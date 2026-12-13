# Plynth 0.6.0 alpha: closer looks, faster open worlds

Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the 0.6.0 alpha, the second alpha. The version number stays plain 0.6.0, and the app, the installer and the update dialog say "alpha". It works end to end, but expect rough edges and keep a copy of projects you care about. It is free and open source.

This release is about three things. Buildings look better up close and inside: walls, floors, ceilings, roofs, trims and stairs are built without gaps, overlaps and flicker, and lights have real brightness. Big open worlds run faster in Unreal Engine 5.9 and 5.8: one glass mesh for each building, small parts joined for each floor, and lights that only exist near the camera. And the whole code went through a full review, which brought dozens of fixes to builds, saves, exports and the Unreal Engine link, listed below.

## Rooms

- **Set dressing is removed:** Plynth no longer adds books, table props or pictures; furnish rooms yourself from the app, the command line or the library. Old projects open as before.

## Lights

- **Realistic brightness that stays in its room.** Every Plynth light now has a real brightness in lumens, by the same rules in Blender, the FBX and Unreal Engine: a ceiling light gives 800 to 1600 lumens by its room's area (always 800 before), a wall light 400, a standing lamp 800, light strips at most 300 lumens a metre (100 for step lights; the modern villa's upper soffit strip went from 13,600 to 2,550 lumens) and downlights share their room at about 150 lumens a square metre. In Unreal Engine each light reaches no further than the far corner of its room, and cove, soffit and edge strips now cast shadows, so lights inside no longer shine through walls onto the facade. Plans are unchanged: a strip's power and a fixture's watts keep their values and count as LED watts. Blender renders change too: ceiling lights in large rooms and cove strips are brighter there than before, step lights a little dimmer.

- **Lights matched to the level's sun in Unreal Engine.** Real lumens beside the 10 to 12 lux sun of Unreal's templates and Plynth's levels outshone the sun and burnt the modern villa's soffit, slat screen and drive to white by day and at night. Each send now scales the lights to the open level's sun: a sun of 2000 lux or more keeps real lumens, a dimmer one gives sun/2000 of them (half a percent with a 10 lux sun), and a night level is scaled to its moon instead (moon/2.5 of the lumens, 16 percent with a 0.4 lux moon), so a lit room gets about 40 times the moon's light and unlit rooms stay dim behind the glass. The headless test's night now uses an exposure 1 stop above its day instead of 2.5, so moonlit surfaces read dim and blue as in a game's night. Plynth's warm white goes to Unreal as a warm lamp of about 2800 K, the colour of the lit windows far away. By day the lights barely show, at night rooms, soffits and wall washes read lit and warm without glare; send again after turning a level from day to night. The send notes give the factor; Blender, the FBX and the gameplay file keep real lumens. The headless Unreal test now fails when the lights make the street picture's brightest tenth more than 8 brighter, or more than 1 percent more of it white, than the same view with the lights off, when more than 4 percent of the night pictures is white, and when less than 3 percent of the close night picture is lit and warm.

- **Light brightness of your choice.** The Unreal Engine card's game settings have **Light brightness**: Auto, from the level's sun, as above, or a number that multiplies the real lumens of every light by day and by night, for example 0.005. The command line is `plynth link unreal set --light-scale auto|<number>`, `link unreal status` shows it as `light_scale`, and the send notes give the scale used. It is saved as `links.unreal.light_scale` only when set, so the export options stay at version 6.

- **Warm night windows.** Fake interior windows and far glass burnt out to white at night. A lit room now glows in a warm lamp colour of about 2800 K, the same colour as the far glass glow, each window a little brighter or dimmer than the next, the brightest just under white at night, and dark rooms read dark (`NightLitGlow` 0.3 from 1.5, `NightDarkGlow` 0.03 from 0.05, `NightWindowStrength` 0.3 from 2.0, `NightWindowColor` warmer). The day look is unchanged. Materials are made again on the next send. The headless test now fails when the lit windows of the fake interiors night picture are near white or not warm. Unlit rooms behind clear glass, lit only by the moon, now read dim at night instead of pale blue (see the Lights bullet), and at night a fake interior's room picture no longer takes the moonlight that falls on the window as if it were the facade, so unlit fake rooms read dim and lit ones stay warm. The user guide says how to keep a game's sky light right at night. Far away the lit windows now stay the same windows from the glass twin to the far version, each pane solid instead of speckled where a window had a sash, and the far version's unlit windows read dark at night like the twin's instead of pale blue. Plynth's warm white lamps are now sent in the linear colour of about 2800 K, the colour of the far window glow, where the colour before was about 4000 K in Unreal and lit white rooms cream. The headless test measures the warmth only of the light the building adds at night, against the same view with its lights off, so moonlit trims no longer count.

- **Windows follow their room's lights.** At night a window now glows only while a light of its room is on, up close and on the far glass, and rooms without lamps stay dark. Turn a room's lamps off in a game and its windows go dark while the other rooms stay lit, and the far version beyond 200 m dims as a whole by the share of rooms turned off, with no code of your own: the building's NearLights component looks at the lights every half second near the camera and every eight seconds far from it, and writes only when a room changed. Games can also call SetRoomLights and SetBuildingLights on it. LitShare now only picks the lit windows of glass with no room, such as buildings sent before. The export marks each window's room in the building glass and the far glow picture, and the openings file lists the rooms. Materials and the far version are made again on the next send.

- **Lamp assets give the same light as the rest.** The power of a lamp asset's light is now in LED watts, about 100 lumens each, like light strips and ceiling fixtures, so a lamp is no longer about 7 times dimmer in Unreal Engine than in 0.5.5 (and brighter in Blender renders). A 10 W lamp is 1000 lumens.

## Reliability

- **Commands that edit at once no longer lose each other's changes.** Two commands, or the edit session and a command, that save the same project at the same moment used to be able to overwrite one another or leave a damaged `plan.json`. Saves now write to their own temporary file, reach the disk before they replace the old file, and wait for each other, and a session that ended is never brought back by a late refresh.

- **An export that fails keeps your last export.** The previous files are moved aside and deleted only when the new export is whole, so a file that is open in another program no longer leaves a half empty export folder.

- **Cancel reaches the right job.** A second build or export that is turned away because one is running no longer removes the running job's cancel request.

- **A changed worker always builds again.** Builds and exports kept from before now also check the Blender scripts, so a kept 0.5.5 build is made again once.

- **Kit pieces in Unreal Engine are no longer changed under older buildings.** A send now makes its kit pieces under a new name ending in `_c2`, so buildings you have not sent again keep their pieces with doors, windows and glass. `link unreal clean` removes the older pieces when nothing uses them.

- **Older projects still validate.** A project saved by 0.5.5 with a removed set dressing texture size, or an export options file that moves set dressing, opens without notes. The app also redraws every part of a plan that another program changed.

## Performance

- **Occlusion tests.** The 0.5.5 marks on glass and small pieces did not stop Unreal's occlusion queries (about 9,900 a frame in the 500 building test), so sends no longer set them and the first send puts them back to the engine's defaults. Each mesh without Nanite, such as glass, costs one query a frame. A send to a project with Unreal's default `r.HZBOcclusion 0` now says how many the building has, and `r.HZBOcclusion=1` under `[SystemSettings]` in the project's `Config/DefaultEngine.ini` tests them all in one pass with the same picture. Plynth changes no project setting.

- **Glass in one mesh.** A send to Unreal Engine now puts the glass of every window, door, railing and other part, of library assets, of placed kit pieces and of the closed door leaves and window sashes into the building's one glass mesh. Everything else keeps only its frames and draws with Nanite, which never takes an occlusion query, so a building has one or two components without Nanite instead of one for each piece with glass (about 23 in the house before). When the real doors appear near the player, the building's glass hides the leaves' panes and each real leaf carries its own, so glass moves with an opening door; the doors stay real while one stands open. The near openings component is the new class `BPC_PlynthNearOpenings`, and the occlusion note now appears only for a building with more than 8 meshes without Nanite. Up close nothing looks different. Kit wall pieces no longer hold a door or window of their own as well as the building's, so every opening has one frame and one pane, and the next send gives the building new kit pieces without them (see Reliability).

- **Sturdier sends to Unreal Engine.** A library lamp, table or railing with glass no longer fails the collision check and blocks the send. The building's joined glass mesh gets no simpler distance versions, which broke its panes. The outside only version has its lightmap map and leaf marks in the right maps. The far version closes the wall cut of every library door and window, is written only when the checks let the building out, and puts the render device back after its bake. Library assets use one glass rule in the library export and in the building, decals and cutout cards never go into the glass mesh, the glass of a kit piece has its own kind, and a zone with one piece of glass gets the building's tags. The export's helper attributes no longer change a mesh hash, so asking for the far version or the split inside no longer renames every part model. The openings file is version 3, which also lists the building's rooms, and the Unreal link reads versions 1 to 3.

- **Lights only near the camera.** The 500 building test holds 7,151 lights, and Unreal keeps every one in the scene although nearly all of them are past the distance where they fade out; taking them out saved about 1.4 ms a frame. Each building whose lights fade out now gets a NearLights component that takes its lights out of the scene in the game while the camera is farther than any of them could show, plus 20 m, and brings them back before they could fade in, so the picture does not change. At night the far glass glow and the rooms behind the windows still show from far away. In the editor nothing changes. Game code can keep a building's lights with KeepNear or measure from another actor with Watcher, and the light switch works as before. With Lights fade at set to Never a building gets none. Room lights now stay fully on until the far glass or the far version takes over with its own window glow (about 70 m instead of 40 m by default), so at night the windows no longer go dark between 30 and 60 m. The headless test sends the fake interiors building again after turning the level to night, as a user does, and checks the warm windows from 50, 120 and 300 m too.

- **Small parts joined for each floor.** A send to Unreal Engine now joins the small parts that never move (trims, bands, frames, surrounds, rails, posts, rafters, slat screens, the still frames of doors and windows and other Plynth parts up to 4 m long) into one mesh for each floor, at most four materials each so every colour stays exactly as before, and a kit that replaces the walls has its placed wall, floor and ceiling pieces joined into the building's walls, floors and ceilings meshes. Every part keeps its own simple collision, walls, floors and ceilings stay apart for Lumen, and props, stairs, gates, lights, swapped library assets and the doors and windows that open keep their own components. Unreal pays for each mesh component every frame, and the 500 building test held about 49,000 of them (the modern villa 203 a copy, 160 of them kit pieces); the cost model of that run expects about a quarter as many and about 2 ms less a frame. Each floor's joined parts are a file of their own, so a change to one part sends only its floor again. Games that look up trims or kit pieces one by one can turn it off with **Merge small parts per floor** in the Unreal card's send options or `plynth link unreal set --merge-parts off`. Plain FBX and GLB exports are unchanged.

## Geometry fixes

- **Walls, floors and ceilings.** An open wall no longer leaves a strip with no floor and no ceiling beside it: each room's floor now runs to the centre line of an open wall. Room floors and ceilings are cut with the walls as they are built, so corners that are not square and joins between curved walls no longer leave holes or slits. A door or window that reaches the top of the wall now gets a ceiling over it, in the room's ceiling material. A thick low wall no longer pokes out past a taller, thinner wall at a corner. The thickness of an opening on a battered wall now counts from the storey level in a raised room, and the threshold of a doorway on a curved wall follows the wall's own outline.

- **Double height rooms and tall walls.** A wall that rises through the slab, such as the raised walls of a double height room or any wall taller than its storey, no longer overlaps the slab and flickers where they meet. The slab leaves out the wall's band instead. A false ceiling no longer closes over a stair well or a floor void above its room.

- **Trim on leaning and battered walls.** Bands, cornices, skirting, door casings, window sills, window surrounds and cladding now follow the face of a leaning or battered wall instead of standing upright beside it. Projecting frames and shared corner sills are left out on such walls, and a frame says so in the build checks. Bands, skirting and cornices now stop at the glass of a corner window on both walls instead of running across it.

- **Columns.** A column now stands on the floor of the room it is in and reaches that room's ceiling, so columns in a sunken room or a room with its own ceiling height fit.

- **Stair railings.** Posts now stand on the tread they are over instead of floating or sinking, and they turn with the run of a diagonal stair. The guard round a stair well sits on the floor beside the well, half a rail's depth outside its edge. A stair with no steps to rail no longer crashes the railing step.

- **No more flickering or buried parts.** Built buildings had faces lying in each other, which flicker in a game engine, and parts standing inside other parts. A door casing now narrows where a wall meets the face beside the door (a face with under 2 cm free gets none), sills and casings on clad walls sit on the cladding, cladding over the roof of the floor below starts on top of that roof, railing rails run between the posts instead of through them, a stair's rails stop where the guard round its opening above takes over, the foundation band is cut wide enough for a door's casing, a low deck stops at the foundation band, and on the site boundary walls and fences stop at the wall they meet, gates stand on the paving, and paving and the ground are cut round boundary walls and low decks. The sample sofa, bed and shelf no longer have overlapping parts.

- **A wall raised above its storey under a floor above** is now built to the ceiling, where the slab starts, and the build says so with the warning `wall_above_storey`; before, it ran up through the floor above. A double height room keeps its own rules.

- **No black patches in Unreal Engine.** Mirrored copies of library assets and kit pieces kept their normals pointing into the surface and could render black; they now point out. Each send now always writes the two sided distance field that keeps ceilings and soffits lit by Lumen, also when the engine does not report the setting, and the ceilings check now covers soffits and kit ceilings.

## Roofs and parts

- **Thatch follows the roof.** Thatch used to be built from the whole uncut roof, so it spanned the holes of a ruin, a lift shaft's opening and the upper storey's overhang, and a ruin put no rim round a hole in a thatched roof. It is now built from the roof as the ruin and every cut left it, a thatched hole gets its rim, and a dormer can stand on a thatched roof or on one with lifted eaves (it was refused as "not on a roof").

- **Canopies are cut back only where the roof is.** A canopy was cut back by the whole outline of the roof's eaves whenever the heights overlapped. It is now blocked only where the roof's underside is below the canopy's top and its covering above the canopy's bottom, face by face, and a canopy cut back by a roof says so (`canopy_cut_by_roof`).

- **Roofs and slabs.** Sections that meet are joined before their eaves lift. An A-frame roof whose slopes would run into a wider storey below is built as a gable and says so. A bay window's roof that would reach into the main roof above it is built flat with a warning (`bay_window_roof_flattened`). The slab has a top under a sawtooth or clerestory roof's glass and under the holes a dormer or a lift shaft cuts. Exposed rafters are left out where lifted eaves curve the underside away from a straight rafter. Gable ends, the wall fills under lifted eaves and roof glazing have thin upright collision shapes (0.1 m deep), so they can be leaned on.

- **Parts.** A light well's slab and retaining walls stop at the house's footprint instead of overlapping its walls. The beams of a pergola meet at the corners on the bend's bisector and no longer overlap. The runs of an awning on a curved wall meet on the bisector with no wedge gap or overlap, and a sloped awning's rails follow the pitch of its sheet.

- **Kit.** The kit's `covers` list names the walls for sloped wall pieces. An export leaves the kit out, and says why, for a plan that is a ruin (its wall pieces have no breaks) and for a door or window in a curved wall (a kit piece keeps openings flat).

- **One bad face no longer costs a roof section or a part.** Blender now leaves out a face of a roof section or a prism, face or sweep of a part that cannot be built, reports it (`roof_face_skipped`, `part_piece_skipped`, warnings) and builds the rest. Before, the whole section or part was lost and the cut it made in the roof stayed open.

## Imports

- **Nothing lost on import.** A full review of the asset and material import path: textures keep their full size (Fab sets now come in at their largest size by default, 8K included, and 16 bit normal maps stay 16 bit), packed maps such as ORM, ARM, MRAO and Unity's mask map are read by their channels, and a material whose maps use a model's second UV set keeps it. Lower levels of detail and collision shapes in a model file no longer show as extra geometry, the model's own collision shapes are used in the build and the exports, mirrored models keep their normals facing out, and cut-out materials such as leaves and lace are two sided in Unreal Engine with their own alpha cut-off. Vertex colours are kept, glTF double sided and alpha settings reach the export, and re-cleaning bakes at the source size.
- **Normal maps and new formats.** `plynth assets import --normal auto|opengl|directx` and the import options set a model's normal map convention, and texture sets and Fab zips work it out from their names and height maps, with a `normal_convention` warning when they cannot. USD files (`.usd`, `.usda`, `.usdc`, `.usdz`) import with their units and up axis, and one list of picture types (including `.exr`, `.hdr`, `.webp` and `.dds`) is used everywhere.
- **Licence and author kept.** The licence and author a model's own files name (glTF, Sketchfab `license.txt`, README or LICENSE, USD) are kept word for word with the asset and shown in `assets info`, the app and the licence report.
- **Safer imports.** Names in other scripts get proper ids, inbox files that cannot be moved are not imported twice, warnings survive a rescan, and Import anyway works on every row.

## Building

- **Blender build fixes.** Dome and cone textures no longer shear round the shell, and a shell window's glass fills its opening with an even gap. Slab corners and flush roof edges now round with the walls at every floor line. Wall solids that touch no longer break when a face gets two cuts, and rings given the wrong way round build correctly. Mirrored generator and bridge objects come out with their faces the right way round, generator meshes keep their hard edges, and a shell that fails part way leaves nothing behind. Faces on diagonal walls keep their true texture size, sweeps keep their path UVs, a ruin break that reaches no wall is reported, the preview FBX honours a collection's instance offset, slab side faces and level wall decals get correct UVs, and large cracks in a cut wall are healed in full.

## App fixes

- **Crash recovery for every way of opening a project.** A project opened from the home screen or as a sample now offers the unsaved changes an earlier session left, as File, Open already did, and the terminal moves to the new project instead of staying in the old one.

- **Build, export and Unreal in turn.** A build or an export no longer starts while the Unreal Engine link sends or syncs, and Build and export with Auto sync waits for the sync to end before it exports.

- **Light power in lumens.** A light strip and a downlight now show the light they really give, and their power boxes stop where more watts add nothing (3 W a metre for a cove, soffit or edge strip, 1 W for step lights, 16 W for a downlight). `light-strip` and `fixture` answers carry `lumens_per_metre`, `max_useful_power` and `lumens_each`.

- **Clean shared materials deletes what you confirmed.** The window deletes only the listed assets, in the editor that listed them. `plynth link unreal clean --yes --only <paths>` does the same from the command line.

- **Smaller fixes.** A maximised window follows a move to another monitor and leaves a pixel for an auto-hide task bar, the smallest window size never exceeds the screen, an image dropped on the home screen starts a new project, a plan that cannot be read after a command line session keeps the project read only, the Export step opens its window after a restart, a problem on a column, band or light well selects it, the Export page no longer looks for Blender on the window thread, and the app starts when the 3D view cannot.

## Unreal Engine fixes

- **Clean light strips at night.** Cove and soffit light strips that shine straight up or down now lie along their piece in Unreal Engine. Before, they lay across the building, reached through walls and slabs, and left white speckle in the rooms above and grain on eaves and the ground at night.

- **Safer sends to Unreal Engine.** A send no longer deletes placed copies of the outside only Blueprint, and a send of the shell alone leaves the doors, windows and props as they were and needs none of their meshes. The far version has no collision, the far glass stops where its piece stops drawing and hides the still leaves' panes, a far swap distance of 0 is refused, and the night glow of the far HLOD now lasts after the editor restarts (Plynth makes `BP_PlynthNightHLODModifier` for it). The interiors data layer is a runtime layer, so the game streams the insides. Kit pieces, door leaves and library meshes get the two sided distance field on the send that brings them in, distance versions follow a changed mesh, and copies with their own variation no longer keep values of an earlier send. Near the player, doors and windows now react to every player of a game, and a sliding door that stands open keeps its real door. A building named Library, Kit, Shared, Classes or DataLayers is sent to `<Name>_Building`, and `link unreal clean` refuses to delete while a level or asset has unsaved changes.

## Testing

- **Frame rates of the 500 building test.** The 0.5.5 test level looked capped near 60 fps, but the editor was not: it drew the empty level at about 160 fps, and the test's own frame clock in Unreal 5.8's Python only ticks every 15.6 ms, so it could count at most 64 frames a second. The test now times frames with a fine clock, reports the engine's own frame time beside it, starts the editor with every frame rate limit off (smoothing, fixed frame rate, vsync, t.MaxFPS 1000, in the test project's settings and on the command line) and fails when the empty level sits at 30, 60, 64 or 120 fps while the GPU and game thread idle.

- **PCG on Unreal 5.9.** Unreal 5.9 no longer gives scripts the PCG component's generate, so the 500 building test placed its copies from Python (57 s instead of 11 s). It now generates through the PCG editor subsystem. Its census counts the mesh components hidden for good apart, since Unreal never draws or tests them, and gives the reason of each one drawn without Nanite.

## Downloads



- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.6.0/PlynthSetup.exe

- `Plynth-0.6.0-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.

- `Plynth-0.6.0-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.

- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.



Plynth's own source code is the tag `v0.6.0` of this repository.



## Requirements



- Windows 10 or 11, 64-bit. Plynth is Windows only.

- Blender, installed separately or downloaded by Plynth's Get Blender. The setup check accepts 4.2 or newer.

- The Microsoft Visual C++ runtime (x64), if your PC lacks it. The installer links to Microsoft's page. Plynth does not include it.

- Unreal Engine 5.x with the Python Editor Script Plugin, only if you use the Unreal Engine link.



## Notes



- **Updates.** An installed copy checks the releases page of this repository when it starts. You can switch this off in the installer, in Help, in the setup check, or with `plynth settings set --update-check false`. Every update is verified against the owner's signature before it runs. Your settings, library and projects are kept. The portable zip never checks. Update it by replacing the folder.

- **Code signing.** Free code signing provided by SignPath.io, certificate by SignPath Foundation. The policy is in `docs/CODE_SIGNING.md` and what Plynth sends is in `docs/PRIVACY.md`.

- **This is an alpha.** Keep a copy of projects you care about.



## License



The code is GPL-3.0-or-later. The sample art and sample projects are CC0. The logo is not CC0. The fonts Inter and JetBrains Mono are under the SIL Open Font License 1.1. The licenses of the libraries Plynth uses are in the `licenses` folder of the download.

