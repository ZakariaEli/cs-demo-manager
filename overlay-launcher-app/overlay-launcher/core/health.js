const fs = require('node:fs');

// Lines of csdm.log the plugin writes. They are the plugin's own words, see log.cpp and the Log() calls.
const IGNORED = [
  /Failed to connect to WebSocket server/i,
  /Connecting to WebSocket/i,
  /Cameras file not found/i,
  /Timeline file not found/i,
  /JSON sequences file not found/i,
  /Seek landed/i,
  /Error deleting backup file/i,
  /Client interface not found, loading/i, // normal: the plugin then loads the client library itself
];

// The overlay or the plugin core can't work.
const CRITICAL = [
  /Overlay: hooking Present failed/i,
  /Hooking unserialize of network messages failed/i,
  /Hooking FrameStageNotify failed/i,
  /Hooking Source2ServerConfig001 failed/i,
  /Engine interface not found/i,
  /Demo player interface not found/i,
  /Network messages interface not found/i,
  /String table interface not found/i,
  /Entity system: .* not found/i,
  /^.*\bInterface \S+ not found in\b/i,
];

const WARNING = /(fail(ed|ure)?|not found|can't|cannot|error)/i;
const PLAYBACK_STARTED = /Demo playback started/i;

function analyzeLog(text) {
  const problems = [];
  let playbackStarted = false;

  for (const rawLine of String(text || '').split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line) continue;
    if (PLAYBACK_STARTED.test(line)) playbackStarted = true;
    if (IGNORED.some((pattern) => pattern.test(line))) continue;
    if (CRITICAL.some((pattern) => pattern.test(line))) {
      problems.push({ severity: 'critical', line });
    } else if (WARNING.test(line)) {
      problems.push({ severity: 'warning', line });
    }
  }

  let status = 'waiting';
  if (problems.some((problem) => problem.severity === 'critical')) status = 'failed';
  else if (problems.length > 0) status = 'degraded';
  else if (playbackStarted) status = 'ok';

  return { status, problems, playbackStarted };
}

// Reads the log while the game starts and reports every change. It never throws: a missing log is just "waiting".
function startHealthMonitor({ logPath, isGameRunning, onUpdate, intervalMs = 2000, timeoutMs = 120000 }) {
  let stopped = false;
  let lastSignature = '';
  const startedAt = Date.now();

  async function poll() {
    if (stopped) return;

    let text = '';
    try {
      text = fs.readFileSync(logPath, 'utf8');
    } catch (error) {
      // The game hasn't created the log yet.
    }
    const result = analyzeLog(text);
    const timedOut = Date.now() - startedAt >= timeoutMs;
    const gameGone = Date.now() - startedAt > 15000 && !(await isGameRunning());
    const final = timedOut || gameGone;

    const signature = `${result.status}|${result.problems.length}|${final}`;
    if (signature !== lastSignature) {
      lastSignature = signature;
      onUpdate({ ...result, final });
    }
    if (final) {
      stopped = true;
      return;
    }
    setTimeout(poll, intervalMs).unref?.();
  }

  setTimeout(poll, intervalMs).unref?.();

  return () => {
    stopped = true;
  };
}

module.exports = { analyzeLog, startHealthMonitor };
