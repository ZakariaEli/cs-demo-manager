const { app, BrowserWindow, ipcMain, dialog, shell, screen, clipboard } = require('electron');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { createFlow } = require('./core/flow');
const { getPaths } = require('./core/plugin');
const { listWeaponPresets } = require('./core/weapons');
const { DEFAULTS } = require('./core/config');
const { createLogger } = require('./core/logger');
const { getAnalyzerPath } = require('./core/analyzer');

// Settings the window may change. History and the installed tag are the launcher's own bookkeeping.
const EDITABLE = Object.keys(DEFAULTS).filter((key) => !['history', 'installedTag'].includes(key));

function readDefaultRepo() {
  // Written by the build workflow, so a downloaded launcher already knows where its plugin updates come from.
  try {
    return JSON.parse(fs.readFileSync(path.join(__dirname, 'default-repo.json'), 'utf8')).repo || '';
  } catch (error) {
    return '';
  }
}

let window = null;
let flow = null;

// Errors cross the bridge as plain data so the page can show the message and react to the code.
function handle(channel, fn) {
  ipcMain.handle(channel, async (event, ...args) => {
    try {
      return { ok: true, value: await fn(...args) };
    } catch (error) {
      return { ok: false, error: { code: error.code || 'UNKNOWN', message: error.message } };
    }
  });
}

async function logFolder() {
  const state = await flow.getState();
  if (!state.cs2.valid) return null;

  return path.dirname(getPaths(state.cs2.dir).log);
}

function registerHandlers() {
  handle('app:init', async () => ({
    state: await flow.getState(),
    weapons: listWeaponPresets(),
    screen: screen.getPrimaryDisplay().size,
    version: app.getVersion(),
  }));

  handle('config:set', async (patch) => {
    const clean = {};
    for (const key of EDITABLE) if (key in patch) clean[key] = patch[key];

    return flow.setConfig(clean);
  });

  handle('update:check', () => flow.checkForUpdate());

  handle('demo:pick', async () => {
    const result = await dialog.showOpenDialog(window, { properties: ['openFile'], filters: [{ name: 'CS2 demos', extensions: ['dem'] }] });

    return result.canceled ? null : result.filePaths[0];
  });

  handle('cs2:pick', async () => {
    const result = await dialog.showOpenDialog(window, { properties: ['openDirectory'], title: 'Select the "Counter-Strike Global Offensive" folder' });

    return result.canceled ? null : result.filePaths[0];
  });

  handle('launch', (options) =>
    flow.launchDemo(
      { demoPath: options.demoPath, withOverlay: options.withOverlay !== false, force: Boolean(options.force), killGame: Boolean(options.killGame) },
      {
        onHealth: (result) => window && !window.isDestroyed() && window.webContents.send('health', result),
        onProgress: (progress) => window && !window.isDestroyed() && window.webContents.send('progress', progress),
      },
    ),
  );

  handle('restore', () => flow.restoreGame());

  handle('layout:reset', () => flow.resetLayout());

  // The report goes to the clipboard: the user pastes it in a message to whoever helps.
  handle('diag:copy', async () => {
    const report = await flow.getDiagnostics();
    clipboard.writeText(report);

    return report.length;
  });

  handle('log:open', async () => {
    const folder = await logFolder();
    if (folder) await shell.openPath(folder);
  });
}

function createWindow() {
  window = new BrowserWindow({
    width: 980,
    height: 760,
    minWidth: 780,
    minHeight: 620,
    backgroundColor: '#0c0e12',
    autoHideMenuBar: true,
    title: 'Overlay Launcher',
    webPreferences: { preload: path.join(__dirname, 'preload.js'), contextIsolation: true, nodeIntegration: false },
  });
  window.loadFile(path.join(__dirname, 'renderer', 'index.html'));
  // Links in the page open in the browser, never inside the app.
  window.webContents.setWindowOpenHandler(({ url }) => {
    if (url.startsWith('https://')) shell.openExternal(url);

    return { action: 'deny' };
  });
}

if (!app.requestSingleInstanceLock()) {
  app.quit();
} else {
  app.whenReady().then(() => {
    const log = createLogger(path.join(app.getPath('userData'), 'launcher.log'));
    log.info(`Overlay Launcher ${app.getVersion()} starting on ${process.platform} ${os.release()}`);
    let analyzerPath;
    try {
      analyzerPath = getAnalyzerPath({ isPackaged: app.isPackaged, resourcesPath: process.resourcesPath, appPath: __dirname });
    } catch (error) {
      log.error(`No demo analyzer for this system: ${error.message}`);
    }
    flow = createFlow({
      log,
      analyzerPath,
      appVersion: app.getVersion(),
      system: `${process.platform} ${os.release()}`,
      userDataDir: app.getPath('userData'),
      bundledDir: app.isPackaged ? path.join(process.resourcesPath, 'bundled') : path.join(__dirname, 'bundled'),
      defaultRepo: readDefaultRepo(),
    });
    registerHandlers();
    createWindow();
  });
  app.on('window-all-closed', () => app.quit());
}
