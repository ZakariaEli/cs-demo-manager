const { contextBridge, ipcRenderer, webUtils } = require('electron');

// The only doors between the page and the system. Each one is a request answered by main.js.
contextBridge.exposeInMainWorld('launcher', {
  init: () => ipcRenderer.invoke('app:init'),
  setConfig: (patch) => ipcRenderer.invoke('config:set', patch),
  checkUpdate: () => ipcRenderer.invoke('update:check'),
  pickDemo: () => ipcRenderer.invoke('demo:pick'),
  pickCs2: () => ipcRenderer.invoke('cs2:pick'),
  launch: (options) => ipcRenderer.invoke('launch', options),
  restore: () => ipcRenderer.invoke('restore'),
  resetLayout: () => ipcRenderer.invoke('layout:reset'),
  copyDiagnostics: () => ipcRenderer.invoke('diag:copy'),
  openLogFolder: () => ipcRenderer.invoke('log:open'),
  pathForFile: (file) => webUtils.getPathForFile(file),
  onHealth: (callback) => ipcRenderer.on('health', (event, result) => callback(result)),
  onProgress: (callback) => ipcRenderer.on('progress', (event, progress) => callback(progress)),
});
