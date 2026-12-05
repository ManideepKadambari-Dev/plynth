Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the ninth early preview. It is free and open source. An installed 0.4.2 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.4.3

- Floor voids: the Floor void tool (Q) and `plynth void` cut a hole through a floor for a double height room or an atrium that runs up through several floors. A guard rail stands along the free edges on every floor it opens.
- Cone roofs: the new Cone roof type gives round towers, turrets and huts a smooth cone that follows every curve of the walls (`roof set --type cone`).
- Thatch: a thick covering with rounded eaves, verges and ridges, on any roof type (`plynth roof covering`, the Covering row of the roof groups).
- Lifted eaves: gable, hip and dutch gable roofs can sweep their eaves up at the corners, as on many Chinese and Japanese roofs (`plynth roof eaves`, the Eaves rows).
- Exposed rafters: rafter ends under the overhang of a roof or a canopy, with their spacing, size and tail (`plynth roof rafters`, the Exposed rafters rows).
- Half-timber framing: posts, rails and braces on a wall face in four patterns, stopping round every door and window (`wall set --half-timber`, the Half-timber rows of a wall).
- Log walls: walls of stacked round, square or D-shaped logs that cross at the corners with a saddle, dovetail or butt joint (`wall set --kind log`, `plynth wall finishes`).
- False ceilings: a flat drop, a stepped edge, a cove with a hidden light strip, or coffers, below a room's ceiling (`plynth ceiling`, the False ceiling rows of a room).
- Ceiling fixtures: downlights, supply and return vents, linear diffusers, sprinkler heads, smoke detectors and access panels in a grid, along the walls, by count or at one point. They hang from a false ceiling and cut their hole in it, and downlights light the room (`plynth fixture`, the Ceiling fixtures rows of a room).
- Interior styles: luxury, plain, poor and post-apocalyptic shack set the inside of one room or the whole building in one step: materials, false ceiling, fixtures, trim, weathering and, for the shack, boarded up windows (`plynth interior`, the Interior style groups). Furnishing and set dressing then prefer assets tagged with the style. Save your own with `plynth interior save`.
- Swap for an asset: the guard rail posts and panels of a void, exposed rafters, half-timber bays, log corner crossings, false ceilings and ceiling fixtures can each be built from a library asset, with Plynth's own part as the fallback (`plynth part asset`, the Asset rows).

## Fixes

- Clean surfaces (#158): faces that lie in one plane with the same material and texture mapping are merged before they are cut into triangles, and points sitting on another face's edge are removed. Flat walls no longer show light and dark diagonal splits. The quality check warns about thin sliver triangles and such points, and names each object.
- Textures line up (#159): brick courses, tiles and plaster continue across joined walls, round outside and inside corners, across T junctions and from floor to floor. Floors and ceilings of rooms that share a material line up too. Texture placement still works on top.
- No line at the floor line (#162): where the outside walls of two storeys meet, there is no longer a thin horizontal line. The slab edge between them takes the same material, texture mapping and shading as the wall.
- Soft shadows in the 3D view (#163): sun shadows have soft edges again, without the pale and dark patches on sunlit walls that 0.4.2 avoided with hard shadows.
- Usable export (#164): in the exported copy, a mesh with no texture mapping gets one, faces whose mapping has no area get a new one, and an empty material slot gets the neutral material of its surface. The quality gate names each object it complains about. Your library asset files are not changed.

## Deliberate output changes

- Every plan with walls builds differently: each wall edge in the build job now carries its place along the wall, so wall texture mapping changes, and textures line up where they used to jump.
- Triangle counts drop for walls, slabs, floors, ceilings, roofs and parts. The shapes stay the same.
- In every plan with more than one floor, the outside walls and the slab edge change at the floor line: the edges there have no bevel when the faces meet in one plane with one material.
- Exports of projects that hold assets without texture mapping or with empty slots now have mapping and materials on every mesh.
- Existing projects look different after the update, and better. There is no option to keep the old texture mapping.

## Upgrading

- The plan file is now at format 13. The project file stays at format 9. The upgrade changes no data: every new key is optional and written only when it is used, so a plan that uses none of the new parts differs from a 0.4.2 plan only in its version number.
- A plan saved by 0.4.3 is refused by 0.4.2 and older with `unsupported_version`. Keep a copy of a project before you open it in an older version.
- Older files upgrade by themselves, and the old files are kept in `backup/`.

## Moved to 0.4.4

These were planned for this release and move to the next one: split levels (#134), patterned and perforated screen panels (#135), sloped and leaning walls (#136), shell buildings such as domes and geodesic shells (#141), earth cover over and against a building (#144) and a boat hull under a building (#145).

## What it does

- Load a plan image, pan and zoom, set the scale, and draw walls, points and rooms by hand, or detect walls with sliders and edit the result.
- Openings with shapes you can add, a wall view, wall heights, curved walls, round towers, rounded corners, half-timber framing and log walls.
- Several floors, floors below ground, double height rooms and atria, stairs, stair cores and lifts, and roofs for each section, with cone roofs, thatch, lifted eaves, exposed rafters and stairs from your own models.
- Flats for apartment buildings, columns, open sides, curtain walls, bay windows, awnings and large doors.
- False ceilings, ceiling fixtures and interior styles for the inside of every room.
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
- `Plynth-0.4.3-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.4.3-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.4.3` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- Unreal Engine 5.8: the clear coat and subsurface shading settings are not applied. Materials that ask for them fall back to the default lit look and the link report shows a warning.
- The door fills (garage door, roller shutter, bifold door, shop front) arrive in Unreal closed and static. They have no opening motion.
- The app's panels for curtain walls, bay windows, lifts and ruin rubble have their own asset pickers instead of the shared one used by the other parts. They work the same way.
- Weathering does not show in the app's 3D preview. It is in the vertex colours of the build and the export.
- The materials of half-timber framing, log walls, void guard rails, false ceilings and ceiling fixtures are set from the command line only (`wall set --timber-material` and `--log-material`, `void set`, `ceiling set`, `fixture set`). The app shows the ones it has rows for.
- Saving your own interior style is on the command line only (`plynth interior save`). The app lists and applies it.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
