Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the fifth early preview. It is free and open source. An installed 0.3.0 can update to it from Help, Check for updates, or with `plynth update`.

PLACEHOLDER: copy a floor and the stairs over several floors are not merged yet. Keep their lines below only if they are in this release.

## New in 0.3.1

Fixes:
- A maximised window no longer spills over the screen edges or hides under the taskbar.

Faster:
- Faster builds, searches, saves and command line start. Plan files, build files, exports and reports come out the same as before.
- The 3D view makes one material for each look, so big buildings open and turn more smoothly.

Seeing the building:
- Hide or show floors in the 3D view and in renders. In the app, use the eye button on each floor tab. From the command line, use `plynth render` with `--floors` or `--hide-floor`.

Several floors:
- Copy a floor, with everything on it, in the app or with the command line.
- A stair can rise over several floors, and a stair can have landings.
- Stair cores: the walls round a stair, with a door and one shaft cut through every slab, running up through the floors you choose. In the app, use the Stair cores group in Properties. From the command line, use `plynth stair-core`.

Apartment buildings:
- Flats: group the rooms behind one front door. The check tells you when the front door does not open onto a corridor, or when the corridor does not reach a stair or a stair core. A grouped export gives each flat its own FBX. In the app, use the Flat list of a room and the Flats group. From the command line, use `plynth flat`.

## Upgrading

- The plan file is now format 10. The project file stays at format 8.
- Projects saved by older Plynth versions open and upgrade by themselves. On the first save the old files are copied once into the project's `backup` folder. See Help, Opening old projects.
- A 0.3.1 project cannot be opened by 0.3.0 or older. It is refused with a message and not changed. Keep a copy of a project before you open it in an older version.

## What it does

- Load a plan image, pan and zoom, set the scale, and draw walls, points and rooms by hand, or detect walls with sliders and edit the result.
- Openings with shapes you can add, a wall view, wall heights, curved walls and rounded corners.
- Several floors, stairs and roofs for each section, with stairs from your own models.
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
- `Plynth-0.3.1-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.3.1-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.3.1` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- Unreal Engine 5.8: the clear coat and subsurface shading settings are not applied. Materials that ask for them fall back to the default lit look and the link report shows a warning.
- Light strips under slabs and overhangs glow, but they are small and easy to miss in a distant camera view.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
