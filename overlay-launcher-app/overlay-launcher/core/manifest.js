const { parseVersion, compareVersions } = require('./gameversion');
const { LauncherError } = require('./errors');

// manifest.json is published with every plugin release by the GitHub workflow:
// { schema, tag, file, sha256, builtAt, upstreamRef, sourceTree, notice?, brokenFromGame? }
function parseManifest(value) {
  const manifest = typeof value === 'string' ? JSON.parse(value) : value;
  if (!manifest || manifest.schema !== 1) throw new LauncherError('MANIFEST_INVALID', 'Unknown manifest format.');
  if (typeof manifest.tag !== 'string' || !manifest.tag) throw new LauncherError('MANIFEST_INVALID', 'Manifest has no tag.');
  if (typeof manifest.file !== 'string' || !manifest.file) throw new LauncherError('MANIFEST_INVALID', 'Manifest has no file.');
  if (!/^[0-9a-f]{64}$/i.test(manifest.sha256 || '')) throw new LauncherError('MANIFEST_INVALID', 'Manifest has no valid sha256.');

  return manifest;
}

// Decides whether to launch with the overlay. The levels:
//   ok    nothing known against it.
//   warn  something suggests it won't work, the user can still try.
// The check can't prove the plugin works with a game version, only that nothing known says it doesn't.
function evaluateCompat({ manifest, gameVersion, history }) {
  const messages = [];
  let level = 'ok';

  if (manifest && manifest.notice) messages.push(String(manifest.notice));

  if (manifest && manifest.brokenFromGame && gameVersion && gameVersion.tuple) {
    const broken = parseVersion(manifest.brokenFromGame);
    if (broken && compareVersions(gameVersion.tuple, broken) >= 0) {
      level = 'warn';
      messages.push(`The overlay is known not to work yet with CS2 ${manifest.brokenFromGame} and later. A fix is being prepared.`);
    }
  }

  const key = gameVersion && gameVersion.patchVersion;
  const last = key && history ? history[key] : null;
  if (manifest && last && last.tag === manifest.tag && last.result === 'failed') {
    level = 'warn';
    messages.push('The overlay failed the last time it was started with this plugin on this CS2 version.');
  }

  return { level, messages };
}

module.exports = { parseManifest, evaluateCompat };
