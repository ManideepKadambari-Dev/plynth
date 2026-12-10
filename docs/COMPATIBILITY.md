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

## Plynth 0.5.3

Plynth 0.5.3 saves plans at format 15 and keeps the project file at format 9. The steps from plan 13 and plan 14 change no data. Plan 14 adds an item's `tilt_x`, `tilt_y` and `on_ceiling`, and a light marker's `asset`. Plan 15 adds a room's `level_offset`, `ceiling_height`, `gallery_railing` and `gallery_railing_style`, a floor's `steps_at_doors`, `decals` and `shells`, an opening's `jali` and a wall's `lean` and `batter`. All of them are optional and written only when used. An older plan reads with every item upright and, by its wall, hung on a wall or on neither, and with every wall upright, every room at its floor's level and no decal, shell or jali screen. The first save backs up the old `plan.json` as `backup/plan.v13.json` or `backup/plan.v14.json`. A plan saved in format 15 is refused by 0.5.2 and older with `unsupported_version`.

An asset's `info.json` may have a new `light` key. Older Plynth versions refuse such an asset as a bad file; remove the key (or `plynth assets light <id> --none` before going back) to use it there.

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
