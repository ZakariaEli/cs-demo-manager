const fs = require('node:fs');
const path = require('node:path');
const { loadConfig, saveConfig } = require('./config');
const steam = require('./steam');
const gameVersion = require('./gameversion');
const pluginFiles = require('./plugin');
const updater = require('./updater');
const launch = require('./launch');
const timeline = require('./timeline');
const health = require('./health');
const { evaluateCompat } = require('./manifest');
const { LauncherError } = require('./errors');

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// Everything the interface does goes through here. Dependencies can be replaced, which is how the tests run without a
// game, a network or Windows.
function createFlow({ userDataDir, bundledDir, defaultRepo = '', deps = {} }) {
  const d = {
    detectCs2: steam.detectCs2,
    readGameVersion: gameVersion.readGameVersion,
    installPlugin: pluginFiles.installPlugin,
    uninstallPlugin: pluginFiles.uninstallPlugin,
    listPluginReleases: updater.listPluginReleases,
    ensurePlugin: updater.ensurePlugin,
    listCachedPlugins: updater.listCachedPlugins,
    pruneCache: updater.pruneCache,
    isProcessRunning: launch.isProcessRunning,
    killProcess: launch.killProcess,
    spawnGame: launch.spawnGame,
    startHealthMonitor: health.startHealthMonitor,
    sleep,
    ...deps,
  };
  const cacheDir = path.join(userDataDir, 'plugins');

  function getConfig() {
    const config = loadConfig(userDataDir);
    if (!config.repo && defaultRepo) config.repo = defaultRepo;

    return config;
  }

  function setConfig(patch) {
    saveConfig(userDataDir, { ...loadConfig(userDataDir), ...patch });

    return getConfig();
  }

  function bundledDll() {
    const file = bundledDir ? path.join(bundledDir, 'server.dll') : null;

    return file && fs.existsSync(file) ? file : null;
  }

  async function getState() {
    const config = getConfig();
    const cs2 = await d.detectCs2({ override: config.cs2Dir || undefined });
    const game = cs2.valid ? d.readGameVersion(cs2.dir) : { patchVersion: null };
    const cached = d.listCachedPlugins(cacheDir);

    return {
      platform: process.platform,
      config,
      cs2: { dir: cs2.dir, valid: cs2.valid, source: cs2.source, missing: cs2.missing || [] },
      steamRunning: await d.isProcessRunning('steam.exe'),
      gameRunning: await d.isProcessRunning('cs2.exe'),
      game: { patchVersion: game.patchVersion },
      plugins: {
        cached: cached.map((entry) => ({ tag: entry.tag, builtAt: entry.manifest.builtAt, upstreamRef: entry.manifest.upstreamRef || null })),
        hasBundled: Boolean(bundledDll()),
      },
    };
  }

  // download: false only reports whether something newer exists.
  async function checkForUpdate({ download = true } = {}) {
    const config = getConfig();
    if (!config.repo) return { status: 'no-repo' };

    let releases;
    try {
      releases = await d.listPluginReleases(config.repo);
    } catch (error) {
      return { status: 'offline', error: error.message };
    }
    if (releases.length === 0) return { status: 'no-release' };

    const latest = (config.pinnedTag && releases.find((release) => release.tag === config.pinnedTag)) || releases[0];
    if (d.listCachedPlugins(cacheDir).some((entry) => entry.tag === latest.tag)) return { status: 'up-to-date', tag: latest.tag };
    if (!download) return { status: 'update', tag: latest.tag };

    try {
      const plugin = await d.ensurePlugin(latest, cacheDir);
      d.pruneCache(cacheDir, 3);

      return { status: 'updated', tag: plugin.tag };
    } catch (error) {
      return { status: 'error', error: error.message, code: error.code };
    }
  }

  // The plugin to install: the pinned release, else the newest downloaded one, else the DLL shipped with the launcher.
  async function resolvePlugin(config) {
    if (config.autoUpdate) await checkForUpdate({ download: true });

    const cached = d.listCachedPlugins(cacheDir);
    const chosen = (config.pinnedTag && cached.find((entry) => entry.tag === config.pinnedTag)) || cached[0];
    if (chosen) return { tag: chosen.tag, dll: chosen.dll, manifest: chosen.manifest };

    const bundled = bundledDll();

    return bundled ? { tag: 'bundled', dll: bundled, manifest: null } : null;
  }

  function rememberResult(gameVersionText, tag, result) {
    if (!gameVersionText) return;
    const config = loadConfig(userDataDir);
    config.history = { ...config.history, [gameVersionText]: { tag, result } };
    saveConfig(userDataDir, config);
  }

  async function launchDemo({ demoPath, withOverlay = true, force = false, killGame = false }, { onHealth } = {}) {
    launch.validateDemoPath(demoPath);

    const config = getConfig();
    const cs2 = await d.detectCs2({ override: config.cs2Dir || undefined });
    if (!cs2.valid) throw new LauncherError('CS2_NOT_FOUND', 'CS2 was not found. Pick its folder in the settings.', { missing: cs2.missing });
    if (!(await d.isProcessRunning('steam.exe'))) throw new LauncherError('STEAM_NOT_RUNNING', 'Start Steam first, then try again.');

    if (await d.isProcessRunning('cs2.exe')) {
      if (!killGame) return { needsKill: true };
      await d.killProcess('cs2.exe');
      await d.sleep(2000);
    }

    const game = d.readGameVersion(cs2.dir);
    const paths = pluginFiles.getPaths(cs2.dir);
    let plugin = null;
    let compat = { level: 'ok', messages: [] };

    if (withOverlay) {
      plugin = await resolvePlugin(config);
      if (!plugin) {
        throw new LauncherError('PLUGIN_UNAVAILABLE', 'No plugin yet. Run the "Build overlay plugin" workflow on GitHub once, then press "Check for updates".');
      }
      compat = evaluateCompat({ manifest: plugin.manifest, gameVersion: game, history: config.history });
      if (compat.level === 'warn' && !force) return { needsConfirm: true, compat, tag: plugin.tag };

      d.installPlugin(cs2.dir, plugin.dll);
      launch.writeCfg(paths.cfgDir, config);
      setConfig({ installedTag: plugin.tag, lastDemo: demoPath });
    } else {
      d.uninstallPlugin(cs2.dir);
      setConfig({ installedTag: null, lastDemo: demoPath });
    }

    // A fresh log, so the health check only sees this launch.
    fs.rmSync(paths.log, { force: true });

    const launchDemoPath = launch.stageDemoIfNeeded(demoPath, cs2.dir);
    const resolvedDemoFile = launchDemoPath === demoPath ? demoPath : path.join(cs2.dir, 'game', 'csgo', launchDemoPath);
    if (withOverlay) timeline.generateTimelineJson(demoPath, `${resolvedDemoFile}.timeline.json`);
    const args = launch.buildLaunchArgs({ demoPath: launchDemoPath, displayMode: config.displayMode, width: config.width, height: config.height });
    await d.spawnGame(paths.exe, args);

    if (withOverlay) {
      let recorded = false;
      d.startHealthMonitor({
        logPath: paths.log,
        isGameRunning: () => d.isProcessRunning('cs2.exe'),
        onUpdate: (result) => {
          if (!recorded && (result.status === 'ok' || result.status === 'failed')) {
            recorded = true;
            rememberResult(game.patchVersion, plugin.tag, result.status === 'ok' ? 'ok' : 'failed');
          }
          if (onHealth) onHealth(result);
        },
      });
    }

    return { launched: true, pluginTag: plugin ? plugin.tag : null, compat, game: game.patchVersion, logPath: paths.log };
  }

  async function restoreGame() {
    const config = getConfig();
    const cs2 = await d.detectCs2({ override: config.cs2Dir || undefined });
    if (!cs2.valid) throw new LauncherError('CS2_NOT_FOUND', 'CS2 was not found.');
    if (await d.isProcessRunning('cs2.exe')) throw new LauncherError('GAME_RUNNING', 'Close CS2 first.');
    d.uninstallPlugin(cs2.dir);
    setConfig({ installedTag: null });
  }

  return { getConfig, setConfig, getState, checkForUpdate, launchDemo, restoreGame, cacheDir };
}

module.exports = { createFlow };
