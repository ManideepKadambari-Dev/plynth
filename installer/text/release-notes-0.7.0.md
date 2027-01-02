# Plynth 0.7.0 alpha: builds in seconds, with no Blender

Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Plynth builds the building itself and exports it as GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the 0.7.0 alpha. The version number stays plain 0.7.0, and the app, the installer and the update dialog say "alpha". It works end to end, but expect rough edges and keep a copy of projects you care about. It is free and open source.

This release is about speed. Building and exporting no longer start Blender. They run inside Plynth, on all the cores of your PC, and sending to Unreal Engine is much faster too.

## Speed

- **The native build.** Plynth builds the building in memory and writes one GLB, `build\building.glb`. A furnished two floor house that took 93 seconds with Blender now builds in about 11 seconds, and a 24 floor office tower with all its furniture in 30 to 80 seconds.
- **A much faster export.** The same house exported in 863 seconds. A GLB export now takes about a minute the first time and under 40 seconds after that, and the export for Unreal Engine about 24 seconds. The 24 floor tower, with 1.4 billion triangles, exports in about a minute and a half once its assets have been exported before.
- **A faster send to Unreal Engine.** The first send shows the building first: plain boxes stand where new furniture will go, and the real furniture follows. The furnished two floor house stands in Unreal after about 48 seconds and is complete after about two and a quarter minutes. The office tower stands after a little over two minutes and is complete after about four. These times are from a PC whose Unreal cache already knew the pictures and meshes; the very first send on a new PC takes longer. Sending again when nothing changed takes about a second.
- **A 3D view for large buildings.** The 3D view draws repeated parts once for every copy, so large buildings stay smooth: the office tower turns at about 40 frames a second on an RTX 4070. The first view of a building takes longer, because its pictures are prepared once. It uses the fast graphics card of a PC that has two, and full size pictures near the camera only.
- **Opening a project no longer freezes the window.** A project opens in the background with a progress line and a Cancel button, and the project you have open stays until the new one is read.
- **Lighter copies of heavy assets.** Some store models have millions of triangles. Select one in the Assets window, press **Optimize**, compare the original and the lighter copy side by side, and use the copy only if you like it. The original always stays. `plynth assets lighter` does the same.

## Live changes in Unreal Engine

With **Live sync** on, an edit in Plynth shows in the open Unreal editor without a build or a send:

- Moved and turned furniture, paint and lights in a fraction of a second on a house, and up to two or three seconds on the office tower.
- Walls, windows and doors in about a second for a house, and two to three seconds for the office tower. A new shape takes a little longer.
- Live sync needs Unreal open and one finished send. A few changes wait for the next sync, such as new stairs, roofs and storeys, and the app says so.

## Large buildings in a game

- **Rooms floor by floor.** For buildings of four floors or more, each floor's rooms can be a Blueprint of their own, so a game loads and draws the floors near the player while the outside always shows. Off by default, under **Send options**.
- **Shell only.** For buildings nobody enters: only the outside is made, with pictures of its rooms behind the windows, which light up at night. The office tower goes from 36 million triangles to 1.4 million. Switch it off and send again to get the whole building back. Under **Export options**, or `--shell-only`.
- **Better from far away.** The far version of a building no longer has holes, and its windows take the colour of the rooms behind them.

## Unreal Engine

- **Plynth Link.** The Unreal Engine plugin that builds the meshes in the editor is open source under the MIT license, in `engines/unreal` in the repository. A send hands the building to it as one bundle, and an unchanged building builds no mesh again.
- **Install with one click.** **Settings > Engines** and the Export page have an **Install Plynth Link** button for the Unreal project you have open. Restart Unreal once and send. There is nothing to switch on in Unreal. A ready-built plugin for Unreal Engine 5.9 is included.
- **Memory.** A send frees the memory it used as it goes, so one house after another can be sent without restarting Unreal. Plynth itself needs far less memory for towers, because it no longer holds every copy of a repeated part.
- **Materials.** Library materials use every map they come with, and a send warns you when Unreal cannot compile a material, with its name and the reason.
- **No false glow.** Some store materials, such as velvet, leaves and boucle fabric, glowed white in Unreal because the import joined two materials wrongly. New imports are right, and assets you already have are corrected when they are read. Build and send again. If a lamp shade or another part that should glow a plain grey or white stays dark, import that asset again.
- **One way to send.** The old route that went through Blender and FBX files is gone.

- **Fixes.** A wall's end keeps the right material, and a part that changes its material under the same slot name no longer shows the old one. A building without doors that open no longer sends the doors of an earlier send.

## Files and library

- **GLB only.** Export writes GLB files with their textures inside. FBX export was removed. Importing FBX files still works, and an old project that saved FBX as its export format exports GLB.
- **The library is converted once.** Each library asset gets a GLB with its textures the first time it is needed, and every build and send after that reads it. Only a `.blend` or USD asset needs Blender for that one step.
- **Front and top.** Set which side of an asset is its front and its top in the Assets window, or with `plynth assets orient --front --top`.
- **Tight collision for furniture.** Furniture gets a box that fits the piece closely, so a chair no longer blocks the space round it.

## What was removed

- **Blender is not needed to build or export.** It is still used to import from BlenderKit and from `.blend` files, and to convert library assets once. The setup check no longer asks for it.
- **The add-on bridges are gone.** BlenderKit is the one add-on Plynth works with, and the setup check requires it. Parts made by Blender generators are not built any more: the build leaves them out with a warning.
- **Commands and buttons.** `plynth parity`, `plynth build open`, `build --full`, `build --no-reuse`, Open in Blender, Build everything and the build engine choice in Settings are gone. `--engine native` is accepted and does nothing; `--engine blender` says the Blender build engine was removed.
- **Build files.** A build writes `building.glb`, `build.json`, `built-plan.json` and `used-items.json`. Build again after you update. The build folder can always be deleted.

## Opening old projects

Projects from older versions open as before and nothing in a plan changes. See "Opening old projects" in the help.
