const fs = require('node:fs');

function toTeamSide(value) {
  if (value === 2 || value === '2' || value === 'T' || value === 'TERRORIST') return 2;
  if (value === 3 || value === '3' || value === 'CT') return 3;
  return 0;
}

function generateTimelineJson(demoPath, outputPath = `${demoPath}.timeline.json`) {
  if (fs.existsSync(outputPath)) return outputPath;
try {
  const stat = fs.statSync(demoPath);
  if (stat.size < 16) return null;
  const header = Buffer.alloc(8);
  const fd = fs.openSync(demoPath, 'r');
  fs.readSync(fd, header, 0, 8, 0);
  fs.closeSync(fd);
  if (!header.toString('ascii').startsWith('PBDEMS2')) return null;
} catch {
  return null;
}
  
  let parseEvents;
  try {
    ({ parseEvents } = require('@laihoe/demoparser2'));
  } catch {
    return null;
  }
  if (typeof parseEvents !== 'function') return null;

  let events;
  try {
    events = parseEvents(
      demoPath,
      ['round_start', 'round_freeze_end', 'round_end', 'player_death', 'bomb_planted', 'bomb_defused', 'bomb_exploded'],
      ['team_num'],
      [],
    );
  } catch {
    return null;
  }
  if (!Array.isArray(events) || events.length === 0) return null;

  const rounds = [];
  const kills = [];
  const bombPlants = [];
  const bombDefuses = [];
  const bombExplosions = [];
  let currentRound = null;

  for (const ev of events) {
    const tick = Number(ev.tick) || 0;
    const name = ev.event_name;

    if (name === 'round_start') {
      if (currentRound) {
        if (!currentRound.endTick) currentRound.endTick = tick;
        rounds.push(currentRound);
      }
      currentRound = { startTick: tick, freezeTimeEndTick: tick, endTick: 0, winnerSide: 0, endReason: 0 };
    } else if (name === 'round_freeze_end') {
      if (currentRound) currentRound.freezeTimeEndTick = tick;
    } else if (name === 'round_end') {
      if (currentRound) {
        currentRound.endTick = tick;
        currentRound.winnerSide = toTeamSide(ev.winner);
        currentRound.endReason = Number(ev.reason) || 0;
        rounds.push(currentRound);
        currentRound = null;
      }
    } else if (name === 'player_death') {
      const killerSteamId = ev.attacker_steamid ? String(ev.attacker_steamid) : '0';
      const victimSteamId = ev.user_steamid ? String(ev.user_steamid) : '0';
      kills.push({
        tick,
        killerSide: toTeamSide(ev.attacker_team_num),
        victimSide: toTeamSide(ev.user_team_num),
        killerSteamId,
        victimSteamId,
        killerName: ev.attacker_name ? String(ev.attacker_name) : '',
        victimName: ev.user_name ? String(ev.user_name) : '',
        weaponName: ev.weapon ? String(ev.weapon) : '',
        isHeadshot: Boolean(ev.headshot),
        penetratedObjects: Number(ev.penetrated) || 0,
      });
    } else if (name === 'bomb_planted') {
      bombPlants.push({
        tick,
        site: ev.site ? String(ev.site) : '?',
        planterSteamId: ev.user_steamid ? String(ev.user_steamid) : '0',
      });
    } else if (name === 'bomb_defused') {
      bombDefuses.push({
        tick,
        site: ev.site ? String(ev.site) : '?',
        defuserSteamId: ev.user_steamid ? String(ev.user_steamid) : '0',
      });
    } else if (name === 'bomb_exploded') {
      bombExplosions.push({
        tick,
        site: ev.site ? String(ev.site) : '?',
      });
    }
  }
  if (currentRound) rounds.push(currentRound);

  const payload = {
    checksum: '',
    roundDurationSeconds: 115,
    rounds,
    kills,
    bombPlants,
    bombDefuses,
    bombExplosions,
    highlights: [],
    lowlights: [],
  };
  fs.writeFileSync(outputPath, JSON.stringify(payload));
  return outputPath;
}

module.exports = { generateTimelineJson };
