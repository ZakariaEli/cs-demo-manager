# Overlay Launcher: setup

Your own app that opens a CS2 demo with your overlay inside the game, and keeps the overlay plugin up to date by
itself.

STATUS: the app's logic is tested (26 automated tests: game detection, plugin install and removal, updates, launch,
health check) and the GitHub workflows were checked for syntax and for their merge logic. The window itself, the
Windows installer build and the plugin build have NOT been run end to end yet (no Windows or internet where this was
written). Expect to fix a small thing or two on the first run. Send me any red error and I will fix it.

## How the pieces fit

    your GitHub repository (fork of CS Demo Manager + your changes)
       |  every Monday, and when you press "Run workflow":
       |  merges the newest CS Demo Manager, builds server.dll, publishes a release "plugin-DATE"
       v
    GitHub Releases  --->  Overlay Launcher (on your PC) downloads the newest plugin, checks its checksum,
                           installs it, starts CS2 with your overlay, then reads the plugin's log to tell you
                           if the overlay really started.

## One-time setup (about 30 minutes, mostly waiting)

You already have a fork of CS Demo Manager with the branch `accuracy-graph` (the plugin with your graph).

1. **Make that branch the main one.** Your repository on GitHub > Settings > Branches > default branch > switch to
   `accuracy-graph`. (Scheduled updates only run from the default branch.)
2. **Upload these to that branch** (Add file > Upload files, drag them in, commit to `accuracy-graph`):
   - the folder `overlay-launcher`
   - the folder `.github` (it holds the two workflows)
   - the file `plugin-status.json`
   If GitHub does not take the `.github` folder, use Add file > Create new file, type
   `.github/workflows/overlay-plugin.yml` as the name, paste the content of that file, and do the same for
   `overlay-launcher.yml`.
3. **Turn on Actions:** the Actions tab > "I understand my workflows, go ahead and enable them".
4. **Build the plugin once:** Actions > "Build overlay plugin" > Run workflow. It takes 10 to 20 minutes. When it is
   green, the Releases section of your repository shows a release named `plugin-...` with `server.dll` and
   `manifest.json`. If it is red, open it and send me the red lines.
5. **Build the launcher:** Actions > "Build launcher" > Run workflow. When green, open the run, download the artifact
   `Overlay-Launcher-installer` and install it. Windows may warn that the app is unknown because it is not signed:
   More info > Run anyway.

## Giving the launcher to friends

After step 5 the "Build launcher" workflow also publishes a release named `launcher-...` with the installer. On your
repository page, the Releases box on the right shows it: send your friends the link of that release, they download the
`.exe` and run it. Your repository must be public, otherwise their launcher can not download the plugin.

The launcher copies a demo to a plain folder by itself when its path has accents or Arabic letters (CS2 can not open
those). If something fails on a friend's PC, the red message has a "Copy diagnostics" button: they paste the report to you.
After a new launcher version, friends install the new `.exe` once (the plugin itself updates by itself).

## Daily use

1. Start Steam. Open Overlay Launcher. It checks for plugin updates by itself.
2. Drop a `.dem` file on the window (keep it in a simple folder like `C:\demos`: CS2 cannot open paths with accents).
3. Choose the weapon you want to analyse (it sets the accuracy limit) and press **Launch with overlay**.
4. The first time a demo is opened, the launcher analyses it (up to a minute) to build the timeline file. Then, in the
   game, `csdm_ui` shows the timeline with your kills, deaths and the other players' kills. The Status box tells you if the
   overlay started. If you cannot see it, open the CS2 console (key ~) and type
   `exec overlaylauncher`.

## What happens after a CS2 update

CS2 updates can break the plugin's hooks. This is the plan:

- The launcher reads the game's version and the plugin's own log. If the overlay failed, the Status box says so and
  the next launch warns you first, offering "Launch without overlay" so you can still watch your demo.
- Every Monday the workflow takes the newest CS Demo Manager release (they usually publish a fix quickly), merges
  your changes, builds and publishes. The launcher downloads it on its next start. If they fixed it on their
  development branch but have not released yet, run the workflow by hand and type `main` in "upstream_ref".
- If you want to warn yourself (and anyone using your app) while waiting, edit `plugin-status.json` in your repository:
  `{ "notice": "Overlay is down after the 1.42 update, fix coming", "brokenFromGame": "1.42.0.0" }`
  The next plugin release carries it; remove the text when it is fixed.
- Press **Watch** on the CS Demo Manager repository (github.com/akiver/cs-demo-manager) > Custom > Releases, to get an
  email when they publish.
- If the workflow turns red with "conflicts", their change touched the same lines as yours. That is rare, because your
  changes are small and separate. Send me the error and I will resolve it.

## In the game

- Drag any overlay panel to move it, drag its bottom right corner to resize it. The places are remembered. "Reset the
  places of the overlay panels" in Advanced puts them back.
- Timeline: click a skull or a crosshair (your kills and deaths) or a small dot (another player's kill) to jump 3 seconds
  before it. With "Spectate the killer" on, you also switch to the killer.

## Safety

The launcher always starts CS2 with `-insecure`, which keeps it off VAC protected servers and is the only mode where the
plugin loads. Never use it to play online. "Remove the plugin from the game" (Advanced) puts the CS2 files back exactly as
they were.

## Where to change things

See `overlay-launcher/README.md`: one short paragraph per file.
