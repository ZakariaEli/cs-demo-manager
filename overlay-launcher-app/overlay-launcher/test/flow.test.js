const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const crypto = require('node:crypto');
const { tempDir, makeFakeSteam } = require('./helpers');
const updater = require('../core/updater');
const plugin = require('../core/plugin');
const { createFlow } = require('../core/flow');
const { loadConfig, saveConfig } = require('../core/config');

const sha = (text) => crypto.createHash('sha256').update(text).digest('hex');

// A tiny GitHub: the releases API, release assets, and a redirect like the real download URLs do.
async function startFakeGithub(releases) {
  const hits = { downloads: 0 };
  const server = http.createServer((req, res) => {
    const url = new URL(req.url, 'http://x');
    if (url.pathname === '/repos/me/repo/releases') {
      const base = `http://127.0.0.1:${server.address().port}`;
      const body = releases.map((r) => ({
        tag_name: r.tag,
        draft: Boolean(r.draft),
        prerelease: false,
        published_at: r.builtAt,
        assets: r.noAssets ? [] : [
          { name: 'manifest.json', browser_download_url: `${base}/redirect/${r.tag}/manifest.json` },
          { name: 'server.dll', browser_download_url: `${base}/redirect/${r.tag}/server.dll` },
        ],
      }));
      res.end(JSON.stringify(body));
      return;
    }
    const [, kind, tag, file] = url.pathname.split('/');
    const release = releases.find((r) => r.tag === tag);
    if (kind === 'redirect' && release) {
      res.writeHead(302, { Location: `/files/${tag}/${file}` });
      res.end();
      return;
    }
    if (kind === 'files' && release) {
      hits.downloads++;
      if (file === 'manifest.json') {
        res.end(JSON.stringify({ schema: 1, tag, file: 'server.dll', sha256: sha(release.dll), builtAt: release.builtAt, ...(release.manifestExtra || {}) }));
      } else {
        res.end(release.serveWrongDll ? 'tampered' : release.dll);
      }
      return;
    }
    res.statusCode = 404;
    res.end('nope');
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));

  return { server, hits, apiBase: `http://127.0.0.1:${server.address().port}`, close: () => server.close() };
}

const R2 = { tag: 'plugin-20261207-0600', builtAt: '2026-12-07T06:00:00Z', dll: 'dll-two' };
const R1 = { tag: 'plugin-20261130-0600', builtAt: '2026-11-30T06:00:00Z', dll: 'dll-one' };

test('updater: lists only complete plugin releases, downloads through a redirect, verifies and caches', async () => {
  const gh = await startFakeGithub([
    { tag: 'v9', builtAt: '2026-12-08T00:00:00Z', dll: 'x' },
    { ...R2, draft: true, tag: 'plugin-draft' },
    { ...R1, tag: 'plugin-empty', noAssets: true },
    R2,
    R1,
  ]);
  try {
    const releases = await updater.listPluginReleases('me/repo', { apiBase: gh.apiBase });
    assert.deepEqual(releases.map((r) => r.tag), [R2.tag, R1.tag]);

    const cacheDir = tempDir();
    const first = await updater.ensurePlugin(releases[0], cacheDir);
    assert.equal(first.fromCache, false);
    assert.equal(fs.readFileSync(first.dll, 'utf8'), 'dll-two');
    const downloadsAfterFirst = gh.hits.downloads;
    assert.equal((await updater.ensurePlugin(releases[0], cacheDir)).fromCache, true);
    assert.equal(gh.hits.downloads, downloadsAfterFirst, 'a cached plugin is not downloaded again');

    await updater.ensurePlugin(releases[1], cacheDir);
    assert.deepEqual(updater.listCachedPlugins(cacheDir).map((p) => p.tag), [R2.tag, R1.tag], 'newest first');
    updater.pruneCache(cacheDir, 1);
    assert.deepEqual(updater.listCachedPlugins(cacheDir).map((p) => p.tag), [R2.tag]);
    await assert.rejects(() => updater.listPluginReleases('not a repo', { apiBase: gh.apiBase }), { code: 'REPO_INVALID' });
  } finally {
    gh.close();
  }
});

test('updater: a file that does not match its checksum is discarded', async () => {
  const gh = await startFakeGithub([{ ...R2, serveWrongDll: true }]);
  try {
    const [release] = await updater.listPluginReleases('me/repo', { apiBase: gh.apiBase });
    const cacheDir = tempDir();
    await assert.rejects(() => updater.ensurePlugin(release, cacheDir), { code: 'HASH_MISMATCH' });
    assert.deepEqual(updater.listCachedPlugins(cacheDir), []);
    assert.equal(fs.existsSync(path.join(cacheDir, release.tag)), false);
  } finally {
    gh.close();
  }
});

function setup({ deps = {}, config = {}, bundled = false, gameRunning = false, steamRunning = true } = {}) {
  const root = tempDir();
  const cs2 = makeFakeSteam(root);
  const userDataDir = tempDir();
  const bundledDir = tempDir();
  if (bundled) fs.writeFileSync(path.join(bundledDir, 'server.dll'), 'bundled-dll');
  saveConfig(userDataDir, { ...loadConfig(userDataDir), cs2Dir: cs2, autoUpdate: false, accuracyLimit: 77, ...config });
  const demo = path.join(tempDir(), 'match.dem');
  fs.writeFileSync(demo, 'demo');

  const calls = { spawn: [], killed: [], monitors: [] };
  const state = { gameRunning, steamRunning };
  const flow = createFlow({
    userDataDir,
    bundledDir,
    deps: {
      isProcessRunning: async (name) => (name === 'steam.exe' ? state.steamRunning : state.gameRunning),
      killProcess: async (name) => { calls.killed.push(name); state.gameRunning = false; return true; },
      spawnGame: async (exe, args) => { calls.spawn.push({ exe, args }); return 1234; },
      startHealthMonitor: (options) => { calls.monitors.push(options); },
      sleep: async () => {},
      ...deps,
    },
  });

  return { flow, cs2, demo, userDataDir, calls, state, paths: plugin.getPaths(cs2) };
}

function cachePlugin(userDataDir, tag, dllText, extra = {}) {
  const dir = path.join(userDataDir, 'plugins', tag);
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, 'server.dll'), dllText);
  fs.writeFileSync(path.join(dir, 'manifest.json'), JSON.stringify({ schema: 1, tag, file: 'server.dll', sha256: sha(dllText), builtAt: '2026-12-07T06:00:00Z', ...extra }));
}

test('launch with overlay: installs the plugin, writes the config, starts CS2 with -insecure', async () => {
  const t = setup();
  cachePlugin(t.userDataDir, 'plugin-a', 'dll-a');
  const result = await t.flow.launchDemo({ demoPath: t.demo }, { onHealth() {} });

  assert.equal(result.launched, true);
  assert.equal(result.pluginTag, 'plugin-a');
  assert.equal(fs.readFileSync(t.paths.dll, 'utf8'), 'dll-a');
  assert.match(fs.readFileSync(t.paths.gameInfo, 'utf8'), /csgo\/csdm/);
  assert.match(fs.readFileSync(path.join(t.paths.cfgDir, 'overlaylauncher.cfg'), 'utf8'), /csdm_accuracy_limit 77/);
  assert.equal(t.calls.spawn[0].exe, t.paths.exe);
  assert.equal(t.calls.spawn[0].args[0], '-insecure');
  assert.ok(t.calls.spawn[0].args.includes(t.demo));
  assert.equal(t.flow.getConfig().installedTag, 'plugin-a');
  assert.equal(t.flow.getConfig().lastDemo, t.demo);
});

test('launch records whether the overlay worked and warns before repeating a failure', async () => {
  const t = setup();
  cachePlugin(t.userDataDir, 'plugin-a', 'dll-a');
  const seen = [];
  await t.flow.launchDemo({ demoPath: t.demo }, { onHealth: (r) => seen.push(r.status) });
  t.calls.monitors[0].onUpdate({ status: 'failed', problems: [{ severity: 'critical', line: 'Overlay: hooking Present failed' }], final: false });
  assert.deepEqual(seen, ['failed']);
  assert.deepEqual(t.flow.getConfig().history['1.41.9.6'], { tag: 'plugin-a', result: 'failed' });

  const again = await t.flow.launchDemo({ demoPath: t.demo });
  assert.equal(again.needsConfirm, true);
  assert.equal(t.calls.spawn.length, 1, 'nothing was started while waiting for the user');
  assert.equal((await t.flow.launchDemo({ demoPath: t.demo, force: true })).launched, true);

  // A newer plugin build gets a fresh chance.
  cachePlugin(t.userDataDir, 'plugin-b', 'dll-b', { builtAt: '2026-12-09T06:00:00Z' });
  assert.equal((await t.flow.launchDemo({ demoPath: t.demo })).pluginTag, 'plugin-b');
  t.calls.monitors[2].onUpdate({ status: 'ok', problems: [], final: false });
  assert.equal(t.flow.getConfig().history['1.41.9.6'].result, 'ok');
});

test('launch warns about a known broken game version from the manifest', async () => {
  const t = setup();
  cachePlugin(t.userDataDir, 'plugin-a', 'dll-a', { brokenFromGame: '1.41.9.0', notice: 'Fix coming' });
  const result = await t.flow.launchDemo({ demoPath: t.demo });
  assert.equal(result.needsConfirm, true);
  assert.deepEqual(result.compat.messages[0], 'Fix coming');
  assert.equal(fs.existsSync(t.paths.dll), false, 'nothing is installed before the user decides');
});

test('launch without overlay puts the game back as it was', async () => {
  const t = setup();
  cachePlugin(t.userDataDir, 'plugin-a', 'dll-a');
  await t.flow.launchDemo({ demoPath: t.demo });
  assert.equal(plugin.isPluginInstalled(t.cs2), true);
  const result = await t.flow.launchDemo({ demoPath: t.demo, withOverlay: false });
  assert.equal(result.launched, true);
  assert.equal(plugin.isPluginInstalled(t.cs2), false);
  assert.equal(fs.readFileSync(t.paths.gameInfo, 'utf8').includes('csgo/csdm'), false);
  assert.equal(t.flow.getConfig().installedTag, null);
});

test('launch: Steam, running game, missing plugin and bad demo are handled with clear errors', async () => {
  let t = setup({ steamRunning: false });
  await assert.rejects(() => t.flow.launchDemo({ demoPath: t.demo }), { code: 'STEAM_NOT_RUNNING' });

  t = setup({ gameRunning: true });
  cachePlugin(t.userDataDir, 'plugin-a', 'dll-a');
  assert.deepEqual(await t.flow.launchDemo({ demoPath: t.demo }), { needsKill: true });
  assert.equal(t.calls.spawn.length, 0);
  assert.equal((await t.flow.launchDemo({ demoPath: t.demo, killGame: true })).launched, true);
  assert.deepEqual(t.calls.killed, ['cs2.exe']);

  t = setup();
  await assert.rejects(() => t.flow.launchDemo({ demoPath: t.demo }), { code: 'PLUGIN_UNAVAILABLE' });
  t = setup({ bundled: true });
  assert.equal((await t.flow.launchDemo({ demoPath: t.demo })).pluginTag, 'bundled');
  assert.equal(fs.readFileSync(t.paths.dll, 'utf8'), 'bundled-dll');
  await assert.rejects(() => t.flow.launchDemo({ demoPath: path.join(tempDir(), 'x.dem') }), { code: 'DEMO_NOT_FOUND' });

  t = setup({ config: { cs2Dir: path.join(tempDir(), 'missing') } });
  await assert.rejects(() => t.flow.launchDemo({ demoPath: t.demo }), { code: 'CS2_NOT_FOUND' });
});

test('auto update: a launch downloads the newest plugin, an offline launch keeps the cached one', async () => {
  const gh = await startFakeGithub([R2, R1]);
  try {
    const apiDeps = { listPluginReleases: (repo) => updater.listPluginReleases(repo, { apiBase: gh.apiBase }) };
    const t = setup({ config: { autoUpdate: true, repo: 'me/repo' }, deps: apiDeps });
    assert.equal((await t.flow.checkForUpdate({ download: false })).status, 'update');
    const result = await t.flow.launchDemo({ demoPath: t.demo });
    assert.equal(result.pluginTag, R2.tag);
    assert.equal(fs.readFileSync(t.paths.dll, 'utf8'), 'dll-two');
    assert.equal((await t.flow.checkForUpdate()).status, 'up-to-date');

    gh.close();
    const offline = await t.flow.launchDemo({ demoPath: t.demo, force: true });
    assert.equal(offline.pluginTag, R2.tag, 'the launch still works without a network');
    assert.equal((await t.flow.checkForUpdate()).status, 'offline');
  } finally {
    gh.close();
  }
});

test('update check: no repository, no release, pinned version', async () => {
  let t = setup();
  assert.equal((await t.flow.checkForUpdate()).status, 'no-repo');
  t = setup({ config: { repo: 'me/repo' }, deps: { listPluginReleases: async () => [] } });
  assert.equal((await t.flow.checkForUpdate()).status, 'no-release');

  const gh = await startFakeGithub([R2, R1]);
  try {
    t = setup({ config: { repo: 'me/repo', pinnedTag: R1.tag, autoUpdate: true }, deps: { listPluginReleases: (repo) => updater.listPluginReleases(repo, { apiBase: gh.apiBase }) } });
    assert.equal((await t.flow.launchDemo({ demoPath: t.demo })).pluginTag, R1.tag, 'a pinned version stays');
  } finally {
    gh.close();
  }
});

test('restore: removes the plugin and refuses while the game runs', async () => {
  const t = setup();
  cachePlugin(t.userDataDir, 'plugin-a', 'dll-a');
  await t.flow.launchDemo({ demoPath: t.demo });
  t.state.gameRunning = true;
  await assert.rejects(() => t.flow.restoreGame(), { code: 'GAME_RUNNING' });
  t.state.gameRunning = false;
  await t.flow.restoreGame();
  assert.equal(plugin.isPluginInstalled(t.cs2), false);
  const state = await t.flow.getState();
  assert.equal(state.cs2.valid, true);
  assert.equal(state.game.patchVersion, '1.41.9.6');
  assert.deepEqual(state.plugins.cached.map((p) => p.tag), ['plugin-a']);
});
