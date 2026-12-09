const fs = require('node:fs');
const path = require('node:path');
const { execFile } = require('node:child_process');
const { parseVdf } = require('./vdf');

const CS2_APP_ID = '730';
const CS2_FOLDER_NAME = 'Counter-Strike Global Offensive';

// The registry stores c:/program files (x86)/steam, Windows tools want C:\program files (x86)\steam.
function sanitizeRegistryPath(value) {
  const withBackslashes = value.replace(/\//g, '\\');
  return withBackslashes.replace(/^([a-z]):/, (match, letter) => `${letter.toUpperCase()}:`);
}

function parseRegQueryOutput(stdout) {
  const match = /SteamPath\s+REG_SZ\s+(.+)/i.exec(stdout);
  return match ? sanitizeRegistryPath(match[1].trim()) : null;
}

function getSteamPath() {
  return new Promise((resolve) => {
    if (process.platform !== 'win32') {
      resolve(null);
      return;
    }
    execFile('reg', ['query', 'HKCU\\Software\\Valve\\Steam', '/v', 'SteamPath'], { windowsHide: true }, (error, stdout) => {
      resolve(error ? null : parseRegQueryOutput(stdout));
    });
  });
}

// Every Steam library that has CS2 installed, from steamapps/libraryfolders.vdf.
function listCs2Libraries(steamPath) {
  const vdfPath = path.join(steamPath, 'steamapps', 'libraryfolders.vdf');
  if (!fs.existsSync(vdfPath)) return [];

  const data = parseVdf(fs.readFileSync(vdfPath, 'utf8'));
  const libraries = [];
  for (const key of Object.keys(data.libraryfolders || {})) {
    const entry = data.libraryfolders[key];
    if (entry && typeof entry === 'object' && entry.path && entry.apps && CS2_APP_ID in entry.apps) {
      libraries.push(entry.path);
    }
  }

  return libraries;
}

// A valid CS2 folder has the game executable and the file the plugin is registered in.
function validateCs2Folder(dir) {
  const exe = path.join(dir, 'game', 'bin', 'win64', 'cs2.exe');
  const gameInfo = path.join(dir, 'game', 'csgo', 'gameinfo.gi');
  const missing = [];
  if (!fs.existsSync(exe)) missing.push(exe);
  if (!fs.existsSync(gameInfo)) missing.push(gameInfo);

  return { valid: missing.length === 0, exe, gameInfo, missing };
}

// override: a folder the user picked by hand, tried first.
async function detectCs2({ override, steamPathOverride } = {}) {
  if (override) {
    return { dir: override, source: 'manual', steamPath: steamPathOverride || null, ...validateCs2Folder(override) };
  }

  const steamPath = steamPathOverride || (await getSteamPath());
  if (steamPath) {
    const candidates = [];
    try {
      for (const library of listCs2Libraries(steamPath)) {
        candidates.push(path.join(library, 'steamapps', 'common', CS2_FOLDER_NAME));
      }
    } catch (error) {
      // An unreadable libraryfolders.vdf falls through to the default location.
    }
    candidates.push(path.join(steamPath, 'steamapps', 'common', CS2_FOLDER_NAME));

    for (const candidate of candidates) {
      if (fs.existsSync(candidate)) {
        return { dir: candidate, source: 'steam', steamPath, ...validateCs2Folder(candidate) };
      }
    }
  }

  return { dir: null, source: 'none', steamPath: steamPath || null, valid: false, missing: [] };
}

module.exports = { sanitizeRegistryPath, parseRegQueryOutput, getSteamPath, listCs2Libraries, validateCs2Folder, detectCs2 };
