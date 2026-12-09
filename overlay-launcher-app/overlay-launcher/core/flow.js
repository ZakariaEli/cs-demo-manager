const fs = require('node:fs');
const path = require('node:path');
const { loadConfig, saveConfig } = require('./config');
const steam = require('./steam');
const gameVersion = require('./gameversion');
const pluginFiles = require('./plugin');
const updater = require('./updater');
const launch = require('./launch');
const health = require('./health');
const { evaluateCompat } = require('./manifest');
const { LauncherError } = require('./errors');
const demo = require('./demo');
const analyzer = require('./analyzer');
const timelineFile = require('./timeline');
const os = require('node:os');
const { silentLogger } = require('./logger');
const { buildReport } = require('./diagnostics');

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// Everything the interface does goes through here. Dependencies can be replaced, which is how the tests run without a
// game, a network or Windows.
function createFlow({ userDataDir, bundledDir, defaultRepo = '', deps = {}, log = silentLogger, safeDemoDir, appVersion = 'dev', system = process.platform, analyzerPath }) {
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
    analyzeDemo: (options) => analyzer.analyzeDemo({ executablePath: analyzerPath, ...options }),
    prepareDemo: (demoPath) => demo.prepareDemo(demoPath, safeDemoDir ? { safeDir: safeDemoDir } : {}),
    sleep,
    ...deps,
  };
  const cacheDir = path.join(userDataDir, 'plugins');
  const memory = { lastError: null, lastLaunch: null, health: null };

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
      log.error(`Update check failed: ${error.message}`);
      const code = error.details && error.details.statusCode;
      if (code === 404) return { status: 'not-found', error: error.message };
      if (code === 403 || code === 429) return { status: 'rate-limited', error: error.message };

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

  // The match timeline: the demo is analysed once, the result is kept next to the demo. Never fatal: without it the
  // overlay and the demo work, only the kills and rounds are missing from the timeline.
  async function ensureTimeline(demoPath, config, onProgress) {
    if (!config.timeline) return { status: 'off' };

    try {
      const key = timelineFile.demoKey(demoPath);
      if (timelineFile.isTimelineCurrent(demoPath, key)) return { status: 'cached' };

      if (onProgress) onProgress({ stage: 'analyzing' });
      log.info('Analyzing the demo to build the timeline');
      const outputDir = path.join(os.tmpdir(), `overlay-analysis-${process.pid}-${Date.now()}`);
      try {
        const match = await d.analyzeDemo({ demoPath, outputDir, source: config.demoSource || 'valve' });
        const timeline = timelineFile.buildTimeline(match, { checksum: key, launcherKey: key });
        fs.writeFileSync(timelineFile.timelinePathOf(demoPath), JSON.stringify(timeline));
        log.info(`Timeline created: ${timeline.rounds.length} rounds, ${timeline.kills.length} kills`);

        return { status: 'created', rounds: timeline.rounds.length, kills: timeline.kills.length };
      } finally {
        fs.rmSync(outputDir, { recursive: true, force: true });
      }
    } catch (error) {
      log.error(`Timeline failed: ${error.code || 'UNKNOWN'}: ${error.message}`);
      memory.lastError = { code: error.code || 'UNKNOWN', message: error.message };

      return { status: 'failed', code: error.code || 'UNKNOWN', error: error.message };
    }
  }

  async function launchDemo(options, hooks = {}) {
    try {
      const result = await launchDemoUnsafe(options, hooks);
      memory.lastLaunch = { ...result, demo: undefined };
      log.info(`Launch result: ${JSON.stringify({ ...result, compat: undefined })}`);

      return result;
    } catch (error) {
      memory.lastError = { code: error.code || 'UNKNOWN', message: error.message };
      log.error(`Launch failed: ${error.code || 'UNKNOWN'}: ${error.message}`);
      throw error;
    }
  }

  async function launchDemoUnsafe({ demoPath, withOverlay = true, force = false, killGame = false }, { onHealth, onProgress } = {}) {
    launch.validateDemoPath(demoPath);
    log.info(`Launch requested: overlay ${withOverlay}, force ${force}, kill ${killGame}`);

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

    const prepared = d.prepareDemo(demoPath);
    if (prepared.copied) log.info('The demo path has special characters: the demo was copied to a plain folder.');
    const timeline = withOverlay ? await ensureTimeline(prepared.path, config, onProgress) : { status: 'off' };
    const args = launch.buildLaunchArgs({ demoPath: prepared.path, displayMode: config.displayMode, width: config.width, height: config.height });
    await d.spawnGame(paths.exe, args);

    if (withOverlay) {
      let recorded = false;
      d.startHealthMonitor({
        logPath: paths.log,
        isGameRunning: () => d.isProcessRunning('cs2.exe'),
        onUpdate: (result) => {
          memory.health = result;
          log.info(`Overlay status: ${result.status}${result.problems.length ? ` (${result.problems.length} problems)` : ''}`);
          if (!recorded && (result.status === 'ok' || result.status === 'failed')) {
            recorded = true;
            rememberResult(game.patchVersion, plugin.tag, result.status === 'ok' ? 'ok' : 'failed');
          }
          if (onHealth) onHealth(result);
        },
      });
    }

    return { launched: true, pluginTag: plugin ? plugin.tag : null, compat, game: game.patchVersion, logPath: paths.log, demoCopied: prepared.copied, timeline };
  }

  async function restoreGame() {
    const config = getConfig();
    const cs2 = await d.detectCs2({ override: config.cs2Dir || undefined });
    if (!cs2.valid) throw new LauncherError('CS2_NOT_FOUND', 'CS2 was not found.');
    if (await d.isProcessRunning('cs2.exe')) throw new LauncherError('GAME_RUNNING', 'Close CS2 first.');
    d.uninstallPlugin(cs2.dir);
    setConfig({ installedTag: null });
  }

  function tailOf(file, lines = 40) {
    try {
      return fs.readFileSync(file, 'utf8').split(/\r?\n/).filter(Boolean).slice(-lines);
    } catch (error) {
      return [];
    }
  }

  // The text a friend copies and sends: what is installed, what failed, and the end of both logs.
  async function getDiagnostics() {
    const state = await getState();
    const pluginLog = state.cs2.valid ? tailOf(pluginFiles.getPaths(state.cs2.dir).log) : [];

    return buildReport({ appVersion, system, state, lastError: memory.lastError, lastLaunch: memory.lastLaunch, health: memory.health, launcherLog: log.tail(40), pluginLog });
  }

  // Forgets the places the user moved the overlay panels to.
  async function resetLayout() {
    const config = getConfig();
    const cs2 = await d.detectCs2({ override: config.cs2Dir || undefined });
    if (!cs2.valid) throw new LauncherError('CS2_NOT_FOUND', 'CS2 was not found.');
    fs.rmSync(path.join(pluginFiles.getPaths(cs2.dir).cfgDir, 'overlay_layout.txt'), { force: true });
  }

  return { getConfig, setConfig, getState, checkForUpdate, launchDemo, restoreGame, getDiagnostics, resetLayout, cacheDir };
}

module.exports = { createFlow };
