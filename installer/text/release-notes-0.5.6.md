Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.



This is the second alpha. The version number stays plain 0.5.6, and the app, the installer and the update dialog say "alpha". It works end to end, but expect rough edges and keep a copy of projects you care about. It is free and open source.

## Rooms

- **Set dressing is removed:** Plynth no longer adds books, table props or pictures; furnish rooms yourself from the app, the command line or the library. Old projects open as before.

## Lights

- **Realistic brightness that stays in its room.** Every Plynth light now has a real brightness in lumens, by the same rules in Blender, the FBX and Unreal Engine: a ceiling light gives 800 to 1600 lumens by its room's area (always 800 before), a wall light 400, a standing lamp 800, light strips at most 300 lumens a metre (100 for step lights; the modern villa's upper soffit strip went from 13,600 to 2,550 lumens) and downlights share their room at about 150 lumens a square metre. In Unreal Engine each light reaches no further than the far corner of its room, and cove, soffit and edge strips now cast shadows, so lights inside no longer shine through walls onto the facade. Plans are unchanged: a strip's power and a fixture's watts keep their values and count as LED watts. Blender renders change too: ceiling lights in large rooms and cove strips are brighter there than before, step lights a little dimmer.

- **Lights matched to the level's sun in Unreal Engine.** Real lumens beside the 10 to 12 lux sun of Unreal's templates and Plynth's levels outshone the sun and burnt the modern villa's soffit, slat screen and drive to white by day and at night. Each send now scales the lights to the open level's sun: a sun of 2000 lux or more keeps real lumens, a dimmer one gives sun/2000 of them (half a percent with a 10 lux sun), and a night level is scaled to its moon instead (moon/20 of the lumens, 2 percent with a 0.4 lux moon), so a lit room gets about five times the moon's light. Plynth's warm white goes to Unreal as a warm lamp of about 2900 K. By day the lights barely show, at night rooms, soffits and wall washes read lit and warm without glare; send again after turning a level from day to night. The send notes give the factor; Blender, the FBX and the gameplay file keep real lumens. The headless Unreal test now fails when the lights make the street picture's brightest tenth more than 8 brighter, or more than 1 percent more of it white, than the same view with the lights off, when more than 4 percent of the night pictures is white, and when less than 3 percent of the close night picture is lit and warm.

- **Warm night windows.** Fake interior windows and far glass burnt out to white at night. A lit room now glows in a warm lamp colour of about 2800 K, the same colour as the far glass glow, each window a little brighter or dimmer than the next, the brightest just under white at night, and dark rooms read dark (`NightLitGlow` 0.1 from 1.5, `NightDarkGlow` 0.01 from 0.05, `NightWindowStrength` 0.1 from 2.0, `NightWindowColor` warmer). The day look is unchanged. Materials are made again on the next send. The headless test now fails when the lit windows of the fake interiors night picture are near white or not warm. Known in this alpha: through clear glass, rooms with no light still show their white inside walls lit by the moon, so those windows read pale blue rather than dark at night. The user guide says how to keep a game's sky light right at night.

## Performance

- **Occlusion tests.** The 0.5.5 marks on glass and small pieces did not stop Unreal's occlusion queries (about 9,900 a frame in the 500 building test), so sends no longer set them and the first send puts them back to the engine's defaults. Each mesh without Nanite, such as glass, costs Unreal one query a frame. A send to a project with Unreal's default `r.HZBOcclusion 0` now says how many the building has, and `r.HZBOcclusion=1` under `[SystemSettings]` in the project's `Config/DefaultEngine.ini` tests them all in one pass with the same picture. Plynth changes no project setting.

- **Glass in one mesh.** A send to Unreal Engine now puts the glass of every window, door, railing and other part, of library assets, of placed kit pieces and of the closed door leaves and window sashes into the building's one glass mesh. Everything else keeps only its frames and draws with Nanite, which never takes an occlusion query, so a building has one or two components without Nanite instead of one for each piece with glass (about 23 in the house before). When the real doors appear near the player, the building's glass hides the leaves' panes and each real leaf carries its own, so glass moves with an opening door; the doors stay real while one stands open. The near openings component is the new class `BPC_PlynthNearOpenings`, and the occlusion note now appears only for a building with more than 8 meshes without Nanite. Up close nothing looks different. Kit wall pieces no longer hold a door or window of their own as well as the building's, so every opening has one frame and one pane, and a kit piece an earlier send made with them is made again in place on the next send.

## Roofs and parts

- **Thatch follows the roof.** Thatch used to be built from the whole uncut roof, so it spanned the holes of a ruin, a lift shaft's opening and the upper storey's overhang, and a ruin put no rim round a hole in a thatched roof. It is now built from the roof as the ruin and every cut left it, a thatched hole gets its rim, and a dormer can stand on a thatched roof or on one with lifted eaves (it was refused as "not on a roof").

- **Canopies are cut back only where the roof is.** A canopy was cut back by the whole outline of the roof's eaves whenever the heights overlapped. It is now blocked only where the roof's underside is below the canopy's top and its covering above the canopy's bottom, face by face, and a canopy cut back by a roof says so (`canopy_cut_by_roof`).

- **Roofs and slabs.** Sections that meet are joined before their eaves lift. An A-frame roof whose slopes would run into a wider storey below is built as a gable and says so. A bay window's roof that would reach into the main roof above it is built flat with a warning (`bay_window_roof_flattened`). The slab has a top under a sawtooth or clerestory roof's glass and under the holes a dormer or a lift shaft cuts. Exposed rafters are left out where lifted eaves curve the underside away from a straight rafter. Gable ends, the wall fills under lifted eaves and roof glazing have thin upright collision shapes (0.1 m deep), so they can be leaned on.

- **Parts.** A light well's slab and retaining walls stop at the house's footprint instead of overlapping its walls. The beams of a pergola meet at the corners on the bend's bisector and no longer overlap. The runs of an awning on a curved wall meet on the bisector with no wedge gap or overlap, and a sloped awning's rails follow the pitch of its sheet.

- **Kit.** The kit's `covers` list names the walls for sloped wall pieces. An export leaves the kit out, and says why, for a plan that is a ruin (its wall pieces have no breaks) and for a door or window in a curved wall (a kit piece keeps openings flat).

- **One bad face no longer costs a roof section or a part.** Blender now leaves out a face of a roof section or a prism, face or sweep of a part that cannot be built, reports it (`roof_face_skipped`, `part_piece_skipped`, warnings) and builds the rest. Before, the whole section or part was lost and the cut it made in the roof stayed open.

## Testing

- **Frame rates of the 500 building test.** The 0.5.5 test level looked capped near 60 fps, but the editor was not: it drew the empty level at about 160 fps, and the test's own frame clock in Unreal 5.8's Python only ticks every 15.6 ms, so it could count at most 64 frames a second. The test now times frames with a fine clock, reports the engine's own frame time beside it, starts the editor with every frame rate limit off (smoothing, fixed frame rate, vsync, t.MaxFPS 1000, in the test project's settings and on the command line) and fails when the empty level sits at 30, 60, 64 or 120 fps while the GPU and game thread idle.

- **PCG on Unreal 5.9.** Unreal 5.9 no longer gives scripts the PCG component's generate, so the 500 building test placed its copies from Python (57 s instead of 11 s). It now generates through the PCG editor subsystem. Its census counts the mesh components hidden for good apart, since Unreal never draws or tests them, and gives the reason of each one drawn without Nanite.

## Downloads



- `PlynthSetup.exe`: the installer. It installs for your user only, needs no administrator rights, adds a Start menu entry and puts `plynth` on your command line path. Also on the mirror at https://pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev/releases/v0.5.6/PlynthSetup.exe

- `Plynth-0.5.6-windows-x64.zip`: the portable copy. Unpack it anywhere and run `plynth.exe`. It changes no PATH.

- `Plynth-0.5.6-third-party-sources.zip`: the exact sources of the libraries Plynth uses. It holds no program.

- `SHA256SUMS.txt`: checksums of the files above. To check one in PowerShell, run `Get-FileHash <file>` and compare the result with the line in this file.



Plynth's own source code is the tag `v0.5.6` of this repository.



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

