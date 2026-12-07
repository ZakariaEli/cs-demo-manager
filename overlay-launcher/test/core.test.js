const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { tempDir, GAME_INFO, makeFakeCs2, makeFakeSteam } = require('./helpers');
const { parseVdf } = require('../core/vdf');
const steam = require('../core/steam');
const gv = require('../core/gameversion');
const gi = require('../core/gameinfo');
const plugin = require('../core/plugin');
const { parseManifest, evaluateCompat } = require('../core/manifest');
const { buildLaunchArgs, buildCfg, validateDemoPath, stageDemoIfNeeded, parseTasklist } = require('../core/launch');
const { analyzeLog } = require('../core/health');
const { accuracyLimit, listWeaponPresets } = require('../core/weapons');
const { buildManifest } = require('../tools/make-manifest');

test('vdf: nested objects, escaped Windows paths and comments', () => {
  const data = parseVdf('// c\n"libraryfolders"\n{\n "0" { "path" "C:\\\\Games\\\\Steam" "apps" { "730" "5" } }\n}\n');
  assert.equal(data.libraryfolders['0'].path, 'C:\\Games\\Steam');
  assert.deepEqual(Object.keys(data.libraryfolders['0'].apps), ['730']);
});

test('steam: registry output and path cleanup', () => {
  assert.equal(steam.parseRegQueryOutput('\r\n    SteamPath    REG_SZ    c:/program files (x86)/steam\r\n'), 'C:\\program files (x86)\\steam');
  assert.equal(steam.parseRegQueryOutput('nothing'), null);
});

test('steam: finds CS2 through libraryfolders.vdf', async () => {
  const root = tempDir();
  const cs2 = makeFakeSteam(root);
  const found = await steam.detectCs2({ steamPathOverride: root });
  assert.equal(found.dir, cs2);
  assert.equal(found.valid, true);
  assert.equal(found.source, 'steam');
});

test('steam: falls back to the default folder and reports a broken install', async () => {
  const root = tempDir();
  const cs2 = makeFakeCs2(root); // no libraryfolders.vdf
  assert.equal((await steam.detectCs2({ steamPathOverride: root })).dir, cs2);
  fs.rmSync(path.join(cs2, 'game', 'bin', 'win64', 'cs2.exe'));
  const broken = await steam.detectCs2({ override: cs2 });
  assert.equal(broken.valid, false);
  assert.equal(broken.missing.length, 1);
  assert.equal((await steam.detectCs2({ steamPathOverride: tempDir() })).dir, null);
});

test('game version: parse, compare and read steam.inf', () => {
  assert.deepEqual(gv.parseVersion('1.41.9.6'), [1, 41, 9, 6]);
  assert.equal(gv.parseVersion('garbage'), null);
  assert.equal(gv.compareVersions([1, 41, 9, 6], [1, 41, 10, 0]), -1);
  assert.equal(gv.compareVersions([1, 42, 0, 0], [1, 41, 99, 9]), 1);
  assert.equal(gv.compareVersions([1, 41, 9, 6], [1, 41, 9, 6]), 0);
  const cs2 = makeFakeCs2(tempDir(), { patchVersion: '1.41.9.6' });
  assert.equal(gv.readGameVersion(cs2).patchVersion, '1.41.9.6');
  fs.rmSync(path.join(cs2, 'game', 'csgo', 'steam.inf'));
  assert.equal(gv.readGameVersion(cs2).patchVersion, null);
});

test('gameinfo: patch is idempotent and unpatch restores the exact file', () => {
  const first = gi.patchGameInfo(GAME_INFO);
  assert.equal(first.ok && first.changed, true);
  assert.match(first.text, /Game\tcsgo\/csdm\n\t\t\tGame\tcsgo\n/);
  assert.equal(gi.patchGameInfo(first.text).changed, false);
  assert.equal(gi.unpatchGameInfo(first.text).text, GAME_INFO);
  assert.equal(gi.patchGameInfo('no search paths here').ok, false);
});

test('plugin: install, reinstall after a game update, uninstall', () => {
  const cs2 = makeFakeCs2(tempDir());
  const dll = path.join(tempDir(), 'server.dll');
  fs.writeFileSync(dll, 'plugin-v1');
  const p = plugin.getPaths(cs2);

  assert.equal(plugin.installPlugin(cs2, dll).gameInfoPatched, true);
  assert.equal(fs.readFileSync(p.dll, 'utf8'), 'plugin-v1');
  assert.equal(fs.readFileSync(p.gameInfoBackup, 'utf8'), GAME_INFO);
  assert.equal(plugin.isPluginInstalled(cs2), true);

  // Steam restores gameinfo.gi (with a new line from Valve) during an update: the next launch patches it again.
  fs.writeFileSync(p.gameInfo, GAME_INFO.replace('Game\tcore', 'Game\tcore\n\t\t\tGame\tnew'));
  fs.writeFileSync(dll, 'plugin-v2');
  assert.equal(plugin.installPlugin(cs2, dll).gameInfoPatched, true);
  assert.equal(fs.readFileSync(p.dll, 'utf8'), 'plugin-v2');

  plugin.uninstallPlugin(cs2);
  assert.equal(plugin.isPluginInstalled(cs2), false);
  const after = fs.readFileSync(p.gameInfo, 'utf8');
  assert.equal(after.includes('csgo/csdm'), false);
  assert.equal(after.includes('Game\tnew'), true, "Valve's new line survives the uninstall");
  assert.equal(fs.existsSync(p.gameInfoBackup), false);
});

test('plugin: a changed gameinfo format is reported, not guessed', () => {
  const cs2 = makeFakeCs2(tempDir());
  fs.writeFileSync(plugin.getPaths(cs2).gameInfo, '"GameInfo" { }');
  const dll = path.join(tempDir(), 'server.dll');
  fs.writeFileSync(dll, 'x');
  assert.throws(() => plugin.installPlugin(cs2, dll), { code: 'GAMEINFO_FORMAT' });
});

test('manifest: validation and compatibility warnings', () => {
  const base = { schema: 1, tag: 'plugin-1', file: 'server.dll', sha256: 'a'.repeat(64), builtAt: '2026-12-06T00:00:00Z' };
  assert.throws(() => parseManifest({ ...base, sha256: 'short' }), { code: 'MANIFEST_INVALID' });
  assert.throws(() => parseManifest({ schema: 2 }), { code: 'MANIFEST_INVALID' });
  const manifest = parseManifest(base);

  const game = { patchVersion: '1.41.9.6', tuple: [1, 41, 9, 6] };
  assert.equal(evaluateCompat({ manifest, gameVersion: game, history: {} }).level, 'ok');
  assert.equal(evaluateCompat({ manifest: { ...manifest, brokenFromGame: '1.41.9.6' }, gameVersion: game, history: {} }).level, 'warn');
  assert.equal(evaluateCompat({ manifest: { ...manifest, brokenFromGame: '1.42.0.0' }, gameVersion: game, history: {} }).level, 'ok');
  const failedBefore = evaluateCompat({ manifest, gameVersion: game, history: { '1.41.9.6': { tag: 'plugin-1', result: 'failed' } } });
  assert.equal(failedBefore.level, 'warn');
  // A failure with an older plugin says nothing about a newer one.
  assert.equal(evaluateCompat({ manifest, gameVersion: game, history: { '1.41.9.6': { tag: 'plugin-0', result: 'failed' } } }).level, 'ok');
  assert.equal(evaluateCompat({ manifest: { ...manifest, notice: 'Heads up' }, gameVersion: game, history: {} }).messages[0], 'Heads up');
  assert.equal(evaluateCompat({ manifest: null, gameVersion: game, history: {} }).level, 'ok');
});

test('launch: arguments, config file and demo path rules', () => {
  const args = buildLaunchArgs({ demoPath: 'C:\\demos\\a b.dem', displayMode: 'windowed', width: 1920, height: 1080 });
  assert.deepEqual(args, ['-insecure', '-novid', '+exec', 'overlaylauncher', '+playdemo', 'C:\\demos\\a b.dem', '-sw', '-width', '1920', '-height', '1080']);
  assert.ok(buildLaunchArgs({ demoPath: 'x.dem', displayMode: 'fullscreen', width: 1, height: 1 }).includes('-fullscreen'));
  assert.ok(buildLaunchArgs({ demoPath: 'x.dem', displayMode: 'borderless', width: 1, height: 1 }).includes('-noborder'));
  assert.equal(args[0], '-insecure', 'the plugin only loads without VAC');

  const cfg = buildCfg({ accuracyGraph: true, accuracyLimit: 77, accuracySmoothing: 999, extraCommands: 'cl_showfps 1\n\n  \u0007bad\nnet_graph 1' });
  assert.match(cfg, /csdm_buttons_overlay 1/);
  assert.match(cfg, /csdm_accuracy_limit 77/);
  assert.match(cfg, /csdm_accuracy_smoothing 32/, 'out of range values are clamped');
  assert.match(cfg, /cl_showfps 1\nbad\nnet_graph 1/);
  assert.doesNotMatch(buildCfg({ accuracyGraph: false }), /csdm_accuracy/);
  assert.match(buildCfg({ accuracyGraph: true, accuracyLimit: 'oops' }), /csdm_accuracy_limit 73/);

  const dir = tempDir();
  const demo = path.join(dir, 'match.dem');
  fs.writeFileSync(demo, 'x');
  assert.doesNotThrow(() => validateDemoPath(demo));
  assert.throws(() => validateDemoPath(path.join(dir, 'none.dem')), { code: 'DEMO_NOT_FOUND' });
  const nonAsciiDemo = path.join(dir, 'démos_match.dem');
  fs.writeFileSync(nonAsciiDemo, 'demo-bytes');
  assert.doesNotThrow(() => validateDemoPath(nonAsciiDemo));
  const fakeCs2 = path.join(dir, 'cs2');
  assert.equal(stageDemoIfNeeded(nonAsciiDemo, fakeCs2), 'replays/_overlay_launch.dem');
  assert.equal(fs.readFileSync(path.join(fakeCs2, 'game', 'csgo', 'replays', '_overlay_launch.dem'), 'utf8'), 'demo-bytes');
  assert.throws(() => validateDemoPath('C:\\demos\\a.txt'), { code: 'DEMO_INVALID' });
  assert.throws(() => validateDemoPath(''), { code: 'DEMO_MISSING' });

  assert.equal(parseTasklist('"cs2.exe","123","Console","1","900,000 K"', 'cs2.exe'), true);
  assert.equal(parseTasklist('INFO: No tasks are running which match the specified criteria.', 'cs2.exe'), false);
});

test('health: reads the plugin log', () => {
  assert.equal(analyzeLog('').status, 'waiting');
  const good = 'Hooked unserialize of network messages\nFailed to connect to WebSocket server.\nCameras file not found at x\n[10] Demo playback started, sequences 0\n';
  assert.equal(analyzeLog(good).status, 'ok');
  assert.equal(analyzeLog('Demo playback started\nSchema: CBasePlayerWeapon::m_iClip1 not found\n').status, 'degraded');
  const failed = analyzeLog('Overlay: hooking Present failed, the overlay is off\nDemo playback started\n');
  assert.equal(failed.status, 'failed');
  assert.equal(failed.problems[0].severity, 'critical');
  assert.equal(analyzeLog('Hooking unserialize of network messages failed, the buttons overlay and voice indicator are off').status, 'failed');
  assert.equal(analyzeLog('Client interface not found, loading C:\\x\\client.dll\nDemo playback started').status, 'ok', 'a normal fallback is not a failure');
});

test('weapons: limit is 34% of the max speed, rounded like the game shows it', () => {
  assert.equal(accuracyLimit(215), 73);
  assert.equal(accuracyLimit(225), 77);
  assert.equal(accuracyLimit(200), 68);
  assert.ok(listWeaponPresets().every((weapon) => weapon.limit === Math.round(weapon.maxSpeed * 0.34)));
});

test('make-manifest: hash, tag and optional status', () => {
  const dll = path.join(tempDir(), 'server.dll');
  fs.writeFileSync(dll, 'hello');
  const m = buildManifest({ dll, tag: 'plugin-x', upstream: 'v3.21.1', tree: 'abc', status: { notice: 'n', brokenFromGame: '1.42.0.0' } });
  assert.equal(m.sha256, '2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824');
  assert.equal(m.notice, 'n');
  assert.equal(parseManifest(m).tag, 'plugin-x');
});
