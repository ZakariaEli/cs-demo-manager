const os = require('node:os');

// A user name or folder can be personal: the home folder is replaced before the report is shared.
function redact(text, home = os.homedir()) {
  return home ? String(text).split(home).join('%USERPROFILE%') : String(text);
}

function section(title, lines) {
  return [`== ${title} ==`, ...(lines.length > 0 ? lines : ['(empty)']), ''];
}

// info: { appVersion, system, state, lastError, lastLaunch, health, launcherLog[], pluginLog[] }
function buildReport(info, home) {
  const { state } = info;
  const lines = [
    ...section('Launcher', [`version: ${info.appVersion}`, `system: ${info.system}`]),
    ...section('Game', [
      `CS2 folder: ${state.cs2.dir || 'not found'} (${state.cs2.source}, ${state.cs2.valid ? 'valid' : 'invalid'})`,
      ...(state.cs2.missing.length > 0 ? [`missing: ${state.cs2.missing.join(', ')}`] : []),
      `CS2 version: ${state.game.patchVersion || 'unknown'}`,
      `Steam running: ${state.steamRunning}`,
      `CS2 running: ${state.gameRunning}`,
    ]),
    ...section('Plugin', [
      `downloaded: ${state.plugins.cached.map((plugin) => plugin.tag).join(', ') || 'none'}`,
      `installed: ${state.config.installedTag || 'none'}`,
      `bundled: ${state.plugins.hasBundled}`,
      `repository: ${state.config.repo || 'not set'}`,
      `auto update: ${state.config.autoUpdate}, pinned: ${state.config.pinnedTag || 'no'}`,
    ]),
    ...section('Last problem', info.lastError ? [`${info.lastError.code}: ${info.lastError.message}`] : []),
    ...section('Last launch', info.lastLaunch ? [JSON.stringify(info.lastLaunch)] : []),
    ...section('Overlay status', info.health ? [`${info.health.status}`, ...info.health.problems.map((p) => `${p.severity}: ${p.line}`)] : []),
    ...section('Launcher log (end)', info.launcherLog),
    ...section('Plugin log (end)', info.pluginLog),
  ];

  return redact(lines.join('\n'), home);
}

module.exports = { buildReport, redact };
