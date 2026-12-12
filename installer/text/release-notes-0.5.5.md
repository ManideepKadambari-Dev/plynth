Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.



This is the first alpha. The version number stays 0.5.5, and the app, the installer and the update dialog now say "alpha". It works end to end, but expect rough edges and keep a copy of projects you care about. This release makes buildings in Unreal Engine cheaper to draw in a big level: fewer meshes, fewer draws, shared materials, windows that light up at night and a two step far chain. It is free and open source.

## New in 0.5.5

- **One glass mesh and a shell in three parts.** A send to Unreal Engine makes one glass mesh for the whole building (one more for the rooms' side when the inside is split off) instead of one for each floor. Door leaves and window sashes that swing keep their own glass. The shell of each floor is cut into walls, floors and ceilings (`Shell_f1_Walls`, `Shell_f1_Floors`, `Shell_f1_Ceilings` in the Blueprint), so the engine's lighting sees each surface on its own. Same faces, UVs and materials. Files for other engines and the plain export are unchanged.
- **Thin wall notes.** A send says which walls are thinner than 0.10 m, floor by floor, for example "Floor 1 has 3 walls thinner than 0.10 m (w4, w7, w9, thinnest 0.06 m): light may leak through them in Unreal Engine." Nothing is changed.
- **Cheaper pieces.** Window glass and small pieces without Nanite no longer cost a visibility test each frame, and glass never hides what is behind it from the engine's culling. Props up to 0.5 m stay out of Lumen's distance field lighting and props up to 0.15 m have no collision. Walls, floors, ceilings, roofs, stairs, railings, doors and windows are never changed. Turn the props part off with `plynth link unreal set --cheap-small-props off` or **Lighter small props** in the app's Unreal link section.
- **No second pass for glass.** Plynth glass is flat and bends no light, so it no longer draws again in the refraction pass. The look stays the same.
- **Far buildings keep their lit windows at night.** The far version carries a window glow picture that picks lit or dark windows by the same rule as the night windows up close, and the far material and the simplified far mesh glow with `NightAmount`. By day nothing changes.
- **Windows light up at night.** Interior windows (fake interiors) and the far glass pick a lit or dark room for each window from the copy and the window's place, so a street of copies looks lived in. Set `NightAmount` of the material parameter collection `/Game/Plynth/Classes/MPC_Plynth` (0 day, 1 night) from a level Blueprint, a sequence or a game. `LitShare` (0.6) is the share of lit windows. At 0 everything looks as in 0.5.4.
- **A two step far chain.** Up to the far layer's range (512 m by default) each streamed out building shows its far version as an instance, as in 0.5.4. Beyond that, a second HLOD layer, `HLOD_Plynth_Far1`, draws one simplified mesh with baked textures for each 1 km cell, loaded up to 4 km and part of Lumen's far field. Interiors, props and lights stay out of both. Nothing changes up close. Far cells look the same by day and night for now. Build HLODs in the editor to see it. A layer you name yourself is left alone.
- **Shared materials.** A building's material instance and its textures are made once in `/Game/Plynth/Shared` and used by every building that shows the material the same way. Far glass and kit versions are shared too. Library materials stay where they were.
- **Clean shared materials.** `plynth link unreal clean` lists the shared material instances and textures in `/Game/Plynth/Shared` that no building or other asset uses, and `plynth link unreal clean --yes` deletes them. In the app, **Clean shared materials...** shows the list and asks first. Sends and removes still never delete shared assets.
- **Shared colours.** Materials that differ only in colour and roughness, such as the same plaster in another colour, now share one material instance: each component carries its own colour and roughness as custom data, so it looks exactly as before. With many buildings in many styles each material needs at most four instances instead of one for each colour. Equal trim sheets of different buildings share one instance and one texture set.
- **Optional packed level.** `plynth link unreal set --packed-level on` (or **Also send a packed level**) also makes `LV_<Building>_Packed` and `BPP_<Building>`, a Packed Level Actor of the building's still meshes, for static buildings nobody enters. Off by default.
- **Performance numbers.** Measured on the 500 building test level in the Unreal Engine 5.8 editor, every copy visible, far version and far glass on: GPU 5.95 ms a frame (6.75 ms in 0.5.4) and 12,050 draw calls (12,800 in 0.5.4); PCG places the 500 copies in 11 seconds. The editor capped the frame rate near 60 fps in this run, so frame rates are left out. Marking glass and small pieces to skip occlusion tests did not lower the tests in Unreal 5.8; a different approach follows in 0.5.6. The packaged game test is added but not measured yet.

## What moved where

Nothing was removed. The master material has no `RefractionIOR` any more.

## Changes you will notice

- Plans are still saved as format 16 and styles as format 2. Nothing in your files changes.
- The first send after updating makes the master material again (graph version 8) and fills every Plynth material instance again, moves each building's instances and textures into `Plynth/Shared` (an instance you changed in the editor stays in the building), rewrites the glass and small prop components and writes each building's Blueprint once again. Sends take longer once.
- Unreal mesh names change: floor meshes are `SM_<Building>_<floor>_<Walls|Floors|Ceilings>` and the glass is `SM_<Building>_Glass`.
- An options file that holds `cheap_small_props` or `packed_level` is refused by 0.5.4 and older.

## Safety

Nothing changes in how an update is trusted. Whatever server the installer comes from, it is checked against the owner's signature and its signed version before it runs. A file that fails the check is deleted and never run.

## Upgrading from 0.5.4

Update from inside Plynth, or run `PlynthSetup.exe` over the installed copy. It keeps your settings, library and projects. Plans open unchanged. Shared assets in an Unreal project are never deleted by Plynth.

## Downloads



- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.5/PlynthSetup.exe

- `Plynth-0.5.5-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.

- `Plynth-0.5.5-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.

- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.



Plynth's own source code is the tag `v0.5.5` of this repository.



## Requirements



- Windows 10 or 11, 64-bit. Plynth is Windows only.

- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.

- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.

- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.



## Notes



- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in the installer, in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.

- **Code signing.** Free code signing provided by SignPath.io, certificate by SignPath Foundation. The policy is in `docs/CODE_SIGNING.md` and what Plynth sends is in `docs/PRIVACY.md`.

- **This is an alpha.** Keep a copy of projects you care about.



## License



The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The fonts Inter and JetBrains Mono are under the SIL Open Font License 1.1. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.

