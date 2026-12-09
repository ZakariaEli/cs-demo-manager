const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');

// CS2 can't open a demo whose path has other characters than basic Latin ones (accents in "Téléchargements", Arabic
// user names...). Such a demo is copied once to a plain folder and played from there.
const BASIC_LATIN = /^[\x20-\x7E]*$/;

function isSafePath(demoPath) {
  return BASIC_LATIN.test(demoPath);
}

function defaultSafeDir() {
  const base = process.env.ProgramData || 'C:\\ProgramData';
  const dir = path.join(base, 'OverlayLauncher', 'demos');

  return isSafePath(dir) ? dir : 'C:\\OverlayLauncher\\demos';
}

// Keeps only the newest copies: demos are big. The files that were generated next to a copy go with it.
function pruneCopies(dir, keep, protectedFile) {
  const copies = fs
    .readdirSync(dir)
    .filter((name) => name.toLowerCase().endsWith('.dem'))
    .map((name) => ({ name, file: path.join(dir, name), time: fs.statSync(path.join(dir, name)).mtimeMs }))
    .sort((a, b) => b.time - a.time);

  for (const copy of copies.slice(keep)) {
    if (copy.file === protectedFile) continue;
    fs.rmSync(copy.file, { force: true });
    for (const side of fs.readdirSync(dir).filter((name) => name.startsWith(`${copy.name}.`))) fs.rmSync(path.join(dir, side), { force: true });
  }
}

// { path, copied, reused }: the path to give to the game.
function prepareDemo(demoPath, { safeDir = defaultSafeDir(), keep = 3 } = {}) {
  if (isSafePath(demoPath)) return { path: demoPath, copied: false, reused: false };

  const stat = fs.statSync(demoPath);
  const hash = crypto.createHash('sha1').update(`${demoPath}|${stat.size}|${stat.mtimeMs}`).digest('hex').slice(0, 8);
  const name = path.basename(demoPath, path.extname(demoPath)).replace(/[^A-Za-z0-9._-]+/g, '_').slice(0, 40) || 'demo';
  const destination = path.join(safeDir, `${name}-${hash}.dem`);

  fs.mkdirSync(safeDir, { recursive: true });
  const reused = fs.existsSync(destination) && fs.statSync(destination).size === stat.size;
  if (!reused) fs.copyFileSync(demoPath, destination);
  // A fresh timestamp keeps the demo in use among the newest copies.
  fs.utimesSync(destination, new Date(), new Date());
  pruneCopies(safeDir, keep, destination);

  return { path: destination, copied: !reused, reused };
}

module.exports = { isSafePath, defaultSafeDir, prepareDemo };
