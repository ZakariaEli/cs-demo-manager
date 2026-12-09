// What the window says, as pure functions: no DOM here, so the tests can check the wording.
(function (root) {
  // plugin-20261207-0600 -> 2026-12-07 06:00
  function tagLabel(tag) {
    const match = /^plugin-(\d{4})(\d{2})(\d{2})-(\d{2})(\d{2})$/.exec(tag || '');
    if (match) return `${match[1]}-${match[2]}-${match[3]} ${match[4]}:${match[5]}`;

    return tag === 'bundled' ? 'built into the app' : tag || 'none';
  }

  function updateText(update) {
    if (!update) return { tone: 'wait', text: 'Not checked yet.' };
    switch (update.status) {
      case 'no-repo': return { tone: 'warn', text: 'Enter your GitHub repository (owner/name) to receive plugin updates.' };
      case 'offline': return { tone: 'warn', text: 'Could not reach GitHub. The plugin already downloaded is used.' };
      case 'not-found': return { tone: 'bad', text: 'Repository or releases not found. Check the name, and that the repository is public.' };
      case 'rate-limited': return { tone: 'warn', text: 'GitHub is limiting this connection for now. Try again in an hour: the plugin already downloaded is used.' };
      case 'no-release': return { tone: 'warn', text: 'No plugin published yet. Run the "Build overlay plugin" workflow on GitHub once.' };
      case 'up-to-date': return { tone: 'ok', text: `Plugin is up to date (${tagLabel(update.tag)}).` };
      case 'update': return { tone: 'warn', text: `A newer plugin is available (${tagLabel(update.tag)}).` };
      case 'updated': return { tone: 'ok', text: `Plugin updated to ${tagLabel(update.tag)}.` };
      default: return { tone: 'bad', text: `Update failed: ${update.error || 'unknown error'}` };
    }
  }

  function chipsFromState(state) {
    const newest = state.plugins.cached[0];
    const plugin = newest ? tagLabel(newest.tag) : state.plugins.hasBundled ? 'built into the app' : 'none yet';

    return [
      { id: 'cs2', tone: state.cs2.valid ? 'ok' : 'bad', label: state.cs2.valid ? 'CS2 found' : 'CS2 not found' },
      { id: 'steam', tone: state.steamRunning ? 'ok' : 'warn', label: state.steamRunning ? 'Steam running' : 'Steam not running' },
      { id: 'game', tone: 'info', label: `CS2 version ${state.game.patchVersion || 'unknown'}` },
      { id: 'plugin', tone: newest || state.plugins.hasBundled ? 'ok' : 'warn', label: `Plugin: ${plugin}` },
    ];
  }

  function healthSummary(result) {
    if (!result) return { tone: 'wait', title: 'Starting CS2...', lines: [] };
    const lines = result.problems.map((problem) => problem.line);
    switch (result.status) {
      case 'ok':
        return { tone: 'ok', title: 'The overlay is running.', lines };
      case 'degraded':
        return { tone: 'warn', title: 'The overlay is running, with warnings.', lines };
      case 'failed':
        return {
          tone: 'bad',
          title: 'The overlay failed to start. This usually follows a CS2 update: check for a plugin update.',
          lines,
        };
      default:
        return result.final
          ? { tone: 'warn', title: 'No sign of the overlay in the log. Is the demo loading?', lines }
          : { tone: 'wait', title: 'Starting CS2...', lines };
    }
  }

  const api = { tagLabel, updateText, chipsFromState, healthSummary };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.ViewModel = api;
})(typeof window !== 'undefined' ? window : globalThis);
