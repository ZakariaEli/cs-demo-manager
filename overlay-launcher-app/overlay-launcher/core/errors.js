// Errors carry a stable code so the interface can show a clear message and the right next step.
class LauncherError extends Error {
  constructor(code, message, details) {
    super(message);
    this.name = 'LauncherError';
    this.code = code;
    this.details = details;
  }
}

module.exports = { LauncherError };
