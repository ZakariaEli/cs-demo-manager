const fs = require('node:fs');
const crypto = require('node:crypto');
const { LauncherError } = require('./errors');

// Turns what the demo analyzer found into the file the in-game timeline reads (<demo>.timeline.json). The structure is
// the one CS Demo Manager writes, so the plugin's timeline, kill arrows and "follow the killer" work as they do there.

// RoundEndReason values of the analyzer, see the plugin's playback_timeline.h.
const ROUND_END_TARGET_SAVED = 12;
const ROUND_END_HOSTAGES_NOT_RESCUED = 13;

// Steam IDs are 17 digits, more than a JavaScript number keeps exactly. They are quoted before parsing so none is
// silently altered if the analyzer wrote them as numbers.
function quoteBigIntegers(text) {
  return text.replace(/("[A-Za-z]*[Ss]team_?[Ii]d"\s*:\s*)(\d{15,})/g, '$1"$2"');
}

function parseMatchJson(text) {
  return JSON.parse(quoteBigIntegers(text));
}

// The analyzer names fields in camelCase, the database that CS Demo Manager builds from it in snake_case: both work.
function pick(object, names, fallback) {
  for (const name of names) {
    if (object && object[name] !== undefined && object[name] !== null) return object[name];
  }

  return fallback;
}

function list(match, names) {
  const found = pick(match, names, []);

  return Array.isArray(found) ? found : [];
}

const str = (value) => (value === undefined || value === null ? '' : String(value));
const num = (value) => (Number.isFinite(Number(value)) ? Number(value) : 0);

function teamOf(round, letter) {
  const nested = pick(round, [`team${letter}`, `team_${letter.toLowerCase()}`], null);
  const get = (flat, snake, inner) => pick(round, [flat, snake], pick(nested, [inner], undefined));

  return {
    name: str(get(`team${letter}Name`, `team_${letter.toLowerCase()}_name`, 'name')),
    side: num(get(`team${letter}Side`, `team_${letter.toLowerCase()}_side`, 'side')),
    score: num(get(`team${letter}Score`, `team_${letter.toLowerCase()}_score`, 'score')),
    economyType: str(get(`team${letter}EconomyType`, `team_${letter.toLowerCase()}_economy_type`, 'economyType')),
  };
}

// How long the round clock runs: read from a round the clock ran out on, else the default of the game mode.
function getRoundDurationSeconds(rounds, tickrate, gameMode) {
  if (tickrate > 0) {
    for (const round of rounds) {
      const clockRanOut = round.endReason === ROUND_END_TARGET_SAVED || round.endReason === ROUND_END_HOSTAGES_NOT_RESCUED;
      if (!clockRanOut || round.endTick <= round.freezeTimeEndTick) continue;
      const seconds = Math.round((round.endTick - round.freezeTimeEndTick) / tickrate);
      if (seconds > 0) return seconds;
    }
  }

  return /scrimmage2v2|wingman/i.test(gameMode) ? 90 : 115;
}

function buildTimeline(match, { checksum, launcherKey } = {}) {
  const tickrate = num(pick(match, ['tickrate', 'tickRate'], 64));
  const gameMode = str(pick(match, ['gameMode', 'game_mode', 'gameModeStr', 'game_mode_str'], ''));

  const rounds = list(match, ['rounds']).map((round) => {
    const teamA = teamOf(round, 'A');
    const teamB = teamOf(round, 'B');
    const winnerSide = num(pick(round, ['winnerSide', 'winner_side'], 0));
    // The score the teams have when the round starts: the analyzer's score already counts the round it ends.
    if (winnerSide !== 0 && winnerSide === teamA.side) teamA.score = Math.max(0, teamA.score - 1);
    if (winnerSide !== 0 && winnerSide === teamB.side) teamB.score = Math.max(0, teamB.score - 1);

    return {
      startTick: num(pick(round, ['startTick', 'start_tick'], 0)),
      freezeTimeEndTick: num(pick(round, ['freezeTimeEndTick', 'freeze_time_end_tick'], 0)),
      endTick: num(pick(round, ['endTick', 'end_tick'], 0)),
      winnerSide,
      endReason: num(pick(round, ['endReason', 'end_reason'], 0)),
      teamA,
      teamB,
    };
  });

  const kills = list(match, ['kills'])
    .map((kill) => ({
      tick: num(pick(kill, ['tick'], 0)),
      killerSide: num(pick(kill, ['killerSide', 'killer_side'], 0)),
      victimSide: num(pick(kill, ['victimSide', 'victim_side'], 0)),
      killerSteamId: str(pick(kill, ['killerSteamId', 'killer_steam_id', 'killerSteamID'], '')),
      victimSteamId: str(pick(kill, ['victimSteamId', 'victim_steam_id', 'victimSteamID'], '')),
      killerName: str(pick(kill, ['killerName', 'killer_name'], '')),
      victimName: str(pick(kill, ['victimName', 'victim_name'], '')),
      weaponName: str(pick(kill, ['weaponName', 'weapon_name'], '')),
      isHeadshot: Boolean(pick(kill, ['isHeadshot', 'is_headshot'], false)),
      penetratedObjects: num(pick(kill, ['penetratedObjects', 'penetrated_objects'], 0)),
    }))
    .sort((a, b) => a.tick - b.tick);

  if (rounds.length === 0 && kills.length === 0) {
    throw new LauncherError('ANALYSIS_EMPTY', 'The analysis found no rounds and no kills in this demo.');
  }

  return {
    checksum: checksum || str(pick(match, ['checksum'], '')),
    roundDurationSeconds: getRoundDurationSeconds(rounds, tickrate, gameMode),
    rounds,
    kills,
    bombPlants: list(match, ['bombsPlanted', 'bombs_planted', 'bombPlants']).map((bomb) => ({
      tick: num(pick(bomb, ['tick'], 0)),
      site: str(pick(bomb, ['site'], '')),
      planterSteamId: str(pick(bomb, ['planterSteamId', 'planter_steam_id'], '')),
    })),
    bombDefuses: list(match, ['bombsDefused', 'bombs_defused', 'bombDefuses']).map((bomb) => ({
      tick: num(pick(bomb, ['tick'], 0)),
      site: str(pick(bomb, ['site'], '')),
      defuserSteamId: str(pick(bomb, ['defuserSteamId', 'defuser_steam_id'], '')),
    })),
    bombExplosions: list(match, ['bombsExploded', 'bombs_exploded', 'bombExplosions']).map((bomb) => ({
      tick: num(pick(bomb, ['tick'], 0)),
      site: str(pick(bomb, ['site'], '')),
    })),
    // The app's highlight playlists are not generated: the timeline, the kill arrows and the round view don't need them.
    highlights: [],
    lowlights: [],
    launcherKey: launcherKey || null,
  };
}

function timelinePathOf(demoPath) {
  return `${demoPath}.timeline.json`;
}

// A key that changes when the demo file changes, so a timeline is rebuilt only when needed.
function demoKey(demoPath) {
  const stat = fs.statSync(demoPath);

  return crypto.createHash('sha1').update(`${stat.size}|${Math.round(stat.mtimeMs)}`).digest('hex');
}

function isTimelineCurrent(demoPath, key) {
  try {
    return JSON.parse(fs.readFileSync(timelinePathOf(demoPath), 'utf8')).launcherKey === key;
  } catch (error) {
    return false;
  }
}

module.exports = { quoteBigIntegers, parseMatchJson, buildTimeline, getRoundDurationSeconds, timelinePathOf, demoKey, isTimelineCurrent };
