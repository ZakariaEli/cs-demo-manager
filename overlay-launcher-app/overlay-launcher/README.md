# Overlay Launcher: code map

Run `npm install` once, then `npm start` to open the app, `npm test` to run the tests (they need no game and no network).

core/ holds all the logic, plain Node, no dependencies, covered by tests in test/.
- steam.js: finds Steam and the CS2 folder (registry, libraryfolders.vdf). vdf.js reads Valve's text format.
- gameversion.js: reads the game's version from steam.inf and compares versions.
- gameinfo.js and plugin.js: install or remove the plugin (copy server.dll, add or remove one line in gameinfo.gi).
- updater.js: lists your GitHub releases, downloads the plugin, checks its SHA-256, keeps a small cache.
- manifest.js: reads manifest.json and decides if the overlay should be launched or if the user needs a warning.
- launch.js: launch arguments (always -insecure), the overlaylauncher.cfg that switches your overlay on, starting CS2.
- health.js: reads csdm.log after the launch and says whether the overlay started or which hook failed.
- flow.js: ties everything together. The window only talks to this file (through main.js).
- weapons.js: accuracy limit = 34% of a weapon's top speed.
- config.js: the settings saved in the user's AppData.

main.js is the Electron main process, preload.js the bridge, renderer/ the window (index.html, styles.css, app.js,
and view-model.js for the wording). tools/make-manifest.js is run by the GitHub workflow.

To add a setting: add it to DEFAULTS in core/config.js, put the field in renderer/index.html, read and save it in
renderer/app.js, and use it in core/launch.js (for a console command: add a line in buildCfg).
To add a new in-game panel: do it in the plugin (C++), then add its convar line in buildCfg.
