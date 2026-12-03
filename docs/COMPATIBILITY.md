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
