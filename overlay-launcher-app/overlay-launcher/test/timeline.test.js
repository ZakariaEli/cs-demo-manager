const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { tempDir, makeFakeSteam } = require('./helpers');
const { quoteBigIntegers, parseMatchJson, buildTimeline, getRoundDurationSeconds, timelinePathOf, demoKey, isTimelineCurrent } = require('../core/timeline');
const { getAnalyzerPath, analyzeDemo } = require('../core/analyzer');
const { createFlow } = require('../core/flow');
const { loadConfig, saveConfig } = require('../core/config');
const { buildCfg } = require('../core/launch');

// A match as the analyzer writes it (camelCase), Steam IDs as bare numbers to prove they survive.
const MATCH_JSON = `{
  "checksum": "abc", "tickrate": 64, "gameMode": "premier",
  "rounds": [
    { "number": 1, "startTick": 1000, "freezeTimeEndTick": 1500, "endTick": 8000, "endReason": 8, "winnerSide": 3,
      "teamAName": "Alpha", "teamASide": 3, "teamAScore": 1, "teamAEconomyType": "pistol",
      "teamBName": "Bravo", "teamBSide": 2, "teamBScore": 0, "teamBEconomyType": "pistol" },
    { "number": 2, "startTick": 8500, "freezeTimeEndTick": 9000, "endTick": 16000, "endReason": 12, "winnerSide": 2,
      "teamAName": "Alpha", "teamASide": 3, "teamAScore": 1, "teamAEconomyType": "eco",
      "teamBName": "Bravo", "teamBSide": 2, "teamBScore": 1, "teamBEconomyType": "full" }
  ],
  "kills": [
    { "tick": 5000, "killerSteamId": 76561198012345678, "killerName": "me", "killerSide": 3, "victimSteamId": 76561198087654321, "victimName": "foe", "victimSide": 2, "weaponName": "AK-47", "isHeadshot": true, "penetratedObjects": 1 },
    { "tick": 3000, "killerSteamId": "76561198087654321", "killerName": "foe", "killerSide": 2, "victimSteamId": "76561198011111111", "victimName": "mate", "victimSide": 3, "weaponName": "AWP", "isHeadshot": false, "penetratedObjects": 0 }
  ],
  "bombsPlanted": [{ "tick": 12000, "site": "A", "planterSteamId": 76561198087654321 }],
  "bombsDefused": [], "bombsExploded": [{ "tick": 15000, "site": "A" }]
}`;

test('timeline: Steam IDs keep all their digits and the file has the shape the plugin reads', () => {
  assert.equal(quoteBigIntegers('{"killerSteamId":76561198012345678}'), '{"killerSteamId":"76561198012345678"}');
  assert.equal(quoteBigIntegers('{"tick":76561198012345678}'), '{"tick":76561198012345678}', 'only Steam ID fields are touched');
  const timeline = buildTimeline(parseMatchJson(MATCH_JSON), { checksum: 'key1', launcherKey: 'key1' });

  assert.equal(timeline.checksum, 'key1');
  assert.deepEqual(timeline.kills.map((k) => k.tick), [3000, 5000], 'kills are in order');
  assert.equal(timeline.kills[1].killerSteamId, '76561198012345678');
  assert.equal(timeline.kills[1].isHeadshot, true);
  assert.equal(timeline.kills[1].penetratedObjects, 1);
  assert.equal(timeline.kills[1].weaponName, 'AK-47');
  assert.equal(timeline.rounds.length, 2);
  assert.equal(timeline.rounds[0].freezeTimeEndTick, 1500);
  assert.equal(timeline.rounds[0].teamA.economyType, 'pistol');
  assert.deepEqual([timeline.rounds[0].teamA.score, timeline.rounds[0].teamB.score], [0, 0], 'scores are those at the start of the round');
  assert.deepEqual([timeline.rounds[1].teamA.score, timeline.rounds[1].teamB.score], [1, 0]);
  assert.equal(timeline.bombPlants[0].site, 'A');
  assert.equal(timeline.bombPlants[0].planterSteamId, '76561198087654321');
  assert.equal(timeline.bombExplosions.length, 1);
  assert.deepEqual([timeline.highlights, timeline.lowlights], [[], []]);
  assert.equal(timeline.roundDurationSeconds, Math.round((16000 - 9000) / 64), 'read from the round where the clock ran out');
});

test('timeline: snake_case fields and nested teams are understood too', () => {
  const match = { tickrate: 128, game_mode: 'wingman',
    rounds: [{ start_tick: 10, freeze_time_end_tick: 20, end_tick: 30, end_reason: 8, winner_side: 2, teamA: { name: 'A', side: 2, score: 3, economyType: 'full' }, teamB: { name: 'B', side: 3, score: 2 } }],
    kills: [{ tick: 25, killer_steam_id: '1', victim_steam_id: '2', killer_name: 'k', victim_name: 'v', weapon_name: 'Glock-18', is_headshot: 1, killer_side: 2, victim_side: 3 }],
    bombs_planted: [{ tick: 5, site: 'B', planter_steam_id: '1' }] };
  const t = buildTimeline(match);
  assert.equal(t.rounds[0].teamA.name, 'A');
  assert.equal(t.rounds[0].teamA.score, 2, 'winner side 2 = team A: one point less at the start');
  assert.equal(t.rounds[0].teamB.score, 2);
  assert.equal(t.kills[0].killerName, 'k');
  assert.equal(t.kills[0].isHeadshot, true);
  assert.equal(t.bombPlants[0].site, 'B');
  assert.equal(t.roundDurationSeconds, 90, 'wingman rounds are 90 seconds');
  assert.throws(() => buildTimeline({ rounds: [], kills: [] }), { code: 'ANALYSIS_EMPTY' });
  assert.equal(getRoundDurationSeconds([], 64, 'premier'), 115);
});

test('timeline: the key follows the demo file', () => {
  const dir = tempDir();
  const demo = path.join(dir, 'a.dem');
  fs.writeFileSync(demo, 'one');
  const key = demoKey(demo);
  assert.equal(isTimelineCurrent(demo, key), false);
  fs.writeFileSync(timelinePathOf(demo), JSON.stringify({ launcherKey: key }));
  assert.equal(isTimelineCurrent(demo, key), true);
  fs.writeFileSync(demo, 'one-changed');
  assert.notEqual(demoKey(demo), key);
  assert.equal(isTimelineCurrent(demo, demoKey(demo)), false);
});

test('analyzer: program path, a failed run, a demo cut short, a missing program', async () => {
  assert.match(getAnalyzerPath({ isPackaged: true, resourcesPath: 'C:\\app\\resources', platform: 'win32', arch: 'x64' }), /app\.asar\.unpacked.*windows-x64.*csda\.exe$/);
  assert.match(getAnalyzerPath({ isPackaged: false, appPath: '/dev/app', platform: 'win32', arch: 'x64' }), /node_modules.*cs-demo-analyzer.*dist.*bin.*windows-x64/);
  assert.throws(() => getAnalyzerPath({ isPackaged: false, appPath: '/', platform: 'freebsd', arch: 'x64' }), { code: 'ANALYZER_UNSUPPORTED' });

  const ok = await analyzeDemo({ demoPath: 'x.dem', outputDir: path.join(tempDir(), 'out'), source: 'faceit',
    runner: async (o) => { assert.equal(o.format, 'json'); assert.equal(o.source, 'faceit'); fs.writeFileSync(path.join(o.outputFolderPath, 'abc.json'), MATCH_JSON); } });
  assert.equal(ok.rounds.length, 2);

  await assert.rejects(() => analyzeDemo({ demoPath: 'x.dem', outputDir: tempDir(), runner: async () => { throw new Error('boom'); } }), { code: 'ANALYSIS_FAILED' });

  const cut = await analyzeDemo({ demoPath: 'x.dem', outputDir: tempDir(),
    runner: async (o) => { fs.writeFileSync(path.join(o.outputFolderPath, 'abc.json'), MATCH_JSON); o.onStderr('ErrUnexpectedEndOfDemo'); throw new Error('exit 1'); } });
  assert.equal(cut.kills.length, 2, 'a demo that stops early is analysed up to there');

  await assert.rejects(() => analyzeDemo({ demoPath: 'x.dem', outputDir: tempDir(), runner: async () => {} }), { code: 'ANALYSIS_FAILED' });
  await assert.rejects(() => analyzeDemo({ demoPath: 'x.dem', outputDir: tempDir(), executablePath: path.join(tempDir(), 'none.exe') }), { code: 'ANALYZER_MISSING' });
});

function setup(analyzeDemoImpl, configExtra = {}) {
  const cs2 = makeFakeSteam(tempDir());
  const userDataDir = tempDir();
  saveConfig(userDataDir, { ...loadConfig(userDataDir), cs2Dir: cs2, autoUpdate: false, ...configExtra });
  const dir = path.join(userDataDir, 'plugins', 'plugin-a');
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, 'server.dll'), 'dll');
  fs.writeFileSync(path.join(dir, 'manifest.json'), JSON.stringify({ schema: 1, tag: 'plugin-a', file: 'server.dll', sha256: require('node:crypto').createHash('sha256').update('dll').digest('hex'), builtAt: '2026-12-07T00:00:00Z' }));
  const calls = { analyze: 0, spawn: [] };
  const flow = createFlow({ userDataDir, safeDemoDir: tempDir('safe-'), deps: {
    isProcessRunning: async (n) => n === 'steam.exe', spawnGame: async (e, a) => { calls.spawn.push(a); return 1; }, startHealthMonitor: () => {},
    analyzeDemo: async (o) => { calls.analyze++; return analyzeDemoImpl(o); } } });
  const demo = path.join(tempDir(), 'match.dem');
  fs.writeFileSync(demo, 'demo-bytes');

  return { flow, demo, calls };
}

test('launch builds the timeline next to the demo, once, and shows progress', async () => {
  const t = setup(async () => parseMatchJson(MATCH_JSON));
  const progress = [];
  const first = await t.flow.launchDemo({ demoPath: t.demo }, { onProgress: (p) => progress.push(p.stage) });
  assert.deepEqual(first.timeline, { status: 'created', rounds: 2, kills: 2 });
  assert.deepEqual(progress, ['analyzing']);
  const file = JSON.parse(fs.readFileSync(`${t.demo}.timeline.json`, 'utf8'));
  assert.equal(file.kills.length, 2);
  assert.equal(file.kills[1].killerSteamId, '76561198012345678');

  const second = await t.flow.launchDemo({ demoPath: t.demo });
  assert.equal(second.timeline.status, 'cached');
  assert.equal(t.calls.analyze, 1, 'the same demo is analysed once');
  assert.equal(t.calls.spawn.length, 2);
});

test('launch: a failed analysis never blocks the demo, and the timeline can be turned off', async () => {
  const failing = setup(async () => { throw Object.assign(new Error('the analyzer crashed'), { code: 'ANALYSIS_FAILED' }); });
  const result = await failing.flow.launchDemo({ demoPath: failing.demo });
  assert.equal(result.launched, true);
  assert.equal(result.timeline.status, 'failed');
  assert.equal(result.timeline.code, 'ANALYSIS_FAILED');
  assert.equal(failing.calls.spawn.length, 1, 'CS2 still starts');
  assert.equal(fs.existsSync(`${failing.demo}.timeline.json`), false);
  assert.match(await failing.flow.getDiagnostics(), /ANALYSIS_FAILED: the analyzer crashed/);

  const off = setup(async () => parseMatchJson(MATCH_JSON), { timeline: false });
  assert.equal((await off.flow.launchDemo({ demoPath: off.demo })).timeline.status, 'off');
  assert.equal(off.calls.analyze, 0);
  const plain = setup(async () => parseMatchJson(MATCH_JSON));
  assert.equal((await plain.flow.launchDemo({ demoPath: plain.demo, withOverlay: false })).timeline.status, 'off', 'no overlay, no timeline');
});

test('config file: follow the killer and the demo source reach the game', () => {
  assert.match(buildCfg({ followKiller: true }), /csdm_follow_killer 1/);
  assert.match(buildCfg({ followKiller: false }), /csdm_follow_killer 0/);
});
