Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the thirteenth early preview. Every screen of the app has a new look and a new layout. It is free and open source.

## New in 0.5.2

- **A new look, Ink and Slate.** A calm dark theme with a warm white main button, one blue accent, and one set of colors, spacing and rounded corners used everywhere. The plan sits on a sheet of paper in the middle of the dark window.
- **Modern typography.** Text is set in Inter, numbers and file paths in JetBrains Mono, with a clear size for titles, labels, notes and small print. Both fonts come with Plynth.
- **A new layout.** A top bar with Plan, 3D and Export and one **Build** button with its menu and a state chip. A grouped tool rail with labels on hover and a pin. A docked inspector with Selection, Project and Floor tabs and folding sections. A bottom panel with Terminal, Problems and Build log. Export is a page with one card for each place the building goes.
- **A new home.** Recent projects as cards with plan pictures, a drop area for a plan image, sample projects and plans, help links and the setup status.
- **Progress you can read.** Every job longer than half a second shows one progress line in place: the step in words, step N of M, a bar with the percent, the time so far and **Cancel** where the job can stop. Builds, exports, Unreal sends, imports, rescans, packing, downloads, the setup check and the 3D preview load all use it.
- **New icons and calmer states.** 54 icons drawn for Plynth, the same hover, pressed, focus and disabled states on every control, a clear focus ring for keyboard use, and short motion that switches off when Windows animations are off.
- **Better Help.** The Help window is a docs reader with a contents column, search (Ctrl+F) and text set at a comfortable width.
- **Dialogs and windows.** The setup check is one card for each requirement with a state chip and one fix button. The new project, settings, pack, style, variations and update dialogs share one layout, with the main action at the bottom right. The Assets, Materials and Sources windows stay in front of the main window.

## What moved where

Nothing was removed. Every action is still in a menu, and every shortcut works except where listed below.

- The **Properties** panel is the **inspector**. It has Selection, Project and Floor tabs. Ctrl+Shift+P and View > Inspector still show and hide it.
- The **Build report** window is the **Problems** tab of the bottom panel. The Build log has its own tab.
- The **Export** tab of the side panel is the **Export page**, the third step of the top bar. **View > Export in own window** keeps it in a window of its own.
- The Assets, Materials and Sources buttons moved from the top bar to the tool rail. The Catalog menu and their shortcuts are unchanged.
- The round terminal button is gone. The terminal is a tab of the bottom panel (Ctrl+`, the rail, the status bar or View > Terminal).
- The strip of tool buttons is the grouped tool rail. Tool keys are the same.
- The build bar is the top bar's Build button, its state chip and its progress line.
- Buttons were renamed to match: **Done** is **Continue** in the setup check, **Stop** is **Cancel** on downloads and exports, and the unpack button says **Keep mine and unpack** when files would be replaced.

## Changes you will notice

- **View keys.** **1** shows the plan, **2** shows the 3D view and **3** shows the Export page. Key 3 used to open the 3D view.
- **Ctrl+Shift+B** opens the Problems tab (it opened the Build report window).
- **Ctrl+Shift+X** shows the Export page, or the Export window when you chose it.
- **Ctrl+F** in the Help window goes to the search box.
- The settings file is version 7. A version 6 file reads with defaults and is written as 7. `plynth settings show` prints the new keys. 0.5.1 cannot read a version 7 settings file.
- The picture `plynth` draws of a plan uses the new plan sheet colors, so it matches the app. Shapes are the same.

## Fixes

- **Maximized window.** A maximized Plynth window fills the screen exactly, on every monitor. It no longer jumps when a window opens or when you click back into Plynth, and no black strip is left at the right and bottom.
- **Send anyway.** After Send shell or Send parts was stopped by a quality check, Send anyway sends only that part, not the whole building.
- **Unreal data files.** The gameplay data and license report files go to `Plynth/<Building>/Data/` in the Unreal project folder, beside `Content`, so Unreal no longer asks to import them. Copies in `Content` from an earlier send are removed on the next send.
- **Build log.** The Build log shows the log of the open project, also after you switch projects or build from the command line.
- **Quitting** with the export in its own window no longer fails on the way out.

## Nothing else changed in what the app does

Apart from the fixes above, this release is design only. Plans, projects, builds, exports, the Unreal link, the library and the command line do the same as in 0.5.1. The plan file stays at format 13 and the project file at format 9.

## Safety

Nothing changes in how an update is trusted. Whatever server the installer comes from, it is checked against the owner's signature and its signed version before it runs. A file that fails the check is deleted and never run.

## Upgrading from 0.5.1

Update from inside Plynth, or run `PlynthSetup.exe` over the installed copy. It keeps your settings, library and projects. Your panel layout starts at the defaults and is remembered from then on.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.2/PlynthSetup.exe
- `Plynth-0.5.2-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.5.2-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.5.2` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The fonts Inter and JetBrains Mono are under the SIL Open Font License 1.1. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
