Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the eleventh early preview. It is free and open source. An installed 0.4.4 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.5.0

- One file export: the plain export can now write a GLB (binary glTF 2.0) with its full materials and textures inside, and an FBX can hold its textures inside too. One file, no Textures folder. In the app: Export window, File format and Textures inside the file. On the command line: `plynth export --format glb`, `--embed-textures` and `plynth export format`. Engine links still use FBX.
- Lighter exports with the same look: repeated placements share one mesh, slots with equal materials are joined, one colour pictures become a value, grey pictures use one channel, equal pictures are written once, and faces on top of each other and unused UV and colour layers are removed. The export report has a new `weight` with the numbers before and after, and the Export window shows them.
- Honest checks: a slot with the neutral look and very blurry textures are warnings, not fails. A check that breaks gets the status "error". It is shown and never blocks an export or a send.
- A steadier app: a crash writes a crash file and the next start tells you where it is. The app starts when a projects folder or a recent project is on a locked or missing drive. Long work runs in the background with a task strip, so the window does not show Not responding. Closing Plynth or installing an update while work runs asks first and names the work. The window keeps the size and place you left it.
- Import fixes: .blend imports keep instanced geometry, leave out what the scene does not render and use render settings. Maps are read right (GLB occlusion, two channels in one name, cavity, fuzz, smoothness, curvature, Unreal style suffixes, sibling texture folders, LOD maps, several MTL files, packed non PNG pictures, more shaders, empty slots). EXR and HDR colour is converted, 16 bit maps stay 16 bit, specular maps are read as Principled does, second UV maps, tiled and UDIM textures keep their detail, and Megascans and material.json values are used.
- Glass looks the same in the FBX, the GLB and Unreal as in the Blender build.

## Speed

Measured against 0.4.4 on the large test house (668 objects, 18.8 million triangles), Release build, with the asset library already prepared.

- Full build: from 123 seconds to 116, and 91 with the new caches warm. Peak memory from 11.2 GB to 9.8 GB.
- Plain FBX export: from 233 seconds to 194. Peak memory from 18.7 GB to 10.8 GB.
- First send to Unreal: from 727 seconds to 431.
- Unchanged send to Unreal: from 14.5 seconds to 5.2.
- Finding the Unreal editor: from 3.0 seconds to 0.25.
- The 3D preview of a large project loads in the background.

## Changes you will notice

- Buildings sent to Unreal look right again. Since 0.4.4, Plynth-made parts such as trims, frames, railings, slats and stone cladding kept the engine's grid material, glass came out opaque, and packed maps made walls dark and metallic. The next send rebuilds the master material once and puts every material in place. A new check fails a send when a material shows a default texture.
- Virtual texture streaming is off for Plynth textures for now, also in projects that have virtual textures on. Pictures keep their full size.
- Exports are lighter. A repeated item is one mesh in the file, placed once for each copy, so the file has fewer meshes than objects. A one colour picture is a value in the materials file and in a GLB, and a 4 by 4 picture in an FBX. The look does not change.
- Glass is brighter than in 0.4.4, as in the Blender build. Imported glass is known by its mark or its transmission, not by the name of its material.
- These findings changed. Neutral look in a slot: fail before, warning now ("Pick a material for" the slot). Texel density far below the median: fail before, warning now, naming the asset and the fix. A check that breaks: fail before, "error" now. Sliver triangles on Plynth's own shell (for example in cornices): gone, because the ends of those parts are cut better, so shell meshes change slightly. Duplicate textures are found by content, so there are fewer findings. Missing maps on the shipped sample furniture: gone. The Unreal master's missing displacement output on 5.8: one line in the link report's notes, not a warning on every send.
- Assets you imported before 0.5.0 keep the result they had. The import fixes apply to assets imported or refreshed in 0.5.0. Import again any asset that lost instances, a map, colour accuracy or detail, such as a model with chairs placed as collection instances, a tree with scattered leaves, a GLB with occlusion or a texture set with cavity or smoothness maps.
- A material.json value outside the allowed range is now limited to it with the warning `value_out_of_range`, and the import goes on. Before, the whole import was refused.
- Hair strands in an import are not kept and a warning names them. UDIM textures are laid out in one full size picture with moved UVs.
- A .blend import is evaluated with its render settings, which can add triangles where the render level is higher than the viewport level.
- Crash files are written to `%APPDATA%\Plynth\crashes` (the newest 10 are kept) and nothing is sent anywhere.

## Upgrading

- The plan file stays at format 13 and the project file at format 9. The export options file moves to version 5 (the file format choice) and opens old files by itself.
- The first send to Unreal after the update exports every library asset again, once, because the saved exports changed. That send is slower. Later sends are not.
- A door and window Blueprint left half made by 0.4.4 is found broken and made again on the first send.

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
- Export as FBX or GLB, in one file with its textures inside, or as groups, or as a modular kit, with quality targets, a quality check, packed maps and a game budget before export.
- A setup check, `plynth doctor`, and a full command line with JSON answers, a render command and a developer guide.
- An `AGENTS.md` guide in each new project, for your own coding assistant.
- Help pages inside the app, sample projects and a license report.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path.
- `Plynth-0.5.0-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.5.0-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.5.0` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Known issues

- An FBX has no slot for roughness and metallic. With textures inside, the file is set up for Blender and Unreal, and other tools can show those two maps as plain pictures. The export report says what common tools read. Use a GLB when you need them everywhere.
- Unreal Engine: clear coat and subsurface are set through each material instance's shading model. If an engine version refuses that, the master material falls back to its own switches and the link report names the materials that are not shown exactly.
- The door fills (garage door, roller shutter, bifold door, shop front) arrive in Unreal closed and static. They have no opening motion.
- The app's panels for curtain walls, bay windows, lifts and ruin rubble have their own asset pickers instead of the shared one used by the other parts. They work the same way.
- Weathering does not show in the app's 3D preview. It is in the vertex colours of the build and the export.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.
- **Crash files.** If Plynth closes unexpectedly it tells you where the crash file is. To report the problem, open an issue and attach the text file. Check it first, as it can hold file paths. Nothing is uploaded by Plynth.
- **BlenderKit, Fab, Poly Haven and ambientCG imports.** BlenderKit and Fab need your own account. You follow each source's terms. Plynth never bundles store assets and never calls private store endpoints.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
