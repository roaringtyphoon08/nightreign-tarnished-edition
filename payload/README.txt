# Tarnished for Elden Ring Nightreign

Create and play a customizable Tarnished, with appearance, armor, stats, starting weapons, passive, skill and ultimate choices. Save eight full-character presets at Change Garb and keep them with your character.

This is an unofficial offline single-player mod. It is not affiliated with FromSoftware or Bandai Namco.

## Requirements

- Windows 10/11, 64-bit, and Steam signed into the account you use to play.
- Your own supported installations of **Elden Ring (executable 2.7.1.0)** and **Nightreign (1.3.3.0)**. Setup checks exact executable and data fingerprints; matching version labels alone are insufficient.
- Approximately **9 GiB free** during setup. The installed mod occupies about 7 GiB.
- Start Nightreign normally once with your Steam account before using the mod.

Development and gameplay testing used **Elden Ring with Shadow of the Erdtree installed**. Installs without DLC have not been tested and are not supported by this release's complete-content recipe. Tarnished DLC items and weapons have not been validated. Having DLC installed does not mean every DLC item is usable.

The download includes the mod's native components, ME3 0.13.0, and installer runtimes. You do not need a compiler, .NET SDK or a separate Python installation. Setup uses the compression library already present in Nightreign; it does not distribute that game DLL.

## Install and play

1. Extract the release download into its own folder. Keep all included files together.
2. Close Nightreign, run `Setup.cmd`, and select each game's `Game` folder.
3. Choose a **new, separate mod folder**. Do not choose either game directory or your save directory.
4. Let setup finish generating and checking the assets. It reads your games and creates the mod locally; original game assets are not included in the download.
5. Run `Launch.cmd` from the installed mod folder, with Steam running.
6. Use the Roundtable customization menus and Change Garb to configure your Tarnished and manage presets.

The launcher selects the active Steam account, forces offline mode, and uses the separate `CHR_TARNISHED.sl2` save. It does not import a developer save or replace your normal Nightreign save. Always launch through the included launcher; do not enable online play or copy the mod into an anti-cheat-enabled game installation.

## Updates and uninstall

Automatic updates are not included. Install future releases into a new folder and follow that release's compatibility instructions. Keep the prior installation until you have checked the new one. Do not rename or copy account-bound save sidecars between users.

To uninstall, close the game and use the installer folder's `Uninstall.ps1` with the mod installation path:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\installer\Uninstall.ps1 -Installation "D:\Mods\Tarnished"
```

Uninstall removes only unchanged files recorded by setup. Modified files, unknown files, logs, empty directories and the receipt remain for inspection. Saves and presets in Windows Roaming AppData are preserved.

## Compatibility and troubleshooting

- **Unsupported game data / missing source:** setup stops instead of silently dropping equipment or renumbering saved selections. Restore the supported original files. New editions do not automatically add items to this mod's fixed catalog.
- **Game updated after setup:** the launcher checks the installed Nightreign fingerprints and refuses changed files. Wait for a mod release supporting the updated game. It does not downgrade or modify your game.
- **Not enough space:** choose a drive with sufficient free space. Setup does not delete existing installations or personal data to make room.
- **Setup failed:** no new playable installation is activated. Its `.tarnished-stage-…` folder may remain beside the requested installation, with conversion diagnostics in `_work`. Do not upload that entire folder: it contains locally generated game assets and local paths.
- **Launch says no active account:** sign into Steam. If necessary, start unmodded Nightreign once and close it, then retry.
- **Missing or changed renderer data:** reinstall from supported original games. The renderer refuses unexpected reference data.
- **Repeated appearance editing:** renderer resources are finite. Save and restart if a long editing session stops refreshing correctly.
- **Other mods and multiplayer:** co-op and combinations with other mods are untested. No compatibility with online play is claimed.
- **Preset failure:** a failed application may require reloading and reapplying the preset; restoration is not guaranteed to be atomic if native writes fail.

The mod writes local diagnostic logs beside its native DLLs. There is no telemetry or automatic upload. Review and redact local paths/account information before sharing any diagnostic file. Back up your own save and its associated sidecars before troubleshooting.

## Credits and source

Developed with assistance from OpenAI Codex. No generated art or audio is included. Assets are reconstructed from the player's own game files.

- [ME3](https://github.com/garyttierney/me3), MIT / Apache-2.0.
- [Smithbox / Andre](https://github.com/vawser/Smithbox) and Joseph Anderson's [SoulsFormats](https://github.com/JKAnderson/SoulsFormats); MIT and GPL-3.0 components, respectively. The managed converters ship with their corresponding source and GPL notice.
- [Python](https://www.python.org/), Python Software Foundation license and included third-party notices.
- [.NET](https://github.com/dotnet/runtime), MIT and included third-party notices.
- Managed format-library dependencies: see `licenses/` and the dependency inventory.

Original mod code is available under the included MIT license. That license does not grant rights to game assets, game libraries, trademarks or third-party components. Do not redistribute the generated installation as the mod download.

For developers, `tools/build-release-native.ps1` builds the native modules with Visual Studio C++ x64 tools. `tools/build-release-managed.ps1` builds the three managed converters with the .NET 10 SDK. Runtime test data is generated locally from supported original games, never supplied as a player capture. `DEPENDENCIES.md` identifies the changes to the bundled format libraries.


## Packaging revision 0.1.1

The bundled Python standard library is stored as ordinary files in `support/python/stdlib`, rather than a nested ZIP. Keep that folder intact with the installer. Gameplay and supported game versions are unchanged. Existing 0.1.0 installations do not need reinstalling for this packaging-only revision.
