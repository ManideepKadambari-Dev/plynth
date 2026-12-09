Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the twelfth early preview, a small release that makes updates fast and reliable. It is free and open source.

## New in 0.5.1

- Fast mirrored downloads: every release is also copied to a Cloudflare mirror. Updates download the installer from the mirror first and from GitHub when the mirror fails. On some routes GitHub's release files came at a few KB per second, so an update could take over an hour.
- Resume: a download that is cut goes on from where it stopped instead of starting again.
- Host switching: when a server sends nothing for 15 seconds, or starts very slowly, the download moves to the other one, and a few attempts are made in all.
- Speed: the update window shows how much has arrived, the speed and whether it comes from the mirror or GitHub. `plynth update` writes the same in its progress lines, with `bytes_per_second`, `source` and `host`.
- The update check asks the mirror for the newest release when GitHub cannot be reached.

## Safety

Nothing changes in how an update is trusted. Whatever server the installer comes from, it is checked against the owner's signature and its signed version before it runs. A file that fails the check is deleted and never run.

## Upgrading from 0.5.0

0.5.0 downloads from GitHub only, which can be very slow. Install 0.5.1 once by hand from the mirror: download https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.1/PlynthSetup.exe and run it. It updates the installed copy in place and keeps your settings, library and projects. From 0.5.1 on, updates use the mirror by themselves. Updating from inside 0.5.0 still works too, at GitHub's speed.

The plan file stays at format 13 and the project file at format 9.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.1/PlynthSetup.exe
- `Plynth-0.5.1-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.5.1-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.5.1` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
