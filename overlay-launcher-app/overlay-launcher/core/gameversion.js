const fs = require('node:fs');
const path = require('node:path');

function parseSteamInf(text) {
  const values = {};
  for (const line of text.split(/\r?\n/)) {
    const match = /^\s*([A-Za-z_]+)\s*=\s*(.*?)\s*$/.exec(line);
    if (match) values[match[1]] = match[2];
  }

  return values;
}

// "1.41.9.6" -> [1, 41, 9, 6]
function parseVersion(text) {
  const match = /^(\d+)\.(\d+)\.(\d+)\.(\d+)$/.exec(text || '');
  return match ? match.slice(1).map(Number) : null;
}

function compareVersions(a, b) {
  for (let i = 0; i < 4; i++) {
    if (a[i] !== b[i]) return a[i] < b[i] ? -1 : 1;
  }

  return 0;
}

// The game's version lives in game/csgo/steam.inf. Null values mean it couldn't be read, which is never fatal.
function readGameVersion(cs2Dir) {
  const infPath = path.join(cs2Dir, 'game', 'csgo', 'steam.inf');
  try {
    const inf = parseSteamInf(fs.readFileSync(infPath, 'utf8'));
    return { patchVersion: inf.PatchVersion || null, tuple: parseVersion(inf.PatchVersion), serverVersion: inf.ServerVersion || null };
  } catch (error) {
    return { patchVersion: null, tuple: null, serverVersion: null };
  }
}

module.exports = { parseSteamInf, parseVersion, compareVersions, readGameVersion };
