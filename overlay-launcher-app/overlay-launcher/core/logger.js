const fs = require('node:fs');
const path = require('node:path');

// A small log file in the user's data folder: what happened, so a problem on a friend's PC can be understood.
function createLogger(file, { maxBytes = 512 * 1024 } = {}) {
  function write(level, message) {
    try {
      fs.mkdirSync(path.dirname(file), { recursive: true });
      if (fs.existsSync(file) && fs.statSync(file).size > maxBytes) fs.renameSync(file, `${file}.old`);
      fs.appendFileSync(file, `${new Date().toISOString()} [${level}] ${message}\n`);
    } catch (error) {
      // Logging never breaks the app.
    }
  }

  function readLines(source) {
    try {
      return fs.readFileSync(source, 'utf8').split(/\r?\n/).filter(Boolean);
    } catch (error) {
      return [];
    }
  }

  // Right after a rotation the current file is short: the older one completes the end of the log.
  function tail(lines = 40) {
    const current = readLines(file);

    return (current.length >= lines ? current : [...readLines(`${file}.old`), ...current]).slice(-lines);
  }

  return { info: (message) => write('INFO', message), error: (message) => write('ERROR', message), tail };
}

const silentLogger = { info() {}, error() {}, tail: () => [] };

module.exports = { createLogger, silentLogger };
