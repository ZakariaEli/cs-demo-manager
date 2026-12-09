const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const https = require('node:https');
const crypto = require('node:crypto');
const { parseManifest } = require('./manifest');
const { LauncherError } = require('./errors');

const USER_AGENT = 'overlay-launcher';
const TIMEOUT_MS = 20000;

function get(url, { maxRedirects = 5 } = {}) {
  return new Promise((resolve, reject) => {
    const lib = url.startsWith('https:') ? https : http;
    const request = lib.get(url, { headers: { 'User-Agent': USER_AGENT, Accept: '*/*' }, timeout: TIMEOUT_MS }, (response) => {
      const { statusCode, headers } = response;
      if (statusCode >= 300 && statusCode < 400 && headers.location) {
        response.resume();
        if (maxRedirects <= 0) {
          reject(new LauncherError('NETWORK', 'Too many redirects.'));
          return;
        }
        resolve(get(new URL(headers.location, url).toString(), { maxRedirects: maxRedirects - 1 }));
        return;
      }
      if (statusCode !== 200) {
        response.resume();
        reject(new LauncherError('NETWORK', `Request failed with status ${statusCode}: ${url}`, { statusCode }));
        return;
      }
      resolve(response);
    });
    request.on('timeout', () => request.destroy(new LauncherError('NETWORK', 'The request timed out.')));
    request.on('error', (error) => reject(error instanceof LauncherError ? error : new LauncherError('NETWORK', error.message)));
  });
}

async function fetchText(url) {
  const response = await get(url);
  const chunks = [];
  for await (const chunk of response) chunks.push(chunk);

  return Buffer.concat(chunks).toString('utf8');
}

async function downloadFile(url, destination) {
  const response = await get(url);
  const partial = `${destination}.partial`;
  fs.mkdirSync(path.dirname(destination), { recursive: true });
  await new Promise((resolve, reject) => {
    const out = fs.createWriteStream(partial);
    response.pipe(out);
    out.on('finish', resolve);
    out.on('error', reject);
    response.on('error', reject);
  });
  fs.renameSync(partial, destination);
}

function sha256File(file) {
  return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

// The newest published plugin release of the repository: tag "plugin-*" with both a manifest and the DLL.
async function listPluginReleases(repo, { apiBase = 'https://api.github.com' } = {}) {
  if (!/^[\w.-]+\/[\w.-]+$/.test(repo || '')) throw new LauncherError('REPO_INVALID', 'The GitHub repository must look like owner/name.');

  const releases = JSON.parse(await fetchText(`${apiBase}/repos/${repo}/releases?per_page=15`));
  const result = [];
  for (const release of releases) {
    if (release.draft || release.prerelease || !String(release.tag_name).startsWith('plugin-')) continue;
    const manifestAsset = (release.assets || []).find((asset) => asset.name === 'manifest.json');
    const dllAsset = (release.assets || []).find((asset) => asset.name === 'server.dll');
    if (!manifestAsset || !dllAsset) continue;
    result.push({
      tag: release.tag_name,
      publishedAt: release.published_at,
      manifestUrl: manifestAsset.browser_download_url,
      dllUrl: dllAsset.browser_download_url,
    });
  }

  return result;
}

// Downloads a release into the cache and checks the DLL against the hash in its manifest before it is ever used.
async function ensurePlugin(release, cacheDir) {
  const dir = path.join(cacheDir, release.tag);
  const dllPath = path.join(dir, 'server.dll');
  const manifestPath = path.join(dir, 'manifest.json');

  if (fs.existsSync(dllPath) && fs.existsSync(manifestPath)) {
    const cached = parseManifest(fs.readFileSync(manifestPath, 'utf8'));
    if (sha256File(dllPath).toLowerCase() === cached.sha256.toLowerCase()) {
      return { tag: release.tag, dll: dllPath, manifest: cached, fromCache: true };
    }
  }

  await downloadFile(release.manifestUrl, manifestPath);
  const manifest = parseManifest(fs.readFileSync(manifestPath, 'utf8'));
  await downloadFile(release.dllUrl, dllPath);
  if (sha256File(dllPath).toLowerCase() !== manifest.sha256.toLowerCase()) {
    fs.rmSync(dir, { recursive: true, force: true });
    throw new LauncherError('HASH_MISMATCH', 'The downloaded plugin does not match its checksum, it was discarded.');
  }

  return { tag: release.tag, dll: dllPath, manifest, fromCache: false };
}

// What is already on disk, newest first, so the launcher keeps working offline and can roll back.
function listCachedPlugins(cacheDir) {
  if (!fs.existsSync(cacheDir)) return [];
  const found = [];
  for (const name of fs.readdirSync(cacheDir)) {
    const dll = path.join(cacheDir, name, 'server.dll');
    const manifestPath = path.join(cacheDir, name, 'manifest.json');
    if (!fs.existsSync(dll) || !fs.existsSync(manifestPath)) continue;
    try {
      const manifest = parseManifest(fs.readFileSync(manifestPath, 'utf8'));
      if (sha256File(dll).toLowerCase() === manifest.sha256.toLowerCase()) found.push({ tag: name, dll, manifest });
    } catch (error) {
      // A damaged cache entry is ignored.
    }
  }

  return found.sort((a, b) => String(b.manifest.builtAt).localeCompare(String(a.manifest.builtAt)));
}

function pruneCache(cacheDir, keep = 3) {
  for (const entry of listCachedPlugins(cacheDir).slice(keep)) {
    fs.rmSync(path.join(cacheDir, entry.tag), { recursive: true, force: true });
  }
}

module.exports = { fetchText, downloadFile, sha256File, listPluginReleases, ensurePlugin, listCachedPlugins, pruneCache };
