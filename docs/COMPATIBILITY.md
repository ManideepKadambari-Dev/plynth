# Opening old projects

## The promise

Every Plynth release opens projects saved by any older release. You never need to convert a project by hand. When Plynth opens an old file, it upgrades it in memory. Nothing on disk changes until you save.

## What happens on the first save

The first time you save an upgraded project, Plynth copies the old files once into the project's `backup/` folder:

```
MyApartment/
  backup/
    plan.v7.json
    project.v6.json
    export-options.v3.json
```

The number is the format version the file had before the upgrade. The names above are only an example. A backup is never overwritten, so the copy always holds the file as it was before the upgrade. Later saves do not add more copies.

## Plynth 0.7.0

- **The Blender build engine was removed.** A build, an export and a send to Unreal Engine always use the native engine and need no Blender. Plans, projects and the plan format (still 19) are not changed. Settings stay at version 8: no `build_engine` setting was ever released, so there is nothing to upgrade.
- **Build folder.** A build writes `build/building.glb`, `build/meshes/` with the shapes of the bigger library items that `building.glb` names, `build.json`, `built-plan.json` and `used-items.json`. `building.blend`, `building.fbx`, `materials.json`, `preview/`, `preview_textures/`, `job.json`, `result.json` and `blender.log` are no longer written. A `build` folder from 0.6.2 is not read as a current build: build again, and delete the old folder when you like. It can always be deleted.
- **Build report.** `outputs` has only `glb_file`. The keys `blender_version`, `engine`, `rebuilt_floors`, `kept` and `reused_results`, and `outputs.blend_file`, `fbx_file`, `materials_file` and `log_file`, are gone. A report from 0.6.2 still reads, with no `glb_file`: the app shows the project as not built and `plynth build report` adds the warning `out_of_date` until the next build. The progress stage `blender` is now `building`.
- **Export report.** The keys `blender_version`, `engine` and `outputs.log_file` are gone. The report gains `link_bundle_file` for a send to Unreal Engine. `budget.textures[].hash` now has 16 digits instead of 40; a report from 0.6.2 still reads.
- **Texture limits.** A picture within its size limit is now copied as it is. 0.6.2 also moved such a picture to the nearest power of two. With no limit set nothing changes.
- **Far version of a plain export.** It is `<Name>_Far.glb` with its picture inside, where 0.6.2 wrote `<Name>_Far.fbx`.
- **GLB only.** FBX export was removed. An export options file that has `fbx` saved reads as `glb`, and `--format fbx` is refused with `bad_arguments`. FBX import stays.
- **Command line.** Removed: `plynth parity`, `plynth build open`, `build --full`, `build --no-reuse`, `settings set --build-engine`, and `--blender` on `export` and on `link ... send` and `sync`. `--engine native` is accepted and does nothing; `--engine blender` is refused with `bad_arguments`. `build` keeps `--blender` for converting a `.blend` library asset once.
- **App.** The build engine choice in Settings, Open in Blender, Build everything and Build everything from scratch are gone.
- **Library assets.** A library gets `asset.glb`, `asset-glb.json` and a `textures` folder in each asset's folder when the asset is converted, once. `asset.blend` and the old files stay. An unconverted library works and is converted when a build, the 3D view or a send needs it; a `.blend` or USD asset needs Blender for that.
- **Lighter asset copies (new).** An asset's folder may hold `asset-light.glb` and `asset-light.json`, format version 1, described by `schema/asset-light.schema.json`. They are only written when you make a lighter copy, and `asset.glb` is never changed by it. Plynth 0.6.2 and older do not know the files and use the original.
- **Generators and add-on bridges removed.** The five Blender add-on bridges are gone, and BlenderKit is required in the setup check. Generator items are not built any more: they are left out with the warning `generator_unavailable`. A plan is not changed by this.
- **Unreal Engine.** Unreal receives only the Plynth Link bundle. The Plynth Link plugin is MIT licensed and lives in `engines/unreal`. The older Blender FBX route is gone. Shared kit pieces are made under a new name ending in `_c3` (tagged `PlynthKitContent` 3), with the top and foot of each wall piece sharp. Older pieces stay for the buildings that still use them, and `link unreal clean` removes them once no building does.
- **Shell only (new).** The `shared` object of `export-options.json` gets the optional key `shell_only`, written only when it is on, so the file stays at version 7 and an existing project exports what it did before. 0.6.2 refuses a file that has it. The export report gets the optional object `shell_only`, and the job file of a send to Unreal Engine the optional key `shell_only`.
- **Live sync (new).** An engine link in `export-options.json` gets the optional key `live_sync`, written only when it is off, so the file stays at version 7. 0.6.2 refuses a file that has it. `link unreal set` gets `--live-sync on|off`, `link unreal live` is new, and a full send keeps what it delivered in `build/links/unreal/live`.
- **Rooms floor by floor (new).** An engine link in `export-options.json` gets the optional key `interior_floors`, written only when it is on, so the file stays at version 7. 0.6.2 refuses a file that has it. It is off for every existing project, and a send without it is not changed. `link unreal set` gets `--interior-floors on|off`.
- **Unreal Engine link through Plynth Link.** Plynth no longer uses Unreal's Python remote execution: it finds the open editors from the running Unreal programs and sends through the Plynth Link plugin, which listens on 127.0.0.1 with a secret of its Unreal session in the project's `Saved/PlynthLink/link.json`. Install Plynth Link once in each Unreal project (**Settings > Engines** or `plynth link unreal plugin install`) and restart Unreal; a send never installs it and stops with the new error code `engine_plugin_missing` until it is loaded. The remote execution setting can be switched off again. The Unreal result's error codes gain `plugin_not_loaded`. `link unreal status` lists an editor's process id as its `id`, so a script that kept an older id must read it again. Projects, plans and the files in Unreal are not changed.

## Plynth 0.6.2

- **Plan 19.** An item gets the optional key `asset_size`, the library size of its asset when you gave the item a size of its own (the inspector's Length, Breadth and Height, or `plynth item set`). It is written only when set, and the step from plan 18 adds nothing, so an older project opens with every item at its library size and a plan without resized items has the same bytes apart from the version. A plan saved by 0.6.2 is refused by 0.6.1 and older with `unsupported_version`. The Blender job gets an optional `scale` on each item.
- **Settings file, version 8.** Version 8 adds `interface_scale` (100, 125 or 150 percent) and `autosave_seconds` (10 to 600), and a `terminal` tab in `side_panel`: the terminal moved from the bottom panel to the side panel. A version 7 file reads with a scale of 100 percent and an autosave every 30 seconds, and a bottom panel left on the Terminal tab opens on Problems. It is written as version 8 the next time Plynth saves its settings. A file saved as version 8 is refused by 0.6.1 and older. To go back, delete the new keys and set `"version": 7`, or delete the file and let the setup check make a new one. Your projects and library are not affected either way.
- **Export options 7.** `export-options.json` gets the optional `shared` object, the five export choices the plain export and the Unreal Engine link now share: `atlas`, `trim_sheets`, `bake_wear`, `split_interior` and `exterior_version`, each written only when on. They move out of `links.unreal`. A version 6 file reads them from `links.unreal` into `shared` and is written as version 7 the next time it changes, with the old copy kept in `backup/` as `export-options.v6.json`. Plain FBX and GLB exports now use the shared choices too, so a project whose Unreal link had the atlas, trim sheets, wear, rooms or outside only version on now applies them to plain exports as well; switch one off with `plynth export options set --atlas off` and the like. `plynth link unreal set` still takes the same five flags and writes `shared`. A file saved as version 7 is refused by 0.6.1 and older with `unsupported_version`. To go back, restore the copy in `backup/`. `schema/export-options.v6.schema.json` keeps the old form.
- **Clip file, version 1 (new).** Copy, Paste and Duplicate in the app and `plynth objects copy` and `plynth objects paste` use a new clip format, `plynth-clip` version 1, described by `schema/clip.schema.json`. It holds the copied objects as a plan in the form of `plan.json`, so a clip made with an older plan format is upgraded when it is pasted, and a clip made by a newer Plynth is refused with `unsupported_version`. Clips are not saved in projects, so nothing changes in your files.

## Plynth 0.6.1

- **Plan 18.** The plan gets the optional key `details` (parapet copings, slab edge bands, the assets that replace Plynth's details and the skirting and cornice rules per room type), the optional light plan keys of a light marker (`fixture`, `role`, `rotation`, `lumens`, `kelvin`, `ies`, `ies_brightness`, `scenes`, `planned`) and the optional `light_scene`. Each is written only when it is not the defaults, and the step from plan 17 adds nothing, so an older project builds as before with copings and slab edges off and every light at full. A plan saved by 0.6.1 is refused by 0.6.0 and older with `unsupported_version`.
- **Interior style 2.** Adds the optional keys `light` (a colour temperature and fixture swaps for planned lights), `furniture` and `rooms` (values per room type). Interior style 1 files read with none of them. Every interior style is written as version 2, which 0.6.0 and older refuse as a bad interior style file. `schema/interior-style.v1.schema.json` keeps the old form. The sample interior styles are version 2. The plan format does not change for interior styles.
- **Asset lights.** An asset's `info.json` now writes its lights as a `lights` list and may have `glows` and `pieces` keys, and a light may have `radius`, `length`, `ies` and `ies_brightness`. The version stays 1: 0.6.1 still reads the one `light` of an older file and writes it as `lights` when the asset is next changed. Plynth 0.6.0 and older refuse an asset with these keys as a bad file; `plynth assets light <id> --none` before going back removes the lights and glows, and `pieces` must be removed by hand. The Unreal library export cache is at version 3, so every library asset is exported once more on the first send.

## Plynth 0.6.0

- **Plan 17.** Set dressing is removed, so the step from plan 16 drops each room's `dressing` key. Nothing else changes. Older projects open as before, and the key is gone from the file on the next save. A `dressing` size in the texture budget of `project.json` is dropped the same way. A plan saved by 0.6.0 is refused by 0.5.5 and older with `unsupported_version`.
- **Glass of the parts.** A send to Unreal Engine puts the glass of every part, library assets, placed kit pieces and the still door leaves and window sashes included, into the building's glass mesh `SM_<Building>_Glass`, whose second UV map now marks the leaves' panes. The first send after updating imports the parts again without their glass and adds a `<leaf>_Still` mesh for each leaf with glass and something else; a sash of glass alone gets none. Kit pieces an earlier send made with their doors, windows and glass are left as they are for buildings that were not sent again; a send now makes its own kit pieces under a new name ending in `_c2` (tagged `PlynthKitContent` 2), and `link unreal clean` removes the older pieces once no building uses them. A kit piece someone changed still stops the send. The master material is made again once (graph version 9) and reads `PlynthLeafGlass` at custom primitive data index 22; interior window instances (fake interiors) become masked. Plain FBX and GLB exports are unchanged.
- **Near openings class.** Sends make `BPC_PlynthNearOpenings` and give each building's `Openings` component that class; `BPC_PlynthOpenings` stays for buildings not sent again. Game code that names the class should use the new one. Doors left open now keep the real doors near until they are shut.
- **Near lights.** The first send after updating gives each building whose lights fade out a `NearLights` component (`BPC_PlynthNearLights`), which hides the building's Plynth lights in the game (Hidden in Game) while the camera is too far for them to show. Game code that reads a light's Hidden in Game, or needs its lights in the scene at any distance, sets the component's `KeepNear`. The editor and the light switch are not affected.
- **Windows follow their room's lights.** The openings file is version 3: it adds `rooms`, the building's room ids in the order of the room index the windows carry. The Unreal link reads versions 1 to 3, and a file of version 1 or 2 has no rooms, so its windows keep the lit share of `MPC_Plynth`. The building's glass mesh gets a third UV map, `Plynth_Room`, before the lightmap map, and the far glow picture holds the room in blue. The first send after updating makes the master material, the far material and `BPC_PlynthNearLights` again; the glass components and the far version get the custom primitive data `PlynthRoomKnown`, `PlynthRoomBits` and `PlynthRoomLamps` (indices 23 to 28) and the tag `Plynth.RoomGlass`. Game code that writes those indices of the glass components should move to others. Rooms without Plynth lamps are dark at night; `SetRoomLights` on `NearLights` lights one.
- **Small components.** The first send after updating puts glass and small piece components marked by 0.5.5 back to the engine's defaults for `treat_as_background_for_occlusion` (off) and `use_as_occluder` (on). They did not stop Unreal's occlusion queries. The `pieces` check no longer counts them. Nothing changes on screen.
- **Joined small parts.** The first send to Unreal Engine after updating replaces each building's part components of small parts (trims, frames, rails, posts and the like) with one merged component for each floor, `Part_<hash>_0` showing `SM_<Building>_Merged_<floor>`, and removes the old part meshes it no longer uses. With a kit that replaces the walls, the instanced kit components of wall, corner, opening, floor and ceiling pieces go too: those pieces are now in the building's walls, floors and ceilings meshes. Game code or tools that looked for one component per trim, post or kit piece should look for the `Part.Kind:merged` component, or the shell meshes, instead. Materials, colours, collision and the look stay the same. The shared kit pieces stay in `Plynth/Kit` until `plynth link unreal clean --yes` removes the ones nothing uses.
- **New optional keys.** `links.unreal.merge_parts` in the export options (written only when `false`; a missing key reads as on) and `merge_parts` in the Unreal job the same way; a 0.5.5 or older Plynth refuses an options file that holds it, so run `plynth link unreal set --merge-parts on` first to take it out. The Blender job gets `merge_parts` (written only when true) and each kit placement its build `slots`; the worker's kit result gets `merged_pieces`; a parts file record may carry `merged`. No project, plan or settings file changes.
- **New optional key.** `links.unreal.light_scale` in the export options, a number above 0 and up to 100, written only when the link sets a fixed light scale; a missing key or `"auto"` reads as the scale from the level's sun. The Unreal job gets the optional key `light_scale` the same way; its version stays 4 and the export options stay at version 6. A 0.5.5 or older Plynth refuses an options file that holds `light_scale`; run `plynth link unreal set --light-scale auto` in 0.6.0 to take it out.

## Plynth 0.5.5

Plynth 0.5.5 is the first alpha. The version number stays 0.5.5. It changes no file format: plans stay at format 16, styles at format 2, the project file at format 9 and the export options at version 6. The Unreal link files keep their versions: job version 4, result version 2, link report version 2 and kit layout version 2. The settings file is unchanged. A plan saved by 0.5.5 opens in 0.5.4.

- **New optional keys.** `links.unreal.cheap_small_props` (written only when `false`; a missing key reads as on) and `links.unreal.packed_level` (written only when `true`) in the export options. The Unreal job gets the optional keys `cheap_small_props` and `packed_level` the same way. The Unreal result and the link report get the optional entry `packed` (`blueprint`, `level`). The Blender job gets the optional keys `glass_together` and `surfaces_apart`, written only when true. A 0.5.4 or older Plynth refuses an options file that holds `cheap_small_props` or `packed_level`; run `plynth link unreal set --cheap-small-props on --packed-level off` in 0.5.5 to take them out.
- **Master material graph 7.** The master material is made again once on the first send after updating, and every Plynth material instance is filled again with it. Unreal Engine 5.8: the master is made with refraction off and no refraction output. A material instance of 0.5.4 that set `RefractionIOR` loses that value; it did nothing visible on flat glass.
- **Shared materials.** The first 0.5.5 send replaces `Plynth/<Building>/Materials` and `Textures` with shared assets in `Plynth/Shared`. Instances you edited stay in the building. Plynth deletes shared assets only when you ask: `plynth link unreal clean --yes`, or **Clean shared materials...** in the app, removes the ones nothing uses. A material or texture that changes gets a new shared asset and the old one stays until then. A send or a remove never deletes them. The Unreal job gets the action `clean_shared` and the optional key `clean` (with an optional `only` list of the asset paths to delete since 0.6.0), the result's asset action may be `would_remove`, and the link report gets the optional key `shared_clean`; the versions stay.
- **Shared colours.** Components that show a shared `MI_<material>_Copy_<8 characters>` instance carry up to 22 Custom Primitive Data numbers instead of six (Unreal Engine allows 36). The master material is made again once (graph version 8). Tools of your own that write a placed copy's Custom Primitive Data should change only the first six numbers.
- **Mesh names of a send.** Sends to Unreal Engine now name floor meshes `SM_<Building>_<floor>_<Walls|Floors|Ceilings>` and make one glass mesh for the building. The first send writes each building's Blueprint again. Files written for other engines and the plain export are unchanged.
- **Small components.** The first send rewrites the glass and small prop components of each building once. It uses the Unreal 5.8 mesh component settings `treat_as_background_for_occlusion`, `use_as_occluder`, `affect_distance_field_lighting` and collision enabled. An engine without one gets a warning in the `pieces` check and keeps the engine's own value.
- **HLOD chain.** Unreal Engine 5.8: the layer parent, cell size, loading range, approximated settings with baked emissive, HLOD material and the force ray tracing far field setting are set from Python. An engine without the parent setting keeps the 0.5.4 single far layer and the `hlod` check warns.
- **Packed level.** Needs a Python route to a Packed Level Actor in the engine. Without one nothing is made and the send says so.

## Plynth 0.5.4

Plynth 0.5.4 saves plans at format 16 and styles at format 2. The project file stays at format 9 and the export options at version 6. The Unreal link files are unchanged: job version 4, result version 2, link report version 2 and kit layout version 2. The settings file is unchanged.

- **Plan 16.** Adds one optional decal key, `style`, the id of the style that laid the decal. It is written only when set. The step from plan 15 changes no data, and an older decal reads as one you placed yourself. The first save backs up the old `plan.json` as `backup/plan.v15.json` (or an older version). A plan saved in format 16 is refused by 0.5.3 and older with `unsupported_version`. `schema/plan.v15.schema.json` keeps the old form.
- **Style 2.** Adds the optional keys `weathering`, `decals` and `variation`. Style 1 files read with none of them. Every style is written as version 2, which 0.5.3 and older refuse as a bad style file. `schema/style.v1.schema.json` keeps the old form. The three sample styles are version 2.
- **Export report stays version 1.** `reused_files`, `reused_textures`, `outputs.files[].hash`, `outputs.files[].reused`, `budget.textures[].source_hash` and `budget.textures[].reused` are new optional keys. Older reports read as before and show no reuse.
- **Blender job and result keep their versions.** The job's `reuse` parameter (`folder`, `files`, `textures`) and the result's `output.files[].hash`, `output.files[].reused`, `output.texture_files[].source_hash` and `output.texture_files[].reused` are new and optional.
- **Export options and Unreal job keep their versions.** `links.unreal` gets the optional keys `nanite`, `lods` (each written only when `false`) and `light_distance` (written only when not 40), and the Unreal job the same optional keys plus `export_choices.cull_classes` when the project's cull budget is on. A 0.5.3 or older Plynth refuses an options file with one of the keys; run `plynth link unreal set --nanite on --lods on --light-distance 40` before going back. The first send after updating turns Nanite on for smaller meshes and kit pieces, makes the engine's distance versions of glass, and writes each building's Blueprint once again (repeated parts become one instanced component, so some component names go away).
- **Far version and far glass on by default in Unreal sends.** Project and options files keep their versions, because nothing new is required in them. What an absent key means changes for sends to Unreal Engine only. A project without `budget.far_proxy.enabled` now gets the far version in every Unreal send (swap distance 200 m unless `budget.far_proxy.distance` says otherwise), and an options file without `links.unreal.far_glass_distance` now gets far glass at 60 m. Plain FBX and GLB exports are as before: no far version unless `enabled` is `true`. A saved `false` (`plynth budget far --enabled off`) and a saved `far_glass_distance` of `0` (`plynth link unreal set --far-glass off`) stay off. `far_proxy.enabled` is now written only when it was chosen, and an old file that has `far_proxy` with `enabled: false` reads as a saved off. 0.5.3 and older read the new files, but read a `far_proxy` without `enabled` as off. The first Unreal send after updating therefore bakes the far version, which makes it take longer, and sets the far glass twins.
- **Doors and windows in Unreal.** `links.unreal` gets the optional keys `openings` (written only when `always`) and `openings_radius` (written only when not 30), and the Unreal job the same optional keys. A 0.5.3 or older Plynth refuses an options file with one of them; run `plynth link unreal set --openings near --openings-radius 30` before going back. The first send after updating replaces each building's door and window child actors with still mesh components (`Static_<leaf>`), the `OpeningsHolder` and `Openings` components and `BP_<Building>_Openings`, makes `BPC_PlynthOpenings` in `Content/Plynth/Classes/` and tags the leaf of `BP_PlynthDoor` and `BP_PlynthWindow` `PlynthLeaf`. Game code that found a door's child actor component in `BP_<Building>` by name finds it in `BP_<Building>_Openings` while the player is near, or with `OpeningActor`; `--openings always` keeps the old layout.
- **Unreal result and link report.** `interior` (`blueprint`, `data_layer`) is a new optional entry in both. The assembly file stays at format 1, and its `budgets` is now filled when a lights or shadow lights limit is set.
- **FBX files.** The header carries a fixed creation time and node ids come from a stable hash of their key instead of one that changed on every run. The content is otherwise unchanged, and two exports of the same building are now the same bytes. The first export after updating writes everything once.
- **Part meshes.** Equal parts whose UV maps lay on the world planes now become one mesh wherever they stand and however they turn. The names and hashes of those meshes change once.
- **Decal pictures.** The sample decal pictures are larger (2048 pixels on the longer side). Their ids and `material.json` files did not change.
- **Not copied in 0.5.4.** The copying of unchanged output covers the building's FBX files and pictures. The kit file, the distance version files, the instances, openings and exterior files, the far version and the parts data are written every time, as before.

## Plynth 0.5.3

Plynth 0.5.3 saves plans at format 15 and keeps the project file at format 9. The steps from plan 13 and plan 14 change no data. Plan 14 adds an item's `tilt_x`, `tilt_y` and `on_ceiling`, and a light marker's `asset`. Plan 15 adds a room's `level_offset`, `ceiling_height`, `gallery_railing` and `gallery_railing_style`, a floor's `steps_at_doors`, `decals` and `shells`, an opening's `jali` and a wall's `lean` and `batter`. All of them are optional and written only when used. An older plan reads with every item upright and, by its wall, hung on a wall or on neither, and with every wall upright, every room at its floor's level and no decal, shell or jali screen. The first save backs up the old `plan.json` as `backup/plan.v13.json` or `backup/plan.v14.json`. A plan saved in format 15 is refused by 0.5.2 and older with `unsupported_version`.

An asset's `info.json` may have a new `light` key. Older Plynth versions refuse such an asset as a bad file; remove the key (or `plynth assets light <id> --none` before going back) to use it there.

This section covers the files of the Unreal Engine link. The plan and project formats are described where they change; nothing in this section changes them.

- **Export options keep version 6.** `plain` gets the optional key `lods` (the plain export's LOD groups), written only when `false`. A file without it reads with the groups on, which is the new default. A 0.5.3 or older Plynth refuses a file that has the key; remove it (or `plynth export format --lods on`) before going back. The export report gets the optional keys `lod_triangles` (and `lod_meshes` now counts the meshes of an LOD group); its version stays 1. The Blender job's `lod_groups` and the result's `lods.level_triangles` are optional too, so the job and result versions stay. FBX and GLB files of a plain export hold LOD groups unless the switch is off: an empty named like the mesh with `<name>_LOD0` (the full mesh, as before), `_LOD1` and `_LOD2` under it, so a tool that lists every object sees more of them.
- **Export options, version 6.** `export-options.json` gets the link's send set (`send`: shell, openings, props), the Unreal classes for doors, windows and lights (`door_class`, `window_class`, `light_class`) the World Partition settings (`spatially_loaded`, `hlod_layer`) and the two choices for the rooms and the outside only version (`split_interior`, `exterior_version`). A version 5 file reads with everything sent, Plynth's own classes, spatial loading on, no HLOD layer and both choices off, and is written as version 6 the next time it changes, with the old copy kept in `backup/` as `export-options.v5.json`. A file saved as version 6 is refused by 0.5.2 and older. To go back, restore the copy in `backup/`.
- **Unreal job version 4 and result version 2.** The files `unreal_job.json` and `unreal_result.json` in the link's work folder under `build/links/unreal` are written and read by the Plynth that ran the send and are not meant to be edited. A job from an older Plynth is not read: send again. The job is small now: it names the assembly file, and the building is described there.
- **Link report version 2.** `build/links/unreal/link_report.json` and the answer of `plynth link unreal send` add `blueprint`, `changed_meshes`, `unchanged_meshes`, `removed`, `old_actors_elsewhere` and `used_elsewhere`. A version 1 report still reads. Scripts that read the answer keep working, the new keys are written only when they apply.
- **Kit layout version 2.** The kit layout file in the export folder (`<Name>_Kit_layout.json`) gets the full 16 digit `hash` and the generic `slots` of each piece, and `materials` and `slots` on each placement. The new piece kinds floor, ceiling, roof, stair and railing exist in the file. Version 1 layouts are no longer written, so send again after updating.
- **Kit piece ids end in 12 hex digits.** They had 6 before, because the kit folder in Unreal is shared by every building. The pieces a 0.5.2 send made are replaced by the 0.5.3 send. Two buildings whose walls have the same shape share one piece.
- **The export assembly file, new.** An Unreal send writes `<Name>_assembly.json` (`schema/export-assembly.schema.json`, version 1) next to the other export files. It lists every mesh with its role, file, hash, slots and collision, every material and texture with a hash, and the building as components: shell meshes, part models placed as instances, library items, doors and windows, lights, a footprint line and the front door marker. Metres, Z up, in the building's frame. It is written by Plynth and read by the engine link, so you never edit it. The meshes and textures hashes are what lets a later send import only what changed.
- **Fewer meshes.** The Plynth-made parts of a building (columns, pergolas, awnings and the like) are written once for each distinct shape and placed as instances, in the `_parts.json` file (records with a `model` object). Each of them has simple collision as UCX meshes in the file: its own from the build, a box or a convex hull by kind, or none for a tiny prop or a door or window, which are walked through. The export report lists the meshes without collision under `budget.no_collision`. A plain FBX or glTF export is not changed.

## Plynth 0.5.2

Plynth 0.5.2 changes how the app looks and where its controls are. It does not change what the app does. The plan stays at format 13 and the project file at format 9, so a plan or project saved by 0.5.2 is the same as one from 0.5.1, and an older Plynth that opens plan 13 and project 9 opens it. Export options stay at version 5.

One file that Plynth keeps for you changes:

- **Settings file, version 7.** The settings file (`%APPDATA%\Plynth\settings.json`) belongs to your computer, not to a project. Version 7 adds where the app left its panels: the inspector tab and folded sections (`side_panel.tab` and `side_panel.folds`), the bottom panel (`bottom_panel`), the tool rail pin (`rail`) and whether Export is in its own window (`export_page`). A version 6 file reads with the defaults for these (the Selection tab, a closed bottom panel, an unpinned rail, Export on the main window) and is written as version 7 the next time Plynth saves its settings. Everything else in the file is kept. A file saved as version 7 is refused by 0.5.1 and older. To go back, delete the new keys and set `"version": 6`, or delete the file and let the setup check make a new one. Your projects and library are not affected either way.

## Plynth 0.5.0

Plynth 0.5.0 keeps the plan at format 13 and the project file at format 9. A plan or project saved by 0.5.0 is the same as one from 0.4.4, and an older Plynth that opens plan 13 and project 9 opens it.

Two files that Plynth keeps for you change:

- **Export options, version 5.** `export-options.json` gets the optional `plain` key with the file format (`fbx` or `glb`) and whether textures are inside the file. It is written only when it is not the default, so a project that never changed the format is the same as before apart from its version number. A version 4 file opens with the format `fbx` and the textures beside the file, and is written as version 5 the next time it changes, with the old copy kept in `backup/` as `export-options.v4.json`. A file saved as version 5 is refused by 0.4.4 and older. To go back, restore the copy in `backup/`.
- **Library export cache, version 2.** The saved exports of library assets (in the library's `cache` folder) are made again with the lighter export. The first Unreal send in 0.5.0 exports every library asset it needs once more, so it is slower. Old cache entries are not read. **File, Clean library cache** or `plynth library cache clean` removes saved work no building uses. Nothing in your library is changed.

Assets you imported before 0.5.0 keep the result they had. The new import fixes (instances in .blend files, better map names, 16 bit and EXR colour, more shaders) apply to assets imported or refreshed in 0.5.0. Import an asset again to get them.

Crash files in the `crashes` folder of the settings folder are new in 0.5.0 and are not part of a project.

## Plan format 13

Plynth 0.4.3 saves the plan as format 13. The project file stays at format 9.

Plan format 13 adds optional keys: floor voids (`voids`), ceiling fixture sets (`ceiling_fixtures`), a room's `false_ceiling` and `interior_style`, a wall's `half_timber` and log wall settings with the `log` wall kind, a roof's `covering`, `eave_lift`, `eave_curve` and `rafters`, and the plan's `interior_style`. All of them are written only when they are used, so a plan that uses none is the same as before apart from its version number. Nothing is added to an older plan when it is upgraded.

Format 12 plans open like any other older format. A project saved in plan format 13 does not open in Plynth 0.4.2 or older.

## Plan format 12 and project format 9

Plynth 0.4.2 saves the plan as format 12 and the project file as format 9.

Plan format 12 adds optional keys: library assets that replace a part (the `asset` keys and the curtain wall, lift, corner post and rubble assets), curtain walls and their grid, lifts in stair cores, corner windows, bay windows, the plan's `ruin` and its `surface_uvs` list for texture placement. All of them are written only when they are used, so a plan that uses none is the same as before apart from its version number. Nothing is added to an older plan when it is upgraded.

Project format 9 adds the optional `quality_target` and `look` keys, written only when they are used. It also changes one thing on upgrade: a game budget that still has the old automatic texture caps, 2048 for textures and 1024 for small items, gets full size for both, because full size is the default now. Any other caps were chosen by you and are kept. To get the old sizes back, set the caps again or pick a quality target.

Format 11 plans and format 8 projects open like any other older format. A project saved in plan format 12 or project format 9 does not open in Plynth 0.4.1 or older.

## Plan format 11

Plynth 0.4.0 saves the plan as format 11. It adds optional keys for the new parts: columns, the kind and beam of a wall, light wells, stairs marked down, awnings, pergolas (with their covering), bands, the surround of an opening, the plan's `frames` list, and the new door and window fills.

All of them are written only when they are used, so a plan that uses none is the same as before apart from its version number. Nothing is added to an older file when it is upgraded. Format 10 opens like any other older format. A project saved in format 11 does not open in Plynth 0.3.1 or older.

## Plan format 10

Plynth 0.3.1 saves the plan as format 10. It adds two optional lists:

- Stair cores: the plan's `stair_cores` list.
- Flats: each floor's `flats` list.

Both are written only when there is something in them, so a plan that uses neither is the same as before apart from its version number. Nothing is added to an older file when it is upgraded. Format 9 opens like any other older format. A project saved in format 10 does not open in Plynth 0.3.0 or older.

## Plan format 9 and project format 8

Plynth 0.3.0 saves the plan as format 9 and the project file as format 8. They add:

- Openings: how a door or window asset fits its opening, whether Plynth builds its own frame, casing and sill, and how deep the fill sits in the wall.
- Items: the look of an item, and railing assets.
- The project: the lighting, including the sun and sky.

An older project gets sensible defaults for all of these, so it looks as it did before until you change a setting. Formats 8 and 7 open and upgrade like any other older format. A project saved in format 9 does not open in Plynth 0.2.0 or older.

## A file from a newer Plynth

If a project was saved by a newer Plynth than the one you run, Plynth refuses to open it. It tells you to update Plynth. It changes nothing in the project, so you can open it later with a newer release.

## How we check

Every older file format is kept as a test file. Every build opens all of them and checks that they upgrade correctly.

## Going back to an older Plynth

1. Close Plynth.
2. Open the project's `backup/` folder.
3. Copy the backup files over the current ones, and remove the version part of the name. For example, copy `backup/plan.v7.json` to `plan.json` in the project folder.
4. Open the project with the older Plynth.

Keep a copy of the whole project folder before you do this.
