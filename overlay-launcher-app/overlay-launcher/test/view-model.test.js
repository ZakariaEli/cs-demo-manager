const test = require('node:test');
const assert = require('node:assert/strict');
const VM = require('../renderer/view-model');

test('tag labels are readable dates', () => {
  assert.equal(VM.tagLabel('plugin-20261207-0600'), '2026-12-07 06:00');
  assert.equal(VM.tagLabel('bundled'), 'built into the app');
  assert.equal(VM.tagLabel(null), 'none');
});

test('update messages tell the next step', () => {
  assert.match(VM.updateText({ status: 'no-release' }).text, /workflow/);
  assert.equal(VM.updateText({ status: 'offline' }).tone, 'warn');
  assert.equal(VM.updateText({ status: 'updated', tag: 'plugin-20261207-0600' }).tone, 'ok');
  assert.match(VM.updateText({ status: 'error', error: 'boom' }).text, /boom/);
  assert.equal(VM.updateText(null).tone, 'wait');
  assert.match(VM.updateText({ status: 'not-found' }).text, /public/);
  assert.match(VM.updateText({ status: 'rate-limited' }).text, /hour/);
});

test('status chips and health wording', () => {
  const state = { cs2: { valid: true }, steamRunning: false, game: { patchVersion: '1.41.9.6' }, plugins: { cached: [{ tag: 'plugin-20261207-0600' }], hasBundled: false } };
  const chips = VM.chipsFromState(state);
  assert.deepEqual(chips.map((c) => c.tone), ['ok', 'warn', 'info', 'ok']);
  assert.match(chips[3].label, /2026-12-07/);
  assert.equal(VM.chipsFromState({ ...state, plugins: { cached: [], hasBundled: false } })[3].tone, 'warn');

  assert.equal(VM.healthSummary(null).tone, 'wait');
  assert.equal(VM.healthSummary({ status: 'ok', problems: [] }).tone, 'ok');
  const failed = VM.healthSummary({ status: 'failed', problems: [{ line: 'Overlay: hooking Present failed' }] });
  assert.equal(failed.tone, 'bad');
  assert.match(failed.title, /update/);
  assert.equal(failed.lines.length, 1);
  assert.equal(VM.healthSummary({ status: 'waiting', problems: [], final: true }).tone, 'warn');
});
