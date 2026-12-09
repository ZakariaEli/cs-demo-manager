const fs = require('node:fs');
const path = require('node:path');

const DEFAULTS = {
  repo: '', // "owner/name" of the GitHub repository that publishes the plugin
  autoUpdate: true,
  pinnedTag: null, // a plugin release to keep using, null follows the newest
  installedTag: null, // the plugin release currently installed in the game folder
  cs2Dir: '', // manual CS2 folder, empty detects it through Steam
  displayMode: 'windowed', // windowed | borderless | fullscreen
  width: 1920,
  height: 1080,
  accuracyGraph: true,
  timeline: true, // the match timeline with kills, deaths and rounds, made by analysing the demo
  followKiller: true, // clicking a kill on the timeline also spectates the killer
  demoSource: 'valve', // where the demo comes from: valve, faceit, esea...
  mouseTrace: true, // the small graph of the player's mouse movement
  mouseTraceScale: 14, // its zoom, in pixels per degree
  accuracyLimit: 73,
  accuracySmoothing: 10,
  extraCommands: '', // extra console commands run at startup, one per line
  history: {}, // game version -> { tag, result } of the last launch with that plugin
  lastDemo: '',
};

function configPath(dir) {
  return path.join(dir, 'config.json');
}

function loadConfig(dir) {
  try {
    const saved = JSON.parse(fs.readFileSync(configPath(dir), 'utf8'));
    return { ...DEFAULTS, ...saved };
  } catch (error) {
    return { ...DEFAULTS };
  }
}

function saveConfig(dir, config) {
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(configPath(dir), JSON.stringify(config, null, 2));
}

module.exports = { DEFAULTS, loadConfig, saveConfig };
