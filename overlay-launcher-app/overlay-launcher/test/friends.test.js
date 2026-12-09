const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { tempDir, makeFakeSteam } = require('./helpers');
const { isSafePath, prepareDemo } = require('../core/demo');
const { createLogger } = require('../core/logger');
const { buildReport, redact } = require('../core/diagnostics');
const { createFlow } = require('../core/flow');
const { loadConfig, saveConfig } = require('../core/config');
const { LauncherError } = require('../core/errors');
const plugin = require('../core/plugin');

test('demo: a path with accents is copied once to a plain folder, an ordinary path is left alone', () => {
  const safeDir = tempDir('safe-');
  const plain = path.join(tempDir(), 'match.dem');
  fs.writeFileSync(plain, 'abc');
  assert.deepEqual(prepareDemo(plain, { safeDir }), { path: plain, copied: false, reused: false });

  const accented = path.join(tempDir(), 'Téléchargements', 'Match été.dem');
  fs.mkdirSync(path.dirname(accented), { recursive: true });
  fs.writeFileSync(accented, 'demo-bytes');
  assert.equal(isSafePath(accented), false);

  const first = prepareDemo(accented, { safeDir });
  assert.equal(first.copied, true);
  assert.equal(isSafePath(first.path), true, 'the copy has a plain path');
  assert.match(path.basename(first.path), /^Match_t_-[0-9a-f]{8}\.dem$/);
  assert.equal(fs.readFileSync(first.path, 'utf8'), 'demo-bytes');

  const again = prepareDemo(accented, { safeDir });
  assert.equal(again.path, first.path);
  assert.equal(again.copied, false, 'the same demo is not copied twice');
});

test('demo: only the newest copies are kept, with their side files', () => {
  const safeDir = tempDir('safe-');
  const dir = path.join(tempDir(), 'é');
  fs.mkdirSync(dir);
  const made = [];
  for (let i = 0; i < 5; i++) {
    const file = path.join(dir, `d${i}é.dem`);
    fs.writeFileSync(file, `demo${i}`);
    const copy = prepareDemo(file, { safeDir, keep: 2 });
    fs.writeFileSync(`${copy.path}.timeline.json`, '{}');
    const when = new Date(Date.now() + i * 1000);
    fs.utimesSync(copy.path, when, when);
    made.push(copy.path);
  }
  const left = fs.readdirSync(safeDir).filter((n) => n.endsWith('.dem'));
  assert.ok(left.length <= 3, `kept ${left.length}`);
  assert.equal(fs.existsSync(made[4]), true);
  assert.equal(fs.existsSync(made[0]), false);
  assert.equal(fs.existsSync(`${made[0]}.timeline.json`), false, 'side files go with their demo');
});

test('logger: appends, returns the end and rotates', () => {
  const file = path.join(tempDir(), 'sub', 'launcher.log');
  const log = createLogger(file, { maxBytes: 200 });
  for (let i = 0; i < 12; i++) log.info(`line ${i} ${'x'.repeat(20)}`);
  log.error('boom');
  const tail = log.tail(3);
  assert.equal(tail.length, 3);
  assert.match(tail[2], /\[ERROR\] boom/);
  assert.equal(fs.existsSync(`${file}.old`), true, 'a big log is rotated');
  assert.deepEqual(createLogger(path.join(tempDir(), 'none.log')).tail(), []);
});

test('diagnostics: a readable report without the home folder', () => {
  const state = {
    cs2: { dir: 'C:\\Users\\Fahd\\Steam\\cs2', source: 'steam', valid: true, missing: [] },
    game: { patchVersion: '1.41.9.6' }, steamRunning: true, gameRunning: false,
    plugins: { cached: [{ tag: 'plugin-20261207-0600' }], hasBundled: false },
    config: { installedTag: 'plugin-20261207-0600', repo: 'me/repo', autoUpdate: true, pinnedTag: null },
  };
  const report = buildReport({
    appVersion: '1.1.0', system: 'win32 10.0', state, lastError: { code: 'STEAM_NOT_RUNNING', message: 'Start Steam first.' }, lastLaunch: null,
    health: { status: 'failed', problems: [{ severity: 'critical', line: 'Overlay: hooking Present failed' }] },
    launcherLog: ['a'], pluginLog: [],
  }, 'C:\\Users\\Fahd');
  assert.match(report, /CS2 version: 1\.41\.9\.6/);
  assert.match(report, /STEAM_NOT_RUNNING: Start Steam first\./);
  assert.match(report, /critical: Overlay: hooking Present failed/);
  assert.match(report, /%USERPROFILE%\\Steam\\cs2/);
  assert.doesNotMatch(report, /Fahd/);
  assert.equal(redact('abc', ''), 'abc');
});

function setup(extra = {}) {
  const cs2 = makeFakeSteam(tempDir());
  const userDataDir = tempDir();
  const safeDir = tempDir('safe-');
  saveConfig(userDataDir, { ...loadConfig(userDataDir), cs2Dir: cs2, autoUpdate: false });
  const dll = path.join(userDataDir, 'plugins', 'plugin-a');
  fs.mkdirSync(dll, { recursive: true });
  fs.writeFileSync(path.join(dll, 'server.dll'), 'dll');
  fs.writeFileSync(path.join(dll, 'manifest.json'), JSON.stringify({ schema: 1, tag: 'plugin-a', file: 'server.dll', sha256: require('node:crypto').createHash('sha256').update('dll').digest('hex'), builtAt: '2026-12-07T00:00:00Z' }));
  const spawned = [];
  const logLines = [];
  const flow = createFlow({
    userDataDir, safeDemoDir: safeDir, appVersion: '1.1.0',
    log: { info: (m) => logLines.push(m), error: (m) => logLines.push(`E ${m}`), tail: () => logLines.slice(-40) },
    deps: {
      isProcessRunning: async (name) => name === 'steam.exe',
      spawnGame: async (exe, args) => { spawned.push(args); return 1; },
      startHealthMonitor: () => {},
      ...extra,
    },
  });

  return { flow, cs2, userDataDir, spawned, logLines };
}

test('launch: a demo in an accented folder is played from a plain copy', async () => {
  const t = setup();
  const dir = path.join(tempDir(), 'Téléchargements');
  fs.mkdirSync(dir);
  const demo = path.join(dir, 'partie.dem');
  fs.writeFileSync(demo, 'bytes');
  const result = await t.flow.launchDemo({ demoPath: demo });
  assert.equal(result.demoCopied, true);
  const played = t.spawned[0][t.spawned[0].indexOf('+playdemo') + 1];
  assert.notEqual(played, demo);
  assert.equal(/^[\x20-\x7E]*$/.test(played), true);
  assert.equal(fs.readFileSync(played, 'utf8'), 'bytes');
  assert.equal(t.flow.getConfig().lastDemo, demo, 'the user keeps seeing their own file');
});

test('diagnostics: the last error and the logs come out of the flow', async () => {
  const t = setup({ isProcessRunning: async () => false });
  const demo = path.join(tempDir(), 'a.dem');
  fs.writeFileSync(demo, 'x');
  await assert.rejects(() => t.flow.launchDemo({ demoPath: demo }), { code: 'STEAM_NOT_RUNNING' });
  const report = await t.flow.getDiagnostics();
  assert.match(report, /STEAM_NOT_RUNNING/);
  assert.match(report, /Launcher log/);
  assert.match(report, /Launch failed: STEAM_NOT_RUNNING/);
  assert.match(report, /Steam running: false/);
});

test('update check: a private or wrong repository and the GitHub limit are named', async () => {
  const failing = (statusCode) => async () => { throw new LauncherError('NETWORK', 'x', { statusCode }); };
  for (const [code, status] of [[404, 'not-found'], [403, 'rate-limited'], [429, 'rate-limited'], [500, 'offline']]) {
    const t = setup({ listPluginReleases: failing(code) });
    t.flow.setConfig({ repo: 'me/repo' });
    assert.equal((await t.flow.checkForUpdate()).status, status);
  }
});

test('reset layout deletes the saved places of the panels', async () => {
  const t = setup();
  const file = path.join(plugin.getPaths(t.cs2).cfgDir, 'overlay_layout.txt');
  fs.writeFileSync(file, 'graph 0.1 0.1 640 250\n');
  await t.flow.resetLayout();
  assert.equal(fs.existsSync(file), false);
  await t.flow.resetLayout(); // nothing left: still fine
});
