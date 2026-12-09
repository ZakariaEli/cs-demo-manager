// Run by the GitHub workflow after the plugin is built: describes the DLL so the launcher can verify it.
// node make-manifest.js --dll server.dll --tag plugin-20261206-0600 --upstream v3.21.1 --tree <git tree> --out manifest.json
const fs = require('node:fs');
const crypto = require('node:crypto');

function parseArgs(argv) {
  const values = {};
  for (let i = 0; i < argv.length; i += 2) {
    if (!argv[i].startsWith('--')) throw new Error(`Unexpected argument ${argv[i]}`);
    values[argv[i].slice(2)] = argv[i + 1];
  }

  return values;
}

function buildManifest({ dll, tag, upstream, tree, status }) {
  const sha256 = crypto.createHash('sha256').update(fs.readFileSync(dll)).digest('hex');
  const manifest = {
    schema: 1,
    tag,
    file: 'server.dll',
    sha256,
    builtAt: new Date().toISOString(),
    upstreamRef: upstream || null,
    sourceTree: tree || null,
  };
  // plugin-status.json, edited by hand in the repository, can warn every launcher: { "notice": "...", "brokenFromGame": "1.42.0.0" }
  if (status) {
    if (status.notice) manifest.notice = String(status.notice);
    if (status.brokenFromGame) manifest.brokenFromGame = String(status.brokenFromGame);
  }

  return manifest;
}

if (require.main === module) {
  const args = parseArgs(process.argv.slice(2));
  if (!args.dll || !args.tag || !args.out) throw new Error('Usage: --dll <file> --tag <tag> --out <file> [--upstream ref] [--tree sha] [--status plugin-status.json]');
  const status = args.status && fs.existsSync(args.status) ? JSON.parse(fs.readFileSync(args.status, 'utf8')) : null;
  fs.writeFileSync(args.out, JSON.stringify(buildManifest({ ...args, status }), null, 2));
  console.log(`Wrote ${args.out}`);
}

module.exports = { buildManifest, parseArgs };
