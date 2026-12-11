Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the fifteenth early preview. Style presets now set weathering and decals, exports are faster after a small change, and buildings in Unreal keep their inside in a Blueprint of its own. It is free and open source.

## New in 0.5.4

- **Style presets with weathering, decals and variation.** A style can set the project's weathering (or turn it off), lay decal rules on every floor, such as dirt along the foot of the walls and leak streaks under sills, and set the wear, dirt and random values of the Unreal link. The three sample styles use them: Cottage has moderate weathering and light dirt and leak decals, Industrial has heavy weathering with soot, rust and dirt, and Modern has almost none. Applying a style takes away the decals an earlier style laid and keeps the ones you placed yourself, and one undo step puts everything back. **Save current as style** keeps the weathering and the engine variation (`plynth style`).
- **Faster exports after a small change.** The worker still opens the building and rebuilds every mesh, but it no longer writes a file or a picture whose content did not change since the last export. It copies the old one, byte for byte what a full export writes. Moving one wall rewrites only the file that holds it. The answer says how many were copied (`reused_files`, `reused_textures`), and `plynth export --no-reuse` writes everything again.
- **The same FBX bytes every time.** The FBX files carry no export time and no ids that change from run to run, so two exports of an unchanged building are identical. A link sync after a small change imports only what changed. Expect one full write the first time after updating.
- **The inside in a Blueprint of its own.** With **Rooms as meshes of their own** on, Unreal now keeps the inside of a building in `BP_<Building>_Interior`, and each placed copy of the building gets one interior copy at the same place. In a World Partition level the interior copies sit on one shared data layer, `DL_Plynth_Interiors`, so insides load and unload on their own. Furniture and set dressing move into the interior Blueprint too. The link report has an `interior` entry. Moving a building copy moves its interior copy on the next send.
- **A leaner far version.** The far version of a building leaves out the inside walls, floors and ceilings. Door and window leaves hide beyond the far swap distance again, and with an HLOD layer the HLOD mesh is the far version alone.
- **Light budget checked in Unreal.** The assembly file carries the project's light limits, and a send warns when the building's Blueprint holds more lights, or more shadow casting lights, than the limits allow (`plynth export budget set --lights`, `--shadow-lights`).
- **Distance versions in the plain FBX and GLB.** Each mesh that is worth it also carries a half and a quarter version of its triangles in the same file, as an LOD group (`<name>_LOD0` to `_LOD2` under a `LodGroup` empty), for engines that do not draw with Nanite. The full mesh is never changed. Small meshes, decals and glass panes get none. On by default; **Distance versions** in the export panel, `plynth export --lods off` and `plynth export format --lods off` turn it off. The report lists the triangles at each level. A GLB holds the same objects as plain named nodes.
- **Far version and far glass on by default in Unreal.** A send to Unreal Engine now makes the far version of the building (one merged mesh with one baked picture, swapping at 200 m) and shows window glass as a cheap opaque twin from 60 m. In a test of 500 visible buildings in the Unreal 5.8 editor, the fixed camera went from 36 to 53 frames a second, draw calls from 23,000 to 12,800 and GPU time from 8.7 to 6.75 ms. Nothing changes up close. A send takes longer, because the build bakes the far version. Plain FBX and GLB exports are unchanged and give the full building. Turn either off with `plynth budget far --enabled off` and `plynth link unreal set --far-glass off`, or in the app under Export budget and the Unreal Engine card.
- **Many buildings in one Unreal level.** A test city of 500 copies of three sample buildings cost about 145 draw calls for each copy, most of them the visibility test Unreal runs for every ordinary mesh. Every opaque mesh of a send now uses Nanite, small parts, kit pieces and door leaves too, with all its triangles and a fallback mesh at full detail. Glass gets two distance versions Unreal Engine makes, at half and a quarter of its triangles, with the mesh itself unchanged. Parts that show the same mesh join into one instanced component, parts that never move are static in a project without baked lighting so their shadows stay cached, small props in the rooms cast no shadow, props get a cull distance by size, every light fades out at 40 m (80 m outside), and a far version streams as Plynth's own HLOD layer when no layer is set. Nothing changes up close. Nanite needs a project with shader model 6, as Unreal 5.8's templates have; a send to a project without it says so. **Nanite**, **Distance versions without Nanite** and **Lights fade at** in the link's Game settings, or `plynth link unreal set --nanite`, `--lods` and `--light-distance`, change the three that are choices.
- **Doors and windows that open only near the player.** The 500 building city held about 30,500 door and window actors and the editor needed about 14 GB. Door leaves and window sashes are now still meshes of the building and become the real door and window actors (Plynth's classes or yours, with the same values and tags) only within 30 m of the player. A door left open stays open when its building goes still. It looks the same at every distance. Game code finds the real ones with the building's **Openings** component (**OpeningActor**, **KeepNear**, **Check**, **Watcher**). **Doors and windows open only near the player** and **Doors open within** in the link's Game settings, or `plynth link unreal set --openings near|always` and `--openings-radius`, change it. Every mesh also keeps its shadow cached until it moves, small glowing pieces light their room in Lumen, and with an HLOD layer but no far version the inside and the props stay out of the HLOD mesh.
- **Sharp decals.** The sample decal pictures are drawn at 2048 pixels on the longer side, no texture cap makes a decal picture smaller, and in Unreal decal textures are imported with no LOD bias and no size limit.
- **Fewer meshes.** Equal columns, pergolas and other parts become one mesh in the parts file wherever they stand and however they turn.
- **Update check in the installer.** The installer has a tick box, **Check for a newer Plynth when it starts**. Clear it and Plynth never asks GitHub for the newest version. It can still be changed later in Help or with `plynth settings set --update-check false`.
- **Code signing and privacy pages.** The code signing policy and a privacy page say who signs the Windows programs, how, and what Plynth sends. `plynth.exe` and `plynth.com` now carry version fields.

## Fixes

- Buildings sent to Unreal Engine with 0.5.3 rendered almost black: the per copy variation of the master material read an unset tint as zero. An unset tint now leaves the colours as they are. The master builds again once on the first send after updating, and every building sent before looks right after that send.
- Applying the Modern style after another style now takes away the decals the earlier style laid.
- Plynth's master material and each far version's material are now saved marked for static meshes, Nanite meshes, instanced components and baked lighting, so a packaged game never shows the engine's grey default material on Nanite or joined parts. The first send after updating rebuilds them once.

## What moved where

Nothing was removed.

## Changes you will notice

- Plans are saved as format 16 and styles as format 2. Older plans and style files still open.
- `plynth link unreal send` includes the modular kit unless it was turned off with `plynth link unreal set --kit off`. Plain exports never include the kit.
- The first send after updating turns each building's door and window actors into still meshes with `BP_<Building>_Openings` beside the Blueprint. Use `plynth link unreal set --openings always` to keep them all as actors.
- The first send after updating makes the far version and the far glass twins of each building, which takes longer. A project that saved them as off keeps them off.
- The first send after updating sets Nanite on the smaller meshes and kit pieces and writes each building's Blueprint once again. A project whose renderer allows baked lighting keeps every part movable, so it never needs a lighting build.
- Part mesh names and hashes change once for exports whose parts now merge. FBX files differ from 0.5.3 only in the fixed header time and the stable node ids.

## Safety

Nothing changes in how an update is trusted. Whatever server the installer comes from, it is checked against the owner's signature and its signed version before it runs. A file that fails the check is deleted and never run.

## Upgrading from 0.5.3

Update from inside Plynth, or run `PlynthSetup.exe` over the installed copy. It keeps your settings, library and projects. Plans open unchanged and are saved as format 16 on the first save, with the old file kept in `backup`. A plan saved by 0.5.4 cannot be opened by 0.5.3 or older. A style file saved by 0.5.4 is version 2, which 0.5.3 and older refuse. The first export and the first send after updating write everything once, and later ones copy what did not change.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.4/PlynthSetup.exe
- `Plynth-0.5.4-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.5.4-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.5.4` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in the installer, in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **Code signing.** Free code signing provided by SignPath.io, certificate by SignPath Foundation. The policy is in `docs/CODE_SIGNING.md` and what Plynth sends is in `docs/PRIVACY.md`.
- **This is a preview.** Keep a copy of projects you care about.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The fonts Inter and JetBrains Mono are under the SIL Open Font License 1.1. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
