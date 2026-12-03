Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the sixth early preview. It is free and open source. An installed 0.3.1 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.4.0

Columns and open sides:
- Columns: square, round, octagon and tapered, with a size, height and material. They count as posts under canopies. In the app, use the Column tool and the Column group in Properties. From the command line, use `plynth column`.
- Open walls: a wall can be open. It still bounds rooms and carries the slab and the roof, but no wall is built there, so a veranda or a covered side needs no trick. An open wall can carry a beam along its top. In the app, use the kind of the wall in the Wall group. From the command line, use `plynth wall set --kind open --beam`.

Below ground:
- Light wells that open the earth in front of a basement wall, and stairs marked down that climb from the floor below. Stair cores and stairs can start below ground. In the app, use the Light well tool and the Down switch in the Stair group. From the command line, use `plynth lightwell` and `plynth stair add --down`.

Shop fronts, large doors and awnings:
- Four new door and window fills: garage door, roller shutter, bifold door and shop front. Choose them in the fill list of an opening, or with `plynth opening set --fill`. They are plain closed meshes with frames and panels at full detail.
- Awnings: a sloped, box or dome cover that stands out from one face of a wall, over a shop front or a door, with cloth, a valance and a frame. In the app, use the Awning tool and the Awning group. From the command line, use `plynth awning`.

Facade trim:
- Bands and cornices: a string course, a plinth or a cornice that runs along the outside faces of the walls of a floor, broken at openings, mitred at corners and following curved walls. The shape comes from a trim profile. In the app, select a wall and use the Facade trim group in Properties. From the command line, use `plynth band`.
- Frames round windows and doors: a deep box or a moulding that stands out from the wall round an opening, on one face. Choose the depth, the width, the side and the profile, and leave the bottom out for a door. In the app, select an opening and turn on Frame round the opening. From the command line, use `plynth opening set` with the surround options.
- Frames over several floors: a deep open box on a span of a wall that runs up through the floors you choose, as round the balconies of a modern apartment block. In the app, use Add frame on this wall in the Facade trim group. From the command line, use `plynth frame`.

Pergolas:
- A pergola is an open frame over an outline: posts, beams along the edges and rafters across, for a terrace, a deck or a patio. An edge next to a solid wall gets a ledger on the wall instead of posts. The rafters can be covered with slats or with a pane of glass. In the app, use the Pergola group in Properties. From the command line, use `plynth pergola`.

Materials:
- The bake size of a store or Blender material is now 0 by default. A map that Blender makes by baking is as large as the largest image the material reads, so 4K and 8K sources stay 4K and 8K, and a material with no image gets at least 2048. You can still choose a size from 256 to 8192, in the import options or with `--bake-size`. Only a new import changes an item that is already in your library.

Copy a floor:
- Copying a floor now copies its columns, pergolas, awnings, bands and light wells with it.

## Upgrading

- The plan file is now format 11. The project file stays at format 8.
- Format 11 adds only optional keys for the new parts. A plan that uses none of them is the same as one saved by 0.3.1, apart from its version number.
- Projects saved by older Plynth versions open and upgrade by themselves. On the first save the old files are copied once into the project's `backup` folder. See Help, Opening old projects.
- A 0.4.0 project cannot be opened by 0.3.1 or older. It is refused with a message and not changed. Keep a copy of a project before you open it in an older version.
- A building made of the new parts (columns, open walls, light wells, awnings and the other new objects) needs plan format 11, so it opens only in 0.4.0 or newer.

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
- `Plynth-0.4.0-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.4.0-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.4.0` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- Unreal Engine 5.8: the clear coat and subsurface shading settings are not applied. Materials that ask for them fall back to the default lit look and the link report shows a warning.
- Light strips under slabs and overhangs glow, but they are small and easy to miss in a distant camera view.
- The new door fills (garage door, roller shutter, bifold door, shop front) arrive in Unreal closed and static. They have no opening motion.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
