Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the seventh early preview. It is free and open source. An installed 0.4.0 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.4.1

- Deep project folders: Plynth now works out the longest path a build or an export will write before Blender starts. If it would pass the Windows limit of 260 characters, the build stops with a message that names the folder, instead of failing part way. Long image names inside the build folder are shortened only when they would not fit, so projects that worked before give the same files.
- Sample materials: the drawn white paint and brushed steel samples now come with normal, roughness, metallic, occlusion and height maps, and every sample material lists its height map.
- Unreal link check: the night check aims a camera at one light strip and reads its glow, instead of counting bright pixels in a wide view.
- Faster full builds from source: Visual Studio and local builds use precompiled headers. This changes nothing in what Plynth makes.

## Upgrading

- The plan file stays at format 11 and the project file at format 8. Files saved by 0.4.0 and 0.4.1 are the same.

## What it does

- Load a plan image, pan and zoom, set the scale, and draw walls, points and rooms by hand, or detect walls with sliders and edit the result.
- Openings with shapes you can add, a wall view, wall heights, curved walls and rounded corners.
- Several floors, floors below ground, stairs, stair cores and roofs for each section, with stairs from your own models.
- Flats for apartment buildings, columns, open sides, awnings and large doors.
- A furniture and assets catalog, with import from your own model files, thumbnails and a library folder you control.
- Materials catalog and material import, with different looks for the inside and outside wall faces, and baking.
- Optional imports from BlenderKit, from Fab zip files, from Poly Haven and from ambientCG.
- Generators and add-on bridges for things such as columns and cabinets.
- Set dressing, variations, gameplay data, light markers and trim.
- A real 3D preview of the build result, with sun and sky.
- Export as one FBX with textures, as groups, or as a modular kit, with a quality check and a game budget before export.
- A setup check, `plynth doctor`, and a full command line with JSON answers, a render command and a developer guide.
- An `AGENTS.md` guide in each new project, for your own coding assistant.
- Help pages inside the app, sample projects and a license report.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path.
- `Plynth-0.4.1-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.4.1-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.4.1` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- Unreal Engine 5.8: the clear coat and subsurface shading settings are not applied. Materials that ask for them fall back to the default lit look and the link report shows a warning.
- The new door fills (garage door, roller shutter, bifold door, shop front) arrive in Unreal closed and static. They have no opening motion.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
