Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the fourteenth early preview. Buildings now arrive in Unreal Engine as one Blueprint each, share a modular kit, update in seconds and cost less to draw. It is free and open source.

## New in 0.5.3

- **One Blueprint for each building.** A send makes `BP_<Building>`: floor meshes, repeated meshes as instances, doors and windows as child actors, and lights. A later send updates the Blueprint in place, so every placed copy in every level shows the change and stays where you put it. Components you add yourself are never touched.
- **A modular kit shared by every building.** Walls, floors, ceilings, stairs and sloped walls are cut into pieces that are matched by shape alone, so the same wall in brick in one building and in plaster in another is one mesh, with the materials set on each placed piece. Pieces go to `Content/Plynth/Kit/<Kind>/`. A send imports only pieces that are not there yet and never deletes one another building uses. **Send as modular kit** is on by default.
- **Fast sync and Auto sync.** Plynth remembers a fingerprint of every mesh, material and texture it sends, so the next send imports only what changed, in place. The first send is **Send to Unreal**, after that the button is **Sync**, and **Auto sync** syncs after every good build. The report says what changed and how long each step took. **Shell**, **Doors and windows** and **Furniture and props** are boxes in Send options. On the command line: `plynth link unreal sync`, `send --what`, `set --send`, `set --auto-sync`.
- **Remove and upgrade.** **Remove from Unreal** takes a building out of the open level and unlinks it, after asking, and can also delete its folder and the kit pieces no other building uses (`plynth link unreal remove`). The first send to a level with a building from 0.5.2 replaces its loose actors with one Blueprint where the old building stood.
- **Fewer meshes.** Every distinct Plynth-made part (a column, a pergola, an awning) is written once and placed as instances. Parts of the same shape, turned or moved, share one mesh. Every part has simple collision, and a new Part collision check reads it back.
- **Budgets and a performance report.** For each building and floor: triangles, draw calls, texture memory, lights and shadow lights. It is on the Export page, in the Unreal Engine section and from `plynth export performance`. The game budget can limit draw calls, texture memory, lights and shadow lights, and going over a limit warns (`plynth export budget set`).
- **Your own budget choices, off by default.** Smaller textures for small parts (`plynth budget parts`), lights without shadows and ranges fitted to rooms (`plynth budget lights`, `budget light`), a cull distance for small props (`plynth budget cull`) and a far version of each building, one merged mesh with one baked texture (`plynth budget far`). `plynth budget show` lists them. In Unreal the Blueprint swaps to the far mesh beyond its distance.
- **Cheap glass and fake interiors.** From a distance you choose, window glass is drawn as an opaque reflective twin (`plynth link unreal set --far-glass`). Windows of buildings nobody enters can show rooms rendered by Plynth into one atlas, or pictures from your own folder, with depth that follows the view (`--fake-interiors`).
- **An outside only version.** **Also write an outside only version** (`plynth export --exterior-only`) writes one mesh of the outside faces with window and door openings closed by a flat back plane. The Unreal link can also send `BP_<Building>_Exterior`, never placed in the level, for PCG to scatter on buildings the player never enters.
- **Rooms as objects of their own.** **Rooms as objects of their own** (`plynth export --split-interior`) cuts every mesh into the outside part and an `_Inside` part, so an engine can hide the rooms while the player is outside. The same choice for Unreal makes `SM_<Building>_<floor>` and `SM_<Building>_<floor>_Inside`.
- **Hidden faces removed.** Exports also drop the undersides of furniture on a floor and the backs of items flush on a wall. Only fully covered faces go, so nothing visible changes, and the report lists what was removed. **Keep faces nobody can see** (`--keep-hidden-faces`) keeps them for files you edit in another program.
- **Atlas, trim sheets and wear.** `plynth export --atlas` puts the pictures of small fittings and props on shared pages, `--trim-sheets` puts skirtings, sills, casings, cornices and railings on shared sheets, and `--bake-wear` writes a vertex colour layer with corners, edges and thickness so engine materials put dirt and wear in the right places. No picture is made smaller. They are boxes under File options and Send options, and `plynth link unreal set` has the same switches.
- **Variation without new materials.** A tint, wear and dirt for the whole building and for any placed copy, and a random amount so 500 copies placed by PCG do not look the same. They work through the one master material (`plynth link unreal set --tint`, `--wear`, `--dirt`, `--random`, `--copy`).
- **Game-ready doors, windows and lights.** Doors and windows are copies of `BP_PlynthDoor` and `BP_PlynthWindow` with Open, Close, Lock, Unlock and IsOpen. Every building with lights has a LightSwitch component with TurnOn, TurnOff and SetLevel for a room or the whole building. You can use your own classes (`--door-class`, `--window-class`, `--light-class`). Doors and lights carry room tags.
- **PCG and World Partition.** Blueprints carry the tags PCG needs (size, floor count, style and a building type you choose), a Footprint spline and a FrontDoor arrow. Copies stream with the World Partition grid and can use an HLOD layer (`--spatially-loaded`, `--hlod-layer`). The user guide has a small PCG graph.
- **Wall and ceiling items with real lights.** Mount an item on the ceiling, place wall and ceiling items from the plan, and tilt any item on both axes (`item mount-ceiling`, `place --ceiling`, `item tilt`). A lamp asset can carry a real point, spot or rect light that shows in the 3D view, renders, exports and Unreal, and its bulb glows. A light marker can be swapped for a lamp asset (`light set --asset`).
- **Jali screens.** The fill **Jali screen** cuts a pattern (lattice, hexagonal, star, floral, perforated or a picture of your own) right through a panel as real holes, in any opening outline (`opening jali`, `opening patterns`).
- **Decals.** Twelve stains, cracks, leaks and dirt patches on walls, floors and ceilings, placed by hand or by rule, such as under sills (`decal place`, `decal catalog`).
- **Split levels.** A room can stand higher or lower than its floor and have a ceiling of its own, with steps at its doors (`room level`, `room ceiling`, `floor steps`).
- **Sloped walls.** A wall can lean up to 45 degrees or narrow toward the top (`wall lean`). Openings, corners and the ceiling follow.
- **Shell buildings.** Domes, cones (tipis) and geodesic domes, each one closed curved solid that is wall and roof together, with doors and windows cut through it (**Shell** tool, `plynth shell`).
- **Double height rooms.** A room with a ceiling above its floor's height cuts the floor above over it and gets a gallery rail (`room ceiling`, `room gallery`, `room double-height`).
- **A plan without an image.** A project made from the command line now shows its plan on a blank sheet, and the tools work on it as on a traced plan.
- **Material value check.** The quality check warns about colour, metallic and roughness values real materials cannot have.

## What moved where

Nothing was removed except the items below.

- The separate **Modular kit** card is gone. **Send as modular kit** is in the Unreal Engine section of the Export page.
- **Send shell** and **Send parts** are replaced by the **Shell**, **Doors and windows** and **Furniture and props** boxes in Send options. `--part` and `set --sync` still work for one more release and say so.
- The **Grouped** switch is gone for Unreal, because the Blueprint holds the groups. `plynth link unreal set --grouped` answers `invalid_value`.
- The shared `BP_<Building>_HingedPiece` is no longer made. Door leaves and window sashes are child actors of the building's Blueprint.

## Changes you will notice

- The modular kit is on by default for new projects and for projects that never set it. A project that turned it off keeps it off. FBX and glTF exports are unchanged.
- Kit pieces have new names. Every piece sent by 0.5.2 is replaced by the 0.5.3 send. Old meshes that other levels still use are kept, and the report lists those levels as `old_actors_elsewhere` so you can open and sync them.
- Each send also writes `<Name>_assembly.json`, a file that describes the whole building as components with a hash for every mesh, material and texture.
- The plan file is format 15 and the export options file is version 6. The Unreal link files are job version 4, result version 2, link report version 2 and kit layout version 2. The compatibility page has the details.

## Fixes

- **Imports.** Importing a model with the surface bake no longer stops on a list entry left behind by a removed object. A flat panel that arrives lying on its back gets a warning that names the asset and the turn that stands it up.
- **Materials and ceilings in Unreal.** A fabric or other asset material with subsurface scattering no longer shows Unreal's grey checker. Ceilings are no longer black, because Lumen now brings bounced light to them. The Unreal self check names a material that does not compile and a ceiling that faces up.
- **Hidden faces on Blender 5.** Removing faces nobody can see did nothing there, because every opaque material was read as see-through. It works again.
- **Saving in Unreal.** A send saves the shared library, the shared kit and the Plynth classes too, so they are not missing after Unreal starts again.

## Safety

Nothing changes in how an update is trusted. Whatever server the installer comes from, it is checked against the owner's signature and its signed version before it runs. A file that fails the check is deleted and never run.

## Upgrading from 0.5.2

Update from inside Plynth, or run `PlynthSetup.exe` over the installed copy. It keeps your settings, library and projects. Plans open unchanged and are saved as format 15 on the first save, with the old file kept in `backup`. A plan saved by 0.5.3 cannot be opened by 0.5.2 or older. Send each building to Unreal once more after updating, so the Blueprint and the shared kit replace the loose actors and pieces of 0.5.2.

## Downloads

- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.3/PlynthSetup.exe
- `Plynth-0.5.3-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.
- `Plynth-0.5.3-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.
- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.

Plynth's own source code is the tag `v0.5.3` of this repository.

## Requirements

- Windows 10 or 11, 64-bit. Plynth is Windows only.
- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.
- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.
- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.

## Notes

- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.
- **This is a preview.** Keep a copy of projects you care about.

## License

The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The fonts Inter and JetBrains Mono are under the SIL Open Font License 1.1. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.
