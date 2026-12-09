const fs = require('node:fs');
const path = require('node:path');
const { patchGameInfo, unpatchGameInfo } = require('./gameinfo');
const { LauncherError } = require('./errors');

function getPaths(cs2Dir) {
  const game = path.join(cs2Dir, 'game');
  const pluginDir = path.join(game, 'csgo', 'csdm');

  return {
    pluginDir,
    binDir: path.join(pluginDir, 'bin'),
    dll: path.join(pluginDir, 'bin', 'server.dll'),
    gameInfo: path.join(game, 'csgo', 'gameinfo.gi'),
    gameInfoBackup: path.join(game, 'csgo', 'gameinfo.gi.backup'),
    cfgDir: path.join(game, 'csgo', 'cfg'),
    log: path.join(game, 'bin', 'win64', 'csdm.log'),
    exe: path.join(game, 'bin', 'win64', 'cs2.exe'),
  };
}

// Safe to call before every launch: the game may have restored gameinfo.gi since the last one.
function installPlugin(cs2Dir, dllSource) {
  const p = getPaths(cs2Dir);
  if (!fs.existsSync(dllSource)) throw new LauncherError('PLUGIN_FILE_MISSING', `Plugin file not found: ${dllSource}`);

  fs.mkdirSync(p.binDir, { recursive: true });
  fs.copyFileSync(dllSource, p.dll);

  const result = patchGameInfo(fs.readFileSync(p.gameInfo, 'utf8'));
  if (!result.ok) {
    throw new LauncherError('GAMEINFO_FORMAT', 'gameinfo.gi has no "Game csgo" line: Valve probably changed its format.');
  }
  if (result.changed) {
    fs.copyFileSync(p.gameInfo, p.gameInfoBackup);
    fs.writeFileSync(p.gameInfo, result.text);
  }

  return { gameInfoPatched: result.changed };
}

// Puts the game back as it was: no plugin folder, no entry in gameinfo.gi.
function uninstallPlugin(cs2Dir) {
  const p = getPaths(cs2Dir);
  fs.rmSync(p.pluginDir, { recursive: true, force: true });

  if (fs.existsSync(p.gameInfo)) {
    const result = unpatchGameInfo(fs.readFileSync(p.gameInfo, 'utf8'));
    if (result.changed) {
      fs.writeFileSync(p.gameInfo, result.text);
    } else if (fs.existsSync(p.gameInfoBackup) && fs.readFileSync(p.gameInfo, 'utf8').includes('csgo/csdm')) {
      // The entry has an unexpected shape: the backup made before the first patch is the safe way back.
      fs.copyFileSync(p.gameInfoBackup, p.gameInfo);
    }
  }
  fs.rmSync(p.gameInfoBackup, { force: true });
}

function isPluginInstalled(cs2Dir) {
  return fs.existsSync(getPaths(cs2Dir).dll);
}

module.exports = { getPaths, installPlugin, uninstallPlugin, isPluginInstalled };
