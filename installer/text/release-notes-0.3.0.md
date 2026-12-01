Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the fourth early preview. It is free and open source. An installed 0.2.0 can update to it from Help, Check for updates, or with `plynth update`.

## New in 0.3.0

Fitting doors and windows:
- Choose how a door or window model fits its opening: Stretch, Keep proportions, Repeat (windows only) or Leaf only.
- Turn Plynth's own frame, casing and sill on or off for one opening, and pick the casing profile.
- Set how deep a door or window sits in the wall: Outside, Centre, Inside, or a number in metres.
- Command line: `plynth opening set` with `--fit`, `--plynth-frame`, `--casing`, `--sill`, `--casing-profile` and `--depth`.

Imported assets:
- Turn upright: a model that lies on its back or its side can be turned in quarter turns when you import it, or later with Turn upright in the Assets window or `plynth assets orient`. Placed items can take the new size in one step.
- Surface bake: materials that draw themselves from the model's position now become real image textures, laid out over the model's surface, so they look right in the FBX and in the engine. Set the bake size on import.
- Looks: put a library material on one material slot of a placed model, or hide one part of it. The library is never changed. In the app this is the Look group in Properties. On the command line it is `plynth item look`, `item material` and `item hide`.
- Railing assets: use a model as the posts or the panels of a railing.
- Stair assets: build a stair from a catalog model of the same kind (straight, L shape, U shape or spiral). The hole in the floor above, the slab edges and the guard follow it, you can swap it with Plynth's own stair types and back, and it takes a look like any item.

Sun, sky and cameras:
- Sun and sky lighting for the 3D page and renders: time of day, latitude and north, or a sun direction you set. It is saved with the project and never goes into an export.
- Render cameras: a close-up of a door, window or item, a view from inside a room, and one item shown alone with its floor's walls. In the app, use Frame selected, Look from inside this room and Show only this item. From the command line, use `plynth render` with `--time`, `--frame`, `--inside`, `--target` and `--isolate`.

Engine-ready export:
- Named material slots: an exported building lists one named slot for every wall side and every part, such as `Wall_w3_Left`, `Floor_r2` or a door's parts. The names come from plan ids, so they are the same after the next build. Swap any of them in your engine and the swap is kept when Plynth updates the building. The Export window lists the slots and `plynth export slots` prints them.
- Engine material classes: every material has a class such as wood, stone, glass or metal. Set it in the Materials window or with `plynth materials set --class`.
- Full quality parent materials in Unreal Engine, one instance for each class and one for each material under it, with tiling, offset, rotation, tint and strength settings, and switches for height, emissive, detail normal, macro variation, packed ORM, subsurface, clear coat and glass refraction. Light strips glow in Unreal. Plynth never changes a material you have edited.
- A materials file, `<Name>_materials.json`, next to each export. It describes every material and slot in plain terms, so any engine link can use it.
- Game budget: every export is measured against a budget you set for the project (materials, texture sizes, triangles). It warns and never blocks. See `plynth export budget` and the Export window. Exports remove faces nobody can see and cap texture sizes.
- Nanite and instances in Unreal Engine: buildings arrive as one mesh for each floor with glass apart, Nanite on where it can be, repeated models written once and placed as instances, and simple collision only. Mesh names now carry the floor, so the first update from 0.2.0 replaces the old mesh once.
- Lightmap UVs on every exported mesh.
- Distance versions (LODs) for meshes that do not use Nanite.
- Swinging doors and windows: doors and windows open in the engine on their hinges.
- A starter level in Unreal Engine, with the building lit and ready to walk through.

Reading a plan image:
- A thick wall line is found as one wall, not two.
- Better door and window proposals.
- Furniture proposed from plan symbols.
- Railings and stairs proposed from the plan.
- A detection test set and a score, so each change to detection can be measured.

Working faster:
- Style presets for the whole house: pick a style and it sets materials, trim and openings together.
- Furnish a room in one step.
- Change many parts at once: select several walls, openings or items and edit them together.
- Plan sheets as PDF and SVG: the plan with dimensions and room names, ready to print.
- Poly Haven and ambientCG: import materials from both, with the license kept with each one.
- Faster rebuilds: Plynth builds only what changed.
- Sharper sample materials. They are still CC0.

App and command line:
- Everything the app can do, the command line can do. New commands include changing a site boundary between fence and wall, putting an item under another, listing sample plan images, adding projects to the recent list, and `plynth build open` to open the built file in Blender. The app gains Open last build in Blender and shows the sample plan images on Home.

## Upgrading

- The plan file is now format 9 and the project file format 8.
- Projects saved by older Plynth versions open and upgrade by themselves. On the first save the old files are copied once into the project's `backup` folder. See Help, Opening old projects.
- A 0.3.0 project cannot be opened by 0.2.0. It is refused with a message and not changed. Keep a copy of a project before you open it in an older version.
- The first Unreal Engine update after upgrading rebuilds the parent materials and replaces `SM_<Name>` with the per floor meshes. Plynth names every asset it removes in the link report.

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
- `Plynth-0.3.0-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.3.0-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.3.0` of this repository.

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
