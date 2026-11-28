Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the third early preview. It is free and open source. An installed 0.1.1 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.2.0

New building tools:
- Decks and terraces, with outside steps and ramps up to a door or a deck.
- Railings in six styles, along a line you draw or round a deck.
- Canopies over porches and carports, and floors that overhang the floor below.
- Dormers, gable or shed, cut into a pitched roof.
- Twenty roof types, including mansard, saltbox, butterfly, dome and green roofs.
- Light strips for coves, shelves and the steps of a stair, and a ceiling light tool.
- A site round the building: ground, paths, driveways, lawns, fences, boundary walls, gates and a foundation band.
- Floors below ground for a basement, with ramps down to a sunken garage.
- A modern facade: cladding zones with their own material, sliding doors, fixed windows, glass walls and corner glass.
- Round, square and tapered column generators and a louvers generator.
- Check build lists the problems a build would have without running Blender.
- Slat screens: timber slats or fins standing in front of a wall or window, with a tool, a Properties group and CLI commands.
- New tool keys: L light, K light strip, C canopy, B deck, H railing, J slat screen, M dormer, Y site.
- Five new sample materials: grass, stone cladding, timber cladding, a wood soffit and a light wall render. Light strips now get their own glowing material in the build.
- A new sample project, `modern-villa`: a two floor villa with a glass wall, a timber deck, slat screens, stone and timber cladding and a landscaped site.

Export and engines:
- The plain FBX is now plain: applied transforms, plain object names, named material slots and textures, with no engine rules in it.
- Unreal Engine link: send the building into the Unreal project you have open, under `Content/Plynth/`, and have it updated after every build. Pack with materials sends ready material assets. Grouped sends the walls, floors and furniture as separate assets. Your moves in Unreal are kept. The link adds the `SM_` names and `UCX_` collision. It was tested headless against Unreal Engine 5.8.

Get Blender:
- The setup check, the installer and `plynth blender get` can download the official portable Blender from blender.org, checked against its checksum, so you do not install it yourself.

Project format:
- The plan file is now format 8 and the project file format 7.
- Projects saved by older Plynth versions open and upgrade by themselves. On the first save the old files are copied once into the project's `backup` folder. A project from a newer Plynth is refused with a message and not changed. See Help, Opening old projects.

Fixes:
- Hip roofs no longer leave gaps or overlaps, and valley and Dutch gable roofs sit right.
- Openings keep their face values when they are cut from part of a wall.
- Other fixes to export, site and settings handling found by the new tests.

## What it does

- Load a plan image, pan and zoom, set the scale, and draw walls, points and rooms by hand, or detect walls with sliders and edit the result.
- Openings with shapes you can add, a wall view, wall heights, curved walls and rounded corners.
- Several floors, stairs and roofs for each section.
- A furniture and assets catalog, with import from your own model files, thumbnails and a library folder you control.
- Materials catalog and material import, with different looks for the inside and outside wall faces, and baking.
- Optional imports from BlenderKit and from Fab zip files.
- Generators and add-on bridges for things such as columns and cabinets.
- Set dressing, variations, gameplay data, light markers and trim.
- A real 3D preview of the build result.
- Export as one FBX with textures, as groups, or as a modular kit, with a quality check before export.
- A setup check, `plynth doctor`, and a full command line with JSON answers, a render command and a developer guide.
- An `AGENTS.md` guide in each new project, for your own coding assistant.
- Help pages inside the app, sample projects and a license report.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path.
- `Plynth-0.2.0-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.2.0-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.2.0` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- The glow of light strips does not show in Unreal Engine yet. The strips arrive with their material, but unlit.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit and Fab imports need your own account.** You follow each store's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
