const fs = require('node:fs');
const path = require('node:path');
const { LauncherError } = require('./errors');
const { parseMatchJson } = require('./timeline');

// Where the analyzer program is: CS Demo Manager's @akiver/cs-demo-analyzer package ships it for each platform.
const BINARY_SUBPATHS = {
  'win32-x64': 'windows-x64/csda.exe',
  'darwin-x64': 'darwin-x64/csda',
  'darwin-arm64': 'darwin-arm64/csda',
  'linux-x64': 'linux-x64/csda',
  'linux-arm64': 'linux-arm64/csda',
};

// In the installed app the program is outside of the archive (see asarUnpack in package.json), it can't run from inside.
function getAnalyzerPath({ isPackaged, resourcesPath, appPath, platform = process.platform, arch = process.arch }) {
  const subpath = BINARY_SUBPATHS[`${platform}-${arch}`];
  if (!subpath) throw new LauncherError('ANALYZER_UNSUPPORTED', `The demo analysis is not available on ${platform}-${arch}.`);
  const base = isPackaged
    ? path.join(resourcesPath, 'app.asar.unpacked', 'node_modules')
    : path.join(appPath, 'node_modules');

  return path.join(base, '@akiver', 'cs-demo-analyzer', 'dist', 'bin', ...subpath.split('/'));
}

function defaultRunner(options) {
  // Loaded on demand: a launcher without the package still works, only the timeline is missing.
  const { analyzeDemo } = require('@akiver/cs-demo-analyzer');

  return analyzeDemo(options);
}

// Reads the whole match from the folder the analyzer wrote its JSON in.
function readAnalysis(outputDir) {
  const files = fs.existsSync(outputDir) ? fs.readdirSync(outputDir).filter((name) => name.toLowerCase().endsWith('.json')) : [];
  if (files.length === 0) return null;
  const biggest = files.map((name) => path.join(outputDir, name)).sort((a, b) => fs.statSync(b).size - fs.statSync(a).size)[0];

  return parseMatchJson(fs.readFileSync(biggest, 'utf8'));
}

// Runs the analyzer on a demo and returns the match. A demo cut short (the game was closed during the match) is still
// analysed up to where it stops, like CS Demo Manager does.
async function analyzeDemo({ demoPath, outputDir, source = 'valve', executablePath, runner = defaultRunner, onStderr }) {
  if (executablePath && !fs.existsSync(executablePath)) {
    throw new LauncherError('ANALYZER_MISSING', `The demo analyzer program was not found: ${executablePath}`);
  }

  fs.mkdirSync(outputDir, { recursive: true });
  let stderr = '';
  try {
    await runner({
      demoPath,
      outputFolderPath: outputDir,
      format: 'json',
      source,
      executablePath,
      analyzePositions: false,
      onStderr: (data) => {
        stderr += String(data);
        if (onStderr) onStderr(String(data));
      },
    });
  } catch (error) {
    const isCut = stderr.includes('ErrUnexpectedEndOfDemo') || /UnexpectedEndOfDemo/.test(String(error && error.message));
    if (!isCut || readAnalysis(outputDir) === null) {
      throw new LauncherError('ANALYSIS_FAILED', `The demo analysis failed: ${error && error.message ? error.message : error}`, { stderr: stderr.slice(-500) });
    }
  }

  const match = readAnalysis(outputDir);
  if (match === null) throw new LauncherError('ANALYSIS_FAILED', 'The analyzer finished without producing a result.', { stderr: stderr.slice(-500) });

  return match;
}

module.exports = { getAnalyzerPath, analyzeDemo, readAnalysis, BINARY_SUBPATHS };
