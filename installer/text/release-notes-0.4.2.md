Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the eighth early preview. It is free and open source. An installed 0.4.1 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.4.2

- Round towers and curved walls: the Tower tool (N) and `plynth tower add` draw a round tower with curved walls and a room on every floor of a range. Openings, cladding and roofs work on it like on any wall.
- Glass curtain walls and lift shafts: a wall can be built as a glass grid with mullions, transoms, a sill and a head (`wall set --kind curtain`). A stair core can be a lift shaft with a pit, an overrun through the roof, a car and a lift door on every floor (`stair-core add --kind lift`).
- Bay windows and corner windows: the Bay window tool (I) and `plynth bay` add canted, box and bow bays that stand out from a wall, with their own roof, and that can run through several floors. The Corner window tool (X) and `plynth opening corner add` join two windows round a corner, with or without a post.
- Ruins: `plynth ruin` and the Ruin group build a broken version of the building, with breaks in the walls, holes in roofs and slabs, doors and glass left out, and heaps of rubble. The same seed gives the same ruin. The plan is not changed.
- Swap any part for an asset: every part Plynth adds, other than the shell, can be built from a library asset instead, with Plynth's own part as the fallback. `plynth part roles`, `part asset` and `part look` work on columns, pergolas, awnings, bands, frames, light wells, opening surrounds, bay windows, lifts, curtain walls and ruin rubble.
- Quality targets: `full`, `pc_high`, `console` and `mobile`, picked with `plynth project set --quality-target` or in the Export window. Textures now keep their full size by default. The old automatic caps of 2048 and 1024 are gone, and `none` is accepted for the budget caps.
- Quality check: `plynth check` and the Quality check group score the last export from 0 to 100 against a target and say what to fix, lossless fixes first.
- ORM packing: `plynth export --pack-orm` packs each material's occlusion, roughness and metallic maps into one image without loss. The targets other than `full` pack them too.
- Look: `plynth look set` and the Look group add weathering (dirt, streaks and corner wear in the vertex colours), your own bevel width, weighted normals and tiling breakup in the engine materials. All are off at first.
- Light strips light up Unreal: with gameplay data on (`plynth link unreal set --gameplay on`), the Unreal Engine link places a rect light at every light strip piece, as Blender does. A resend moves the lights in place.
- Soffit light strips now hang just below their line, so their glowing face shows under a ceiling in every engine.
- Texture placement: a material, or a single wall side, floor or ceiling, can have a texture offset and rotation (`surface list`, `surface uv set`, `materials set --uv-offset`, `select set --uv-offset`).

## Upgrading

- The plan file is now at format 12 and the project file at format 9. Every new key is optional and written only when it is used. A plan that uses none of the new parts differs from a 0.4.1 plan only in its version number.
- A 0.4.2 file that uses the new parts is refused by 0.4.1 and older with `unsupported_version`. Keep a copy of a project before you open it in an older version.
- A game budget that still has the old automatic texture caps, 2048 and 1024, gets full size for both when the project is upgraded. Caps you chose yourself are kept. To get a cap back, set it again or pick a quality target.
- Soffit light strips move down by their depth, 1.5 cm, so they hang below the ceiling instead of sitting inside the slab.
- Older files upgrade by themselves, and the old files are kept in `backup/`.

## What it does

- Load a plan image, pan and zoom, set the scale, and draw walls, points and rooms by hand, or detect walls with sliders and edit the result.
- Openings with shapes you can add, a wall view, wall heights, curved walls, round towers and rounded corners.
- Several floors, floors below ground, stairs, stair cores and lifts, and roofs for each section, with stairs from your own models.
- Flats for apartment buildings, columns, open sides, curtain walls, bay windows, awnings and large doors.
- A furniture and assets catalog, with import from your own model files, thumbnails and a library folder you control.
- Materials catalog and material import, with different looks for the inside and outside wall faces, baking, texture placement and weathering.
- Optional imports from BlenderKit, from Fab zip files, from Poly Haven and from ambientCG.
- Generators and add-on bridges for things such as columns and cabinets.
- Set dressing, variations, ruins, gameplay data, light markers and trim.
- A real 3D preview of the build result, with sun and sky.
- Export as one FBX with textures, as groups, or as a modular kit, with quality targets, a quality check, packed maps and a game budget before export.
- A setup check, `plynth doctor`, and a full command line with JSON answers, a render command and a developer guide.
- An `AGENTS.md` guide in each new project, for your own coding assistant.
- Help pages inside the app, sample projects and a license report.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path.
- `Plynth-0.4.2-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.4.2-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.4.2` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- Unreal Engine 5.8: the clear coat and subsurface shading settings are not applied. Materials that ask for them fall back to the default lit look and the link report shows a warning.
- The new door fills (garage door, roller shutter, bifold door, shop front) arrive in Unreal closed and static. They have no opening motion.
- The app's panels for curtain walls, bay windows, lifts and ruin rubble have their own asset pickers instead of the shared one used by the other parts. They work the same way.
- Weathering does not show in the app's 3D preview. It is in the vertex colours of the build and the export.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
