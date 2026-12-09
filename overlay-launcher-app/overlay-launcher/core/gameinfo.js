// The game loads the plugin because gameinfo.gi lists its folder in the search paths, before the game's own folder.
// The edit is the one CS Demo Manager makes, so both tools can coexist.
const PLUGIN_ENTRY = 'Game\tcsgo/csdm';
const GAME_ENTRY = 'Game\tcsgo';

function isPatched(text) {
  return text.includes(PLUGIN_ENTRY);
}

// ok is false when the file has no "Game<TAB>csgo" line, which means Valve changed the format.
function patchGameInfo(text) {
  if (isPatched(text)) return { text, changed: false, ok: true };
  if (!text.includes(GAME_ENTRY)) return { text, changed: false, ok: false };

  return { text: text.replace(GAME_ENTRY, `${PLUGIN_ENTRY}\n\t\t\t${GAME_ENTRY}`), changed: true, ok: true };
}

// Exact reverse of patchGameInfo. Unlike restoring a backup, it keeps whatever a game update changed in the file.
function unpatchGameInfo(text) {
  const patched = `${PLUGIN_ENTRY}\n\t\t\t${GAME_ENTRY}`;
  if (!text.includes(patched)) return { text, changed: false };

  return { text: text.replace(patched, GAME_ENTRY), changed: true };
}

module.exports = { isPatched, patchGameInfo, unpatchGameInfo };
