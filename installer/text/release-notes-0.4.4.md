Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the tenth early preview. It is free and open source. An installed 0.4.3 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.4.4

- Whole materials from every source: imports from BlenderKit, Fab and Megascans, glTF, FBX, OBJ and your own .blend files now keep glow (emission), height, specular, transmission for glass, subsurface, sheen and clear coat, besides colour, normal, roughness, metal, opacity and occlusion. Assets without these maps come out the same as before.
- Missing images: an import whose model points at an image that is not there now stops and names the files. Import anyway (or `--allow-missing-images`) goes on with a neutral colour and a warning, never a pink texture.
- Pieces without a material get a Default material, and a material that cannot be carried over exactly is named in a warning.
- Look check: each import compares a picture of the original with the imported result and warns when they differ. The Compare button shows both side by side.
- Shared Unreal library: library assets, materials and textures go to `/Game/Plynth/Library` once and every building uses them. Two houses with the same sofa or the same oak floor share one copy. Plynth sends only what the editor does not have yet.
- One master material: every material in Unreal is an instance of one Plynth master material, with switches for each feature.
- Shell first, then parts: Send shell sends walls, floors, slabs, ceilings and roofs with an empty slot for every door, window, stair, railing, item and other part. Send parts fills the slots (`link unreal send --part shell|parts|all`). Each slot can be swapped for another mesh in Unreal.
- Nanite at full detail for library meshes and heavy parts, virtual textures for 4K and 8K maps when the project has them on, and texture settings by role (colour, normal, masks, height).
- Reuse: an unchanged build, export or send reuses the work already done, with the same output. `--no-reuse` and File, Build everything from scratch do it all again. `plynth library cache clean` and File, Clean library cache remove saved work no building uses.

## Speed

On a large test house (668 objects, 18.8 million triangles): an unchanged rebuild takes about 4 seconds, an unchanged export about 1 second, and an unchanged send to Unreal about 28 seconds instead of minutes. A full export went from 271 to 229 seconds with the same files.

## Upgrading

- The plan file stays at format 13 and the project file at format 9. The Unreal job file moves to version 3.
- In Unreal, the 0.4.3 parent materials and per-building textures are replaced by the shared library and the master material on the first send.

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

- Unreal Engine: clear coat and subsurface are set through each material instance's shading model. If an engine version refuses that, the master material falls back to its own switches and the link report names the materials that are not shown exactly.
- Glass from an import is carried as a see-through opacity map, so it can look a little darker than in the original. The look check warns about it.
- Opening a very large project (hundreds of objects) can keep the app busy for a while, because the 3D preview loads its file before the window answers.
- The door fills (garage door, roller shutter, bifold door, shop front) arrive in Unreal closed and static. They have no opening motion.
- The app's panels for curtain walls, bay windows, lifts and ruin rubble have their own asset pickers instead of the shared one used by the other parts. They work the same way.
- Weathering does not show in the app's 3D preview. It is in the vertex colours of the build and the export.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
