# Plynth 0.7.0 alpha: builds in seconds, with no Blender

Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Plynth builds the building itself and exports it as GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the 0.7.0 alpha. The version number stays plain 0.7.0, and the app, the installer and the update dialog say "alpha". It works end to end, but expect rough edges and keep a copy of projects you care about. It is free and open source.

This release is about speed. Building and exporting no longer start Blender. They run inside Plynth, on all the cores of your PC, and sending to Unreal Engine is much faster too.

## Speed

- **The native build.** Plynth builds the building in memory and writes one GLB, `build\building.glb`. The furnished Modmodern House built in 93 seconds with Blender and builds in 3 to 6 seconds now.
- **A much faster export.** The same house exported in 863 seconds and now exports in about 8 seconds.
- **A faster send to Unreal Engine.** The first send of that house takes about 160 seconds, and sending it again takes under 10 seconds.
- **A 3D view for large buildings.** The 3D view draws repeated parts once for every copy, so large buildings stay smooth.

## Unreal Engine

- **Plynth Link.** The Unreal Engine plugin that builds the meshes in the editor is open source under the MIT license, in `engines/unreal` in the repository. A send hands the building to it as one bundle, and an unchanged building builds no mesh again.
- **One way to send.** The old route that went through Blender and FBX files is gone.

## Files and library

- **GLB only.** Export writes GLB files with their textures inside. FBX export was removed. Importing FBX files still works, and an old project that saved FBX as its export format exports GLB.
- **The library is converted once.** Each library asset gets a GLB with its textures the first time it is needed, and every build and send after that reads it. Only a `.blend` or USD asset needs Blender for that one step.
- **Tight collision for furniture.** Furniture gets a box that fits the piece closely, so a chair no longer blocks the space round it.

## What was removed

- **Blender is not needed to build or export.** It is still used to import from BlenderKit and from `.blend` files, and to convert library assets once. The setup check no longer asks for it.
- **The add-on bridges are gone.** BlenderKit is the one add-on Plynth works with, and the setup check requires it. Parts made by Blender generators are not built any more: the build leaves them out with a warning.
- **Commands and buttons.** `plynth parity`, `plynth build open`, `build --full`, `build --no-reuse`, Open in Blender, Build everything and the build engine choice in Settings are gone. `--engine native` is accepted and does nothing; `--engine blender` says the Blender build engine was removed.
- **Build files.** A build writes `building.glb`, `build.json`, `built-plan.json` and `used-items.json`. Build again after you update. The build folder can always be deleted.

## Opening old projects

Projects from older versions open as before and nothing in a plan changes. See "Opening old projects" in the help.
