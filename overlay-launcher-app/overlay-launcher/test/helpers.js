const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

function tempDir(prefix = 'overlay-test-') {
  return fs.mkdtempSync(path.join(os.tmpdir(), prefix));
}

const GAME_INFO = `"GameInfo"
{
\tgame\t"Counter-Strike 2"
\tFileSystem
\t{
\t\tSearchPaths
\t\t{
\t\t\tGame_LowViolence\tcsgo_lv
\t\t\tGame\tcsgo
\t\t\tGame\tcore
\t\t}
\t}
}
`;

// A CS2 folder as Steam lays it out, inside a Steam library.
function makeFakeCs2(root, { patchVersion = '1.41.9.6' } = {}) {
  const cs2 = path.join(root, 'steamapps', 'common', 'Counter-Strike Global Offensive');
  fs.mkdirSync(path.join(cs2, 'game', 'bin', 'win64'), { recursive: true });
  fs.mkdirSync(path.join(cs2, 'game', 'csgo', 'cfg'), { recursive: true });
  fs.writeFileSync(path.join(cs2, 'game', 'bin', 'win64', 'cs2.exe'), 'exe');
  fs.writeFileSync(path.join(cs2, 'game', 'csgo', 'gameinfo.gi'), GAME_INFO);
  fs.writeFileSync(path.join(cs2, 'game', 'csgo', 'steam.inf'), `ClientVersion=2000\nServerVersion=2000\nPatchVersion=${patchVersion}\nProductName=csgo\n`);

  return cs2;
}

function makeFakeSteam(root) {
  const cs2 = makeFakeCs2(root);
  const vdf = `"libraryfolders"\n{\n\t"0"\n\t{\n\t\t"path"\t\t"${root.replace(/\\/g, '\\\\')}"\n\t\t"apps"\n\t\t{\n\t\t\t"730"\t\t"123"\n\t\t}\n\t}\n}\n`;
  fs.writeFileSync(path.join(root, 'steamapps', 'libraryfolders.vdf'), vdf);

  return cs2;
}

module.exports = { tempDir, GAME_INFO, makeFakeCs2, makeFakeSteam };
