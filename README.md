# Tarnished for Elden Ring Nightreign

**Version 0.4.0** · [Download the installer](https://github.com/roaringtyphoon08/nightreign-tarnished-edition/releases/download/Ver0.4.0/Tarnished-0.4.0-Installer.zip) · [Daybreak compatibility patch](https://github.com/roaringtyphoon08/mmv-compatibility-tarnished-edition/releases/tag/Ver0.4.0)

Create a Tarnished at the Roundtable. Choose your appearance, armor, stats, starting weapon, passive, skill and ultimate. Save up to eight character builds at **Change Garb** and switch between them before expeditions.

**Run `Setup.cmd` once from the extracted ZIP. To play, run `Launch.cmd` from the folder you chose during setup.**

## New in 0.4.0

- Browse icons and descriptions for both hands, armor, abilities and dormant powers in **Change Garb → Equipment**. Switch to **Attributes** to reallocate points and preview levels 1–15. Choose **Apply changes**, then exit Change Garb to refresh your character.
- Try the new Tarnished Edition gear and the fixes for Silver Grooved Armor, scarab helms and Muleta.
- The launcher shows Daybreak status and checks GitHub for updates. Setup can reuse verified assets from a previous installation.

## What's included

- Adds new Tarnished character to the game. Change character, select Tarnished, and go to the Change Garb menu to customize
- Includes the full customization menu of Elden Ring, including facial morphing, skin/hair color, and body hair
- All armor and weapons from Elden Ring and SoTE included, including new incantations, sorceries, and ashes of war
- Change tarnished stats, default is 26 in all stats at lv 15
- Starter weapons (the white common weapons are starter weapons) for all weapons classes and Dormant Powers for all weapon classes
- Change the passive, skill, and ultimate of your tarnished to those of the nightfarers in Nightreign
- An all-white relic vessel for the Tarnished so you may equip and customize relic combinations however you please
- Offline Deep of Night progression


## Before you install

- Use 64-bit Windows 10 or 11 and sign in to Steam with the account you use to play.
- Install **Elden Ring with Shadow of the Erdtree** and **Elden Ring Nightreign 1.3.3.0**. `Setup.cmd` checks for both games.
- Start unmodded Nightreign once, then close it.
- Keep **at least 14 GiB free** on the install drive. Allow time for conversion. The base conversion alone took about 32 minutes on the development machine.

Setup reconstructs game assets locally from your installations. The ZIP includes the mod, ME3 and the required installer runtimes. You don't need to install Python, .NET or a compiler separately.

## Install

1. Extract the entire ZIP into a short, local path outside both games. Keep the extracted files together.
2. Open `Setup.cmd` in the extracted folder. Check the two Steam paths. If either is wrong, use **Browse** to select that game's `Game` folder, then click **Check folders**.
3. Choose a **new mod folder** such as `D:\Mods\Tarnished-0.4.0`. Its parent folder must already exist. Keep it separate from both games, the extracted installer and your saves.
4. If you already have Tarnished, select the installed folder containing `Launch.cmd` as the previous installation to speed up conversion. Leave this field empty for a clean install. Both games are required either way.
5. Click **Install**. Leave the window open while setup converts and verifies files. Wait for **Installation complete**.
6. With Steam running, open the destination folder from step 3 and double-click `Launch.cmd`. For the example above, that's `D:\Mods\Tarnished-0.4.0\Launch.cmd`.

Setup never starts the game automatically. For easier access, create a desktop shortcut to the installed `Launch.cmd`. Keep the extracted installer if you plan to use its uninstall script.

## Saves and offline play

The launcher uses the active Steam account and the separate save file `CHR_TARNISHED.sl2` at `%APPDATA%\Nightreign\<SteamID64>\CHR_TARNISHED.sl2`. A fresh installation can load existing progress for that account. Back up your save and its companion files before updating or troubleshooting. 
Always use the installed launcher for offline play. Leave online play disabled and keep the mod out of the original game folders. Use English for the new menus.

## Optional Daybreak support

Use [patch v10 for Tarnished 0.4.0](https://github.com/roaringtyphoon08/mmv-compatibility-tarnished-edition/releases/tag/Ver0.4.0) with **Daybreak 2.1.9 Hotfix 1** (formerly More Map Variations). Download Daybreak separately. Install the patch in the folder containing `Launch.cmd` after setup finishes. The patch also works with the standalone edition. Keep older MMV patches in their original installations.

## Troubleshooting

| Problem | What to do |
| --- | --- |
| Setup can't find a game | Select the folder containing that game's executable. If you moved Steam libraries, check both paths. |
| Unsupported files or a missing asset | Check that Shadow of the Erdtree is installed and both games have supported, unmodified files. A new game update may require a compatible mod release. |
| Setup stops during conversion | Check free space and save the error message. Look beside the destination for `.tarnished-stage-*.stderr.log` and `.tarnished-stage-*.stdout.log`. A staging folder may also contain conversion logs under `_work`. |
| No `Launch.cmd` in the extracted folder | Open the mod destination shown when setup finished. If setup failed, resolve the error and run setup again with a fresh destination. |
| No active Steam account | Sign in to Steam, launch unmodded Nightreign once, close it and try again. |
| Appearance stops refreshing or a preset fails | Save and restart after a long editing session. Reload and reapply the preset if needed. |

If you report a problem, include version 0.4.0, your game versions and the exact error. Review logs for account information and local paths before sharing. Avoid uploading the staging folder or generated installation, which contain game assets. Runtime logs are stored beside the mod's native DLLs.

## Update or uninstall

For updates, remove Daybreak from the old build with `Remove Daybreak.cmd` if installed. Install into a new folder and keep the old installation until you've checked the new one. Update any desktop shortcut to use the new folder's `Launch.cmd`.

To uninstall, close Nightreign. Open PowerShell in the extracted installer folder and replace the example path below with your installed mod folder.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\installer\Uninstall.ps1 -Installation "D:\Mods\Tarnished-0.4.0"
```

The uninstaller removes unchanged files listed in the installation receipt. It preserves saves, presets, modified or unknown files, logs, folders and the receipt.

## Credits and licenses

Tarnished is an unofficial mod unaffiliated with FromSoftware or Bandai Namco. Developed with assistance from OpenAI Codex.

- [ME3](https://github.com/garyttierney/me3) under MIT / Apache-2.0
- [Smithbox / Andre](https://github.com/vawser/Smithbox) and [SoulsFormats](https://github.com/JKAnderson/SoulsFormats) under MIT and GPL-3.0 respectively
- [Python](https://www.python.org/) and [.NET](https://github.com/dotnet/runtime) under their respective licenses

See `LICENSE.txt`, `DEPENDENCIES.md` and `licenses/` in the extracted installer. The MIT license covers original mod code. Game content, trademarks and third-party components retain their respective rights.
