# Command line guide

Plynth can be driven from a terminal, a script or another program. Every command prints one JSON answer, so a program can read the result without parsing text meant for people.

This page covers every command: version and help; creating, reading, saving elsewhere and recovering a project; the scale, grid and default sizes; floors, floors below ground, stairs, outside steps and ramps, decks, roofs and dormers, points, walls (straight and curved), rounded corners, doors, windows and other openings, rooms, light markers and light strips; the site round the building (ground, paths, fences, boundary walls and gates) and the foundation band; placing furniture with `place` and `item`; finding walls and openings in the plan image with `detect`; trim and variations; building the project with `build`; saving pictures of the build with `render`; exporting with `export`, its groups, the modular kit and gameplay data; moving a project to another machine with `pack` and `unpack`; the edit session that keeps the app and the command line from overwriting each other; and the machine commands: `doctor`, `settings`, `library`, `assets`, `materials` and the integrations. The worked examples near the end show the right order for whole buildings.

The plan file is now at format version 8 and the project file at version 7. Older projects open and upgrade by themselves. See "File format version 8" and the sections after it below.

## Running a command

Two programs sit side by side in the Plynth folder.

| Program | What it is for |
|---|---|
| `plynth.com` | The one to use from a terminal. It waits for the command to finish, so the answer appears before the prompt comes back and the exit code is set. |
| `plynth.exe` | The app. It also runs commands, but a terminal does not wait for it, so the prompt can come back before the answer is printed. Use it from scripts that capture its output. |

Typing `plynth` in a terminal finds `plynth.com` first. The terminal inside Plynth is set up so `plynth` works there without any path.

The first word decides what happens:

- A command word (`version`, `help`, `project`, `scale`, `point`, `wall`, `opening`, `floor`, `room`, `place`, `item`, `detect`, `build`, `session`, `doctor`, `settings`, `library`, `overlaps`, `assets`, `light`, `light-strip`, `dormer`, `trim`, `variation`, `update`, `blender`) runs the command and prints the answer. No window opens.
- A project folder or an app option (`--image`, `--screenshot`, `--size`, `--terminal`), or no argument at all, opens the window. `plynth.com` starts the window and returns at once.
- Anything else prints an `unknown_command` answer and exits with code 2. For example `plynth bogus`.

To open a folder that is literally named after a command word, such as `project`, `room`, `opening`, `floor`, `place`, `item`, `detect` or `build`, write `.\project`, `.\room`, `.\opening`, `.\floor`, `.\place`, `.\item`, `.\detect` or `.\build`. Without the `.\` Plynth runs the command instead. `doctor`, `settings`, `library` and `assets` are new command words, and `blender` is one since 0.2.0, so a project folder with one of those names that worked before now needs the `.\` too. The same goes for `--project`: write `--project .\opening`.

### Which project a command works on

Like git, a command works on the project in the current folder. Add `--project <folder>` to use another one. It works on every command except `version`, `help`, `doctor`, `blender get`, `settings`, `update`, `library`, `assets`, `project recent`, `trim profiles`, `room presets`, `style list`, `style show` and `style remove`, which are about the machine and never open a project.

```
cd D:\Plans\MyApartment
plynth project info

plynth project info --project D:\Plans\MyApartment
```

## The answer

One JSON object on one line, then a line break, on standard output. Nothing is written to standard error. Add `--pretty` anywhere to indent the answer.

Success:

```json
{"ok":true,"command":"point add","result":{"id":"p3","floor":"f1","x":1.5,"y":2.0,"corner_radius":0.0,"corner_radius_used":0.0,"walls":[]}}
```

Failure:

```json
{"ok":false,"command":"wall add","error":{"code":"not_found","message":"There is no point p9."}}
```

- `ok` is true or false.
- `command` is the command that ran, such as `point add`. It is empty when the command could not be recognised.
- `result` holds the values on success. Every command's result is listed below.
- `error.code` is a short name a program can test. `error.message` is one plain sentence for a person.
- `error.where` is added only when a project file is damaged. It is a JSON pointer to the bad value, such as `/floors/0/walls/2/to`.

An answer can also have a top level `warnings` list next to `result`. See "Warnings" below. Paths in answers are absolute and use forward slashes. Lengths are in metres. The shape is described by `schema/cli-answer.schema.json`.

Help text from the command parser is never printed. `--help` or `-h` on any command gives the same answer as `help`.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | The command worked. |
| 1 | The command ran and refused, or failed. The answer has the error. |
| 2 | The command was not understood: unknown command, unknown option, missing option or a bad value for an option. The answer has the error. |

The app itself, when you give it `--screenshot`, uses its own codes. 0 means the picture was saved. 1 means the picture could not be saved. 2 means bad options. 3 means the picture was saved but the project or the image could not be loaded. 4 means the terminal shell could not start.

**If the command crashes.** `plynth` writes a crash file (a `.dmp` minidump and a `.txt` with the last log lines) into the `crashes` folder of the settings folder, `%APPDATA%\Plynth\crashes`, and prints one line on standard error: "Plynth closed unexpectedly. The crash file is <path>. Nothing was sent anywhere." The newest 10 crashes are kept. Nothing is uploaded. The line is not a JSON answer, so a script reads the exit code first.

**Stopping a command.** Ctrl+C or Ctrl+Break in the terminal asks the running command to stop. A long command (`build`, `export`, `render`, `pack`, `unpack`, `blender get`, the material imports) then answers `cancelled` with exit code 1, and keeps nothing it was making. `plynth` waits for that answer, so the terminal never loses it. A script that started a build in another terminal can stop it with `plynth build cancel`.

**Long commands and sessions.** While `build`, `export`, `pack` or `unpack` runs, it keeps an active edit session alive, so the session does not expire in the middle of a long build.

## Error codes

| Code | When |
|---|---|
| `bad_arguments` | A required option is missing, a value is not a number, or an option is unknown. Exit 2. |
| `unknown_command` | The command word is not one of the commands. Exit 2. |
| `invalid_value` | A number or name is out of range, for example a scale of 0. Also used when an opening does not fit its wall, a wall is bent too far, or a height would leave an opening sticking out. The message says what is wrong. |
| `not_found` | A floor, point, wall, room, opening or file does not exist, or there is no closed area at the position given to `room add`, or there is no wall at the position given to `opening add`. |
| `already_exists` | The thing to create is already there, for example `project new` in a folder that is not empty, a wall between two points that already have one, or a room where one already is. |
| `in_use` | Removing something would leave another item pointing at nothing, for example a wall that a room uses. Add `--cascade` to remove what depends on it as well (see `point remove`). Also used by `build` when another build of the same project is already running, and by `export` when a build or an export is running. |
| `not_a_project` | The folder has no `project.json`. |
| `cannot_read` | A file or folder could not be opened. |
| `cannot_write` | A file or folder could not be written. |
| `bad_file` | A project file is not valid or breaks the format rules. `error.where` says where. |
| `unsupported_version` | The file was written by a newer version of Plynth than this one. Older files are upgraded, not refused. |
| `image_error` | The plan image was refused: missing, empty, damaged, too large or not PNG, JPEG or BMP. `detect` also uses it when the image cannot be decoded or processed. |
| `locked` | The project is open in the app and no edit session is active, or the session ended. See "Working while the app is open". |
| `unsaved_changes` | The app has unsaved changes, so an edit session cannot begin. |
| `no_library` | No library folder is set, or the folder given is not a library. The message names `plynth library init`. |
| `blender_not_found` | No usable Blender: none is installed, the one asked for is missing, or it is older than 4.2. Install Blender from blender.org yourself, or run `plynth blender get --yes`, and then run `plynth doctor`. |
| `blender_failed` | Blender ran but the job failed, crashed or gave no result. The message says why, with the end of Blender's log when there is one. |
| `quality_failed` | `export` found a failed quality check and `--force` was not given. Exit 1. The report is still written. |
| `cancelled` | The job was stopped before it finished. Nothing is kept. |
| `database_error` | The catalog database could not be opened or written. `assets rescan` rebuilds it from the folders. |
| `graphics_unavailable` | `render` could not start the 3D view: there is no graphics device, the driver cannot run it, or the program was started without the app's 3D view. |
| `render_failed` | `render` started the 3D view but got no usable picture, for example only the background, the wrong size, or no picture within the time limit. The old picture is kept. |
| `update_not_installed` | `update` was asked in a copy that is not an installed release. Nothing is sent. |
| `update_not_available` | This installed copy has no public key built in, so it cannot check a signature. |
| `update_blocked` | `update` cannot install now. The message says what to close or finish. |
| `update_in_progress` | An update is being installed, so no command can run until it ends. |
| `signature_invalid` | A downloaded installer or its signature did not verify. Nothing was started. |
| `network_failed` | `update` could not reach GitHub, `blender get` could not reach blender.org, or the download failed. |
| `engine_not_found` | No running game engine editor answered, or the one that answered is not the one asked for, or it closed while the building was prepared. |
| `engine_failed` | The game engine editor ran the import and it failed. The message gives the editor's reason. |
| `checksum_failed` | A download did not match its published checksum, so it was deleted and not used. |
| `path_too_long` | `build` or `export` would write a file whose full path is over the 260 character Windows limit. Nothing is started. The message names the folder. Move the project to a shorter folder. |
| `engine_plugin_missing` | `link unreal send` or `sync` stopped before importing anything: the Unreal project does not have the Plynth Link plugin, has an older one, or Unreal has not loaded it yet. Install it with `link unreal plugin install` or from the export window, then restart Unreal and send again. |
| `internal_error` | Something unexpected went wrong inside Plynth. Exit 1. The message says what. |

`plynth help` lists the same codes under `error_codes`, each with `code`, `description` and `from` (`core` for codes the shared engine gives, `cli` for the three only the command line gives), and the exit codes under `exit_codes`. A script can read both lists instead of copying this table.

## Commands

### version

Shows the program version and the file format versions it reads and writes.

```
plynth version
```

```json
{"ok":true,"command":"version","result":{"version":"0.1.0","plan_format":8,"project_format":7}}
```

`plan_format` and `project_format` are the versions this program writes. It reads these and older ones.

### help

Lists every command with its options, every error code and every exit code. The lists are built from the real commands and codes, so they are always current.

```
plynth help
```

```json
{"ok":true,"command":"help","result":{"commands":[{"command":"project new","description":"Create a project in a new or empty folder, optionally with a plan image.","options":[{"name":"--image","value":"file","positional":false,"required":false,"description":"Plan image to use for the first floor (PNG, JPEG or BMP)."}]}],"error_codes":[{"code":"invalid_value","description":"A number or name is out of range or malformed.","from":"core"},{"code":"unknown_command","description":"The first words name no command. Run plynth help to list them.","from":"cli"}],"exit_codes":[{"code":0,"description":"The command worked. The answer has ok true."},{"code":1,"description":"The command ran and refused. The answer has the error code and the reason."},{"code":2,"description":"Unknown command or bad options. The answer has unknown_command or bad_arguments."}]}}
```

The example is shortened. The real answer lists every command and every error code.

Each option has `name`, `value` (what to type, such as `metres` or `id`), `positional`, `required` and `description`. `positional` is true for a value you write without a name, such as the id in `point move p3 --x 2 --y 1`. Options with `positional` false are written with their `--name`.

### project new

Creates a project in a new or empty folder, the same as the New project dialog of the app. The folder is made when it does not exist. A folder with anything in it, even one hidden file or an empty folder, is refused with `already_exists`: a folder that already holds a project, a folder with other files in it, or a file of that name. Nothing is changed then, so keep the plan image outside the new folder. The last part of the folder path must be a name Windows allows: no `\ / : * ? " < > |`, no dot or space at the end, and none of the names Windows keeps for itself (`CON`, `PRN`, `AUX`, `NUL`, `COM1` to `COM9`, `LPT1` to `LPT9`, also with an ending such as `nul.txt`). Such a name is `invalid_value`.

| Option | Meaning |
|---|---|
| `--project <folder>` | Where to create it: a new folder or an empty one. Default: the current folder. |
| `--image <file>` | Plan image for the first floor (PNG, JPEG or BMP). It is copied into the project's `plans` folder. |
| `--export single\|grouped` | Export mode. Default: `single`. |
| `--grid <metres>` | Grid size. Default: 0.5. |
| `--name <text>` | Project name. Default: the folder name. |
| `--no-agent-guide` | Do not write `AGENTS.md` into the project. |

```
plynth project new --project D:\Plans\MyApartment --image plan.png
```

```json
{"ok":true,"command":"project new","result":{"folder":"D:/Plans/MyApartment","name":"MyApartment","export_mode":"single","grid_size":0.5,"defaults":{"ceiling_height":3.0,"door_width":0.9,"door_height":2.1,"window_width":1.2,"window_height":1.2,"window_sill":0.9},"has_autosave":false,"plan":{"version":2,"pixels_per_metre":null,"floors":[{"id":"f1","name":"Floor 1","image":"plans/plan.png","image_found":true,"ceiling_height":3.0,"elevation":0.0,"ground":true,"below_ground":false,"points":0,"walls":0,"rooms":0,"openings":0}],"ground_floor":"f1"},"agent_guide":"written"}}
```

Without `--image` the floor has no image and `image` is `null`. Such a project needs no scale: draw in metres with `wall draw`, and the app shows the plan on a blank sheet at 100 pixels per metre. Only `detect` needs an image and a scale. `defaults` holds the default sizes, see `project set`.

`project new` also writes `AGENTS.md` into the project: the rules and the check loop for a tool that works on the project, see `agent-guide`. `agent_guide` says `written` or `skipped` (`--no-agent-guide`, or the master copy was not found, which adds a `not_found` warning). The project is made in every case.

### project info

Shows the settings and contents of a project. It changes nothing. The result is the same as for `project new`.

- `defaults` are the default sizes of new openings, of the ceiling of new floors, and the height of the centre of a new wall item such as a TV (`wall_item_centre`), in metres.
- `plan.version` is the format version of the plan file as it will be saved, always 3 here.
- `pixels_per_metre` is `null` until the scale is set.
- `image_found` says whether the image file the plan points at exists.
- `elevation`, `ground` and `below_ground` on each floor, and `plan.ground_floor`, are as for `floor list`.
- `has_autosave` says whether the app left a recovery copy in the project. The command line never reads, writes or removes it.

```
plynth project info
```

### project set

Changes the grid size, the export mode or the default sizes. Give at least one option. Options you leave out keep their value. Several options in one command run as one step: if one is refused, none is applied.

| Option | Meaning |
|---|---|
| `--grid <metres>` | Distance between grid lines. Above zero. |
| `--export single\|grouped` | The export mode. See below. |
| `--door-width <metres>` | Width of a new door and of a new plain opening. Default: 0.9. |
| `--door-height <metres>` | Height of a new door and of a new plain opening. Default: 2.1. |
| `--window-width <metres>` | Width of a new window. Default: 1.2. |
| `--window-height <metres>` | Height of a new window. Default: 1.2. |
| `--window-sill <metres>` | How far above the floor a new window starts. Default: 0.9. |
| `--new-floor-height <metres>` | Ceiling height of floors made from now on. Default: 3.0. It does not change floors that exist. Use `floor set` for those. |
| `--wall-item-centre <metres>` | Height of the middle of a wall item, such as a TV, when it is mounted without a height of its own. Default: 1.2. Above zero and below the ceiling height. |
| `--quality-target <id>` | What the exports are made for: `full` (the default), `pc_high`, `console` or `mobile`. See `quality targets`. It writes the texture caps and counts of that target into the game budget. |

```
plynth project set --door-height 2.0 --window-sill 0.8
```

```json
{"ok":true,"command":"project set","result":{"folder":"D:/Plans/MyApartment","name":"MyApartment","export_mode":"single","grid_size":0.5,"defaults":{"ceiling_height":3.0,"door_width":0.9,"door_height":2.0,"window_width":1.2,"window_height":1.2,"window_sill":0.8},"has_autosave":false,"plan":{"version":2,"pixels_per_metre":100.0,"floors":[{"id":"f1","name":"Floor 1","image":"plans/apartment-01.png","image_found":true,"ceiling_height":2.8,"elevation":0.0,"ground":true,"below_ground":false,"points":4,"walls":4,"rooms":1,"openings":3}],"ground_floor":"f1"}}}
```

The answer is the same as for `project info`. These sizes are what `opening add` uses when you leave out `--width`, `--height` or `--sill`. They are saved in `project.json` and are the same ones the app's Opening tool page shows.

The sizes must work together. A door can be at most as high as the ceiling, and a window's sill plus its height must be at most the ceiling height. A set that breaks this is refused with `invalid_value` and nothing is changed:

```
plynth project set --window-sill 2.5
```

```json
{"ok":false,"command":"project set","error":{"code":"invalid_value","message":"The window sill 2.50 m plus the window height 1.20 m is more than the ceiling height 3.00 m."}}
```

A grid of 0 or less is refused with `invalid_value`. The grid starts at the top left corner of the image. The app uses it for snapping, and so does `wall draw --grid`. The modular kit cuts walls on the same grid.

**Export mode.** `--export grouped` makes the project write one GLB for each group, and `--export single` goes back to one file. It can be changed at any time, and it can be combined with the other options. The answer shows `export_mode`. Changing the mode does not make the build out of date: `plan_fingerprint` leaves the export mode out, so `build --check` and the export's "Build is up to date" check give the same answer before and after.

```
plynth project set --export grouped
```

Group edits are kept in `export-options.json`, and switching the mode does not touch that file.

The wall item centre is checked against the ceiling height in the same way:

```
plynth project set --wall-item-centre 1.4
plynth project set --wall-item-centre 3.5
```

```json
{"ok":true,"command":"project set","result":{"folder":"D:/Plans/MyApartment","name":"MyApartment","export_mode":"single","grid_size":0.5,"defaults":{"ceiling_height":3.0,"door_width":0.9,"door_height":2.1,"window_width":1.2,"window_height":1.2,"window_sill":0.9,"wall_item_centre":1.4},"has_autosave":false,"plan":{"version":3,"pixels_per_metre":100.0,"floors":[{"id":"f1","name":"Floor 1","image":"plans/apartment-01.png","image_found":true,"ceiling_height":3.0,"elevation":0.0,"ground":true,"below_ground":false,"points":12,"walls":15,"rooms":4,"openings":8}],"ground_floor":"f1"}}}
{"ok":false,"command":"project set","error":{"code":"invalid_value","message":"The wall item centre 3.50 m must be below the ceiling height 3.00 m."}}
```

### project recent

Lists the projects the app opened or saved lately. These are the same projects the home screen shows. The list lives in the machine settings, so this command needs no project and takes no `--project`.

| Option | Meaning |
|---|---|
| `--remove <folder>` | Take this project folder off the list. The folder and its files are not touched. |

```
plynth project recent
```

```json
{"ok":true,"command":"project recent","result":{"projects":[{"path":"D:/Plans/MyApartment","name":"MyApartment","last_opened":"2026-11-20T18:30:00Z","exists":true}],"count":1}}
```

- Most recent first, at most 30.
- `exists` is false when the folder is gone. The entry stays until you remove it. Nothing is pruned by itself.
- The app adds a project when it opens or saves it. On the command line, `project new`, `project save-as`, `samples open` and `session begin` put the project at the top of the list. Other commands do not, so a script does not write the settings file on every edit. When the settings file cannot be written, the command still succeeds and the answer carries a warning.

```
plynth project recent --remove D:/Plans/OldFlat
```

```json
{"ok":true,"command":"project recent","result":{"removed":"D:/Plans/OldFlat","projects":[{"path":"D:/Plans/MyApartment","name":"MyApartment","last_opened":"2026-11-20T18:30:00Z","exists":true}],"count":1}}
```

A folder that is not on the list is refused with `not_found`.

### project save-as

Saves the project into another folder with its plan images, as File > Save as does. The first folder stays as it is, and later commands keep working on it unless you point them at the new one.

```
plynth project save-as D:\Plans\MyApartment-copy
```

The answer is the same as `project info` for the new folder, and the new folder goes to the top of the recent list. A relative folder is taken from the current folder. `already_exists` when the new folder already holds a project, `not_found` when a plan image is missing. Images the save could not find are listed as `image_missing` warnings.

### project recover

When the app stopped with unsaved changes, it leaves an autosave in the project folder, and `project info` reports `"has_autosave": true`. The app asks "Load" or "Keep mine" when it opens such a project. These are the same two choices:

```
plynth project recover
plynth project recover --discard
```

Without `--discard` the autosave becomes the saved project and is removed. With `--discard` only the autosave is removed. The answer is the same as `project info`, plus `recovered` and `discarded`. `not_found` when there is no autosave. It changes the project, so it follows the edit lock like every edit command.

### scale set

Sets how many image pixels make one metre.

| Option | Meaning |
|---|---|
| `--pixels-per-metre <number>` | Required. Above zero. |
| `--keep image\|metres` | What happens to points and walls that already exist when the scale changes. Default: `image`. |

```
plynth scale set --pixels-per-metre 100
```

```json
{"ok":true,"command":"scale set","result":{"pixels_per_metre":100.0,"moved_marks":false}}
```

**Keeping marks.** Points and walls are stored in metres. When the scale changes, one of two things can be true.

- `--keep image` (the default) keeps every mark on the same spot of the plan image. Point positions are multiplied by old scale over new scale, and so are curve and opening positions along a wall. Thickness, heights, widths and corner radius are real sizes, so they do not change. Use it when you fix a scale you got wrong.
- `--keep metres` leaves every number as it is. The marks move on the image. Use it when the metre values are right and only the scale of the picture was wrong.

Setting the first scale, or clearing it, moves nothing in either mode. `moved_marks` is true when marks were moved. Undo in the app brings everything back exactly.

### scale from-points

Works out the scale from two points on the plan image and a distance you know, then sets it. Positions are image pixels, with the origin at the top left corner.

| Option | Meaning |
|---|---|
| `--x1 <pixels>` `--y1 <pixels>` | Required. First point. |
| `--x2 <pixels>` `--y2 <pixels>` | Required. Second point. |
| `--distance <metres>` | Required. The real distance between the two points. Above zero. |
| `--keep image\|metres` | Same as for `scale set`. Default: `image`. |

```
plynth scale from-points --x1 100 --y1 100 --x2 600 --y2 100 --distance 5
```

```json
{"ok":true,"command":"scale from-points","result":{"pixels_per_metre":100.0,"pixel_distance":500.0,"distance":5.0,"moved_marks":false}}
```

Points less than a pixel apart are refused with `invalid_value`.

### point add

Adds a wall corner point to a floor. Coordinates are in metres. The origin is the top left corner of the plan image, x grows to the right and y grows downward.

| Option | Meaning |
|---|---|
| `--x <metres>` | Required. Position to the right. |
| `--y <metres>` | Required. Position down. |
| `--floor <id>` | Floor id. Default: the first floor. |
| `--corner-radius <metres>` | Corner rounding. Default: 0. See "Rounded corners" under `point set`. |

```
plynth point add --x 1.5 --y 2
```

```json
{"ok":true,"command":"point add","result":{"id":"p1","floor":"f1","x":1.5,"y":2.0,"corner_radius":0.0,"corner_radius_used":0.0,"walls":[]}}
```

Ids are a letter plus a number: `p1`, `p2` and so on. An id never changes once it is given.

Every answer that shows a point has the same shape (the "point entry"). `walls` lists the ids of the walls that end at the point. It is empty for a point with no wall. `corner_radius` is the radius you set. `corner_radius_used` is the radius that really applies: 0 when the corner is not rounded, and smaller than `corner_radius` when the walls are too short for it.

### point move

Moves a point. The id is written without a name.

| Option | Meaning |
|---|---|
| `<id>` | Required. The point to move. |
| `--x <metres>` `--y <metres>` | Required. The new position. |

```
plynth point move p6 --x 9 --y 8
```

```json
{"ok":true,"command":"point move","result":{"id":"p6","floor":"f1","x":9.0,"y":8.0,"corner_radius":0.0,"corner_radius_used":0.0,"walls":["w3","w6","w7"]}}
```

The walls that end at the point follow it. An unknown id gives `not_found` and changes nothing. A move that would bend a curved wall past a half circle, or make its radius smaller than half its thickness, is refused with `invalid_value`.

Moving a point can leave an opening hanging past the end of a shortened wall. The move is still allowed. `opening list` then reports the opening with `"fits":false`, and its `problems` count goes up. See "When an opening stops fitting".

`point move` only moves. To join a point onto another point or a wall, use `point join`.

### point join

Joins a point onto another point, or onto a place on a wall, the way dropping a dragged point there does in the app. The walls of the point then run to the other point, and the point itself is removed. On a wall, the wall is split at that place first. Everything is one change that can be undone as one step.

| Option | Meaning |
|---|---|
| `<id>` | Required. The point to join. It is removed. |
| `--to <id>` | The point to join it to. |
| `--wall <id>` `--offset <metres>` | Or a place on a wall: the wall and the distance from its `from` point. |
| `--no-merge` | Keep two straight walls that end up meeting end to end as two walls. By default they become one, as when dropping a point in the app. |

Give exactly one of `--to` and `--wall` with `--offset`, otherwise it is `bad_arguments`.

```
plynth point join p9 --to p3
```

```json
{"ok":true,"command":"point join","result":{"id":"p3","floor":"f1","x":5.0,"y":7.0,"corner_radius":0.0,"corner_radius_used":0.0,"walls":["w2","w3","w9"],"removed_point":"p9","new_rooms":[]}}
```

The answer is the point entry of the point the walls now run to, plus `removed_point`, `new_rooms` and `merged_wall`.

When the target is a point and exactly two walls end up meeting there, one of them the wall that was moved, in a straight line with the same thickness, height and materials (see `wall join`), they become one wall in the same step. `merged_wall` is its id and the answer is then its wall entry, because the target point is gone. Otherwise `merged_wall` is `null`.

- The joined walls take the thickness of the wall they join: the wall that was split, or the first wall of the other point. A curved wall that would then be bent too tightly for its thickness keeps its own.
- A joined wall that now cuts a room in two splits the room, as `wall draw` does. `new_rooms` lists the rooms made.
- A point joined to itself, to a point one of its walls already runs to, or to a wall that ends at it is `invalid_value`. When a wall of the point would then join the same two points as another wall, it is `already_exists`. A place covered by an opening is `in_use`. Nothing changes in each case.

### point set

Changes a point. Today that is its corner radius.

| Option | Meaning |
|---|---|
| `<id>` | Required. The point. |
| `--corner-radius <metres>` | Required. Zero or more. 0 removes the rounding. |

```
plynth point set p3 --corner-radius 1
```

```json
{"ok":true,"command":"point set","result":{"id":"p3","floor":"f1","x":5.0,"y":7.0,"corner_radius":1.0,"corner_radius_used":1.0,"walls":["w2","w3"]}}
```

**Rounded corners.** A corner is rounded with an arc that touches the centre lines of both walls. The arc starts a little way back from the point on each wall, so the walls get shorter at that end. A corner is rounded only when:

- exactly two walls end at the point, and
- both are straight, and
- they meet at an angle between 1 and 179 degrees.

At a point with one wall, three or more walls, or a curved wall, the radius is kept but has no effect: `corner_radius_used` is 0. If the walls are too short, the radius used is made smaller so the arc takes at most half of each wall. A negative radius is refused with `invalid_value`.

Rounding a corner moves the free part of the two walls, so an opening close to the corner may stop fitting. See "When an opening stops fitting".

### point remove

Removes a point.

| Option | Meaning |
|---|---|
| `<id>` | Required. The point to remove. |
| `--cascade` | Also remove what depends on the point. |

```
plynth point remove p6 --cascade
```

```json
{"ok":true,"command":"point remove","result":{"removed":{"items":[],"detached":[],"openings":["o1"],"rooms":["r1"],"walls":["w3","w6","w7"],"points":["p3","p6"]}}}
```

Without `--cascade`, a point that a wall uses is refused with `in_use`. With it, everything goes in one step: the openings on those walls, the walls at the point, the rooms that use those walls, and the end points of removed walls that are left with no wall. A point you placed on its own is only removed when you name it. The `removed` lists show what went. Every remove answer (`point remove`, `wall remove`, `opening remove`, `room remove` and `item remove`) has the same six lists, in this order: `items`, `detached`, `openings`, `rooms`, `walls`, `points`.

- `items` are furniture items that were removed.
- `detached` are wall items that were taken off a removed wall. They are not removed. They stay where they were, as floor items, with their height.

### point list

Lists the points of a floor.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |

```
plynth point list
```

```json
{"ok":true,"command":"point list","result":{"floor":"f1","points":[{"id":"p1","floor":"f1","x":1.0,"y":1.0,"corner_radius":0.0,"corner_radius_used":0.0,"walls":["w1","w4"]}]}}
```

The example shows one point. The real answer has all of them.

### wall add

Adds a straight wall between two existing points.

| Option | Meaning |
|---|---|
| `--from <id>` | Required. Id of the first point. |
| `--to <id>` | Required. Id of the second point. |
| `--thickness <metres>` | Default: 0.2. |
| `--height <metres>` | Default: the floor's ceiling height. The answer shows `null` when it is not set. |
| `--no-merge` | Keep the new wall separate. Without it, a wall that starts or ends at an existing point is merged with the wall that ends there when the two run in a straight line, have the same thickness, height and materials, and no third wall ends at that point. |

```
plynth wall add --from p1 --to p2 --thickness 0.3
```

```json
{"ok":true,"command":"wall add","result":{"id":"w1","floor":"f1","from":"p1","to":"p2","thickness":0.3,"height":null,"bulge":0.0,"length":4.0,"radius":null,"height_used":3.0,"rooms":[],"openings":[]}}
```

When walls are merged, the answer is the wall that remains (the older wall keeps its id) and `merged_walls` and `merged_points` list what was removed. A wall that bridges two such walls makes all three one wall. Merging is part of the same undo step, as in `wall join`.

A wall that names a point that does not exist is refused with `not_found`, and the project files are not touched. A second wall between the same two points is refused with `already_exists`. A new wall is always straight. Bend it afterwards with `wall set --bulge`.

Every answer that shows a wall has the same shape (the "wall entry"):

- `from` and `to` are the point ids. The wall's direction runs from `from` to `to`. This matters for sides, see "Left and right" below.
- `thickness` is in metres.
- `height` is the wall's own height, or `null` when it uses the ceiling height of its floor.
- `height_used` is the height that applies: the own height, or else the floor's ceiling height.
- `kind` and `beam` are only there for an open wall: `"open"` and the beam depth or null.
- `bulge` is how far the middle of the wall is bent away from the straight line, in metres. 0 is straight. See `wall set`.
- `length` is the length along the wall, along the curve when it is bent, in metres.
- `radius` is the radius of the arc, or `null` for a straight wall.
- `rooms` lists the ids of the rooms that use the wall.
- `openings` lists the ids of the openings on the wall.

### wall draw

Draws a wall between two places. A place is an existing point or a position in metres. Positions can snap to points and onto walls, the way clicks do in the app. When an end lands on the body of another wall, that wall is split there so the two walls meet at a shared point (a T junction). Everything is one change that can be undone as one step.

Give each end in one of two forms. Giving both forms, or neither, is `bad_arguments`.

| Option | Meaning |
|---|---|
| `--from <id>` or `--from-x <m>` `--from-y <m>` | The start: a point, or a position. |
| `--to <id>` or `--to-x <m>` `--to-y <m>` | The end: a point, or a position. |
| `--snap <metres>` | Snap radius. A position within this distance of a point snaps to the point, and one within it of a wall snaps onto the wall. Otherwise its x or y lines up with the x or y of a point within this distance (for the end, also of the start), so the wall comes out straight. Default: 0, which means the positions are used exactly. |
| `--grid` | Snap new positions to the project grid. Points, walls and lining up within the snap radius still win. A coordinate that lines up keeps that value; the other one goes to the grid. |
| `--thickness <metres>` | Default: the thickness of the wall the start joins (the wall it lands on, or the first wall of that point), else of the wall the end joins, else 0.2. Given, it is used as it is. |
| `--height <metres>` | Default: the floor's ceiling height. |
| `--floor <id>` | Default: the first floor. |
| `--no-merge` | Keep the new wall separate from a straight wall it continues. See `wall add`. |

```
plynth wall draw --from-x 4 --from-y 1 --to-x 4 --to-y 5 --snap 0.1 --thickness 0.3
```

```json
{"ok":true,"command":"wall draw","result":{"id":"w7","floor":"f1","from":"p5","to":"p6","thickness":0.3,"height":null,"bulge":0.0,"length":4.0,"radius":null,"height_used":3.0,"rooms":[],"openings":[],"new_points":["p5","p6"],"split_walls":["w1","w3"],"new_rooms":[]}}
```

The answer is a wall entry plus `new_points` (points that were created), `split_walls` (walls that were cut) and `new_rooms` (rooms made by splitting a room). In the example the new wall runs across a rectangle, so the top and bottom walls were split and the new wall joins them.

When the new wall runs through the inside of a room from one point of its outline to another, the room is split in two in the same step. The part with the larger area keeps the room's id. The other part is a new room with the same type and materials, and items and light markers standing in it move to it. A wall that touches a room at one point only, or runs outside it, does not split it. Undo makes it one room again.

To draw a closed loop, start each wall at the `to` point of the last one with `--from <id>`, and end the last wall on the first point with `--to <id>`.

### wall split

Cuts a wall in two at a distance from its start.

| Option | Meaning |
|---|---|
| `<id>` | Required. The wall to cut. |
| `--offset <metres>` | Required. Distance from the wall's `from` point. It must be inside the wall, not at an end. |

```
plynth wall split w5 --offset 1
```

```json
{"ok":true,"command":"wall split","result":{"point":{"id":"p7","floor":"f1","x":5.0,"y":1.0,"corner_radius":0.0,"corner_radius_used":0.0,"walls":["w5","w8"]},"walls":[{"id":"w5","floor":"f1","from":"p5","to":"p7","thickness":0.3,"height":null,"bulge":0.0,"length":1.0,"radius":null,"height_used":3.0,"rooms":[],"openings":[]},{"id":"w8","floor":"f1","from":"p7","to":"p2","thickness":0.3,"height":null,"bulge":0.0,"length":2.0,"radius":null,"height_used":3.0,"rooms":[],"openings":[]}]}}
```

The old wall keeps its id and runs to the new point. A new wall runs on to the old end. Rooms that used the wall get the new wall too, so they stay closed. Openings that were past the cut move to the new wall and keep their place.

A curved wall can be split. `--offset` is then measured along the curve. Both parts stay on the same circle, so they have the same radius and bend the same way, and the new point lies on the arc.

### wall join

Merges two straight walls that meet end to end into one wall with no seam. One undo step.

| Option | Meaning |
|---|---|
| `<id>` | Required. The wall that is kept. It runs the whole way and keeps its id. |
| `<other>` | Required. The wall merged into it. It is removed, and so is the point where the two met. |

```
plynth wall join w1 w2
```

```json
{"ok":true,"command":"wall join","result":{"id":"w1","floor":"f1","from":"p1","to":"p3","thickness":0.3,"height":null,"bulge":0.0,"length":8.0,"radius":null,"height_used":3.0,"rooms":[],"openings":[],"removed_wall":"w2","removed_point":"p2"}}
```

The answer is the wall entry of the merged wall plus `removed_wall` and `removed_point`.

- The walls must share one point, run in a straight line (within about one degree), be straight, and have the same thickness, the same height (both unset or equal) and the same inside and outside materials. No third wall may end at the shared point. Anything else is `invalid_value` and the message says which rule failed, for example that the inside materials differ. A wall that already joins the two far points is `already_exists`. An unknown wall is `not_found`. Nothing changes in each case.
- Openings, wall items, slat screens and cladding zones of the removed wall move onto the kept wall with their offsets moved along. When the removed wall was drawn the other way round, hinges, swings, depths and cladding sides are mirrored so they stay in the same place on the plan.
- A room that listed both walls lists the merged wall once.
- `point join` merges walls the same way when the joined point leaves two walls in a line. Use `--no-merge` to keep them apart.

### wall set

Changes a wall. Give at least one option. Options you leave out keep their value. Several options in one command run as one step: if one is refused, none is applied (`--thickness 0.3 --bulge 9` changes nothing).

| Option | Meaning |
|---|---|
| `<id>` | Required. The wall. |
| `--thickness <metres>` | New thickness. Above zero. |
| `--height <metres\|none>` | The wall's own height, or `none` to use the floor's ceiling height again. Above zero. |
| `--bulge <metres>` | Bend the wall. Positive bends it to the right, negative to the left. 0 makes it straight. |
| `--kind <solid, open, curtain or log>` | What the wall is built as. An open wall bounds rooms and carries the slab and roof but is not built. See Columns and open walls. `curtain` and `log` are described below. |
| `--beam <metres\|none>` | Depth of a beam along the top of an open wall, 0.05 to 2, or `none`. Only for an open wall, and not deeper than the wall is high. |

A wall's own height above the floor's ceiling height is built only where no floor above stands over the wall: on the top floor, past the edge of the floor above, or in a double height room. Elsewhere the build holds the wall to the floor's ceiling height, where the slab starts, and warns with `wall_above_storey` (the `object` is the wall). The plan keeps the height you set. Lower the wall, or make its room double height.

```
plynth wall set w3 --bulge 0.5
plynth wall set w1 --kind open --beam 0.3
```

```json
{"ok":true,"command":"wall set","result":{"id":"w3","floor":"f1","from":"p3","to":"p4","thickness":0.2,"height":null,"bulge":0.5,"length":4.16463727315669,"radius":4.25,"height_used":2.8,"rooms":["r1"],"openings":["o2"]}}
```

The answer is a wall entry.

**Bulge.** A bulge turns a straight wall into a true circular arc between the same two points. The number is how far the middle of the arc sits from the middle of the straight line, in metres. A wall 4 m long with a bulge of 0.5 bows out by half a metre and has a radius of 4.25 m. Its `length` is the length along the arc, 4.16 m, and that is the length openings are measured along.

- Positive bulge bends to the right of the wall's direction, negative to the left (see "Left and right").
- A bulge smaller than 0.001 m in either direction is stored as 0, a straight wall.
- The largest bulge is half the straight length, which is a half circle. A 4 m wall can bulge at most 2 m. Anything more is refused with `invalid_value`: "The bend is too large for this wall. The most is a half circle, a bend of 2.00 m."
- The radius must stay above half the thickness, so a very thick wall cannot be bent into a tight curve. This is checked when you bend a wall, change its thickness or move one of its points.

Bending a wall keeps the offsets of its openings. If the new length is shorter, an opening can end up past the free part. See "When an opening stops fitting".

**Height.** `--height 1.1` makes a half wall. `--height none` goes back to the ceiling height. A height that would leave an opening above the top of the wall is refused with `invalid_value`, and the message names the opening:

```json
{"ok":false,"command":"wall set","error":{"code":"invalid_value","message":"The opening o1 would reach above the wall, which would be 2.00 m high."}}
```

Remove or resize the opening first, or pick a larger height.

**Curtain walls.** `--kind curtain` builds the wall as a glass grid with mullions, a sill, a head and spandrels. These options belong to curtain walls and are kept when you change the kind back.

| Option | Meaning |
|---|---|
| `--mullion-spacing <metres>` | Distance between mullions, centre to centre, 0.3 to 6. Default 1.5. |
| `--transom-spacing <metres>` | Distance between transoms, 0.3 to 6, or 0 for none. Default 0. |
| `--mullion-width <metres>`, `--mullion-depth <metres>` | Width seen from the front, 0.01 to 0.5, and depth across the wall, 0.02 to 1. Defaults 0.05 and 0.15. |
| `--frame-material <id or none>`, `--glass-material <id or none>` | Library materials for the mullions, sill, head and spandrels, and for the glass. |
| `--mullion-asset <id or none>` | A library asset, modelled as an upright bar, in place of every mullion. |
| `--panel-asset <id or none>` | A library asset in place of the glass in every cell. |
| `--library <folder>` | The library the assets are checked in. |

```
plynth wall set w3 --kind curtain --mullion-spacing 1.2 --transom-spacing 1.5
plynth wall set w3 --glass-material tinted_glass --mullion-asset steel_bar
```

Plynth's mullions and glass are built whenever an asset is missing or cannot fit.

**Half-timber framing.** `--half-timber <pattern>` puts timber posts, rails and braces on one face of a solid wall, as on a Tudor house. Posts stand at the ends of the wall, at the sides of every door and window, and at most the spacing apart. Rails run along the bottom, the top and the sill and head lines. The pattern fills the bays between them. The members stop round every opening. `wall finishes` lists the patterns.

| Option | Meaning |
|---|---|
| `--half-timber <pattern or none>` | `panels` (posts and rails only), `braced` (one diagonal in each bay, leaning one way and then the other), `close_studding` (upright studs close together) or `cross` (both diagonals). `none` removes the framing and takes no other timber option. |
| `--timber-side <left, right or outside>` | The face the framing is on. `outside` is the face that looks into no room. Default `outside`. |
| `--timber-spacing <metres>` | The most distance between posts, centre to centre, 0.3 to 6. Default 1.2. |
| `--timber-width <metres>` | Width of the posts, rails and braces seen from the front, 0.05 to 0.5, at most half the spacing. Default 0.2. |
| `--timber-depth <metres>` | How far the members stand out from the face, 0 (flush) to 0.2. Default 0.03. |
| `--timber-material <id or none>` | A library material for the members. Without one, a neutral dark timber look is used. |
| `--timber-asset <id or none>` | A library asset in place of the members of each bay. Role `bay` in `part roles`. |

```
plynth wall set w1 --half-timber braced --timber-spacing 1.0
plynth wall set w1 --timber-material dark_oak --timber-depth 0
plynth wall set w1 --half-timber none
```

```json
{"ok":true,"command":"wall set","result":{"id":"w1","floor":"f1","from":"p1","to":"p2","thickness":0.25,"height":null,"bulge":0.0,"length":6.0,"radius":null,"height_used":3.0,"half_timber":{"pattern":"braced","side":null,"spacing":1.0,"member_width":0.2,"depth":0.03,"bottom":0.0,"top":null,"material":null,"asset":null},"rooms":["r1"],"openings":["o1"]}}
```

`half_timber` is in the entry of every wall that has framing. `side` is `null` for the outside face. `bottom` and `top` are where the framing starts and stops above the floor, `top` `null` for the top of the wall. A timber option other than `--half-timber` on a wall with no framing yet is `bad_arguments`: give a pattern first. An unknown pattern is `bad_arguments`, and the message lists the patterns.

`build` leaves the framing out with a warning when the wall is not a solid wall (`half_timber_not_solid`) or is too short or too low for two members (`half_timber_too_small`). A pattern this machine does not know builds only the posts and rails (`half_timber_pattern_missing`).

**Log walls.** `--kind log` builds the wall from stacked logs that cross at the corners, as on a log cabin. The log size becomes the wall's thickness. Openings are cut course by course, and doors and windows go in as on any wall. `wall finishes` lists the profiles and notches.

| Option | Meaning |
|---|---|
| `--log-profile <id>` | The section of the logs: `round`, `square` or `d_shaped` (flat inside, round outside). Default `round`. |
| `--log-size <metres>` | The log diameter or side, 0.1 to 0.6. It is also the wall's thickness. Default 0.25. |
| `--log-overhang <metres>` | How far the logs stick out past a corner where they cross, 0 to 1. Default 0.3. |
| `--log-notch <id>` | How logs meet at a corner: `saddle` (they cross and stick out), `dovetail` (they lock and end flush) or `butt` (one wall runs through, the other stops against it). Default `saddle`. |
| `--log-material <id or none>` | A library material for the logs. Without one, a neutral wood look is used. |
| `--log-corner-asset <id or none>` | A library asset over each corner where the logs cross. Role `corner` in `part roles`. |

```
plynth wall set w1 --kind log --log-profile d_shaped --log-size 0.3
plynth wall set w1 --log-notch dovetail --log-material pine_logs
```

```json
{"ok":true,"command":"wall set","result":{"id":"w1","floor":"f1","from":"p1","to":"p2","thickness":0.3,"height":null,"bulge":0.0,"length":6.0,"radius":null,"height_used":3.0,"kind":"log","beam":null,"log":{"profile":"d_shaped","size":0.3,"overhang":0.3,"notch":"saddle","material":null,"corner_asset":null},"rooms":["r1"],"openings":[]}}
```

`log` is in the entry of every log wall. On a wall of another kind the log options are `bad_arguments` ("The log options need a log wall: add --kind log."). An unknown profile or notch is `bad_arguments`, and the message lists the ones there are. Changing the kind back to `solid` keeps the thickness the logs gave the wall. A profile this machine does not know builds round logs (`log_profile_missing`), and an unknown notch lets the logs cross (`log_notch_missing`).

Plynth's framing and log corners are built whenever the asset is missing or cannot fit.

### wall remove

Removes a wall.

| Option | Meaning |
|---|---|
| `<id>` | Required. The wall. |
| `--cascade` | Also remove what depends on it. |

```
plynth wall remove w6 --cascade
```

```json
{"ok":true,"command":"wall remove","result":{"removed":{"items":[],"detached":["i4"],"openings":["o3"],"rooms":["r5"],"walls":["w6"],"points":[]}}}
```

Without `--cascade`, a wall that a room, an opening or a wall item uses is refused with `in_use`. With it, the openings on the wall go as well, then the rooms that use the wall, and so do end points that are left with no wall. Items hanging on the wall are not removed. They are listed in `detached` and stay in place.

### wall list

Lists the walls of a floor, with `--floor <id>` (default: the first floor).

```
plynth wall list
```

```json
{"ok":true,"command":"wall list","result":{"floor":"f1","walls":[{"id":"w1","floor":"f1","from":"p1","to":"p5","thickness":0.25,"height":null,"bulge":0.0,"length":3.0,"radius":null,"height_used":3.0,"rooms":[],"openings":[]}]}}
```

### wall finishes

Lists the half-timber patterns, log profiles and log notches that `wall set` takes. It needs no project.

```
plynth wall finishes
```

```json
{"ok":true,"command":"wall finishes","result":{"half_timber_patterns":[{"id":"panels","name":"Square panels"},{"id":"braced","name":"Braced"},{"id":"close_studding","name":"Close studding"},{"id":"cross","name":"Cross"}],"log_profiles":[{"id":"round","name":"Round"},{"id":"square","name":"Square"},{"id":"d_shaped","name":"D-shaped"}],"log_notches":[{"id":"saddle","name":"Saddle"},{"id":"dovetail","name":"Dovetail"},{"id":"butt","name":"Butt"}]}}
```

### floor list

Lists the floors of the project, lowest first. It needs no `--floor` option.

```
plynth floor list
```

```json
{"ok":true,"command":"floor list","result":{"ground_floor":"f1","floors":[{"id":"f1","name":"Floor 1","image":"plans/ground.png","ceiling_height":3.0,"slab_thickness":0.2,"image_offset":{"x":0.0,"y":0.0},"elevation":0.0,"ground":true,"below_ground":false,"rise":3.2,"stairs":["s1"],"roof_sections":1},{"id":"f2","name":"Upper floor","image":"plans/upper.png","ceiling_height":3.0,"slab_thickness":0.2,"image_offset":{"x":0.0,"y":0.0},"elevation":3.2,"ground":false,"below_ground":false,"rise":3.2,"stairs":[],"roof_sections":1}]}}
```

| Field | Meaning |
|---|---|
| `image` | The plan image, or `null` for a floor with none. |
| `ceiling_height`, `slab_thickness` | In metres. The slab is the thick floor above the ceiling of this floor. |
| `image_offset` | Where the plan image sits on the plan, in metres. See `floor set`. |
| `elevation` | The level of the floor, measured from the ground floor at 0: the level below, plus that floor's ceiling height, plus its slab. A floor below ground has a level below 0. |
| `ground` | `true` for the floor at ground level. See `floor ground`. |
| `below_ground` | `true` for a floor listed before the ground floor, so its level is below 0. |
| `rise` | Ceiling height plus slab. The distance from this floor's level to the next floor's level. |
| `stairs` | The ids of the stairs that start on this floor. |
| `roof_sections` | How many roof sections the floor has now. 0 when it is fully covered by the floor above. |

`ground_floor` is the id of the floor at ground level. Every other command that takes `--floor` uses the ids from this list. The floor entry is the answer of `floor add` and `floor set` too.

### floor add

Adds an empty floor. By default it goes on top of the others. It gets the next free id, such as `f2`.

| Option | Meaning |
|---|---|
| `--name <text>` | Default: "Floor N", N being the number of floors after adding, or the next number above it that no floor has as its name. After `floor remove` a new floor never repeats a name. The app's Add floor picks the same name. |
| `--ceiling-height <metres>` | Default: the project's new floor height. |
| `--slab-thickness <metres>` | From 0.05 to 1. Default 0.2. |
| `--image <file>` | A plan image for the floor (PNG, JPEG or BMP). A file from outside the project is copied into `plans/` when the project is saved. |
| `--below <floor id>` | Put the new floor right below that floor instead of on top. |

```
plynth floor add --name "Upper floor" --image samples\plans\house-01-upper.png
```

```json
{"ok":true,"command":"floor add","result":{"id":"f2","name":"Upper floor","image":"plans/house-01-upper.png","ceiling_height":3.0,"slab_thickness":0.2,"image_offset":{"x":0.0,"y":0.0},"elevation":3.2,"ground":false,"below_ground":false,"rise":3.2,"stairs":[],"roof_sections":0}}
```

Refusals, with nothing changed: `not_found` for an unknown `--below` floor, `invalid_value` for a ceiling height of 0 or less or a slab outside 0.05 to 1, `image_error` for an image that is missing or cannot be read.

### floor set

Changes the name, the heights, the plan image or the image offset of a floor, all in one undo step. Give at least one option.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |
| `--name <text>` | A new name. |
| `--ceiling-height <metres>` | Above zero. Walls without their own height follow it. |
| `--slab-thickness <metres>` | From 0.05 to 1. |
| `--image <file or none>` | Set the plan image, or clear it with `none`. |
| `--image-offset <x,y>` | Move the plan image to this offset, in metres. The floor's marks (points, walls, rooms, openings, items and stairs) move with it. |
| `--keep-marks` | With `--image-offset`, leave the marks where they are and move only the image. |

```
plynth floor set --floor f2 --image-offset 0.15,-0.05
plynth floor set --floor f2 --slab-thickness 0.3
```

The scale is one for the whole plan, so `--image-offset` is how you line the image of an upper floor up with the floor below. A point at (2, 2) on a floor whose offset goes from (0, 0) to (1, 0) ends up at (3, 2). Detection on a floor with an offset puts its proposals in the right place, by adding the offset.

A ceiling height that would leave an opening above the top of a wall is refused with `invalid_value`. The message names the first opening that would not fit, and nothing is changed:

```json
{"ok":false,"command":"floor set","error":{"code":"invalid_value","message":"The opening o1 would reach above the wall w2, which would be 2.00 m high."}}
```

A wall that has its own height is not affected by the ceiling height. To change the height for new floors, use `project set --new-floor-height`. Other refusals: `not_found` for an unknown floor, `bad_arguments` (exit code 2) for no option at all or an offset that is not two numbers.

### floor copy

Copies everything on a floor onto other floors at the same positions: points, walls with their cladding, rooms, openings, items, stairs, lights, decks, railings, canopies, dormers, light strips, slat screens, its roof section settings, and its ceiling height, slab thickness, plan image and image offset. Every copy gets fresh ids, and the copies refer to each other, not to the source. It is one undo step. Use it to make the floors of an apartment block from one drawn floor.

| Option | Meaning |
|---|---|
| `--from <id>` | The floor to copy. Default: the first floor. |
| `--count <N>` | Add N new floors right above the source, each a copy. They get the next free "Floor N" names. From 1 to 100. |
| `--to <ids>` | Copy onto these existing floors too, ids separated by commas. Their id and name stay, what is on them is replaced. |
| `--replace` | Needed when a floor given with `--to` already has things on it. Without it the command refuses and changes nothing. |

Give `--count`, `--to` or both.

```
plynth floor copy --from f1 --count 4
plynth floor copy --from f1 --to f3,f4 --replace
```

```json
{"ok":true,"command":"floor copy","result":{"from":"f1","floors":[{"id":"f3","name":"Floor 3","image":null,"ceiling_height":3.0,"slab_thickness":0.2,"image_offset":{"x":0.0,"y":0.0},"elevation":3.2,"ground":false,"below_ground":false,"rise":3.2,"stairs":["s2"],"roof_sections":0}],"skipped_stairs":[]}}
```

A stair that climbs to the next floor is not copied onto the top floor, because it would lead nowhere. It is listed in `skipped_stairs` with its floor, the id of the stair on the source and the reason, and a light strip along it is left off too. Outside steps (stairs with a rise) are always copied. A copied stair that names a top floor (`stair add --to-floor`) keeps it only when that floor is above the floor it was copied to. Otherwise the stair is copied with no top floor and listed in `skipped_stairs` with `"to_floor_cleared": true`. Flats are copied with new ids, pointing at the copied rooms and front door. Stair cores belong to the whole plan, so they are not copied. The ground floor setting and the floors that are not named stay as they are.

Refusals, with nothing changed: `not_found` for an unknown floor, `invalid_value` for a floor that is the source or listed twice, a floor with things on it and no `--replace`, or more than 100 new floors, `bad_arguments` (exit code 2) when neither `--count` nor `--to` is given.

### floor remove

Removes a floor with everything on it: its walls, rooms, openings, items, stairs and roof settings. Because that cannot be recovered by this command, `--yes` is required.

```
plynth floor remove f2 --yes
```

```json
{"ok":true,"command":"floor remove","result":{"removed":"f2","stairs_without_floor":["s1"]}}
```

`stairs_without_floor` lists the stairs on the floor below that now have no floor above them. They stay in the plan, and `stair list` and `build` report them as `stair_no_floor_above`. Remove them with `stair remove`, or add a floor on top again. The only floor of a project is refused with `invalid_value`. Without `--yes` the answer is `bad_arguments`.

### floor ground

Sets which floor is at ground level. The floors listed before it in `floor list` sit below ground, one floor rise each, so a basement is made by adding a floor with `floor add --below` and then naming the floor above it here. Every floor keeps its heights. Only the levels move, all by the same amount. `none` puts the lowest floor at ground level again, as in a new project.

| Option | Meaning |
|---|---|
| `<floor id>` | Required. The floor at ground level, or `none` for the lowest floor. |

```
plynth floor add --below f1 --name Basement --ceiling-height 2.6
plynth floor ground f1
```

```json
{"ok":true,"command":"floor ground","result":{"ground_floor":"f1","floors":[{"id":"f2","name":"Basement","image":null,"ceiling_height":2.6,"slab_thickness":0.2,"image_offset":{"x":0.0,"y":0.0},"elevation":-2.8,"ground":false,"below_ground":true,"rise":2.8,"stairs":[],"roof_sections":0},{"id":"f1","name":"Floor 1","image":"plans/ground.png","ceiling_height":3.0,"slab_thickness":0.2,"image_offset":{"x":0.0,"y":0.0},"elevation":0.0,"ground":true,"below_ground":false,"rise":3.2,"stairs":[],"roof_sections":1}]}}
```

The answer is the same as `floor list`. The build cuts the ground round every floor below ground and leaves a courtyard inside its walls open as a light well. A floor below ground with no walls gets the `below_ground_no_walls` warning in `build`, since nothing holds back the ground round it. A stair or ramp from a floor below ground up to the ground floor may stand outside its floor's walls, in the cut: it gets no `stair_outside_floor`, and no `stair_arrival_outside_room` when it arrives outside the ground floor. Removing the ground floor with `floor remove` puts the lowest floor at ground level again.

Refusals, with nothing changed: `not_found` for an unknown floor, `bad_arguments` when no floor id is given.

### Floor voids

A floor void is a hole through a floor, for a double height room or an atrium. You draw it on the upper floor: it opens that floor and the ceiling and slab below it, so the room below rises through two storeys. With `--to-floor` it runs on up through every floor to that one. A guard rail stands along its free edges on every floor it opens, never along a wall. The hole itself is part of the shell. The rail's posts and panels can each be swapped for a library asset (roles `post` and `panel` in `part roles`), with Plynth's rail as the fallback.

### void add

Adds a void.

| Option | Meaning |
|---|---|
| `--floor <id>` | Required. The floor the void opens: the upper floor of a double height room. Not the lowest floor. |
| `--rect <x,y,width,depth>` | The edge of the hole as a rectangle on the plan, in metres. |
| `--outline <x,y> <x,y> ...` | The edge of the hole as a polygon, at least three points. Give `--rect` or `--outline`, not both. |
| `--to-floor <id or none>` | The highest floor the void runs up through, for an atrium. `none` for this floor only. Default `none`. |
| `--railing <on or off>` | The guard rail. Default `on`. |
| `--railing-style <id>` | A railing style, see `railing styles`. Default `glass`. |
| `--railing-height <metres>` | 0.3 to 3, and within the style's own range. Default 1. |
| `--railing-material <id or none>`, `--glass-material <id or none>` | Library materials for the posts, rails and shoe, and for glass panels. `none` uses the project's railing and glass defaults. |
| `--post-asset <id or none>`, `--panel-asset <id or none>` | A library asset at every post place, and in each gap between posts. |
| `--library <folder>` | The library the materials and assets are checked in. |

```
plynth void add --floor f2 --rect 2,2,4,3
plynth void add --floor f2 --outline 1,1 6,1 6,5 1,5 --to-floor f4 --railing-style flat_bars
```

```json
{"ok":true,"command":"void add","result":{"id":"vd1","floor":"f2","outline":[[2.0,2.0],[6.0,2.0],[6.0,5.0],[2.0,5.0]],"to_floor":null,"railing":true,"railing_style":"glass","railing_height":1.0,"railing_material":null,"glass_material":null,"post_asset":null,"panel_asset":null,"problems":[]}}
```

| Field | Meaning |
|---|---|
| `id` | The void's id, `vd1`, `vd2` and so on. |
| `outline` | The edge of the hole on the plan. |
| `to_floor` | The highest floor it opens, or `null` for its own floor only. |
| `post_asset`, `panel_asset` | The asset on each role, with its `id`, `size`, `materials` and `hidden_parts`, or `null`. |
| `problems` | What the build would report for this void. Each has `code`, `severity` and `message`. |

Refusals, with nothing changed:

| Code | When |
|---|---|
| `invalid_value` | The outline has fewer than three points, encloses 0.01 square metres or less, crosses itself or reaches outside the rooms and walls of the floor. The floor is the lowest floor ("Floor 1 is the lowest floor, so a void there has nothing below it to open into. Draw it on the floor above."). `--to-floor` is not above the floor. An unknown railing style, or a height the style cannot be built at. |
| `not_found` | An unknown floor, material or asset. |
| `bad_arguments` | No outline, both `--rect` and `--outline`, or a point that is not two numbers. Exit code 2. |

**Void problem codes.** They appear in `problems` and in the build report.

| Code | Severity | Meaning |
|---|---|---|
| `void_outline_invalid` | error | The outline crosses itself or has no area. The void is left out. |
| `void_on_lowest_floor` | warning | The void is on the lowest floor, with nothing below to open into. It is left out. |
| `void_floor_missing` | warning | `to_floor` is not a floor above, so the void opens its own floor only. |
| `void_railing_style_unknown` | warning | The railing style is not registered, so glass rails are built. |

### void set

Changes a void as one step. Give its id and at least one option of `void add`, except `--floor`. What you leave out stays.

```
plynth void set vd1 --to-floor f3
plynth void set vd1 --railing off
plynth void set vd1 --post-asset steel_post --panel-asset none
```

The answer is the void entry, as for `void add`. An unknown id is `not_found`.

### void remove

Removes a void, so the floors it opened are whole again.

```
plynth void remove vd1
```

```json
{"ok":true,"command":"void remove","result":{"removed":"vd1"}}
```

### void list

Lists the voids of every floor with their values and problems. `--floor <id>` lists the voids drawn on one floor.

```
plynth void list
plynth void list --floor f2
```

```json
{"ok":true,"command":"void list","result":{"voids":[{"id":"vd1","floor":"f2","outline":[[2.0,2.0],[6.0,2.0],[6.0,5.0],[2.0,5.0]],"to_floor":"f3","railing":true,"railing_style":"glass","railing_height":1.0,"railing_material":null,"glass_material":null,"post_asset":null,"panel_asset":null,"problems":[]}]}}
```

### Shape fields of plan 15

Plan format 15 (0.5.3) carries the data of five shapes: split levels, jali screens, leaning walls, shell buildings and decals. The commands below set and clear it. A plan that uses none of them is saved as before and builds as before, and each value is written to the file only when it is not at its default. The same values are set from the app. Split levels (`room level`, `room ceiling`, `floor steps`), jali screens and decals are built (see "Split levels" below, `opening jali` and `decal add`); for the other shapes these commands only store the values until their own feature builds them.

### room level

Puts a room's floor above or below the level of its floor, in metres from -3 to 3, for a split level. Its walls, ceiling, doors, stairs and items follow in the build (see "Split levels" below). An offset of 0 puts the room back and removes the key from the plan.

| Option | Meaning |
|---|---|
| `<id>` | Required. The room. |
| `--offset <metres>` | Required. Positive is above the floor's level, negative below. |

```
plynth room level r1 --offset 0.45
plynth room level r1 --offset 0
```

```json
{"ok":true,"command":"room level","result":{"id":"r1","floor":"f1","type":"living","type_name":"Living room","walls":["w1","w2","w3","w4"],"closed":true,"area":14.44,"label":{"x":3.0,"y":5.0},"level_offset":0.45}}
```

The answer is the room entry, as for `room list`, with `level_offset`. `room list` shows `level_offset` for a room that has one. Refusals, with nothing changed: `invalid_value` for an offset outside -3 to 3, `not_found` for an unknown room, `bad_arguments` (exit code 2) when `--offset` is missing.

### room ceiling

Gives a room its own ceiling height in metres, for a taller or lower room than its floor's. It must be from half to three times the floor's ceiling height and at most 30. `--height none` goes back to the floor's height and removes the key from the plan. The build of split levels uses it. A ceiling above the floor's ceiling height makes the room double height when there is a floor above: see `room gallery` and `room double-height` below.

| Option | Meaning |
|---|---|
| `<id>` | Required. The room. |
| `--height <metres or none>` | Required. |

```
plynth room ceiling r1 --height 4.5
plynth room ceiling r1 --height none
```

The answer is the room entry, as for `room level`, with `ceiling_height` (a number, or `null`), `gallery_railing`, `gallery_railing_style` and `double_height`. For a double height room it also has `ceiling` (the ceiling as built, above the floor's level), `storey`, `upper_floor` and `raised_walls`. `room list` shows `ceiling_height` for a room that has one. Refusals: `invalid_value` outside the range, `not_found` for an unknown room, `bad_arguments` when `--height` is missing or not a number or `none`.

### room gallery

Sets the guard rail round the opening that a double height room makes in the floor above. What you leave out stays.

| Option | Meaning |
|---|---|
| `<id>` | Required. The room. |
| `--railing <on or off>` | A rail round the opening. Default: on. |
| `--style <id or none>` | The railing style (`plynth railing styles` lists them). `none` goes back to glass. |

```
plynth room gallery r1 --railing off
plynth room gallery r1 --style posts_rails
```

The answer is the room entry as for `room ceiling`. The plan keeps `gallery_railing` (written only when false) and `gallery_railing_style` (written only when set). Refusals: `invalid_value` for a railing style that does not exist, `not_found` for an unknown room, `bad_arguments` when both options are missing.

### room double-height

Lists the double height rooms as the build makes them, and the problems of the floors above them. A room is double height when its ceiling is above its floor's ceiling height and there is a floor above.

| Option | Meaning |
|---|---|
| `--floor <id>` | Only the rooms of this floor. |

```
plynth room double-height
plynth room double-height --floor f1
```

```json
{"ok":true,"command":"room double-height","result":{"rooms":[{"room":"r1","floor":"f1","upper_floor":"f2","ceiling":6.2,"storey":3.0,"gallery_railing":true,"gallery_railing_style":"glass","raised_walls":["w1","w2","w3","w4"]}],"problems":[]}}
```

`ceiling` is above the floor's level. `raised_walls` are the walls built up to the ceiling: those the floor above does not stand over and that no low room shares. `problems` are the `room_over_double_height`, `item_over_double_height` and `wall_over_double_height` warnings, each with its `floor`, `object` and `message`. `not_found` for an unknown floor.

**Double height rooms.** A room whose `ceiling_height` takes its ceiling above the floor's ceiling height is double height when a floor above exists. No other value is needed. In metres above the floor's level:

- The ceiling has to reach past the slab above (the floor's ceiling height plus its slab thickness), else it is held to the floor's ceiling height (`room_ceiling_in_slab`). It stops at the ceiling of the floor above (`room_ceiling_too_tall`). On the top floor it is held to the floor's ceiling height.
- The floor above is cut over the room's floor area: its floor, its own ceiling over the opening and the slab between. The room's ceiling is the real ceiling. The opening is a floor void on the upper floor with the id `dh_<room id>`, made by the build only and never saved; its rail is the part `void_railing` with that id.
- The walls of the room that no wall of the floor above stands over are built up to the ceiling, except a wall shared with a room that is not double height: the slab edge and the rail stand over that one. The kit lists the raised walls as pieces of their own height.
- The rail runs along the free edges of the opening, not along a wall. Turn it off with `room gallery --railing off`. It can be swapped for a library asset like any floor void rail.
- A ceiling light of the room and a ceiling item hang from the real ceiling. A sunken double height room counts its ceiling from its own floor.

| Code | Severity | Meaning |
|---|---|---|
| `room_ceiling_in_slab` | warning | The room's ceiling is above the floor's ceiling height but inside the slab above, so it stops at the floor's ceiling height. |
| `room_over_double_height` | warning | A room of the floor above reaches over the opening, so part of its floor is cut away. The `floor` is the upper floor. |
| `item_over_double_height` | warning | An item of the floor above stands in the opening, where there is no floor. |
| `wall_over_double_height` | warning | A wall of the floor above runs through the opening. |

### floor steps

Says whether doors between rooms at different levels of a floor get steps. They do by default. `floor list` shows `steps_at_doors: false` for a floor where they are off.

| Option | Meaning |
|---|---|
| `--at-doors <on or off>` | Required. |
| `--floor <id>` | The floor. Default: the first floor. |

```
plynth floor steps --at-doors off
plynth floor steps --floor f2 --at-doors on
```

```json
{"ok":true,"command":"floor steps","result":{"floor":"f1","steps_at_doors":false}}
```

`not_found` for an unknown floor.

**Split levels.** A plan with no room level builds exactly as before. With one, the build follows these rules, in metres above the floor's level:

- A room's floor is at its `level_offset`. Its ceiling is the floor's ceiling height, or `ceiling_height` above the room's own floor when the room has one. Above the floor's ceiling height it makes a double height room (below); on a floor with no floor above it is held to the floor's ceiling height. A level that would leave less than 2 m of headroom is lowered. The build job lists `floor_z` and `ceiling_z` for every built room.
- Every wall of the floor goes down to the lowest room floor, so the drop between two levels is closed. The wall solids of the build job carry `bottom` (0 or less, left out at 0).
- An opening stands at the higher of the two levels it joins, 0 for a side with no room, and its `sill` in the build job is the plan's sill plus that level. The plan's own `sill` is not changed.
- A door or plain opening at floor level between two levels gets steps on the lower side when `floor steps --at-doors` is on (the default): risers of at most 0.19 m and treads 0.28 m deep, one object `<floor>_<opening>_Steps` of kind `level_step` in the stair material. More than 0.9 m of difference gets no steps.
- The steps can be swapped for a library asset: `part roles <opening id>` lists the role `level_step` for an opening that joins two levels, and `part asset <opening id> --role level_step --asset <asset>` sets it (`--asset none` goes back to Plynth's steps, which are also built when the asset cannot fit). The opening entry shows `steps_asset`.
- A light marker's `z`, like an item's, is measured from the floor of the room it stands in.
- A stair starts at the level of the room it stands in and climbs the rest of the way. An item stands on its room's floor, and its `z` (also a ceiling item's) is measured from there. Both use the level of the room that holds the item's or the stair's position.
- A room on a floor that has a floor below cannot be sunk into the slab: a negative level there is built at the floor's level.

| Code | Severity | Meaning |
|---|---|---|
| `room_level_sunk_in_slab` | warning | A room on a floor with a floor below has a negative level. It is built at the floor's level. The `object` is the room. |
| `room_level_too_high` | warning | The level leaves less than 2 m of headroom, so the room is built lower. |
| `room_ceiling_too_tall` | warning | The room's own ceiling would go past the ceiling of the floor above, or through the slab above when there is no floor above, so it stops there. |
| `door_step_too_tall` | warning | A door joins two levels more than 0.9 m apart, so it has no steps. The `object` is the opening. Use a stair. |
| `door_level_drop` | warning | A door joins two levels more than 0.45 m apart and steps at doors are off, so there is a drop at the door. |
| `opening_above_wall` | warning | An opening in a raised room would reach above its wall's top. Make it lower or shorter. |

### wall lean

Tips a wall sideways (`--lean`, degrees from -45 to 45, positive moves the top toward the wall's right side) or makes it narrower toward the top (`--batter`, metres from -2 to 2 that the top of each face is pulled in, or out when negative). What you leave out stays. `--off` makes the wall upright and of constant thickness again. A batter that would leave the top of the wall thinner than 0.05 metres is refused.

| Option | Meaning |
|---|---|
| `<id>` | Required. The wall. |
| `--lean <degrees>` | The sideways lean. |
| `--batter <metres>` | The inset of the top on each side. |
| `--off` | Clear both. Not together with the other two. |

```
plynth wall lean w2 --lean 8
plynth wall lean w2 --batter 0.05
plynth wall lean w2 --off
```

The build makes both faces of a sloped wall flat planes that lean or close in with height, and the corners where they meet an upright wall or another sloped wall close without gaps. Openings are cut through the wall along the lean and their frames and fills lean with it; the opening's `thickness` in the build is the wall's thickness half way up the opening. The ceiling of a room follows the top of the wall, and the slab and roof above reach the top of a wall that leans outward. In the kit a sloped wall is one unique piece of kind `sloped` (`Sloped_<L>x<H>x<T>_<hash>`), like a curved wall. The batter is cut back to keep 0.05 metres at the top when the wall was made thinner afterwards, and the build reports `wall_top_too_thin` (warning, object the wall). `opening_outside_sloped_wall` (warning, object the opening) says an asset's `depth` reaches past the face of a battered wall at the top of the opening.

The answer is the wall entry, as for `wall list`, with `lean` and `batter`. `wall list` shows them for a wall that has them. Refusals: `invalid_value` for a value out of range or a batter that leaves no top, `not_found` for an unknown wall, `bad_arguments` when none of the options is given or `--off` is given with another.

### opening jali

Makes an opening a jali screen: a panel with a pattern cut through it. The pattern is an entry of the jali pattern registry, or a picture inside the project folder used as the mask. The command sets the opening's `fill` to `jali` and stores the pattern in the opening's `jali` object. What you leave out stays; `--off` takes the pattern off and the fill goes back to the opening's own when it was `jali`. The panel is built as real holes cut through a plate in a frame, in the opening's outline (a rectangle, an arch or any custom shape), for windows and plain openings; a picture's white parts are cut out and its dark or clear parts stay solid. A cut shallower than the thickness leaves a solid back. The panel can be swapped for a library asset (role `jali` in `part roles`), with Plynth's panel as the fallback. The build warns with `jali_pattern_unknown`, `jali_image_failed` or `jali_no_holes` and still builds a panel.

| Option | Meaning |
|---|---|
| `<id>` | Required. The opening. |
| `--pattern <id>` | A pattern id from `opening patterns` (`lattice`, `hexagonal`, `star`, `floral`, `perforated`), or `image` to use `--image`. Default `lattice`. |
| `--image <path>` | A picture in the project folder, as a relative path with forward slashes. Sets the pattern to `image` when `--pattern` is not given. |
| `--thickness <metres>` | The panel's thickness, 0.005 to 0.5. Default 0.05. |
| `--depth <metres>` | How far the pattern is cut through, 0.002 up to the thickness. Default 0.05. |
| `--asset <id or none>` | A library asset in place of the panel. |
| `--library <folder>` | The library the asset is checked in. |
| `--off` | Take the pattern off. |

```
plynth opening jali o1 --pattern star --thickness 0.06
plynth opening jali o1 --image patterns/screen.png
plynth opening jali o1 --off
```

The answer is the opening entry, as for `opening show`, with `fill` and a `jali` object holding `pattern`, `image`, `thickness`, `depth` and `asset`, or `jali: null` after `--off`. Refusals: `not_found` for a pattern that is not in `opening patterns`, `invalid_value` for a badly formed pattern name, a pattern `image` without `--image`, an image path that is absolute or goes up with `..`, or a depth beyond the thickness; `not_found` for an unknown opening or asset; `bad_arguments` when no option is given or `--off` is given with another.

### opening patterns

Lists the jali patterns an opening can use, and the picture mask. Needs no project.

```
plynth opening patterns
```

```json
{"ok":true,"command":"opening patterns","result":{"patterns":[{"id":"floral","name":"Floral","description":"Six petal flowers in staggered rows."},{"id":"image","name":"Image","description":"A picture of your own as the mask: white parts are cut out, dark and clear parts stay solid."}]}}
```

### decal add

Lays a decal (a stain, crack, leak or mark) on a wall, a floor or a ceiling. `--decal` is an id of the decal library (`decal catalog`); the id is also the id of the library material that holds the decal's picture, and Plynth does not check it, like a material id, so a decal of your own is a material of your own library with an opacity map. A decal of the catalog takes its size and, on a wall, its height from the catalog when `--width`, `--height` and `--z` are not given. The sample decals are added to the library with the other sample items (`samples add`). A decal is laid on its surface as a flat quad 3 mm off it with the picture's colour and opacity, so it goes through the GLB and the Unreal materials like any surface; the build warns with `decal_wall_missing` for a decal whose wall is gone and `decal_picture_missing` when the library has no such picture, and leaves the decal out. A wall decal names its wall and the side of it as seen on the plan along the wall from its start. The decal can be swapped for a library asset (role `decal` in `part roles`), with Plynth's decal as the fallback.

| Option | Meaning |
|---|---|
| `--decal <id>` | Required. The decal library id. |
| `--surface <wall, floor or ceiling>` | What it sticks to. Default `wall` when `--wall` is given. |
| `--wall <id>`, `--side <left or right>` | A wall decal's wall, on the same floor, and its face. Both are needed for a wall decal and refused on any other surface. |
| `--x <metres>`, `--y <metres>` | Required. Where the centre is on the plan. |
| `--z <metres>` | Height of the centre above the floor's level for a wall decal. Default 1. A floor or ceiling decal has 0. |
| `--width <metres>`, `--height <metres>` | Size on the surface, 0.01 to 20. Default 0.5 each. |
| `--rotation <degrees>` | The turn in the surface's plane. Any number: it is brought into 0 up to 360. Default 0. |
| `--asset <id or none>` | A library asset in place of the decal. |
| `--floor <id>` | The floor. Default: the first floor. |
| `--library <folder>` | The library the asset is checked in. |

```
plynth decal add --decal damp_stain --wall w2 --side left --x 5 --y 5 --z 0.4 --width 0.6 --height 0.9
plynth decal add --decal crack_1 --surface floor --x 3 --y 5 --rotation 45
```

```json
{"ok":true,"command":"decal add","result":{"id":"dc1","floor":"f1","decal":"crack_1","surface":"floor","wall":null,"side":null,"x":3.0,"y":5.0,"z":0.0,"width":0.5,"height":0.5,"rotation":45.0,"asset":null}}
```

Refusals, with nothing changed: `invalid_value` for a wall decal without a side, a floor or ceiling decal with a wall, a size or rotation out of range; `not_found` for an unknown floor, wall or asset; `bad_arguments` (exit code 2) when `--decal`, `--x`, `--y` or the surface is missing.

### decal set

Changes a decal as one step. Give its id and at least one option of `decal add`, except `--floor`. What you leave out stays. Changing the surface to floor or ceiling drops the wall and side and sets `z` to 0.

```
plynth decal set dc1 --width 1.2 --rotation 30
plynth decal set dc1 --surface ceiling
plynth decal set dc1 --asset stain_mesh
```

The answer is the decal entry, as for `decal add`. An unknown id is `not_found`. Removing a wall removes the decals on it.

### decal remove

Removes a decal.

```
plynth decal remove dc1
```

```json
{"ok":true,"command":"decal remove","result":{"removed":"dc1"}}
```

### decal list

Lists the decals of every floor. `--floor <id>` lists one floor.

```
plynth decal list
plynth decal list --floor f1
```

```json
{"ok":true,"command":"decal list","result":{"decals":[{"id":"dc1","floor":"f1","decal":"crack_1","surface":"floor","wall":null,"side":null,"x":3.0,"y":5.0,"z":0.0,"width":0.5,"height":0.5,"rotation":45.0,"asset":null}]}}
```

### decal catalog

Lists the decals of the library: `id` (also the library material id), `name`, `category` (`stain`, `crack`, `leak` or `dirt`), the default `width` and `height` in metres and the `surfaces` the picture suits. Needs no project.

```
plynth decal catalog
```

```json
{"ok":true,"command":"decal catalog","result":{"decals":[{"id":"decal_damp_patch","name":"Damp patch","category":"stain","width":1.0,"height":0.8,"surfaces":["wall","ceiling"]}]}}
```

### decal rules

Lists the rules that place decals by where they belong: `under_sills` (a streak under each outside window), `near_ground` (a band of dirt along the foot of the outside walls) and `random_stains` (a stain here and there). Each has `id`, `name`, `description` and its own `decal`. Needs no project.

```
plynth decal rules
```

### decal place

Lays decals on a floor by a rule, as one step. The same plan and seed give the same decals.

| Option | Meaning |
|---|---|
| `--rule <id>` | Required. A rule from `decal rules`. |
| `--decal <id>` | A decal from `decal catalog`. Default: the rule's own. |
| `--floor <id>` | The floor. Default: the first. |
| `--seed <number>` | Decides the layout. Default 1. |

```
plynth decal place --rule under_sills
plynth decal place --rule near_ground --decal decal_soot --seed 4
```

The answer holds `rule`, `added` (a count) and `decals`, the entries as for `decal add`. Refusals: `not_found` for an unknown rule, decal or floor, `invalid_value` when the rule finds no place on the floor, `bad_arguments` without `--rule`.

### shell add

Adds a shell building: one curved surface that is wall and roof together, standing on a foot, with openings cut through it. `--type` is an entry of the shell type registry: `dome`, `cone` (a tipi) or `geodesic` (a half sphere of flat triangles); `plynth shell types` lists them, and any other name is refused. The foot must go once round its middle (a circle, an oval, a square or any shape you can see all of from the middle). The shell is made one closed solid with its two surfaces, a flat rim at the foot, each opening cut through it with a frame (a window also has glass), and a floor slab under it. The shell is part of the building's shell, so it has no asset swap; it goes into the 3D view, the GLB export and the Unreal assembly as its own mesh.

| Option | Meaning |
|---|---|
| `--circle <x,y,radius>` | A round foot, in metres. `--segments` sets its corners, 8 to 128. Default 32. |
| `--outline <x,y> <x,y> ...` | A foot of any shape, at least three points. Give `--circle` or `--outline`, not both. |
| `--type <id>` | `dome`, `cone` or `geodesic`. Default `dome`. |
| `--rise <metres>` | Height of the top above the floor's level, 0.1 to 50. Default 3. |
| `--thickness <metres>` | Thickness of the surface, 0.02 to 3. Default 0.3. |
| `--material <id or none>` | A library material. `none` uses the project's wall default. |
| `--door <angle,width,height>` | A door through the shell. `angle` is degrees round the centre, 0 toward plan +x, growing toward plan +y. Can be repeated. |
| `--window <angle,width,height,sill>` | A window through the shell. The sill is optional, default 0.9. Can be repeated. |
| `--floor <id>` | The floor. Default: the first floor. |
| `--library <folder>` | The library the material is checked in. |

```
plynth shell add --circle 3,5,2 --rise 2.5 --door 90,0.9,2.1 --window 200,1,1.2,0.9
plynth shell add --outline 0,0 6,0 6,4 0,4 --type cone --rise 4
plynth shell add --circle 10,5,4.5 --type geodesic --rise 4.5 --door 90,1,2.1 --window 200,0.8,1,1
```

```json
{"ok":true,"command":"shell add","result":{"id":"sh1","floor":"f1","type":"dome","outline":[[5.0,5.0],[4.84,5.76]],"rise":2.5,"thickness":0.3,"material":null,"openings":[{"id":"so1","type":"door","shape":"rectangle","angle":90.0,"width":0.9,"height":2.1,"sill":0.0}]}}
```

The outline in the answer is shortened here. Refusals, with nothing changed: `invalid_value` for an outline of fewer than three points or no area, a rise, thickness or opening size out of range, or more than 64 openings; `not_found` for an unknown floor or material; `bad_arguments` (exit code 2) for a missing foot, both `--circle` and `--outline`, a type that is not registered, or a door or window that is not the right numbers.

What the build says about a shell, in plain words (the same problems are in `plynth build --check` and in the `problems` list of the shell entry, which is left out when there is none): `shell_type_unknown`, `shell_outline_not_round` and `shell_too_thick` are errors and the shell is left out; `shell_opening_shape`, `shell_opening_too_wide`, `shell_opening_too_high` and `shell_openings_overlap` are warnings and only that opening is left out. A door must fit under the surface where it is cut: a dome of rise 3 allows a door 1 m wide up to about 2.7 m high after the thickness, a cone less.

### shell set

Changes a shell as one step. Give its id and at least one option of `shell add`, except `--floor`. What you leave out stays. `--door`, `--window` or `--no-openings` replace all the shell's openings: the new ones get new ids.

```
plynth shell set sh1 --type cone --rise 4
plynth shell set sh1 --no-openings
```

The answer is the shell entry, as for `shell add`. An unknown id is `not_found`.

### shell types

Lists the shell types: `id`, `name` and a one line `description` of each.

```
plynth shell types
```

```json
{"ok":true,"command":"shell types","result":{"types":[{"id":"dome","name":"Dome","description":"A half ellipse turned round the middle, steep at the foot and flat at the top."},{"id":"cone","name":"Cone","description":"A straight slope from the foot up to a point, like a tipi."},{"id":"geodesic","name":"Geodesic dome","description":"A half sphere made of flat triangles."}]}}
```

### shell remove

Removes a shell with its openings.

```
plynth shell remove sh1
```

```json
{"ok":true,"command":"shell remove","result":{"removed":"sh1"}}
```

### shell list

Lists the shells of every floor with their values. `--floor <id>` lists one floor.

```
plynth shell list
```

### stair add

Adds a stair to a floor. It climbs to the next floor up in the plan, and its steps are worked out from the floor heights. With `--rise` it is outside steps instead: see "Outside steps" below.

| Option | Meaning |
|---|---|
| `--floor <id>` | The floor the stair starts on. Default: the first floor. |
| `--x <metres>`, `--y <metres>` | Required. The middle of the front edge of the bottom step. |
| `--rot <degrees>` | The direction of the climb, clockwise from down the plan. 0 climbs toward the bottom of the plan, 90 toward the left. Any number is accepted and turned into 0 up to 360. Default 0. |
| `--type <id>` | `straight`, `l_shape`, `u_shape`, `spiral` or `ramp`. See `stair types`. Default `straight`. |
| `--width <metres>` | From 0.6 to 6. Default 1. |
| `--turn left\|right` | Which way an L, U or spiral stair turns, as you climb. Default `right`. Types without a turn ignore it. |
| `--material <id>` | The material of the steps. Default: none, so the project default for stairs applies. |
| `--rise <metres\|none>` | Climb this many metres from the floor, from 0.1 to 6, for outside steps or a ramp up to a door or a deck. It needs no floor above and cuts no hole. Default `none`: the stair climbs to the next floor. |
| `--cheeks on\|off` | Solid side walls along both sides of a straight flight. Default `off`. |
| `--railing on\|off` | Build the stair's railings. Default `on`. |
| `--to-floor <id\|none>` | Run this stair up to this floor: a lined up flight of the same stair stands on every floor in between, with a hole through every slab. It must be a floor above the next one. Default `none`: the stair reaches the next floor only. See "One stair over several floors" below. |
| `--down` | Mark the stair down: it stands on the floor below this one and climbs to this floor, as a stair of the floor below with the same place. Needs a floor below, and cannot be combined with `--rise` or `--to-floor` (`invalid_value`). A stair marked down on the lowest floor is not built and gets the `stair_down_no_floor` error. `stair set` takes `--up` to mark it up again. `stair list` shows `"down":true` only for such a stair. |
| `--landing-start <metres\|none>` | Depth of a flat landing before the first step, from 0.6 to 3. See "Landings" below. |
| `--landing-end <metres\|none>` | Depth of a flat landing after the last step, from 0.6 to 3. |
| `--asset <id>` | Build the stair from this catalog asset instead of its steps. See "Stairs from the catalog" below. |
| `--asset-top <metres>` | The height of the asset's top step above its bottom, when the guess is wrong. Needs `--asset`. |

```
plynth stair add --floor f1 --x 1 --y 1
```

```json
{"ok":true,"command":"stair add","result":{"id":"s1","floor":"f1","to_floor":"f2","type":"straight","x":1.0,"y":1.0,"rotation":0.0,"width":1.0,"turn":"right","material":null,"outside":false,"cheeks":false,"railing":true,"own_rise":null,"ramp":false,"asset":null,"rise":3.2,"riser_count":17,"riser":0.18824,"going":0.27,"length":4.32,"footprint":[[0.5,1.0],[1.5,1.0],[1.5,5.32],[0.5,5.32]],"arrival":[1.0,5.32],"problems":[]}}
```

| Field | Meaning |
|---|---|
| `to_floor` | The floor the stair reaches. `null` when there is none, and always for outside steps. |
| `outside`, `cheeks`, `railing` | Whether the stair is outside steps (it has its own rise), has solid side cheeks, and builds its railings. |
| `reaches_floor`, `flight_floors`, `landing_start`, `landing_end` | Only present when set. `reaches_floor` is the `--to-floor` the stair was given and `flight_floors` the floors in between that carry its extra flights. `landing_start` and `landing_end` are the landing depths in metres. |
| `own_rise` | The `--rise` the stair was given, or `null` when it climbs to the next floor. |
| `asset` | `null` for a stair built from steps. For a stair built from a catalog asset: `id`, `size` (`width`, `depth`, `height` in metres, as kept in the plan), `top`, `stretch` (how far the asset must stretch to climb `rise`, 0.1 is 10 percent), `scale_z` (the stretch it gets, at most 10 percent), `materials` (`slot` and `material`) and `hidden_parts`. |
| `ramp` | `true` for a ramp: one sloped walkway instead of steps. |
| `rise` | The height climbed, from one level to the next, or `own_rise` when it is set. |
| `riser_count`, `riser` | The number of steps up and the height of each. A riser is at most 0.19 m and all are equal. |
| `going` | The depth of a tread, 0.27 m. |
| `length` | The walk line from the bottom step to the upper floor. |
| `footprint` | The outline of the whole stair on the plan, in metres. This is the hole cut in the slab, the ceilings below and the floors above. |
| `arrival` | Where the stair reaches the upper floor. |
| `problems` | What the build would report for this stair. Each has `code`, `severity` and `message`. See below. |

A stair that has a problem with severity `warning` is still added. Refusals, with nothing changed: `invalid_value` for a stair on the top floor without `--rise` ("Add a floor above before placing a stair."), for a width outside 0.6 to 6, for a rise outside 0.1 to 6 and for an unknown type (the message lists the known ones). A `--rise` that is neither a number nor `none` is `bad_arguments`. A rotation outside 0 to 360 is not refused. It is turned into that range, so `--rot 450` is stored as 90. `not_found` is returned for an unknown floor or an unknown material, and `bad_arguments` for a missing `--x` or `--y`.

**Stair problem codes.** They appear in `problems` and in the build report.

| Code | Severity | Meaning |
|---|---|---|
| `stair_overlaps_wall` | warning | The footprint crosses a wall on the stair's floor or on the floor above. The message names the wall. |
| `stair_outside_floor` | warning | Part of the footprint is outside the walls and rooms of the floor. |
| `stair_arrival_outside_room` | warning | The arrival point is not in any room of the floor above. |
| `stair_no_floor_above` | error | There is no floor above. The stair is left out of the build. |
| `stair_type_unknown` | error | The type is not registered. The stair is left out of the build. |
| `stair_rise_mismatch` | warning | Outside steps end within 0.3 m of a deck or a door, but their top is more than 0.02 m from the deck top or the door sill. The message gives both heights. |
| `stair_off_ground` | warning | Outside steps stand outside the walls of a floor that is not the ground floor, so they do not reach the ground. |
| `stair_cheeks_not_straight` | warning | Cheeks were asked for on a type that is not `straight`. The steps are built without them. |
| `stair_to_floor_unknown` | warning | The stair's `--to-floor` is not a floor of the plan. The extra flights are left out and the stair reaches the next floor only. |
| `stair_to_floor_not_above` | warning | The stair's `--to-floor` is not above the stair's floor. Handled like `stair_to_floor_unknown`. |
| `stair_down_no_floor` | error | A stair marked `--down` is on the lowest floor, so there is no floor below it. It is not built. |
| `opening_below_ground` | warning | An opening on a floor below ground has the earth against its outside face. The `object` is the opening. Move it to an inner wall or dig a light well (`lightwell add`) in front of it. |
| `wall_top_too_thin` | warning | A wall's batter would leave its top thinner than 0.05 m (the wall was made thinner after the batter was set), so the build uses the largest batter that keeps it. The `object` is the wall. Use a smaller batter or a thicker wall. |
| `opening_outside_sloped_wall` | warning | An opening's asset depth reaches past the face of a battered wall at the top of the opening. The `object` is the opening. Move it back toward the middle of the wall. |
| `stair_not_lined_up` | warning | A flight on a floor in between has another number of risers or another outline than the flight on the stair's floor, because the floors differ in height. The message names the floor. |
| `stair_overlaps_stair` | warning | A flight of a stair that reaches over several floors lies over another stair of an in between floor. |
| `ramp_too_steep` | error | A ramp climbs more than 15 cm for each metre of its length. It is left out of the build. |
| `ramp_too_long` | warning | A ramp is longer than 30 m. Lower its rise. |

**Outside steps.** A stair with `--rise` climbs that height from its floor's level, up to a deck, a porch or a door sill. It needs no floor above, so it can go on the top floor, cuts no hole in any slab and arrives on no floor. Its steps are worked out the same way: risers of at most 0.19 m, all equal, treads 0.27 m deep. Only `stair_overlaps_wall`, `stair_type_unknown` and the three outside step codes above are checked for it.

**One stair over several floors.** `--to-floor f4` on a stair marked on `f1` makes the same stair run from `f1` up to `f4`. A flight with the same id, type, place, rotation, width, turn, material, cheeks, railing, asset and landings stands on `f2` and on `f3`, each climbing its own floor. Every slab in between, the ceilings and the floors above get the hole, and every flight gets its railings and the guard round its hole like any stair. The extra flights are worked out from the stair, so there is one stair to edit: `stair set s1 --x 2` moves it on every floor. They are not stored and have no ids of their own. `stair list` shows `reaches_floor` and `flight_floors`. A plan without `--to-floor` builds exactly as before. `--to-floor none` goes back to the next floor only.

The commands refuse with `not_found` a floor that does not exist and with `invalid_value` a floor that is not above the stair's floor, and `--to-floor` on outside steps. If a floor is removed later, the stair keeps its value and the build reports `stair_to_floor_unknown`, then serves the next floor only. The flights also get the usual checks on their own floor, each reported on the floor where it stands: `stair_outside_floor`, `stair_overlaps_wall` and `stair_arrival_outside_room`. `stair_not_lined_up` says a floor in between is another height, so the flight there has another number of risers, and `stair_overlaps_stair` says a flight lies over another stair of that floor. Fix the floor heights, or move the other stair.

**Landings.** `--landing-start 1.0` builds a flat landing 1 m deep before the first step, at the floor's level and as thick as the floor's slab, as wide as the stair. It is not part of the hole, so use it where the floor under the foot of the stair is open, for example when the stair stands in a well. `--landing-end 1.0` builds a landing after the last step, at the level reached, solid from the lower floor's level up, and it is part of the footprint: the hole in the floor above takes it, so the floor above need not run up to the stair's edge. The arrival point and the walk line end at the landing's far edge, in the direction the last flight was climbing. Depths are from 0.6 to 3 m. A spiral stair, a ramp, outside steps and a stair built from an asset take no landings (`invalid_value`). Without landing options nothing changes. Both fields work with `--to-floor`: each flight gets its landings.

```
plynth stair add --x 6.5 --y 5.5 --rise 0.6 --width 1.2 --cheeks on
```

```json
{"ok":true,"command":"stair add","result":{"id":"s2","floor":"f1","to_floor":null,"type":"straight","x":6.5,"y":5.5,"rotation":0.0,"width":1.2,"turn":"right","material":null,"outside":true,"cheeks":true,"railing":true,"own_rise":0.6,"ramp":false,"asset":null,"rise":0.6,"riser_count":4,"riser":0.15,"going":0.27,"length":0.81,"footprint":[[5.9,5.5],[7.1,5.5],[7.1,6.31],[5.9,6.31]],"arrival":[6.5,6.31],"problems":[]}}
```

`--rise` outside 0.1 to 6 is `invalid_value`, and a value that is not a number is `bad_arguments`.

**Ramps.** A ramp (`--type ramp`) is one sloped solid as wide as `--width`, climbing in the direction of `--rot`, as steep as 15 percent allows. Its length is the rise divided by 0.15, so a basement with a rise of 2.8 m gets a ramp 18.67 m long. `riser_count`, `riser` and `going` are still worked out, but nothing is built from them. A ramp down to a sunken garage starts on the floor below ground and climbs to the ground floor:

```
plynth stair add --floor f2 --type ramp --x 7 --y -20 --width 3
```

```json
{"ok":true,"command":"stair add","result":{"id":"s1","floor":"f2","to_floor":"f1","type":"ramp","x":7.0,"y":-20.0,"rotation":0.0,"width":3.0,"turn":"right","material":null,"own_rise":null,"ramp":true,"asset":null,"rise":2.8,"riser_count":15,"riser":0.18667,"going":0.27,"length":18.6667,"footprint":[[5.5,-20.0],[8.5,-20.0],[8.5,-1.3333],[5.5,-1.3333]],"arrival":[7.0,-1.3333],"problems":[]}}
```

### stair set

Changes a stair. Give the id and at least one option. Everything not given stays as it is.

| Option | Meaning |
|---|---|
| `<id>` | The stair. |
| `--x`, `--y`, `--rot`, `--type`, `--width`, `--turn`, `--material`, `--rise` | As for `stair add`. `--rise none` makes the stair climb to the next floor again. |
| `--material <id or none>` | Set the material of the steps, or clear it with `none`. |
| `--rise <metres or none>` | Make the stair outside steps with this rise, or with `none` a stair to the next floor again. |
| `--cheeks on\|off`, `--railing on\|off`, `--to-floor`, `--landing-start`, `--landing-end` | As for `stair add`. `none` clears a floor reached or a landing. |
| `--asset <id\|none>` | Build the stair from this catalog asset, or with `none` from its steps again. Putting on the asset it already has keeps its look and takes the library's size. |
| `--asset-top <metres>` | Set the height of the asset's top step. The stair must be built from an asset. |

```
plynth stair set s1 --type spiral --turn left
```

```
plynth stair set s2 --rise 0.45 --railing off
```

The answer is the stair entry, as for `stair add`. A stair is not moved between floors: to do that, remove it and add it again. Refusals: `not_found` for an unknown stair, material or asset, `invalid_value` for a bad value, `bad_arguments` when no option is given.

**Stairs from the catalog.** `--asset` builds the stair from one asset of the library instead of Plynth's steps. The stair keeps its `--type`, and the type says what kind of stair the asset is: `straight`, `l_shape`, `u_shape` or `spiral`. A ramp takes no asset. `--turn` says which way an L, U or spiral asset turns. The asset is never mirrored. Any asset that has been measured can be used. An asset made another way round is turned once with `assets orient`.

```
plynth stair add --floor f1 --x 1 --y 1 --asset oak_stair
```

```
plynth stair set s1 --asset-top 3.05
```

```
plynth stair set s1 --asset none
```

The asset's `size` stays in the plan and its box is the hole in the slab, so a swap moves the hole, the guard round it and the outline on the floor above. The asset keeps its size on the plan and is stretched in height only, so the top step meets the floor above. It stretches by at most 10 percent. Beyond that the stair gets the `stair_asset_stretched` warning, which says how far the top step misses. Plynth guesses the top step height from the asset's highest flat place, and `--asset-top` corrects it. No railings, cheeks or step lights are built for an asset stair, because the asset brings its own. The guard round the hole stays. Taking the asset off or swapping to another one clears its look; putting on the same asset again keeps it. An asset that is not in the library, or is broken, builds as the stair type instead. Refusals, with nothing changed: `not_found` for an unknown asset, `invalid_value` for a ramp, for an asset with no size yet ("Refresh it in the Assets window first."), for a top step height that is not above 0 or is above the asset's height, and for `--asset-top` on a stair with no asset, and `bad_arguments` for `--asset-top` without `--asset` on `stair add`, or together with `--asset none`.

| Code | Severity | Meaning |
|---|---|---|
| `stair_asset_stretched` | warning | The asset would have to stretch more than 10 percent to meet the floor above. The message says how far the top step misses. |
| `stair_asset_resized` | warning | The asset in the library has another size than the plan kept. Put the asset on again to take its new size. |
| `stair_slot_missing` | warning | A material slot of the look is not in the asset any more. The material is not put on. |
| `stair_part_missing` | warning | A hidden part is not in the asset any more. |

### stair look

Shows the material slots and the parts of a stair built from an asset, with what is set on them. With `--reset` it takes every material and every hidden part off the stair. It works like `item look`.

| Option | Meaning |
|---|---|
| `<id>` | The stair. It must be built from an asset. |
| `--reset` | Take every material and every hidden part off. |
| `--library <folder>` | The library to read the asset from. Default: the settings' library. |

```
plynth stair look s1
```

```json
{"ok":true,"command":"stair look","result":{"stair":"s1","asset":"oak_stair","parts_known":true,"slots":[{"slot":"Wood","material":null,"in_asset":true},{"slot":"Metal","material":null,"in_asset":true}],"parts":[{"part":"stair_01","hidden":false,"materials":["Wood"],"in_asset":true},{"part":"rail_01","hidden":false,"materials":["Metal"],"in_asset":true}],"customised":false}}
```

`material` is the library material on the slot, or `null` for the asset's own. `hidden` says whether the part is left out of the build. `in_asset` is `false` for a slot or part the stair holds but the asset no longer has. `parts_known` is `false` for an asset imported before its parts were listed. The look warnings (`stair_slot_missing`, `stair_part_missing`) come with the answer. A stair without an asset is `invalid_value`, and an unknown stair or an asset that is not in the library is `not_found`.

### stair material

Puts a library material on one material slot of a stair's asset, or takes it off with `none`. The answer is the same as `stair look`.

| Option | Meaning |
|---|---|
| `<id>` | The stair. |
| `--slot <name>` | Required. A material slot of the asset. `stair look` lists them. |
| `--material <id\|none>` | Required. A library material id, or `none` to show the asset's own material. |

```
plynth stair material s1 --slot Wood --material red_brick
```

An unknown slot is `not_found`, and the message lists the slots the asset has. An unknown material is `not_found`.

### stair hide

Hides one part of a stair's asset, or shows it again with `--show`. The answer is the same as `stair look`.

| Option | Meaning |
|---|---|
| `<id>` | The stair. |
| `--part <name>` | Required. A part of the asset. `stair look` lists them. |
| `--show` | Show the part again instead of hiding it. |

```
plynth stair hide s1 --part rail_01
```

An unknown part is `not_found`. An asset imported before its parts were listed is `invalid_value`.

### stair remove

Removes a stair. The hole it cut is filled again at the next build.

```
plynth stair remove s1
```

```json
{"ok":true,"command":"stair remove","result":{"removed":"s1"}}
```

### stair list

Lists the stairs of one floor (`--floor <id>`) or of every floor, each as the stair entry above, with its problems.

```
plynth stair list --floor f1
```

```json
{"ok":true,"command":"stair list","result":{"stairs":[{"id":"s1","floor":"f1","to_floor":"f2","type":"straight","x":1.0,"y":1.0,"rotation":0.0,"width":1.0,"turn":"right","material":null,"outside":false,"cheeks":false,"railing":true,"own_rise":null,"ramp":false,"asset":null,"rise":3.2,"riser_count":17,"riser":0.18824,"going":0.27,"length":4.32,"footprint":[[0.5,1.0],[1.5,1.0],[1.5,5.32],[0.5,5.32]],"arrival":[1.0,5.32],"problems":[]}]}}
```

An unknown `--floor` is `not_found`.

### stair types

Lists the stair types. It needs no project.

```
plynth stair types
```

```json
{"ok":true,"command":"stair types","result":{"types":[{"id":"straight","name":"Straight","uses_turn":false},{"id":"l_shape","name":"L shape","uses_turn":true},{"id":"u_shape","name":"U shape","uses_turn":true},{"id":"spiral","name":"Spiral","uses_turn":true},{"id":"ramp","name":"Ramp","uses_turn":false}]}}
```

A type that is added to Plynth later shows up here with no other change. See "Adding a stair type" in [Writing generators](GENERATORS.md).

### Decks

A deck is a floor outside the walls: a porch, a terrace or a timber deck, drawn as an outline on a floor. The build makes it as a slab whose top is `top` metres above the floor's level and `thickness` deep, cut back where it runs into the outer walls. With a skirt, the space under it is closed down to the floor's level. Railings can stand on a deck, and outside steps (`stair add --rise`) lead up to it.

### deck add

Adds a deck to a floor.

| Option | Meaning |
|---|---|
| `--floor <id>` | The floor the deck stands on. Default: the first floor. |
| `--points <x,y> ...` | Required. The outline, at least three points in metres, in order round the deck. Give each point as its own value, or all of them in one quoted value split by spaces. |
| `--top <metres>` | The height of the deck's top above the floor's level, from 0 to 10. Default 0.6. |
| `--thickness <metres>` | The depth of the boards or slab, from 0.05 to 1. Default 0.15. |
| `--material <id or none>` | The material of the deck. Default: none, so the project default for decks applies. |
| `--skirt on\|off` | Close the space under the deck. Default `on`. |
| `--skirt-material <id or none>` | The material of the skirt. Default: none, so the deck default applies. |

```
plynth deck add --floor f1 --points 5,3 8,3 8,5 5,5 --top 0.45
```

```json
{"ok":true,"command":"deck add","result":{"id":"dk1","floor":"f1","outline":[[5.0,3.0],[8.0,3.0],[8.0,5.0],[5.0,5.0]],"top":0.45,"thickness":0.15,"material":null,"skirt":true,"skirt_material":null,"area":6.0,"railings":[],"problems":[]}}
```

| Field | Meaning |
|---|---|
| `outline` | The outline as drawn, in metres. Where it overlaps the walls, the build cuts it back to the outer wall faces. |
| `area` | The area inside the outline, in square metres. |
| `railings` | The railings that stand on this deck. |
| `problems` | What the build would report for this deck. Each has `code`, `severity` and `message`. |

**Deck problem codes.**

| Code | Severity | Meaning |
|---|---|---|
| `deck_outline_invalid` | error | The outline crosses itself, has no area, or lies wholly on walls. The deck is left out of the build. |
| `deck_inside_building` | warning | More than half of the deck lies inside the walls of its floor. |

Refusals, with nothing changed: `invalid_value` for fewer than three points, an outline with almost no area, a top or thickness out of range, or a material that is not a valid name. `not_found` for an unknown floor or material, and `bad_arguments` for a missing `--points` or a point that is not two numbers.

### deck set

Changes a deck. Give the id and at least one option. Everything not given stays as it is. `--points` replaces the whole outline. Railings that stand on the deck follow its new top.

| Option | Meaning |
|---|---|
| `<id>` | The deck. |
| `--points`, `--top`, `--thickness`, `--skirt` | As for `deck add`. |
| `--material <id or none>`, `--skirt-material <id or none>` | Set a material, or clear it with `none`. |

```
plynth deck set dk1 --top 0.6 --skirt off
```

The answer is the deck entry, as for `deck add`. Refusals: `not_found` for an unknown deck or material, `invalid_value` for a bad value, `bad_arguments` when no option is given.

### deck remove

Removes a deck. Railings that stood on it stay where they are and stand on their own base height instead. They are listed in `unhosted_railings`.

```
plynth deck remove dk1
```

```json
{"ok":true,"command":"deck remove","result":{"removed":"dk1","unhosted_railings":[]}}
```

An unknown deck is `not_found`.

### deck list

Lists the decks of one floor (`--floor <id>`) or of every floor, each as the deck entry above, with its problems.

```
plynth deck list --floor f1
```

```json
{"ok":true,"command":"deck list","result":{"decks":[{"id":"dk1","floor":"f1","outline":[[5.0,3.0],[8.0,3.0],[8.0,5.0],[5.0,5.0]],"top":0.45,"thickness":0.15,"material":null,"skirt":true,"skirt_material":null,"area":6.0,"railings":[],"problems":[]}]}}
```

An unknown `--floor` is `not_found`.

### Railings

A railing runs along a line drawn on the plan: a balcony, terrace, porch or deck edge. Its style says what it is made of, such as posts and rails, spindles or glass panels. Posts go at every corner, at the ends and at most 1.5 m apart, and corners are mitred. A railing either stands on a deck (its host), on the deck's top, or `base` metres above its floor's level. The build makes it and gives it collision.

A railing entry looks like this:

```json
{"id":"rl1","floor":"f1","points":[[1.0,1.0],[5.0,1.0],[5.0,4.0]],"closed":false,"host":null,"base":0.0,"height":1.0,"style":"spindles","material":null,"glass_material":null,"post_asset":null,"panel_asset":null,"length":7.0,"runs":2,"problems":[]}
```

| Field | Meaning |
|---|---|
| `points` | The line, as `[x, y]` pairs in plan metres. |
| `closed` | Whether the line also runs from its last point back to its first. A line whose last point is its first counts as closed too. |
| `host` | The deck the railing stands on, or `null`. |
| `base` | The height of its foot above the floor's level when it has no host, from 0 to 20. |
| `height` | From the foot to the top, from 0.3 to 3, and within the style's own range (see `railing styles`). |
| `material`, `glass_material` | The posts, rails and infill, and the glass panels. `null` uses the project's railing and glass defaults. |
| `post_asset`, `panel_asset` | A library asset repeated at every post place instead of the style's posts, and one repeated in each gap between posts instead of the style's infill and glass. The rails stay. `null` builds the style's own pieces. |
| `length`, `runs` | The length along the line and the number of straight pieces it is built from. |
| `problems` | What the build would report. `railing_style_unknown` (warning): the style is not installed here, so it is built with posts and rails. `railing_host_missing` (warning): the host deck is gone, so it stands on `base`. With a library: `missing_asset` and `asset_broken` (errors) and `asset_unmeasured` (warning) for a post or panel asset that cannot be used, so the style's own pieces are built instead. |

The railing commands follow the edit rules of every command that changes the plan: they take an edit session and are `locked` while the app has the project open without one. `railing list` and `railing styles` only read.

Columns are not railings. Place them with `column add` and change their shape, height and size with `column set` (see "Columns and open walls").

```
plynth column add --x 8 --y 3 --height 2.6
```

### railing add

Adds a railing along a line, or one railing along each open stretch of a deck's edge.

| Option | Meaning |
|---|---|
| `--points <x,y,...>` | The line as x,y pairs in metres, at least two points. Commas, semicolons or spaces separate the numbers, so `1,1,5,1` and `"1,1 5,1"` are the same. A line that starts with a negative number is written `--points=-1,1,5,1`. |
| `--around <deck id>` | Instead of `--points`: follows the deck's outline and leaves out the edges along a wall. Each open stretch becomes one railing standing on the deck. A deck open all round gives one railing all the way round. |
| `--style <id>` | Required. See `railing styles`. |
| `--height <metres>` | Default 1. |
| `--base <metres>` | Default 0. |
| `--host <deck id>` | With `--points`: the deck the railing stands on. |
| `--closed true\|false` | With `--points`: join the last point back to the first. A closed line needs three points. Default `false`. |
| `--material <id>`, `--glass-material <id>` | Materials from the library. Default: none, so the project defaults apply. |
| `--post-asset <id>`, `--panel-asset <id>` | Library assets used as the posts and as the panels. Default: none, so the style's own pieces are built. |
| `--floor <id>` | Default: the first floor, or the deck's floor with `--around`. |

```
plynth railing add --points 1,1,5,1,5,4 --style spindles
plynth railing add --around dk1 --style glass --height 1.1
```

The answer lists the railings added, each as the railing entry:

```json
{"ok":true,"command":"railing add","result":{"railings":[{"id":"rl1","floor":"f1","points":[[1.0,1.0],[5.0,1.0],[5.0,4.0]],"closed":false,"host":null,"base":0.0,"height":1.0,"style":"spindles","material":null,"glass_material":null,"post_asset":null,"panel_asset":null,"length":7.0,"runs":2,"problems":[]}]}}
```

Several railings from `--around` are added as one step. Refusals, with nothing changed: `bad_arguments` for neither or both of `--points` and `--around`, for `--points` that are not pairs of numbers, for `--host` or `--closed` with `--around`, for `--host none` and for a missing `--style`. `invalid_value` for an unknown style, a piece of the line shorter than 0.1 m, a line longer than 1000 m, a height outside 0.3 to 3 or outside the style's range, a base outside 0 to 20, and for a deck with no open edge. `not_found` for an unknown floor, deck, material or, when a library is open, asset.

### railing set

Changes a railing. Give the id and at least one option. Everything not given stays as it is.

| Option | Meaning |
|---|---|
| `<id>` | The railing. |
| `--points`, `--closed`, `--style`, `--height`, `--base` | As for `railing add`. `--points` replaces the whole line. |
| `--host <deck id or none>` | Stand it on a deck of its floor, or clear the host with `none`. |
| `--material <id or none>`, `--glass-material <id or none>` | Set a material, or clear it with `none`. |
| `--post-asset <id or none>`, `--panel-asset <id or none>` | Set a post or panel asset, or clear it with `none`. |

```
plynth railing set rl1 --style flat_bars --height 1.2
plynth railing set rl1 --post-asset baluster --panel-asset none
```

The answer is the railing entry. A railing is not moved between floors: remove it and add it again. Refusals: `not_found` for an unknown railing, deck or material, `invalid_value` for a bad value, `bad_arguments` when no option is given.

### railing remove

```
plynth railing remove rl1
```

```json
{"ok":true,"command":"railing remove","result":{"removed":"rl1"}}
```

An unknown railing is `not_found`. When a deck is removed, its railings stay, lose their host and stand on `base`.

### railing list

Lists the railings of one floor (`--floor <id>`) or of every floor, each as the railing entry, with its problems and its post and panel assets. `--library <folder>` names the library the assets are checked in.

```
plynth railing list --floor f1
```

```json
{"ok":true,"command":"railing list","result":{"railings":[{"id":"rl1","floor":"f1","points":[[1.0,1.0],[5.0,1.0],[5.0,4.0]],"closed":false,"host":null,"base":0.0,"height":1.0,"style":"spindles","material":null,"glass_material":null,"post_asset":null,"panel_asset":null,"length":7.0,"runs":2,"problems":[]}]}}
```

An unknown `--floor` is `not_found`.

### railing styles

Lists the railing styles with their names and the heights each can be built at. It needs no project.

```
plynth railing styles
```

```json
{"ok":true,"command":"railing styles","result":{"styles":[{"id":"posts_rails","name":"Posts and rails","min_height":0.3,"max_height":3.0},{"id":"spindles","name":"Wooden spindles","min_height":0.3,"max_height":3.0},{"id":"flat_bars","name":"Metal bars","min_height":0.3,"max_height":3.0},{"id":"glass","name":"Glass panels","min_height":0.3,"max_height":1.5},{"id":"cables","name":"Horizontal cables","min_height":0.3,"max_height":3.0},{"id":"half_wall","name":"Solid half wall","min_height":0.3,"max_height":1.5}]}}
```

A style that is added to Plynth later shows up here with no other change.

### roof list

Lists the roof default and every roof section. Roof sections are not drawn. They are worked out from the floors: each part of a floor with no floor above it is a section. A part narrower than 0.2 m has no roof. The build gives it a plain flat top in the outside wall material instead. `--floor <id>` lists one floor only.

```
plynth roof list
```

```json
{"ok":true,"command":"roof list","result":{"default":{"type":"flat","pitch":30.0,"overhang":0.3,"parapet":0.6,"direction":null,"second_pitch":15.0,"break_ratio":0.5,"ridge_offset":0.0,"rise":1.0},"sections":[{"floor":"f1","index":0,"area":24.0,"label":[3.0,2.0],"section":null,"settings":{"type":"flat","pitch":30.0,"overhang":0.3,"parapet":0.6,"direction":null,"second_pitch":15.0,"break_ratio":0.5,"ridge_offset":0.0,"rise":1.0},"type_built":"flat","material":{"material":"concrete","origin":"default","from":null},"outline":[[0.0,0.0],[6.0,0.0],[6.0,4.0],[0.0,4.0]]}],"unused":[]}}
```

| Field | Meaning |
|---|---|
| `default` | The roof settings every section without its own uses. `direction` is `null` for automatic. |
| `sections[].floor`, `index` | The floor, and the place of the section among that floor's sections. |
| `area` | Square metres. |
| `label` | A point well inside the section. `roof set --at` takes a point like it. |
| `section` | The id of the roof entry (such as `rf1`) that governs this section, or `null` when the default does. |
| `settings` | The settings that apply: `type`, `pitch`, `overhang`, `parapet`, `direction`, `second_pitch`, `break_ratio`, `ridge_offset` and `rise`. All are always listed, also the ones the type does not use. `covering` is added when the section has one (see `roof covering`). |
| `type_built` | The type the build makes. It differs from `settings.type` when the type does not fit the section and the build uses its fallback (see `roof types`). |
| `material` | The covering material that applies, with its `origin` (`roof` for an entry's own material, otherwise `default`) and `from`. |
| `outline` | The section's outline on the plan. A section can also have holes, which are not listed. |
| `unused` | The ids of roof entries that govern no section. See below. |

### roof set

Changes the roof default, one roof entry, or the section at a point. Give at least one setting option. Every option except `--type` and `--material` must be one the type uses: the type given with `--type`, or else the type the default or entry has now. `roof types` lists what each type uses.

| Form | What it changes |
|---|---|
| `roof set default ...` | The roof default. |
| `roof set rf1 ...` | The roof entry `rf1`. |
| `roof set --floor f1 --at 3,2 ...` | The section of floor `f1` that contains the point. An entry is added when the section has none, starting from the settings that apply to it now. Without `--floor`, the first floor. |

| Option | Meaning |
|---|---|
| `--type <id>` | A roof type. See `roof types`. |
| `--pitch <degrees>` | The slope. A pitched type needs 5 to 75. |
| `--overhang <metres>` | How far the roof reaches past the outer walls, 0 to 2. |
| `--parapet <metres>` | The height of the low wall round a flat roof, 0 to 3. 0 for none. |
| `--direction <degrees or auto>` | From 0 up to 360, clockwise on the plan from +x. The ridge direction of a gable or sawtooth roof, the way a shed roof falls. `auto` stores nothing, so the type picks it from the shape of the section. |
| `--second-pitch <degrees>` | 0 to 75. The upper slope of a gambrel or mansard roof, the flatter slope at the eaves of a bonnet roof. Default 15. |
| `--break-ratio <ratio>` | 0.1 to 0.9. The share of the run the lower slope covers on a gambrel, mansard or bonnet roof, and how high the end walls of a jerkinhead or the cut of a dutch gable reach. Default 0.5. |
| `--ridge-offset <share>` | -0.45 to 0.45. Moves the ridge of a saltbox, the valley of a butterfly or the step of a clerestory across the section, as a share of its width. Above 0 moves it to the left of the direction. 0 is the middle. A new saltbox or butterfly entry made with `--at` starts at 0.25 when this option is not given and the settings it starts from have 0. |
| `--rise <metres>` | 0.1 to 10. The height of a barrel, dome or bow roof, or of the glazed band of a clerestory. Default 1. |
| `--material <id or none>` | The covering material of an entry. Not for `default`. |

```
plynth roof set default --type gable --pitch 35 --direction 90
plynth roof set --floor f1 --at 3,2 --type hip
plynth roof set rf1 --pitch 40 --material grey_tile
plynth roof set rf1 --type gambrel --second-pitch 20 --break-ratio 0.4
plynth roof set rf1 --type saltbox --ridge-offset 0.3
plynth roof set --floor f1 --at 3,2 --type cone --pitch 45
```

```json
{"ok":true,"command":"roof set","result":{"type":"gable","pitch":35.0,"overhang":0.3,"parapet":0.6,"direction":90.0,"second_pitch":15.0,"break_ratio":0.5,"ridge_offset":0.0,"rise":1.0}}
```

The answer of `roof set default` is the settings. The answer of the other two is the section entry as in `roof list`. When an entry's point is no longer inside any section, the answer has only `floor`, `index` (`null`), `section`, `settings` and `material`.

Refusals, with nothing changed:

| Code | When |
|---|---|
| `invalid_value` | An unknown type, a number out of range, a pitched type with a pitch below 5, a setting the type does not use, or `--at` with a point that is in no roof section. The message of a setting the type does not use names the type and the options it uses, for example `The Dome roof (dome) does not use --pitch. It uses --overhang and --rise.` |
| `not_found` | An unknown roof entry, floor or material. |
| `bad_arguments` | No setting option; no target; both an id and `--at`; a `--direction` that is not a number or `auto`; `--at` that is not `x,y`; `--material`, `--floor` or `--at` with `default`. Exit code 2. |

### roof clear

Removes a roof entry, so its section follows the default again. The unused entries listed by `roof list` are removed the same way.

```
plynth roof clear rf1
```

```json
{"ok":true,"command":"roof clear","result":{"removed":"rf1"}}
```

An unknown id is `not_found`.

### roof types

Lists the roof types and the settings each one uses. It needs no project.

```
plynth roof types
```

```json
{"ok":true,"command":"roof types","result":{"types":[{"id":"flat","name":"Flat","uses":["overhang","parapet"]},{"id":"green","name":"Green","uses":["overhang","parapet"]},{"id":"gable","name":"Gable","uses":["pitch","direction","overhang"]},{"id":"hip","name":"Hip","uses":["pitch","overhang"]},{"id":"pyramid","name":"Pyramid","uses":["pitch","overhang"]},{"id":"dutch_gable","name":"Dutch gable","uses":["pitch","overhang","break_ratio"]},{"id":"jerkinhead","name":"Jerkinhead","uses":["pitch","direction","overhang","break_ratio"]},{"id":"shed","name":"Shed","uses":["pitch","direction","overhang"]},{"id":"sawtooth","name":"Sawtooth","uses":["pitch","direction","overhang"]},{"id":"gambrel","name":"Gambrel","uses":["pitch","direction","overhang","second_pitch","break_ratio"]},{"id":"mansard","name":"Mansard","uses":["pitch","overhang","second_pitch","break_ratio"]},{"id":"saltbox","name":"Saltbox","uses":["pitch","direction","overhang","ridge_offset"]},{"id":"butterfly","name":"Butterfly","uses":["pitch","direction","overhang","ridge_offset"]},{"id":"bonnet","name":"Bonnet","uses":["pitch","overhang","second_pitch","break_ratio"]},{"id":"clerestory","name":"Clerestory","uses":["pitch","direction","overhang","ridge_offset","rise"]},{"id":"a_frame","name":"A-frame","uses":["pitch","direction","overhang"]},{"id":"m_shaped","name":"M-shaped","uses":["pitch","direction","overhang"]},{"id":"barrel","name":"Barrel","uses":["direction","overhang","rise"]},{"id":"dome","name":"Dome","uses":["overhang","rise"]},{"id":"bow","name":"Bow","uses":["direction","overhang","rise"]},{"id":"cone","name":"Cone","uses":["pitch","overhang"]}]}}
```

`roof set` refuses a setting the type does not use. A value stored earlier for another type is kept and has no effect. When a type does not fit a section, the build makes its fallback type instead and reports `roof_type_fallback`.

| Type | Uses | What it builds | Fallback |
|---|---|---|---|
| `flat` | overhang, parapet | A flat layer, with a low wall round it when the parapet is above 0. With a parapet it has no overhang. | none |
| `green` | overhang, parapet | A flat roof topped with a planting layer, edged by the parapet or by a low strip along the eaves. | none |
| `gable` | pitch, direction, overhang | Two slopes falling away from a ridge along the direction, with gable walls at the ends. | none |
| `hip` | pitch, overhang | A slope rising from every edge of the section, meeting in hips, valleys and ridges. Works for any outline. | `gable` |
| `pyramid` | pitch, overhang | Every edge rises to one apex above the middle. Needs a section without holes or inward corners. | `hip` |
| `dutch_gable` | pitch, overhang, break_ratio | A hip roof with a small gable at the top of each hip end, cut at the break ratio of its height. | as `hip` |
| `jerkinhead` | pitch, direction, overhang, break_ratio | A gable whose ends are clipped by a small hip. The end walls reach the break ratio of the ridge height. | none |
| `shed` | pitch, direction, overhang | One slope falling toward one side. | none |
| `sawtooth` | pitch, direction, overhang | Bays 3 m wide, each a slope with a glazed upright face at its high side. | none |
| `gambrel` | pitch, direction, overhang, second_pitch, break_ratio | A barn roof: a gable with two slopes on each side, the lower at the pitch and the upper at the second pitch. | none |
| `mansard` | pitch, overhang, second_pitch, break_ratio | A hip roof with two slopes on every side: the lower at the pitch, the upper at the second pitch. | `gambrel` |
| `saltbox` | pitch, direction, overhang, ridge_offset | A gable whose ridge is moved off the middle by the ridge offset, so one side is longer. | none |
| `butterfly` | pitch, direction, overhang, ridge_offset | Two slopes falling inward to a valley along the direction, moved off the middle by the ridge offset. | none |
| `bonnet` | pitch, overhang, second_pitch, break_ratio | A hip roof with a flatter kick at the eaves at the second pitch. | `gable` |
| `clerestory` | pitch, direction, overhang, ridge_offset, rise | Two sheds at different heights with a band of glass as high as the rise between them. Needs a section without holes or inward corners. | `shed` |
| `a_frame` | pitch, direction, overhang | A steep gable whose slopes come down past the walls nearly to the ground. Needs a pitch of at least 45 and a section without holes or inward corners. | `gable` |
| `m_shaped` | pitch, direction, overhang | Two gables side by side along the direction, with a valley between them. | none |
| `barrel` | direction, overhang, rise | A vault along the direction, its top an arc as high as the rise. | `flat` |
| `dome` | overhang, rise | A dome as high as the rise over the section. Needs a section without holes or inward corners. | `flat` |
| `bow` | direction, overhang, rise | A curved shed rising by the rise toward its high side. | `flat` |
| `cone` | pitch, overhang | One face for each edge of the outline, all rising to one apex above the middle. On a round room it follows every arc segment, so a turret gets a smooth cone. The apex is as high as the pitch reaches from the nearest edge. Unlike the pyramid it also roofs outlines with inward corners, as long as the middle sees the whole outline. Needs a section without holes. | `hip` |

"none" means the type fits every section. A barrel, dome or bow whose rise would meet the walls steeper than 75 degrees is built flat.

**Roof problem codes.**

| Code | Severity | Meaning |
|---|---|---|
| `roof_type_fallback` | warning | The type does not fit the section (a hip roof on a section with an inward corner), so the build used the fallback type. The message says why. |
| `roof_type_unknown` | warning | The type is not registered, so the section is built flat. |
| `roof_section_unused` | warning | The entry's point lies in no section of its floor, or in a section another entry already governs. It has no effect. The `object` is the entry. |

### roof covering

Puts a covering such as thatch on the roof default, a roof entry or the section at a point, or takes it off. The covering replaces the roof's plain covering and fascia; the underside and the gable ends stay. Thatch is a thick layer with rounded eaves, verges and ridges, and it works on every roof type. It is part of the shell, so it has no asset swap.

| Form | What it changes |
|---|---|
| `roof covering default ...` | The roof default. |
| `roof covering rf1 ...` | The roof entry `rf1`. |
| `roof covering --floor f1 --at 3,2 ...` | The section of floor `f1` that contains the point. An entry is added when the section has none, with the settings that apply to it now. Without `--floor`, the first floor. |

| Option | Meaning |
|---|---|
| `--type <id or none>` | A covering, see `roof coverings`. `none` takes it off and takes no other option. A new covering is `thatch`. |
| `--thickness <metres>` | How thick the covering is, measured square to the roof, 0.05 to 1. Default 0.35. A thickness below the rounding lowers the rounding with it. |
| `--rounding <metres>` | The radius of the rounded eaves, verges and ridge, from 0 up to the thickness. Default 0.15. |
| `--material <id or none>` | A library material. Without one, the section's covering material is used. |
| `--library <folder>` | The library the material is checked in. |

```
plynth roof covering default --type thatch
plynth roof covering --floor f1 --at 3,2 --type thatch --thickness 0.45 --rounding 0.2
plynth roof covering rf1 --material straw_thatch
plynth roof covering rf1 --type none
```

```json
{"ok":true,"command":"roof covering","result":{"target":"default","covering":{"type":"thatch","thickness":0.35,"rounding":0.15,"material":null}}}
```

`target` is `default` or the roof entry that was changed or added. `covering` is `null` after `--type none`.

Refusals, with nothing changed:

| Code | When |
|---|---|
| `invalid_value` | An unknown covering (the message lists the known ones), a thickness or rounding out of range, or `--at` with a point that is in no roof section. |
| `not_found` | An unknown roof entry, floor or material. |
| `bad_arguments` | No option; no target; both an id and `--at`; `--floor` or `--at` with `default`; `--type none` with another option; `--at` that is not `x,y`. Exit code 2. |

### roof coverings

Lists the roof coverings. It needs no project.

```
plynth roof coverings
```

```json
{"ok":true,"command":"roof coverings","result":{"coverings":[{"id":"thatch","name":"Thatch"}]}}
```

### roof eaves

Lifts the eaves of the roof default or a roof entry at the corners, so they sweep up as on many Chinese and Japanese roofs. The lift is full at each corner and eases to nothing along the eave edge, and it fades out up the slope. The covering, the underside and the edges follow it in narrow flat strips, so the curve is smooth. Only gable, hip and dutch gable roofs lift their eaves. The lift is part of the shell, so it has no asset swap.

| Option | Meaning |
|---|---|
| `<target>` | Required. `default`, or a roof entry such as `rf1`. |
| `--lift <metres>` | How far the eaves rise at the corners, 0 to 1.5. 0 turns the lift off. |
| `--curve <share>` | How much of each eave edge the lift curves over, 0.1 to 0.5 of its length. Default 0.3. |

```
plynth roof eaves default --lift 0.6
plynth roof eaves rf1 --lift 0.4 --curve 0.4
plynth roof eaves rf1 --lift 0
```

```json
{"ok":true,"command":"roof eaves","result":{"roof":"default","type":"hip","eave_lift":0.6,"eave_curve":0.3,"lifted":true}}
```

`lifted` is false when the lift is 0 or the type does not lift its eaves. The value is kept for when you switch to a type that does. A lift or curve out of range is `invalid_value`, an unknown roof entry `not_found`, and neither `--lift` nor `--curve` `bad_arguments`.

### roof rafters

Shows timber rafter ends under the overhang of the roof default, a roof entry or a canopy, changes them, or takes them away. The rafters run square to each eave edge, from the outside wall face out to the eaves, tilted with the roof, and they stop clear of the hips. They follow lifted eaves. Each rafter can be swapped for a library asset, with Plynth's rafters as the fallback.

| Option | Meaning |
|---|---|
| `<target>` | Required. `default`, a roof entry such as `rf1`, or a canopy id. |
| `--spacing <metres>` | Rafter centre to centre, 0.2 to 3. Default 0.6. |
| `--width <metres>` | 0.02 to 0.5, less than the spacing. Default 0.075. |
| `--depth <metres>` | How deep each rafter hangs below the roof, 0.02 to 1. Default 0.2. |
| `--tail <metres>` | How far the rafters reach past the eaves, 0 to 1. Default 0. |
| `--material <id or none>` | A library material. `none` uses the deck default. |
| `--asset <id or none>` | A library asset for each rafter, tilted with the roof. Role `rafter` in `part roles`. |
| `--off` | Take the rafters away. It takes no other option. |
| `--library <folder>` | The library the material and the asset are checked in. |

```
plynth roof rafters default --spacing 0.8 --tail 0.15
plynth roof rafters cn1 --material dark_oak
plynth roof rafters rf1 --asset carved_rafter
plynth roof rafters default --off
```

```json
{"ok":true,"command":"roof rafters","result":{"roof":"default","rafters":{"spacing":0.8,"width":0.075,"depth":0.2,"tail":0.15,"material":null,"asset":null}}}
```

`rafters` is `null` after `--off`. The first command on a roof without rafters starts from the defaults. To swap the rafters of the roof default with `part asset`, name it `roof`: `plynth part asset roof --asset carved_rafter`.

Refusals, with nothing changed: `invalid_value` for a value out of range or a width not less than the spacing, `not_found` for an unknown roof entry, canopy, material or asset, `bad_arguments` for `--off` with another option.

### Canopies

A canopy is a roof over an open area with no walls under it: a porch roof, a veranda, a carport or a deep slab over a terrace. You draw its outline on the plan. The build makes a slab from its height up, with a soffit underneath and a fascia round its edges, and puts its roof type on top, the way a roof section is built. Where the outline meets the building it stops at the outer wall face, and where it meets the main roof it is cut back to the roof's eaves, so the two join without a gap. Posts are columns placed under it with `column add`.

A canopy entry looks like this:

```json
{"id":"cn1","floor":"f1","outline":[[5.0,3.0],[8.0,3.0],[8.0,7.0],[5.0,7.0]],"area":12.0,"height":2.7,"thickness":0.25,"roof":{"type":"flat","pitch":30.0,"overhang":0.0,"parapet":0.0,"direction":null,"second_pitch":15.0,"break_ratio":0.5,"ridge_offset":0.0,"rise":1.0},"material":null,"underside_material":null,"fascia_material":null,"problems":[]}
```

| Field | Meaning |
|---|---|
| `outline` | The outline on the plan as `[x, y]` pairs in metres, the first point not repeated. |
| `area` | Square metres inside the outline. |
| `height` | The underside above the floor's level, in metres. |
| `thickness` | How deep the slab is. A flat type with parapet 0 is a plain slab this deep with a fascia band all round. |
| `roof` | The roof on top, with the settings of `roof set`. `direction` is `null` for automatic. `second_pitch`, `break_ratio`, `ridge_offset` and `rise` only matter for types that list them in `roof types`. |
| `material`, `underside_material`, `fascia_material` | The covering, the soffit and the edges. `null` uses the project's roof or flat roof default for the covering and the neutral soffit and fascia looks for the rest. |
| `problems` | The build problems about this canopy, each with `code`, `severity` and `message`. See below. |

The canopy commands follow the edit rules of every command that changes the plan: they take an edit session and are `locked` while the app has the project open without one. `canopy list` only reads.

### canopy add

Adds a canopy to a floor.

| Option | Meaning |
|---|---|
| `--points <x,y> ...` | Required. Three or more points in metres, separated by spaces. One quoted value with spaces or semicolons works too. For a negative first coordinate write `--points="-2,1 0,1 0,4 -2,4"`. |
| `--floor <id>` | Default: the first floor. |
| `--height <metres>` | The underside above the floor's level, 1 to 20. Default 2.7. |
| `--thickness <metres>` | The slab, 0.05 to 1. Default 0.25. |
| `--type <id>` | A roof type. See `roof types`. Default: `flat`. |
| `--pitch <degrees>` | The slope, as in `roof set`. A pitched type needs 5 to 75. Default 30. |
| `--overhang <metres>` | How far the roof reaches past the outline, 0 to 2. Default 0. |
| `--parapet <metres>` | The low wall round a flat top, 0 to 3. Default 0. |
| `--direction <degrees or auto>` | The ridge direction or the way a shed roof falls, as in `roof set`. Default: `auto`. |
| `--second-pitch <degrees>`, `--break-ratio <ratio>`, `--ridge-offset <share>`, `--rise <metres>` | The settings of the two pitch and curved types: 0 to 75, 0.1 to 0.9, -0.45 to 0.45 and 0.1 to 10. |
| `--material <id or none>`, `--underside-material <id or none>`, `--fascia-material <id or none>` | Materials from the library. |
| `--library <folder>` | The library the materials are checked in. Default: the one in the settings. |

```
plynth canopy add --points 5,3 8,3 8,7 5,7
plynth canopy add --points 5,3 8,3 8,7 5,7 --type shed --pitch 15 --direction 0 --height 2.4
plynth canopy add --points="-2,1 0,1 0,4 -2,4" --type gable --pitch 30 --overhang 0.2
```

```json
{"ok":true,"command":"canopy add","result":{"id":"cn1","floor":"f1","outline":[[5.0,3.0],[8.0,3.0],[8.0,7.0],[5.0,7.0]],"area":12.0,"height":2.7,"thickness":0.25,"roof":{"type":"flat","pitch":30.0,"overhang":0.0,"parapet":0.0,"direction":null,"second_pitch":15.0,"break_ratio":0.5,"ridge_offset":0.0,"rise":1.0},"material":null,"underside_material":null,"fascia_material":null,"problems":[]}}
```

The answer is the canopy entry. Refusals, with nothing changed:

| Code | When |
|---|---|
| `invalid_value` | Fewer than three points, an outline that crosses itself or encloses 0.01 square metres or less, an unknown roof type, a pitched type with a pitch below 5, or a number out of range. |
| `not_found` | An unknown floor or material. |
| `bad_arguments` | No `--points`, a point that is not `x,y`, or a `--direction` that is not a number or `auto`. Exit code 2. |

### canopy set

Changes a canopy. Give its id and at least one of the options of `canopy add` except `--floor`. What you leave out stays. `--points` replaces the whole outline. `none` clears a material. All changes are one step.

```
plynth canopy set cn1 --type gable --pitch 25 --direction 90
plynth canopy set cn1 --height 2.5 --fascia-material none
```

The answer is the canopy entry. An unknown canopy is `not_found`, a bad value `invalid_value`, no option or a point that is not `x,y` `bad_arguments`.

### canopy remove

```
plynth canopy remove cn1
```

```json
{"ok":true,"command":"canopy remove","result":{"removed":"cn1"}}
```

An unknown canopy is `not_found`. `item remove` and `opening remove` refuse a canopy id with `invalid_value` and point to `canopy remove`.

### canopy list

Lists the canopies of every floor, or of one floor with `--floor <id>`.

```
plynth canopy list --floor f1
```

```json
{"ok":true,"command":"canopy list","result":{"canopies":[{"id":"cn1","floor":"f1","outline":[[10.0,10.0],[12.0,10.0],[12.0,12.0],[10.0,12.0]],"area":4.0,"height":2.7,"thickness":0.25,"roof":{"type":"flat","pitch":30.0,"overhang":0.0,"parapet":0.0,"direction":null,"second_pitch":15.0,"break_ratio":0.5,"ridge_offset":0.0,"rise":1.0},"material":null,"underside_material":null,"fascia_material":null,"problems":[{"code":"canopy_unsupported","severity":"warning","message":"Canopy cn1 has no post, wall or deck under it, so it is built as a cantilever."}]}]}}
```

An unknown floor is `not_found`.

**Canopy problem codes.** The entry lists them, and `build --check` and the build report list them with the canopy as the `object`.

| Code | Severity | Meaning |
|---|---|---|
| `canopy_outline_invalid` | error | The outline crosses itself, or nothing of it is left outside the building and under the roof. The canopy is left out. |
| `canopy_type_fallback` | warning | The roof type is unknown or does not fit the outline, so the build used a fallback type, as for `roof_type_fallback`. The message says which and why. |
| `canopy_unsupported` | warning | No column, wall or deck lies under the canopy within 0.3 m of its outline. It is built anyway, as a cantilever. A generator item holds nothing up, because generators are not built. |

### Overhanging upper floors

An upper floor overhangs where its walls reach past the walls of the floor below, for example a jettied storey or a first floor over a carport. There is no setting and no command for it: draw the outer walls of the upper floor where they belong, with `wall draw --floor`, and close a room in them as usual. A canopy is not needed.

```
plynth floor add
plynth wall draw --floor f2 --from-x 1 --from-y 3 --to-x 9 --to-y 3
```

The build then does this for the part of the upper floor that is not above the floor below:

- The slab gets an underside there in the soffit look, not the ceiling of the room below.
- A fascia board 0.02 m deep runs along the free edges of the overhang, from the underside of the slab to its top. It is the object `<floor>_Overhang` of the floor below, in the fascia look with the roof edge material.
- The roof of the floor below stops at the walls above it, and the roof of any lower floor that would rise into the overhang is cut back under it.

An overhang that reaches more than 3 m past the walls of the floor below is still built, and the build reports `floor_overhang`:

| Code | Severity | Meaning |
|---|---|---|
| `slat_screen_wall_missing`, `slat_screen_outside_wall`, `slat_screen_too_many` | warning | The slat screen problems listed under `slat-screen list`. The `object` is the screen. |
| `floor_overhang` | warning | The upper floor reaches further past the walls of the floor below than stands without posts or brackets. The `floor` and `object` are the upper floor. The message says how far. |

### Slat screens

A slat screen is a row of slats standing in front of one face of a wall, for example vertical timber battens beside a window or a glass balcony. It stands `--offset` metres out from the wall face, so it never cuts an opening. The slats are plain boxes joined into one object, `<floor>_<id>_SlatScreen`, with the grain running along each slat. In the unreal profile one simple collision box covers the screen. The slat screen commands follow the edit rules of every command that changes the plan; `slat-screen list` only reads.

A slat screen entry looks like this:

```json
{"id":"sl1","floor":"f1","wall":"w1","side":"left","start":null,"end":null,"offset":0.1,"bottom":0.0,"top":null,"slat_width":0.06,"slat_depth":0.04,"gap":0.04,"direction":"vertical","material":null,"slats":40,"problems":[]}
```

| Field | Meaning |
|---|---|
| `wall`, `side` | The wall and the face of it the screen stands on, `left` or `right` seen from the wall's first point toward its second. |
| `start`, `end` | The stretch of wall covered, in metres along the wall. `null` is the wall's start or end. |
| `offset` | The gap from the wall face to the back of the slats. |
| `bottom`, `top` | Heights above the floor's level. `top` `null` is the wall's height. |
| `slat_width`, `slat_depth`, `gap` | The size of each slat across the screen and out from the wall, and the space between slats. |
| `direction` | `vertical` (upright slats side by side) or `horizontal` (level slats stacked up the wall). |
| `material` | A library material, or `null` for the project's deck default, a timber look. |
| `slats` | How many slats fit. They are spread evenly and centred, so the first and last stay inside the range. |
| `problems` | The build problems about this screen. |

### slat-screen add

Adds a screen in front of a wall.

| Option | Meaning |
|---|---|
| `--wall <id>` | Required. The wall of the screen. |
| `--side <left or right>` | The wall face. Default `right`. |
| `--start <metres>`, `--end <metres>` | The stretch of wall covered. Default: the whole wall. |
| `--offset <metres>` | Gap from the wall face, 0 to 2. Default 0.1. |
| `--bottom <metres>`, `--top <metres>` | Heights above the floor, 0 to 20. Defaults: 0 and the wall's height. |
| `--slat-width <metres>`, `--slat-depth <metres>`, `--gap <metres>` | 0.01 to 0.5, 0.01 to 0.5 and 0.005 to 1. Defaults 0.06, 0.04 and 0.04. |
| `--direction <vertical or horizontal>` | Default `vertical`. |
| `--material <id or none>` | A library material. |
| `--library <folder>` | The library the material is checked in. Default: the one in the settings. |

```
plynth slat-screen add --wall w1 --side left
plynth slat-screen add --wall w1 --side left --start 1 --end 3 --top 2.4 --slat-width 0.08 --gap 0.05
```

An unknown wall is `not_found`, a bad value `invalid_value`, a side that is not `left` or `right` `bad_arguments`. The answer is the screen entry.

### slat-screen set

Changes a screen. Give its id and at least one option of `slat-screen add`. What you leave out stays. `--full-length` clears `--start` and `--end`, `--full-height` clears `--top`, and `--material none` clears the material. All changes are one step. An unknown screen is `not_found`.

```
plynth slat-screen set sl1 --gap 0.1 --direction horizontal
```

### slat-screen remove

Removes a screen. An unknown screen is `not_found`. `wall remove` refuses a screen id with `invalid_value` and points to `slat-screen remove`. It also refuses a wall that has a screen before it (`in_use`); `wall remove --cascade` removes the screens with the wall.

```
plynth slat-screen remove sl1
```

### slat-screen list

Lists the screens of every floor, or of one floor with `--floor <id>`, as `{"slat_screens":[...]}`.

**Slat screen problem codes.** The entry lists them, and `build --check` and the build report list them with the screen as the `object`.

| Code | Severity | Meaning |
|---|---|---|
| `slat_screen_wall_missing` | warning | The wall of the screen is gone. The screen is left out. |
| `slat_screen_outside_wall` | warning | The range or top reaches past the wall, so the screen is cut to fit, or nothing is left and it is left out. |
| `slat_screen_too_many` | warning | More than 2000 slats would fit. The screen is left out. |

### Columns and open walls

A column stands on a floor at a point, from the floor's level up to its height. The default height is the floor's ceiling height, so a column carries the slab or roof above it. A column is made of a shaft, an optional square plinth at the foot (`--base`) and an optional square capital at the top (`--capital`). The shaft has one of the registered shapes: `round`, `square`, `tapered` (a round column that narrows toward the top) and `octagon`. `column list` shows the shapes. The build makes each column one object named `<floor>_<column>_Column` with plain mesh, in the outside wall look unless the column has a material, with collision over the whole column.

A wall can be open instead of solid. An open wall still bounds rooms and carries the slab and roof, but the build makes no wall there: no faces, no trim, no collision, no openings. A beam can run along its top. Use it for a veranda, a car park or a porch held up by columns. The slab and the roof reach the outer face of an open wall as they do for any wall. A door or window on a wall that is open is left out of the build, with the warning `opening_on_open_wall`. A beam is the object `<floor>_<wall>_Beam`.

A free standing roof on columns is a canopy: draw the canopy over the columns. Columns within 0.3 m of the canopy's outline count as its posts, so the build does not report `canopy_unsupported`.

A column entry looks like this:

| Field | Meaning |
|---|---|
| `id`, `floor` | The column and its floor. |
| `x`, `y` | The place on the plan, in metres. |
| `shape` | `round`, `square`, `tapered` or `octagon`. |
| `width` | Diameter or side at the foot, 0.05 to 2. |
| `top_width` | Width at the top, or null for the shape's own (the same as `width`, three quarters of it for `tapered`). |
| `height`, `height_used` | The own height, or null; and the height that applies. |
| `base`, `capital` | Heights of the plinth and capital blocks, 0 to 2. |
| `rotation` | Degrees. |
| `material` | A library material, or null. |
| `problems` | The build problems about this column. |

### column add

Adds a column.

| Option | Meaning |
|---|---|
| `--x <metres>`, `--y <metres>` | Required. The place on the plan. |
| `--floor <id>` | The floor. Default: the first floor. |
| `--shape <id>` | Default `round`. |
| `--width <metres>` | Default 0.3. |
| `--top-width <metres>` | Width at the top. |
| `--height <metres>` | Default: the floor's ceiling height. |
| `--base <metres>`, `--capital <metres>` | Plinth and capital heights. Default 0. |
| `--rotation <degrees>` | Default 0. |
| `--material <id>` | A library material. |
| `--library <folder>` | The library the material is checked in. Default: the one in the settings. |

```
plynth column add --x 1 --y 1
plynth column add --x 4 --y 1 --shape tapered --width 0.4 --base 0.2 --capital 0.2
```

An unknown floor is `not_found`, an unknown shape or a value out of range `invalid_value`. The answer is the column entry.

### column set

Changes a column. Give its id and at least one option of `column add` except `--floor`. What you leave out stays. `--top-width none`, `--height none` and `--material none` clear the value. All changes are one step. An unknown column is `not_found`.

```
plynth column set cl1 --x 2 --y 1.5 --shape square
```

### column remove

Removes a column. An unknown column is `not_found`.

```
plynth column remove cl1
```

### column list

Lists the columns of every floor, or of one floor with `--floor <id>`, and the column shapes, as `{"columns":[...],"shapes":[{"id":"round","name":"Round"},...]}`.

**Column and open wall problem codes.** The entry lists them, and `build --check` and the build report list them.

| Code | Severity | Meaning |
|---|---|---|
| `column_inside_wall` | warning | The column's centre lies inside a solid wall. It is built anyway. The `object` is the column. |
| `column_unknown_shape` | warning | The shape is not registered. The column is left out. |
| `open_wall_beam_too_deep` | warning | The beam is deeper than the wall is high, so it is cut to the wall's height. The `object` is the wall. |
| `opening_on_open_wall` | warning | The opening is on an open wall, so it is left out. The `object` is the opening. |

### Pergolas

A pergola is an open frame over an outline: posts, beams along the outline and rafters across it. Nothing covers it, so the sky shows between the rafters. Use it over a terrace, a deck or a patio.

The beams run along every edge of the outline, with their underside `--height` above the floor's level. Posts stand under the beams, one at each corner and more along an edge so that no two are further apart than `--post-spacing`. The post shape is a column shape (`column list`). An edge that lies within 0.3 m of a solid wall gets no posts: its beam is a ledger fixed to the wall, and the corner where a free edge meets it still gets a post. Rafters run along `--direction` (degrees on the plan) at `--rafter-spacing` or less between centres, on top of the beams and cut to the outline. With automatic direction they run across the longest edge, so they span the short way. `--slat-spacing` above 0 lays battens, as wide and deep as a rafter, across the rafters on top of them, that far apart (the gap).

The build makes each pergola one object named `<floor>_<pergola>_Pergola` with plain mesh, in the deck look (or the pergola's material), with collision over the posts and the beams. Posts take `--post-material`, or the beams' look when it is not set. A plan without pergolas is built exactly as before.

A pergola entry looks like this:

| Field | Meaning |
|---|---|
| `id`, `floor` | The pergola and its floor. |
| `outline` | The points on the plan, `[[x, y], ...]` in metres. |
| `height` | Underside of the beams above the floor, 1 to 8. |
| `direction`, `direction_used` | The own direction in degrees, or null; and the direction that applies. |
| `post_shape`, `post_width`, `post_spacing` | The posts. |
| `beam_depth`, `beam_width` | The beams along the outline. |
| `rafter_depth`, `rafter_width`, `rafter_spacing` | The rafters. |
| `slat_spacing` | Gap between battens, 0.02 or more, 0 for none. |
| `covering` | `slats`, `glass`, or null for none. |
| `material`, `post_material` | Library materials, or null. |
| `posts`, `ledger_edges`, `rafters`, `battens` | How many of each the build makes. |
| `problems` | The build problems about this pergola. |

### pergola add

Adds a pergola.

| Option | Meaning |
|---|---|
| `--points <x,y ...>` | The outline on the plan, three or more points in metres. Required. |
| `--floor <id>` | The floor. Default: the first floor. |
| `--height <m>` | Underside of the beams above the floor, 1 to 8. Default 2.6. |
| `--direction <degrees or auto>` | The way the rafters run. Default `auto`. |
| `--post-shape <id>` | A column shape. Default `square`. |
| `--post-width <m>`, `--post-spacing <m>` | Post width (default 0.15) and most distance between posts (default 3). |
| `--beam-depth <m>`, `--beam-width <m>` | Beam size. Defaults 0.2 and 0.1. |
| `--rafter-depth <m>`, `--rafter-width <m>`, `--rafter-spacing <m>` | Rafter size and most distance between centres. Defaults 0.15, 0.05 and 0.4. |
| `--slat-spacing <m>` | Gap between battens laid across the rafters, 0.02 or more. Default 0, none. |
| `--covering <none, slats or glass>` | What lies on top of the rafters. `slats` lays battens (gap `--slat-spacing`, 0.05 when it is 0); `glass` puts one pane on the rafters, in the glass look, with no collision. Default `none`. |
| `--material <id>`, `--post-material <id>` | Library materials. |

```
plynth pergola add --points 0,0 4,0 4,3 0,3
plynth pergola add --points 0,0 6,0 6,4 0,4 --post-shape round --post-width 0.2 --slat-spacing 0.2
```

An unknown floor is `not_found`. An outline that crosses itself, has no area or needs too many posts or rafters, an unknown post shape, or a value out of range is `invalid_value`. The answer is the pergola entry.

### pergola set

Changes a pergola. Give its id and at least one option of `pergola add` except `--floor`. What you leave out stays. `--direction auto` and `--material none` clear the value. All changes are one step. An unknown pergola is `not_found`.

```
plynth pergola set pg1 --height 2.8 --rafter-spacing 0.3
```

### pergola remove

Removes a pergola. An unknown pergola is `not_found`.

### pergola list

Lists the pergolas of every floor, or of one floor with `--floor <id>`, as `{"pergolas":[...]}`.

**Pergola problem codes.** The entry lists them, and `build --check` and the build report list them.

| Code | Severity | Meaning |
|---|---|---|
| `pergola_outline_invalid` | error | The outline has fewer than three points, no area, or crosses itself. The pergola is left out. |
| `pergola_too_many_parts` | error | It would need more than 200 posts or 400 rafters or battens. The pergola is left out. Use wider spacing. |
| `pergola_post_shape_unknown` | warning | The post shape is not registered. The pergola has no posts. |

### Awnings

An awning is a cover that stands out from one face of a wall, for example over a shop front or a door. It is built from the pieces of its style: cloth, a hanging valance and a frame, as closed solids joined into one object, `<floor>_<id>_Awning`. The styles are `sloped` (the cloth falls from the wall to the front by `--pitch`), `box` (a closed box of cloth) and `dome` (a quarter dome; the pitch is not used). `awning styles` lists them. An awning's collision follows its pieces, so people can stand under it. The awning commands follow the edit rules of every command that changes the plan; `awning list` and `awning styles` only read.

An awning entry looks like this:

```json
{"id":"aw1","floor":"f1","wall":"w1","side":"left","start":null,"end":null,"height":2.4,"projection":1.2,"pitch":20.0,"valance":0.2,"style":"sloped","material":null,"frame_material":null,"problems":[]}
```

| Field | Meaning |
|---|---|
| `wall`, `side` | The wall and the face of it the awning stands on, `left` or `right` seen from the wall's first point toward its second. |
| `start`, `end` | The stretch of wall covered, in metres along the wall. `null` is the wall's start or end. |
| `height` | Where the awning meets the wall, above the floor's level. |
| `projection` | How far it stands out from the wall face. |
| `pitch` | How steeply it falls toward the front, in degrees. |
| `valance` | The depth of the strip that hangs from the front edge. 0 for none. |
| `style` | An awning style id. |
| `material`, `frame_material` | Library materials for the cloth and the frame, or `null` for the neutral look and the project's frame default. |
| `problems` | The build problems about this awning. |

### awning add

Adds an awning on a wall face.

| Option | Meaning |
|---|---|
| `--wall <id>` | Required. The wall of the awning. |
| `--side <left or right>` | The wall face. Default `right`. |
| `--start <metres>`, `--end <metres>` | The stretch of wall covered. Default: the whole wall. |
| `--height <metres>` | Where it meets the wall, 0.5 to 20. Default 2.4. |
| `--projection <metres>` | How far it stands out, 0.2 to 4. Default 1.2. |
| `--pitch <degrees>` | 0 to 60. Default 20. |
| `--valance <metres>` | 0 to 1. Default 0.2. |
| `--style <id>` | A style from `awning styles`. Default `sloped`. |
| `--material <id or none>`, `--frame-material <id or none>` | Library materials. |
| `--library <folder>` | The library the materials are checked in. Default: the one in the settings. |

```
plynth awning add --wall w1 --side left
plynth awning add --wall w1 --side left --start 1 --end 3 --height 2.8 --projection 1.6 --style dome
```

An unknown wall is `not_found`, a bad value or an unknown style `invalid_value`, a side that is not `left` or `right` `bad_arguments`. The answer is the awning entry.

### awning set

Changes an awning. Give its id and at least one option of `awning add`. What you leave out stays. `--full-length` clears `--start` and `--end`, and `--material none` or `--frame-material none` clears a material. All changes are one step. An unknown awning is `not_found`.

```
plynth awning set aw1 --projection 2 --style box
```

### awning remove

Removes an awning. An unknown awning is `not_found`.

```
plynth awning remove aw1
```

### awning list

Lists the awnings of every floor, or of one floor with `--floor <id>`, as `{"awnings":[...]}`.

### awning styles

Lists the awning styles as `{"styles":[{"id":"box","name":"Box"},...]}`.

**Awning problem codes.** The entry lists them, and `build --check` and the build report list them with the awning as the `object`.

| Code | Severity | Meaning |
|---|---|---|
| `awning_wall_missing` | warning | The wall of the awning is gone. The awning is left out. |
| `awning_outside_wall` | warning | The range reaches past the wall, so the awning is cut to fit, or nothing is left and it is left out. |
| `awning_style_unknown` | warning | The style is not known, so the sloped style is built. |

### Bands and cornices

A band is a moulding that runs along the outside faces of the walls of one floor: a string course between floors, a plinth, or a cornice under the roof. It follows the outside face of the solid walls (the faces that look into no room), so corners are mitred, curved walls and rounded corners are followed and it needs no wall list. It is broken where an opening reaches into its height (and a little wider when that opening has a surround), and where the walls are lower than the band. The band is one object, `<floor>_<id>_Band` (`_Cornice` for a cornice), with collision that follows its profile. A plan without bands is built as before.

A band is a `band`, which sits with its bottom `--height` metres above the floor (half the ceiling height when you give none), or a `cornice`, which ends at the top of the walls. The shape comes from a trim profile (`trim profiles` lists them): `square` is a plain rectangle, `bevel` a chamfer, `rounded`, `classic`, `cove`, and `string_course` and `cornice` are classic mouldings. A profile from the library works too.

A band entry looks like this:

```json
{"id":"bd1","floor":"f1","kind":"band","profile":"square","height":null,"profile_height":0.2,"profile_depth":0.1,"walls":[],"material":null,"problems":[]}
```

| Field | Meaning |
|---|---|
| `kind` | `band` or `cornice`. |
| `profile` | The trim profile id. |
| `height` | The bottom of the band above the floor's level, or `null`: half the ceiling height for a band, the wall top for a cornice. |
| `profile_height`, `profile_depth` | How tall the moulding is and how far it stands out from the wall. |
| `walls` | The walls it runs along. Empty is every outside face of the floor. |
| `material` | A library material, or `null` for the project's wall default. |
| `problems` | The build problems about this band. |

**Band problem codes.** The entry lists them, and `build --check` and the build report list them with the band as the `object`.

| Code | Severity | Meaning |
|---|---|---|
| `band_wall_missing` | warning | A wall the band lists is gone. The band skips it, or is left out when none of its walls is left. Deleting a wall keeps the bands that list it. |
| `band_no_face` | warning | Nothing of the band stands on this floor: no solid wall is tall enough for it, or openings cut every face away. It is left out. |
| `band_profile_missing` | warning | The profile is not registered, so the square profile is used. |

### band add

Adds a band or cornice to a floor.

| Option | Meaning |
|---|---|
| `--floor <id>` | The floor. Default: the first floor. |
| `--kind <band or cornice>` | Default `band`. |
| `--profile <id>` | The trim profile. Default `square`. An unknown profile is `not_found`. |
| `--height <metres>` | The bottom of the band above the floor, 0 to 100. Default: half the ceiling height. A cornice ends at the top of the walls unless you give it. |
| `--profile-height <metres>`, `--profile-depth <metres>` | 0.02 to 2 and 0.01 to 1.5. Defaults 0.2 and 0.1. |
| `--walls <id,id>` | The walls it runs along, separated by commas. Default: every outside face of the floor. |
| `--material <id or none>` | A library material. |
| `--library <folder>` | The library the material is checked in. Default: the one in the settings. |

```
plynth band add
plynth band add --kind cornice --profile cornice --profile-height 0.3 --profile-depth 0.25
plynth band add --profile string_course --height 2.9 --walls w1,w2
```

An unknown floor or wall is `not_found`, a bad value `invalid_value`, a kind that is not `band` or `cornice` `bad_arguments`. The answer is the band entry.

### band set

Changes a band. Give its id and at least one option of `band add`. What you leave out stays. `--wall-top` clears `--height`, `--all-walls` clears `--walls` and `--material none` clears the material. All changes are one step. An unknown band is `not_found`.

```
plynth band set bd1 --profile-height 0.3 --profile bevel
plynth band set bd1 --all-walls --wall-top
```

### band remove

Removes a band or cornice. An unknown band is `not_found`.

```
plynth band remove bd1
```

### band list

Lists the bands of every floor, or of one floor with `--floor <id>`, as `{"bands":[...]}`.

### Frames

A frame is a deep open box that stands out from a span of a wall over one or more floors, as round a balcony or a group of windows on a modern villa or apartment block. It reaches from the level of the lowest floor to the top of the slab of the highest floor, so it joins the slabs it passes. It has two sides, and a top and a bottom when they are on. Put frames on some floors and not on others to get the staggered look. Frames belong to the plan, not to a floor; a plan without frames is built as before.

A frame is the object `<id>_Frame`. When it stands out more than 0.05 m it also has collision, one box for each piece, and so does an opening surround that deep (one convex piece for each stretch of the frame).

A frame entry looks like this:

```json
{"id":"fr1","wall":"w1","start":1.0,"end":3.0,"side":null,"from_floor":"f1","to_floor":"f2","depth":0.6,"thickness":0.3,"top":true,"bottom":true,"material":null,"problems":[]}
```

| Field | Meaning |
|---|---|
| `wall`, `start`, `end` | A wall of the lowest floor and the stretch of it, in metres along its centre line. The frame stands on that face at the same place on every floor. |
| `side` | `left` or `right` seen from the wall's first point toward its second, or `null` for the face that looks into no room. |
| `from_floor`, `to_floor` | The lowest and highest floor of the frame. |
| `depth`, `thickness` | How far it stands out from the wall and the width of each side seen from the front. |
| `top`, `bottom` | Whether those sides are there. |
| `material` | A library material, or `null` for the project's wall default. |
| `problems` | The build problems about this frame. |

| Code | Severity | Meaning |
|---|---|---|
| `frame_floor_missing` | warning | A floor of the frame is not in the plan, or the floors are the wrong way round. The frame is left out. |
| `frame_wall_missing` | warning | The wall is not on the lowest floor. The frame is left out. |
| `frame_outside_wall` | warning | The span reaches past the wall, so the frame is cut to fit, or nothing is left and it is left out. |
| `frame_on_sloped_wall` | warning | The wall leans or has a batter. The frame is left out. |

### frame add

Adds a frame.

| Option | Meaning |
|---|---|
| `--wall <id>` | Required. The wall that gives the face and the span. |
| `--start <metres>`, `--end <metres>` | The stretch of wall. Defaults 0 and 1. |
| `--side <left or right or auto>` | The wall face. Default `auto`. |
| `--from-floor <id>`, `--to-floor <id>` | The lowest and highest floor. Defaults: the floor of the wall, and the lowest floor. |
| `--depth <metres>`, `--thickness <metres>` | 0.01 to 3 and 0.02 to 2. Defaults 0.6 and 0.3. |
| `--top <on or off>`, `--bottom <on or off>` | Whether the top and bottom sides are there. Default `on`. |
| `--material <id or none>` | A library material. |

```
plynth frame add --wall w1 --start 1 --end 3
plynth frame add --wall w1 --start 1 --end 4 --to-floor f3 --depth 0.8 --bottom off
```

An unknown wall or floor is `not_found`, a bad value or floors the wrong way round `invalid_value`. The answer is the frame entry.

### frame set

Changes a frame. Give its id and at least one option of `frame add`. What you leave out stays. All changes are one step. An unknown frame is `not_found`.

```
plynth frame set fr1 --depth 1 --top off
```

### frame remove

Removes a frame. An unknown frame is `not_found`.

```
plynth frame remove fr1
```

### frame list

Lists the frames of the plan as `{"frames":[...]}`.

### tower add

Adds a round tower. On every floor of a range it makes points round a circle, curved walls joining them and a room inside, as one step. Openings, cladding and roofs then work on it like on any other wall.

| Option | Meaning |
|---|---|
| `--centre <x,y>` | The centre on the plan, in metres. Required. |
| `--radius <metres>` | Radius to the centre line of the wall, 0.5 to 50. Required. |
| `--thickness <metres>` | Wall thickness, less than the radius. Default 0.2. |
| `--arcs <n>` | How many curved walls make the circle, 2 to 16. Default 4. |
| `--from-floor <id>`, `--to-floor <id>` | The lowest and highest floor. Defaults: the first and the last floor. |

```
plynth tower add --centre 5,5 --radius 3
plynth tower add --centre 12,4 --radius 2.5 --arcs 8 --from-floor f1 --to-floor f3
```

The answer holds the tower and, for each floor, the room, the walls and the points it made. The app's Tower tool (key N) does the same with a drag.

### Stair cores

A stair core is the walls round a stair, running up through a range of floors. You give it an outline and the lowest and highest floor. On every floor of the range the build adds walls along the outline (the same walls as any other: thickness, material, trim, collision), a door in the middle of one edge, and cuts one shaft through every slab between the floors of the range. The stair inside is an ordinary stair. A stair that spans several floors or a landing is whatever `stair add` makes there; the core does not know about them.

The walls are made at build time and are not on any floor, so `wall list` does not show them and a plan without cores is built exactly as before. The lowest floor of the range gets a floor inside the core and the highest gets a ceiling, so the core is closed at the foot and under the roof. The shaft is the outline pushed in by half the wall thickness, the clear area inside the walls. A core on one floor has walls and a door but no shaft. The object names in the build are `<core>_<floor>_w<n>` for walls and `<core>_<floor>_d` for the door.

A stair core entry looks like this:

```json
{"id":"sk1","from_floor":"f1","to_floor":"f3","outline":[{"x":6.0,"y":3.0},{"x":9.0,"y":3.0},{"x":9.0,"y":6.0},{"x":6.0,"y":6.0}],"thickness":0.2,"material":null,"door_edge":2,"door_width":0.9,"door_height":2.1,"floors":3,"shaft_area":7.84,"problems":[]}
```

| Field | Meaning |
|---|---|
| `from_floor`, `to_floor` | The lowest and the highest floor of the core, both included. |
| `outline` | A simple polygon along the centre line of the walls. |
| `thickness`, `material` | The wall thickness and the library material of both faces, or `null` for the project's wall default. |
| `door_edge` | The outline edge, counted from 0, that has the door. Edge n runs from point n to the next point. |
| `door_width`, `door_height` | The size of the door. |
| `floors` | How many floors the core runs through. 0 when a floor it names is missing. |
| `shaft_area` | The clear area inside the walls, in square metres. |
| `problems` | The build problems about this core. |

### stair-core add

Adds a core.

| Option | Meaning |
|---|---|
| `--rect <x,y,width,depth>` | The outline as a rectangle, in metres. Give this or `--points`. |
| `--points <x,y ...>` | The outline as at least three points, each as `x,y`. |
| `--from-floor <id>`, `--to-floor <id>` | The lowest and highest floor. Defaults: the first and the last floor. |
| `--door <north, east, south or west>` | The side that has the door on every floor. Default `south`. |
| `--door-edge <n>` | The outline edge that has the door, instead of `--door`. |
| `--door-width <metres>`, `--door-height <metres>` | 0.5 to 3 and 1.5 to 4. Defaults 0.9 and 2.1. |
| `--thickness <metres>` | 0.05 to 1. Default 0.2. |
| `--material <id or none>` | A library material. |
| `--kind stair\|lift` | `stair` for walls round a stair (the default), or `lift` for a lift shaft. |
| `--pit <metres>` | Lifts: depth of the pit below the lowest floor, 0 to 3. Default 1.2. |
| `--overrun <metres>` | Lifts: height of the shaft above the highest ceiling, through the roof, 0 to 6. Default 1. |
| `--car yes\|no` | Lifts: a lift car at the lowest floor. Default yes. |
| `--lift-door-asset <id or none>`, `--car-asset <id or none>` | Lifts: library assets in place of Plynth's lift door on every floor and of Plynth's car. |
| `--library <folder>` | The library the material and assets are checked in. Default: the one in the settings. |

```
plynth stair-core add --rect 6,3,3,3
plynth stair-core add --rect 6,3,2,2 --kind lift --pit 1.2 --overrun 1 --door south
plynth stair-core add --points "6,3 9,3 9,6 6,6" --from-floor f1 --to-floor f3 --door west
```

An unknown floor is `not_found`. A lowest floor above the highest, an outline that crosses itself, a door edge too short for the door and a bad value are `invalid_value`. A missing outline, a door side that is not one of the four and giving both `--rect` and `--points` are `bad_arguments`. The answer is the core entry.

### stair-core set

Changes a core. Give its id and at least one option of `stair-core add`. What you leave out stays. All changes are one step. An unknown core is `not_found`.

```
plynth stair-core set sk1 --to-floor f2 --door north
```

### stair-core remove

Removes a core. The stairs inside it stay. An unknown core is `not_found`.

```
plynth stair-core remove sk1
```

### stair-core list

Lists the cores as `{"stair_cores":[...]}`.

**Stair core problem codes.** The entry lists them, and `build --check` and the build report list them with the core as the `object`.

| Code | Severity | Meaning |
|---|---|---|
| `stair_core_floor_missing` | warning | A floor of the core is not in the plan, or the lowest floor is above the highest, for example after a floor was removed. The core is left out. |
| `stair_core_outline_invalid` | error | The outline crosses itself or has no area. The core is left out. |

If the door does not fit its edge once the floor heights are known, the build reports `opening_does_not_fit` with the door as the `object`.

### Light wells

A light well is an area beside a floor below ground, dug from ground level down to that floor (or to `--depth` metres below ground), with retaining walls round it and a slab under it. It gives a basement daylight and lets a window there look onto air. It is optional: a plan with no light wells builds and saves exactly as before. The ground is cut round the walls of every light well, and with `--grating on` bars cover the top so it can be walked on. A light well on a floor that is not below ground is left out (see `floor ground`).

A basement wall has the earth against its outside face. An opening in such a wall gets the `opening_below_ground` warning, unless a light well, a stair or a ramp of that floor is in front of it, or the face looks into a courtyard of the floor.

A light well entry looks like this:

```json
{"id":"lw1","floor":"b1","outline":[[1,-2.25],[3,-2.25],[3,-0.25],[1,-0.25]],"depth":null,"wall_thickness":0.2,"grating":false,"material":null,"bottom":-2.8,"built":true,"problems":[]}
```

| Field | Meaning |
|---|---|
| `outline` | The inside edge of the retaining walls, at least three plan points. |
| `depth` | Metres below ground of the pit floor, or `null` for the level of the floor. |
| `bottom` | The height of the pit floor, worked out. |
| `wall_thickness`, `grating`, `material` | The retaining walls, the bars on top and the library material, or `null` for the project's foundation default. |
| `built` | False when the build leaves the well out. |
| `problems` | The build problems about this well. |

**Light well problem codes.** The entry lists them, and `build --check` and the build report list them with the well as the `object`.

| Code | Severity | Meaning |
|---|---|---|
| `light_well_not_below_ground` | warning | The floor is not below ground level. The well is left out. |
| `light_well_outline_invalid` | error | The outline crosses itself or has no area. The well is left out. |

### lightwell add

Adds a light well to a floor.

| Option | Meaning |
|---|---|
| `--floor <id>` | The floor below ground it belongs to. Default: the first floor. |
| `--rect <x,y,width,depth>` | The outline as a rectangle, in metres. Give this or `--points`. |
| `--points <x,y ...>` | The outline as at least three points, each as `x,y`. |
| `--depth <metres or none>` | 0.2 to 30 metres below ground, or `none` for the level of the floor. |
| `--wall-thickness <metres>` | 0.05 to 1. Default 0.2. |
| `--grating <on or off>` | Bars across the top. Default `off`. |
| `--material <id or none>` | A library material. |
| `--library <folder>` | The library the material is checked in. Default: the one in the settings. |

```
plynth lightwell add --floor b1 --rect 1,-2.25,2,2
plynth lightwell add --floor b1 --points "6,1 8,1 8,3 6,3" --depth 2 --grating on
```

An unknown floor is `not_found`. An outline that crosses itself or a bad value is `invalid_value`. A missing outline, a bad `--depth` and giving both `--rect` and `--points` are `bad_arguments`. The answer is the light well entry.

### lightwell set

Changes a light well. Give its id and at least one option of `lightwell add` except `--floor`. What you leave out stays. All changes are one step. An unknown light well is `not_found`.

```
plynth lightwell set lw1 --depth none --grating on
```

### lightwell remove

Removes a light well. An unknown light well is `not_found`.

```
plynth lightwell remove lw1
```

### lightwell list

Lists the light wells of every floor, or of one floor with `--floor <id>`, as `{"light_wells":[...]}`.

### Ruins

A ruin is a building built broken: wall tops and openings with breaks, holes in the roofs and slabs, doors and glass left out, and heaps of rubble at the foot of the breaks. The same seed breaks the building the same way each time. Nothing in the plan is changed. A plan with no ruin builds whole.

### ruin show

Shows the ruin setting, or `null` without one, and what it takes from each floor: the wall breaks, roof holes, slab holes and rubble heaps, and the openings that lose their door or window.

```
plynth ruin show
```

### ruin set

Builds the plan as a ruin, or changes its ruin. What you leave out stays, or takes the default for a new ruin.

| Option | Meaning |
|---|---|
| `--seed <number>` | A whole number. Another seed breaks it another way. Default 1. |
| `--amount <number>` | How ruined, from 0.05 (a few breaks) to 1 (a shell). Default 0.5. |
| `--roofs on\|off` | Whether roofs and slabs break too, and wall tops under a roof. Default on. |
| `--glass on\|off` | Whether glass and doors are left out. Default on. |
| `--rubble on\|off` | Whether heaps of rubble lie at the foot of the breaks. Default on. |
| `--rubble-asset <id or none>` | A library asset placed at every heap instead of Plynth's heaps. Its look is set with `part look ruin --role rubble`. |
| `--library <folder>` | The library the asset is checked in. |

```
plynth ruin set --amount 0.6 --seed 4
plynth ruin set --roofs off --glass off
plynth ruin set --rubble-asset rock_pile
```

### ruin clear

Builds the building whole again. The ruin's settings are not kept.

```
plynth ruin clear
```

### Bay windows

A bay window stands out from a straight wall. Its shape is `canted`, `box` or `bow`. It has its own walls, glass, roof and floor edge, and it can run through several floors. A base above 0 makes an oriel that hangs from the wall.

### bay add

Adds a bay window.

| Option | Meaning |
|---|---|
| `--wall <id>` | The straight wall it stands out from. Required. |
| `--floor <id>` | The floor. Default: the floor of the wall. |
| `--offset <metres>` | From the wall's first point to the centre of the bay. Default: the middle of the wall. |
| `--width <metres>`, `--projection <metres>` | Width at the wall, 0.6 to 8, and how far it stands out, 0.2 to 3. Defaults 2.4 and 0.8. |
| `--shape <id>` | See `bay shapes`. Default `canted`. |
| `--angle <degrees>` | Angle of the side panes, 5 to 85, for shapes that use it. Default 45. |
| `--base <metres>`, `--sill <metres>`, `--height <metres>` | Bottom of the bay above the floor (0 to 10), bottom of the glass above the base (0 to 3), height of the glass on each floor (0.3 to 6). Defaults 0, 0.5 and 1.6. |
| `--to-floor <id>` | The highest floor the bay runs through. Default: its own floor only. |
| `--roof <id>`, `--pitch <degrees>` | The roof type (`roof types`; `flat` gives a sill top) and its pitch, 0 to 75. Defaults `hip` and 30. |
| `--side left\|right` | Which face of the wall the bay stands on. Default: the face that looks into no room. |
| `--material <id>`, `--roof-material <id>`, `--frame-material <id>` | Library materials for the walls, the roof and the frames. |
| `--asset <id>` | A library asset for the whole bay. Plynth's bay is built when the asset cannot fit. |
| `--library <folder>` | The library the materials and the asset are checked in. |

```
plynth bay add --wall w3 --width 2.4 --projection 0.8
plynth bay add --wall w5 --shape bow --width 3 --to-floor f2 --roof hip --pitch 25
```

### bay set

Changes a bay window. Give its id and at least one option of `bay add`, except `--floor`. What you leave out stays. `--to-floor none` and `--side auto` go back to the defaults, and `none` for a material or the asset takes it off.

```
plynth bay set bay1 --projection 1 --shape box
plynth bay set bay1 --asset none
```

### bay remove

Removes a bay window.

```
plynth bay remove bay1
```

### bay list

Lists the bay windows with their values and the problems the build would report. `--floor <id>` lists one floor only.

```
plynth bay list
plynth bay list --floor f1
```

### bay shapes

Lists the bay window shapes.

```
plynth bay shapes
```

### Swapping a generated part for an asset

Every part Plynth adds to a building, other than the shell, can be built from a library asset instead. Plynth's own part is the fallback: it is built again when no asset is set, and when the asset is missing, broken or has no size. The asset is fitted to the size of the part. A part is named by its id, and the opening's id for a surround. Columns, pergolas, awnings, bands, frames, light wells and opening surrounds take `--asset` options on their own commands (`--asset`, `--post-asset`, `--grating-asset`, `--surround-asset`), and so do bay windows, lifts, curtain walls and ruins. The three commands below work on any of them.

### part roles

Lists the roles of a part that can be swapped, with the asset set on each. A pergola has the whole pergola and its posts, a column has one role, an opening has its surround.

```
plynth part roles p1
```

### part asset

Builds a library asset in place of Plynth's part, or of one role of it. `--asset none` builds Plynth's part again.

| Option | Meaning |
|---|---|
| `--role <role>` | The role to swap. `part roles` lists them. Default: the part's only role. |
| `--asset <id or none>` | The asset id. Required. |
| `--library <folder>` | The library the asset is checked in. |

```
plynth part asset c1 --asset round_column
plynth part asset p1 --role post --asset timber_post
plynth part asset c1 --asset none
```

An unknown asset is `not_found`. An asset with no size yet is `invalid_value`: measure it in Blender first.

### part look

Shows the material slots and the parts of the asset on a part, with what is set on them. With options it puts a library material on a slot, hides or shows a part of the asset, or takes every setting off. It is one step.

| Option | Meaning |
|---|---|
| `--role <role>` | The role whose asset to change. Default: the part's only role. |
| `--slot <name>`, `--material <id or none>` | Put a material on a slot of the asset, or `none` to show the asset's own. |
| `--hide <name>`, `--show <name>` | Leave a part of the asset out, or show it again. |
| `--reset` | Take every material and every hidden part off. |

```
plynth part look c1
plynth part look c1 --slot Stone --material limestone
plynth part look c1 --hide Cap
plynth part look c1 --reset
```

The look of a ruin's rubble asset is set with `part look ruin rubble`, as the help for `ruin set` says.

### Flats

A flat is a named group of rooms on one floor behind one front door, for an apartment building. It is optional: a plan with no flats builds, exports and saves exactly as before, and the plan file gets a `flats` list on a floor only when that floor has flats. A flat changes no wall, room or opening. It groups them, checks them, and gives the grouped export one FBX for each flat.

A flat holds rooms of its own floor, and a room is in one flat at most. Its front door is a door of the same floor, on a wall of one of its rooms. The plan check wants that door to open onto a corridor, a room of type `hall` that is not part of the flat, and the corridor to reach a stair. A corridor reaches a stair when it, or a hall joined to it by an opening, comes within 0.5 m of a stair footprint on that floor, or of a stair that arrives at it from the floor below.

A flat entry looks like this:

```json
{"id":"fa1","floor":"f1","name":"Flat A","rooms":["r1","r2"],"front_door":"o1","problems":[]}
```

**Flat problem codes.** The entry lists them, and `build --check` and the build report list them with the flat as the `object`. All are warnings.

| Code | Meaning |
|---|---|
| `flat_room_missing` | A listed room is gone. |
| `flat_no_rooms` | The flat has no rooms. |
| `flat_no_front_door` | No front door is set. |
| `flat_front_door_missing` | The front door is gone, or is no longer a door. |
| `flat_front_door_not_in_flat` | The front door is on a wall that none of the flat's rooms has. |
| `flat_front_door_no_corridor` | The front door does not open onto a hall outside the flat. |
| `flat_corridor_no_stair` | The corridor does not reach a stair. |

**Export groups.** With the grouped export, each flat is a group `flat_<id>` named `Flat <name>`. It holds the floor and ceiling of each of its rooms, the items in those rooms and the front door. It comes before the other groups, so those members are not in them. Walls stay in the structure group. Rename, merge or move members with `export groups` as for any group.

Deleting a room or a door takes it out of the flats that name it, and the flat stays. `delete` with a flat id removes the flat and keeps its rooms.

### flat add

Adds a flat.

| Option | Meaning |
|---|---|
| `--name <text>` | Required. Up to 64 characters. |
| `--floor <id>` | The floor. Default: the floor of the first `--rooms` or `--front-door` object. |
| `--rooms <ids>` | The rooms, separated by commas. |
| `--front-door <id>` | The front door, a door of the same floor. |

```
plynth flat add --name "Flat A" --rooms r1,r2 --front-door o1
plynth flat add --name "Flat B" --floor f1
```

An unknown floor, room or door is `not_found`, a room that another flat has `already_exists`, a bad name or an opening that is not a door `invalid_value`. The answer is the flat entry.

### flat set

Changes a flat. Give its id and at least one option. What you leave out stays. `--rooms` replaces the rooms, `--add-room` and `--remove-room` change them, and `--no-front-door` takes the front door off. All changes are one step. An unknown flat is `not_found`.

```
plynth flat set fa1 --name "North flat" --add-room r3
plynth flat set fa1 --front-door o2
plynth flat set fa1 --remove-room r3 --no-front-door
```

### flat remove

Removes a flat. Its rooms and door stay. An unknown flat is `not_found`.

```
plynth flat remove fa1
```

### flat list

Lists the flats of every floor, or of one floor with `--floor <id>`, as `{"flats":[...]}`, each with its plan check problems.

### Dormers

A dormer is a small box with its own roof and a window in its front, standing out of a pitched roof. The build cuts it cleanly into the main roof, so the covering and its underside are open where it stands. It is one part, `<floor>_<dormer>_Dormer`, with collision.

You place a dormer by the middle of its front on the plan. The front stands on the roof face that holds that point and faces down its slope, so a dormer on the south slope of a gable faces south. The dormer reaches at least its depth back into the roof, to where its own roof meets the main roof. When its window needs a taller front, it reaches further back. It must stay on the face it stands on: not past the ridge, a hip, a valley, the eaves or the edge of the roof section, its own roof and overhang included.

A dormer entry looks like this:

```json
{"id":"dm1","floor":"f1","kind":"gable","x":4.0,"y":5.5,"width":1.6,"depth":2.2,"pitch":30.0,"window_width":0.9,"window_height":1.0,"window_sill":0.2,"material":null,"roof_material":null,"roof":{"index":0,"section":null},"front":[4.0,5.5],"facing":[0.0,1.0],"foot_z":3.7,"footprint":[[3.2,5.5],[3.2,3.7619],[4.0,3.3],[4.8,3.7619],[4.8,5.5]],"fits":true,"problem":null}
```

| Field | Meaning |
|---|---|
| `kind` | `gable` (a ridge running back into the main roof) or `shed` (one slope falling toward the front). |
| `x`, `y` | The middle of the front on the plan, in metres. |
| `width`, `depth` | Across the front, and how far back it reaches at least, in metres. |
| `pitch` | The slope of its own roof, in degrees. |
| `window_width`, `window_height`, `window_sill` | The window in the middle of the front. The sill is measured from the front's foot on the roof. |
| `material`, `roof_material` | The material of the front and cheeks, and of its own roof. `null` uses the outside wall material and the roof material. |
| `roof` | The roof section it stands on: `index` as in `roof list`, and `section`, the roof entry that governs it or `null`. `null` when it stands on no pitched roof. |
| `front`, `facing` | Where the middle of the front's foot is on the plan, and the plan direction it faces. `null` when `roof` is. |
| `foot_z` | The height of the front's foot on the roof, from the first floor's level. `null` when `roof` is. |
| `footprint` | The hole it cuts in the main roof, seen on the plan. Empty for an unknown kind or off every pitched roof. |
| `fits`, `problem` | `false` and a sentence when the dormer does not fit its roof now. See below. |

The dormer commands follow the edit rules of every command that changes the plan: they take an edit session and are `locked` while the app has the project open without one. `dormer list` only reads.

### dormer add

Adds a dormer to a pitched roof of a floor.

| Option | Meaning |
|---|---|
| `--floor <id>` | The floor whose roof takes the dormer. Default: the first floor. |
| `--x <metres>`, `--y <metres>` | Required. The middle of the front on the plan. It must lie on a pitched roof face of that floor. |
| `--kind gable\|shed` | Its own roof. Default `gable`. |
| `--width <metres>` | From 0.5 to 6. Default 1.6. |
| `--depth <metres>` | From 0.5 to 6. Default 1.5. |
| `--pitch <degrees>` | From 5 to 75. Default 30. A shed must be less steep than the roof under it. |
| `--window-width <metres>` | From 0.2 up to the width. Default 0.9. The front keeps 0.05 m on each side of it. |
| `--window-height <metres>` | 0.2 or more. Default 1. The front reaches 0.1 m above it. |
| `--window-sill <metres>` | 0 or more. Default 0.2. |
| `--material <id>`, `--roof-material <id>` | Materials from the library. Default: none, so the outside wall and roof materials apply. |

```
plynth roof set default --type gable --pitch 45 --direction 0
plynth dormer add --floor f1 --x 4 --y 5.5 --depth 2.2
plynth dormer add --x 4 --y 0.5 --kind shed --depth 2.2 --pitch 10
```

```json
{"ok":true,"command":"dormer add","result":{"id":"dm1","floor":"f1","kind":"gable","x":4.0,"y":5.5,"width":1.6,"depth":2.2,"pitch":30.0,"window_width":0.9,"window_height":1.0,"window_sill":0.2,"material":null,"roof_material":null,"roof":{"index":0,"section":null},"front":[4.0,5.5],"facing":[0.0,1.0],"foot_z":3.7,"footprint":[[3.2,5.5],[3.2,3.7619],[4.0,3.3],[4.8,3.7619],[4.8,5.5]],"fits":true,"problem":null}}
```

The answer is the dormer entry. The footprint can start at another corner. A dormer that does not fit is refused, with nothing changed:

| Code | When |
|---|---|
| `invalid_value` | A number out of range or a kind that is not a valid name. Also a dormer that would have one of the problems below: the message is the sentence of that problem, and an overlap says "The dormer would overlap dormer dm1." |
| `not_found` | An unknown floor or material. |
| `bad_arguments` | A missing `--x` or `--y`, or a material that is not a valid id. Exit code 2. |

**Dormer problem codes.** A dormer can stop fitting after it was added, for example when the roof type changes to flat. It stays in the plan, `dormer list` shows it with `"fits":false`, and the build leaves it out with one of these codes. They are checked in this order. The `object` is the dormer.

| Code | Severity | Meaning |
|---|---|---|
| `dormer_type_unknown` | error | The kind is not `gable` or `shed`. |
| `dormer_not_on_roof` | error | The point is on no pitched roof face of the floor's roof sections, for example on a flat roof. |
| `dormer_window_too_big` | error | The window is too wide for the front, or a shed is as steep as the roof under it. The message says which. |
| `dormer_too_big` | error | It reaches past the face it stands on: past the ridge, a hip, a valley, the eaves or the section's edge. The message says when the window made it reach further back. |
| `dormer_overlap` | error | It overlaps a dormer before it on the floor, own roofs included. The later one is left out. |

`dormer list` reports the first four in `problem`. Only the build and `build --check` find an overlap, since a dormer cannot be added or moved onto another one.

### dormer set

Changes a dormer. Give the id and at least one option. Everything not given stays as it is, and all changes are one step.

| Option | Meaning |
|---|---|
| `<id>` | The dormer. |
| `--x`, `--y`, `--kind`, `--width`, `--depth`, `--pitch`, `--window-width`, `--window-height`, `--window-sill` | As for `dormer add`. |
| `--material <id or none>`, `--roof-material <id or none>` | Set a material, or clear it with `none`. |

```
plynth dormer set dm1 --kind shed --pitch 10
```

The answer is the dormer entry. A dormer stays on its floor: to move it to another floor, remove it and add it again. Its own old place does not count as an overlap. Refusals, with nothing changed: as for `dormer add`, `not_found` for an unknown dormer, and `bad_arguments` when no option is given.

### dormer remove

Removes a dormer. The main roof is whole again there at the next build.

```
plynth dormer remove dm1
```

```json
{"ok":true,"command":"dormer remove","result":{"removed":"dm1"}}
```

An unknown dormer is `not_found`. Changing a roof's type or removing the walls under it does not remove its dormers. They stay in the plan and the build reports `dormer_not_on_roof`.

### dormer list

Lists the dormers of one floor (`--floor <id>`) or of every floor, each as the dormer entry above.

```
plynth dormer list
```

```json
{"ok":true,"command":"dormer list","result":{"dormers":[{"id":"dm1","floor":"f1","kind":"gable","x":4.0,"y":5.5,"width":1.6,"depth":2.2,"pitch":30.0,"window_width":0.9,"window_height":1.0,"window_sill":0.2,"material":null,"roof_material":null,"roof":{"index":0,"section":null},"front":[4.0,5.5],"facing":[0.0,1.0],"foot_z":3.7,"footprint":[[3.2,5.5],[3.2,3.7619],[4.0,3.3],[4.8,3.7619],[4.8,5.5]],"fits":true,"problem":null}],"problems":0}}
```

`problems` counts the dormers in the list that do not fit. An unknown floor is `not_found`.

### Left and right

Many options talk about the two sides of a wall. The rule is the same everywhere:

- A wall runs from its `from` point to its `to` point.
- Stand on the `from` point and look toward the `to` point. The side on your right hand is the **right** side. The plan is drawn with y growing downward, as on screen, so this is the right hand side as you see the plan.
- A wall that runs east has its right side to the south. A wall that runs south has its right side to the west.

A positive bulge bends a wall toward its right side. `swing` names a side. A wall seen from its right side shows its `from` point on the left.

### opening add

Adds a door, window or plain opening to a wall. An opening is a cut through the whole wall. A door also has a hinge and a swing, which only matter for doors.

Say where it goes in one of two ways. Giving both ways, or neither, is `bad_arguments`.

| Option | Meaning |
|---|---|
| `--wall <id>` `--offset <metres>` | On this wall, with its centre this far along the wall from the wall's `from` point. Along the curve when the wall is bent. |
| `--x <metres>` `--y <metres>` | At a place on the plan. Plynth finds the nearest wall and the place along it, the way a click does in the app. |
| `--snap <metres>` | With `--x` and `--y`: how far a wall may be from the place. Default: 0.3. No wall that close is `not_found`. |
| `--step <metres>` | With `--x` and `--y`: round the offset to a multiple of this. Default: 0, no rounding. The app uses 0.05. |
| `--floor <id>` | With `--x` and `--y`: the floor. Default: the first floor. |
| `--type door\|window\|plain` | Default: `door`. |
| `--shape <id>` | An opening shape, see `opening shapes`. Default: `rectangle`. |
| `--width <metres>` | Default: from the project's default sizes for the type. |
| `--height <metres>` | Default: from the project's default sizes for the type. |
| `--sill <metres>` | How far above the floor the bottom of the opening is. Default: 0 for doors and plain openings, the window sill default for windows. |
| `--hinge start\|end` | The jamb a door hangs on. `start` is the jamb nearer the wall's `from` point. Default: `start`. |
| `--swing left\|right` | The side of the wall a door opens toward. Default: `right`. |
| `--fill <id\|none>` | The kind of door or window Plynth builds when no catalog asset is fitted, checked the same way as `opening set --fill`. Default: the type's own. `opening fills` lists them. |

With no size options, a door takes the default door size, a window the default window size, and a plain opening the door size with no sill. Change the defaults with `project set`.

```
plynth opening add --wall w2 --offset 2 --type door --swing right
```

```json
{"ok":true,"command":"opening add","result":{"id":"o1","floor":"f1","wall":"w2","offset":2.0,"type":"door","shape":"rectangle","width":0.9,"height":2.1,"sill":0.0,"hinge":"start","swing":"right","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":5.0,"y":5.0},"fits":true,"problem":null,"fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}}
```

The same opening by place on the plan. This one snaps to wall `w4` and rounds the offset to 5 cm:

```
plynth opening add --x 1.05 --y 5 --type window --step 0.05
```

```json
{"ok":true,"command":"opening add","result":{"id":"o4","floor":"f1","wall":"w4","offset":2.0,"type":"window","shape":"rectangle","width":1.2,"height":1.2,"sill":0.9,"hinge":"start","swing":"right","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":1.0,"y":5.0},"fits":true,"problem":null,"fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}}
```

A round arch window and a plain pointed arch opening on a curved wall:

```
plynth opening add --wall w3 --offset 2 --type window --shape round_arch
plynth opening add --wall w1 --offset 3.1416 --type plain --shape pointed_arch --width 1 --height 2.4
```

Every answer that shows an opening has the same shape (the "opening entry"):

| Field | Meaning |
|---|---|
| `id` | `o1`, `o2` and so on. |
| `floor`, `wall` | Where it is. |
| `offset` | Distance along the wall from its `from` point to the centre of the opening, in metres. Along the curve when the wall is bent. |
| `type`, `shape` | `door`, `window` or `plain`, and the shape id. |
| `width`, `height` | Size in metres. Width is measured along the wall. |
| `sill` | Height of the bottom above the floor. |
| `hinge`, `swing` | `start` or `end`, and `left` or `right`. Kept for every type, used for doors. |
| `frame` | Always `null` for now. It is reserved for the asset catalog. |
| `centre` | The plan position of the opening's centre on the wall's centre line, in metres. |
| `fits` | `false` when the opening no longer fits its wall. |
| `problem` | `null`, or the sentence that says why it does not fit. |

**Hinge and swing.** A door hangs on one of its two jambs and opens toward one side of the wall. `hinge` is `start` when the hinge is on the jamb nearer the wall's `from` point and `end` when it is on the other one. `swing` is the side of the wall the leaf swings toward, with the left and right rule above. In the app the leaf is drawn as a line from the hinge jamb with a quarter arc to the other jamb. A door that swings into a room has the room on its `swing` side.

**The fit rules.** `opening add`, `opening move`, `opening resize` and `opening set` refuse an opening that does not fit. They answer `invalid_value` with a sentence and leave `plan.json` exactly as it was. The rules are checked in this order:

1. The wall must exist on the floor (`not_found`).
2. Offset, width, height and sill must be numbers, width and height above zero, sill zero or more.
3. The shape must exist and be able to take the size. Each shape's rule is in `opening shapes`. An unknown shape lists the known ones: `The opening shape "keyhole" is not known. Known shapes: rectangle, round_arch, flat_arch, pointed_arch, circle.`
4. The whole width must lie inside the **free part** of the wall. The free part leaves out the rounded corner at each end, and half the thickness of the thickest other wall that meets the wall there and does not simply continue it. A wall end with nothing else touching it has no clearance. A wall that continues in a straight line past the point (within 10 degrees) leaves no clearance either. The message says how far it reaches out: `The opening reaches 0.05 m past the free part of wall w4 at its start, which begins 0.10 m from the wall's end.`
5. The top of the opening, sill plus height, must be at most the wall's height: `The opening reaches 1.00 m above the top of wall w4, which is 1.10 m high.`
6. It must not overlap another opening on the same wall: `The opening overlaps o1 on wall w2.` Overlap is measured between the boxes of the two openings, so a window above a door at the same place is allowed, and two openings that only touch are allowed.

**When an opening stops fitting.** Changing a wall can break a rule after the fact: moving a point so the wall gets shorter, bending the wall, rounding a corner, making a wall thicker, or splitting. These changes are allowed, so you are never blocked from reshaping walls. The opening is kept, and `opening list` reports it with `"fits":false`:

```json
{"id":"o1","floor":"f1","wall":"w1","offset":3.0,"type":"door","shape":"rectangle","width":0.9,"height":2.1,"sill":0.0,"hinge":"start","swing":"right","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":3.0,"y":0.0},"fits":false,"problem":"The opening reaches 0.25 m past the free part of wall w1 at its end, which stops 0.00 m before the wall's end.","fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}
```

The app shows such openings with a dashed amber outline. Fix them with `opening move` or `opening resize`, or remove them. A script should read `problems` in `opening list` after reshaping walls.

### opening move

Moves an opening along its wall, up or down, or onto another wall. What you leave out stays as it was. Give at least one of `--wall`, `--offset`, `--sill`.

| Option | Meaning |
|---|---|
| `<id>` | Required. The opening. |
| `--wall <id>` | Move it onto this wall of the same floor. |
| `--offset <metres>` | The new distance along the wall to its centre. |
| `--sill <metres>` | The new height of its bottom above the floor. |

```
plynth opening move o1 --offset 1.5 --sill 0.1
```

```json
{"ok":true,"command":"opening move","result":{"id":"o1","floor":"f1","wall":"w2","offset":1.5,"type":"door","shape":"rectangle","width":0.9,"height":2.1,"sill":0.1,"hinge":"start","swing":"right","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":5.0,"y":4.5},"fits":true,"problem":null,"fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}}
```

Moving to another wall keeps the opening's hinge and swing as they are, so check them if the new wall runs the other way. A wall on another floor is `invalid_value`. The fit rules apply: moving `o1` to `--wall w3 --offset 3.5` was refused with "The opening reaches 0.05 m past the free part of wall w3 at its end, which stops 0.10 m before the wall's end."

### opening resize

Gives an opening a new width or height. The centre and the sill stay where they were unless you also give `--offset` or `--sill`. Give at least one of `--width` and `--height`.

| Option | Meaning |
|---|---|
| `<id>` | Required. The opening. |
| `--width <metres>` | The new width. |
| `--height <metres>` | The new height. |
| `--offset <metres>` | Also move the centre to this distance along the wall. |
| `--sill <metres>` | Also set the height of the bottom. |

```
plynth opening resize o2 --width 1 --height 1.5
```

```json
{"ok":true,"command":"opening resize","result":{"id":"o2","floor":"f1","wall":"w3","offset":2.0,"type":"window","shape":"round_arch","width":1.0,"height":1.5,"sill":0.9,"hinge":"start","swing":"right","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":3.0,"y":7.0},"fits":true,"problem":null,"fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}}
```

### opening set

Changes the type, shape, hinge, swing, door or window asset, fill, fit, trim, depth or surround of an opening. What you leave out stays. Give at least one option. All changes are one step.

| Option | Meaning |
|---|---|
| `<id>` | Required. The opening. |
| `--type door\|window\|plain` | The new type. The size and sill are kept, not reset to the defaults of the new type. |
| `--shape <id>` | The new shape. It has to take the opening's size. |
| `--hinge start\|end` | The jamb a door hangs on. |
| `--swing left\|right` | The side a door opens toward. |
| `--frame <asset\|auto\|generated>` | What fills the opening. An asset id from the library sets that door or window. `auto` lets the build pick a catalog door or window that fits (the default for every opening). `generated` keeps the door or window Plynth builds itself. An asset is checked as the app's frame picker checks it: `not_found` when the library does not have it, and `invalid_value` for a plain opening, an asset outside the `door` category for a door or the `window` category for a window, a broken asset ("<name> cannot be fitted: <problem>") and one that is not measured yet ("<name> is not measured yet, so it cannot be fitted. Retry its render first."). |
| `--fill <id\|none>` | The kind of door or window Plynth builds when no catalog asset is fitted: `sliding_door`, `garage_door`, `roller_shutter`, `bifold_door` or `double_door` for a door, `fixed_window`, `glass_wall` or `shop_front` for a window, or `none` for the type's own (a hinged door or a framed window). `opening fills` lists them. |
| `--fit stretch\|keep_proportions\|repeat\|leaf_only` | How a catalog door or window fills the opening. `stretch` (the default) stretches the asset to the opening, `keep_proportions` scales it evenly to the smaller side and centres it, `repeat` sets as many copies side by side as the asset fits across the opening, each stretched to share it (windows only) and `leaf_only` stretches the asset to the opening inside Plynth's frame. |
| `--plynth-frame on\|off\|auto` | Plynth's own frame round the catalog asset. `auto` is on for `leaf_only` and off for the other fits. |
| `--casing on\|off\|auto` | The casing round this opening. `auto` follows the project's trim settings. |
| `--sill on\|off\|auto` | The window sill of this opening. `auto` follows the project's trim settings. |
| `--casing-profile <id\|none>` | The trim profile of this opening's casing, from `trim profiles` or the library. `none` goes back to the project's profile. An unknown profile is `not_found`. |
| `--depth <metres\|outside\|inside\|centre\|none>` | Where the door or window sits across the wall, in metres from the wall's centre line toward its right side. `outside` and `inside` put it flush with that face (outside is the side that looks into no room), `centre` puts it on the centre line and `none` clears the depth. The flush depths use the depth of the asset set with `--frame`, or 0.1 m for the fill Plynth builds. More than half the wall's thickness is `invalid_value`. |
| `--surround on\|off` | A projecting frame round the opening, standing out from one wall face (a deep concrete box round a balcony door, or a moulding round a window). `off` takes it away. Any `--surround-*` option turns it on, with the defaults for what you leave out. |
| `--surround-depth <metres>` | How far the frame stands out from the wall face, 0.01 to 2. Default 0.25. |
| `--surround-width <metres>` | The width of each side of the frame seen from the front, 0.02 to 2. Default 0.15. |
| `--surround-side left\|right\|auto` | The wall face, seen from the wall's first point toward its second. `auto` (the default) is the face that looks into no room. |
| `--surround-profile <id\|none>` | A trim profile swept round the opening instead of a plain box. `none` is the box. An unknown profile is `not_found`. |
| `--surround-bottom on\|off` | `off` leaves the bottom side out, for a door or a window with a sill below it. |
| `--surround-material <id\|none>` | The material of the frame. `none` is the project's wall default. |
| `--library <folder>` | The library a `--frame` asset is checked in. Default: the one in the settings. |

```
plynth opening set o1 --hinge end --swing left
plynth opening set o1 --surround-depth 0.6 --surround-width 0.3 --surround-bottom off
plynth opening set o1 --surround off
```

An opening entry has a `surround` object (`depth`, `width`, `side`, `profile`, `bottom`, `material`) only when it has a surround. The frame is built as the object `<floor>_<opening>_Surround`; a plan without surrounds is built as before. A frame stands only on an opening that fits its wall. The build reports `surround_profile_missing` (warning, the `object` is the opening) when the profile is not registered and the plain box profile is used.

```json
{"ok":true,"command":"opening set","result":{"id":"o1","floor":"f1","wall":"w2","offset":2.0,"type":"door","shape":"rectangle","width":0.9,"height":2.1,"sill":0.0,"hinge":"end","swing":"left","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":5.0,"y":5.0},"fits":true,"problem":null,"fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}}
```

Setting a shape that is not registered is refused, and so is a shape whose size rule the opening breaks, such as a round arch on an opening that is 0.9 m wide and 0.4 m high.

**Fit, trim and depth.** Every opening entry also has `fit`, `trim` (`frame`, `casing`, `sill` and `casing_profile`, each `null` when it follows the default), `plynth_frame` (whether Plynth's frame is built round the asset, after the rules above) and `depth` (`null` when not set). `opening show` gives one entry and `opening list` gives them all.

```
plynth opening set o2 --fit keep_proportions --depth inside
plynth opening set o1 --fit leaf_only --casing off --casing-profile none
plynth opening show o1
```

`repeat` on a door, a depth beyond half the wall's thickness and a depth that is not a number or one of the names are refused and leave `plan.json` as it was. With `--type` and the fitting options together the fitting is checked against the new type.

**Door and window assets.** Every opening entry has `frame`, the asset id the opening is set to or `null`, and `auto_frame`, which is true when the build may pick one. With `frame` null and `auto_frame` true, the build fits a rectangular door or window with an asset of category `door` or `window` whose width and height are within 10 percent of the opening, and keeps its own fill when none fits. `variation preview` shows what it picks.

```
plynth opening set o1 --frame oak_door
plynth opening set o1 --frame generated
plynth opening set o1 --frame auto
```

The first gives `"frame":"oak_door","auto_frame":false`, the second `"frame":null,"auto_frame":false`, the third `"frame":null,"auto_frame":true`. `auto` and `generated` need no library. An asset that is not in the library is `not_found`. An asset that is not in the `door` category for a door or the `window` category for a window is `invalid_value`, and so is any asset for a plain opening and an id that is not a plain catalog id. No library is `no_library`. The front of a door asset faces -Y and its leaf hangs on its left jamb seen from the front, as the [User guide](USER_GUIDE.md) describes.

**Fills.** Every opening entry has `fill`, the fill the opening is set to or `null` for the type's own. A sliding door has two leaves in a thin frame: the one at the hinge jamb is fixed and the other slides on the swing side. A fixed window is one pane with no sashes. A glass wall is floor to ceiling glass in a slim frame, so give the opening sill 0 and the wall's height.

```
plynth opening set o1 --fill sliding_door
plynth opening set o2 --type window --fill glass_wall
plynth opening set o1 --fill none
```

A fill that is not registered is `not_found`. A fill that does not fit the opening's type, such as `glass_wall` on a door, is `invalid_value`. With `--type` and `--fill` together the fill is checked against the new type. Changing only `--type` keeps the fill, and the build then warns with `fill_unknown` and builds the type's own fill. A rectangular door or window with a fill gets no automatic catalog asset, and an asset set with `--frame` still wins over the fill.

**Corner glass.** Two glass walls that meet at a corner become one corner of glass with no post. There is no switch for it: it follows from the two openings. Both have the `glass_wall` fill, the rectangle shape and no `--frame` asset, and both fit their walls. Their walls are straight and are the only two walls at the corner point, which is not rounded, at an angle from 30 to 150 degrees. The jamb of each nearest the corner lies within half the other wall's thickness plus its own wall's thickness of the corner point. Their sills and heights match within 5 mm. `corner_glass` in the opening entry lists the openings it meets this way, and is empty otherwise. When everything but the sill or height matches, the post stays and the build warns with `corner_glass_mismatch`, once for the pair, on the opening with the lower id.

This builds corner glass at corner `p2` of a 4 m square, where `w1` ends and `w2` starts, both 0.2 m thick:

```
plynth opening add --wall w1 --offset 3.4 --type window --width 1 --sill 0 --height 2
plynth opening add --wall w2 --offset 0.6 --type window --width 1 --sill 0 --height 2
plynth opening set o1 --fill glass_wall
plynth opening set o2 --fill glass_wall
```

The last answer has `"fill":"glass_wall","corner_glass":["o1"]`, and `opening list --wall w1` shows `"corner_glass":["o2"]` on `o1`.

### opening corner add

Adds a corner window: two windows, one on each of the two walls that meet at a corner point, joined across the corner. The answer has both ids.

| Option | Meaning |
|---|---|
| `--point <id>` | The corner point where exactly two straight walls meet. Required. |
| `--width <metres>` | Width on the wall with the lower id. Also the other width unless `--second-width` is given. Default 1.2. |
| `--second-width <metres>` | Width on the other wall. Default: the `--width` value. |
| `--sill <metres>`, `--height <metres>` | Bottom above the floor and height. Defaults 0.9 and 1.2. |
| `--fill <id or none>` | What Plynth builds in both windows (`opening fills`). |
| `--post <metres>` | Width of a post at the corner, 0.02 to 0.5. Default: none, glass to glass. |

```
plynth opening corner add --point p5
plynth opening corner add --point p5 --width 1.5 --second-width 1 --post 0.1
```

An existing window joins another at a corner with `opening set <id> --corner on`. `--corner-post <metres or none>` sets the post on a pair, and `--corner-post-asset <id or none>` builds a library asset for the post instead of Plynth's. `--corner off` makes a plain window again.

### opening show

Shows one opening, with its fit, trim and depth.

| Option | Meaning |
|---|---|
| `<id>` | Required. The opening. |

```
plynth opening show o1
```

The answer is the entry of `opening set`. An unknown opening is `not_found`.

### opening remove

Removes an opening. Nothing else is removed.

```
plynth opening remove o4
```

```json
{"ok":true,"command":"opening remove","result":{"removed":{"items":[],"detached":[],"openings":["o4"],"rooms":[],"walls":[],"points":[]}}}
```

### opening list

Lists the openings of a floor. It changes nothing and works while the app is editing the project.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |
| `--wall <id>` | Only the openings on this wall. |

```
plynth opening list --wall w2
```

```json
{"ok":true,"command":"opening list","result":{"floor":"f1","openings":[{"id":"o1","floor":"f1","wall":"w2","offset":2.0,"type":"door","shape":"rectangle","width":0.9,"height":2.1,"sill":0.0,"hinge":"end","swing":"left","frame":null,"auto_frame":true,"fill":null,"corner_glass":[],"centre":{"x":5.0,"y":5.0},"fits":true,"problem":null,"fit":"stretch","trim":{"frame":null,"casing":null,"sill":null,"casing_profile":null},"plynth_frame":false,"depth":null}],"problems":0}}
```

`problems` counts the openings in the list that do not fit. A wall that is not on the floor is `not_found`.

### opening shapes

Lists the opening shapes that Plynth knows. It needs no project, so it does not take `--project`.

```
plynth opening shapes
```

```json
{"ok":true,"command":"opening shapes","result":{"shapes":[{"id":"rectangle","name":"Rectangle","built_in":true,"size_rule":""},{"id":"round_arch","name":"Round arch","built_in":true,"size_rule":"The height must be at least half the width."},{"id":"flat_arch","name":"Flat arch","built_in":true,"size_rule":"The height must be at least a sixth of the width."},{"id":"pointed_arch","name":"Pointed arch","built_in":true,"size_rule":"The height must be at least 0.866 times the width."},{"id":"circle","name":"Circle","built_in":true,"size_rule":""}]}}
```

`size_rule` is empty when any size works. Custom shapes are listed after the built-in ones with `built_in` false. The command line does not read the custom shape folder yet. See [Writing generators](GENERATORS.md) for the file format and for when the folder is read.

### opening fills

Lists the opening fills Plynth knows, with the opening types each fits. It needs no project, so it does not take `--project`.

```
plynth opening fills
```

```json
{"ok":true,"command":"opening fills","result":{"fills":[{"id":"fixed_window","name":"Fixed window","types":["window"],"corner_glass":false},{"id":"glass_wall","name":"Glass wall","types":["window"],"corner_glass":true},{"id":"sliding_door","name":"Sliding door","types":["door"],"corner_glass":false}]}}
```

The list is sorted by id. `corner_glass` is true for a fill whose openings become corner glass where two of them meet at a corner.

### Cladding

A cladding zone covers part of one face of a wall with its own material: wood battens, metal or stone panels over a stretch of the facade instead of the whole wall. It stands out from the face by its depth and is cut round every opening that passes through it. The wall face under it keeps its own material. Removing a wall removes its zones, and splitting a wall splits them.

A zone is a box on the face. `start` and `end` are measured along the wall from its `from` point, like an opening's offset, and `bottom` and `top` are heights above the floor. A cladding entry looks like this:

```json
{"id":"cz1","floor":"f1","wall":"w1","side":"left","faces":"outside","room":null,"start":0.0,"end":4.0,"bottom":0.0,"top":3.0,"depth":0.02,"material":"red_brick"}
```

- `side` is the face, `left` or `right` (see "Left and right"). It is what `plan.json` keeps.
- `faces` is `inside` when that face looks into a room and `outside` when it looks into none. `room` is that room, or `null`.
- `depth` is how far it stands out from the face, from 0.005 to 0.2 metres.

Louvers, fins and columns are not cladding. Stand slats in front of a wall with `slat-screen add` (see "Slat screens"), and place columns with `column add`:

```
plynth slat-screen add --wall w1 --start 0 --end 3 --direction horizontal --gap 0.2
```

The cladding commands follow the edit rules of every command that changes the plan. `cladding list` only reads.

### cladding add

Adds a cladding zone to one face of a wall. What you leave out covers the whole face.

| Option | Meaning |
|---|---|
| `--wall <id>` | Required. The wall. |
| `--side inside\|outside\|left\|right` | Required. The face. `inside` is the face that looks into a room and `outside` the face that looks into none. On a wall with a room on both sides or on neither, name the face with `left` or `right`. |
| `--material <id>` | Required. A material from the library. |
| `--from <metres>`, `--to <metres>` | Where it starts and ends along the wall. Default: 0 and the wall's length. |
| `--bottom <metres>`, `--top <metres>` | Its bottom and top above the floor. Default: 0 and the wall's height. |
| `--depth <metres>` | How far it stands out. Default: 0.02. |
| `--library <folder>` | The library the material is checked in. Default: the one in the settings. |

```
plynth cladding add --wall w1 --side outside --material red_brick
plynth cladding add --wall w1 --side inside --from 1 --to 3 --bottom 0.9 --top 2.1 --material oak_planks
```

```json
{"ok":true,"command":"cladding add","result":{"id":"cz1","floor":"f1","wall":"w1","side":"left","faces":"outside","room":null,"start":0.0,"end":4.0,"bottom":0.0,"top":3.0,"depth":0.02,"material":"red_brick"}}
```

A zone may reach past the end or the top of its wall. It is kept as you gave it, the build cuts it to fit, and the answer has a `cladding_outside_wall` warning. A zone that starts past the wall's end or above its top is refused.

**Refusals.** Nothing changes after any of them.

| Code | When |
|---|---|
| `not_found` | The wall, or the material in the library. |
| `invalid_value` | `--side inside` or `outside` on a wall where it does not pick one face. A start below 0, an end not after the start, a bottom below 0, a top not above the bottom, a depth out of range. A start past the wall's end or a bottom above its top. A zone that overlaps another zone on the same face of the wall: `The cladding overlaps cz1 on wall w1.` Zones that only touch are fine. |
| `no_library` | No library to check the material in. |
| `bad_arguments` | `--wall`, `--side` or `--material` missing, or a `--side` that is not one of the four. |

### cladding set

Changes the face, place, size, depth or material of a zone. What you leave out stays. Give at least one of `--side`, `--from`, `--to`, `--bottom`, `--top`, `--depth` and `--material`. The options are those of `cladding add`. All changes are one step.

```
plynth cladding set cz1 --from 1 --to 2.5 --material grey_tile
plynth cladding set cz1 --side inside
```

The answer is the cladding entry, with the `cladding_outside_wall` warning as for `cladding add`. An unknown zone is `not_found`, and the other refusals are those of `cladding add`.

### cladding remove

```
plynth cladding remove cz1
```

```json
{"ok":true,"command":"cladding remove","result":{"removed":"cz1"}}
```

An unknown zone is `not_found`.

### cladding list

Lists the cladding zones of a floor, wall by wall.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |
| `--wall <id>` | Only the zones of this wall. |

```
plynth cladding list --wall w1
```

```json
{"ok":true,"command":"cladding list","result":{"floor":"f1","cladding":[{"id":"cz1","floor":"f1","wall":"w1","side":"left","faces":"outside","room":null,"start":0.0,"end":4.0,"bottom":0.0,"top":3.0,"depth":0.02,"material":"red_brick"}]}}
```

A wall that is not on the floor is `not_found`.

### Rooms

A room is a closed area made of walls, with an optional type such as Living room. The room commands work on the walls you already drew. Curved walls and rounded corners are followed: a room closed by a wall bent into a half circle has the area of that half circle.

The script way to make rooms: draw the walls, run `room find` to see the closed areas, then run `room add` with a position inside each area you want.

The `room` word is a command, so a project folder named `room` has to be given as `--project .\room`, and opened from a terminal as `.\room`.

A room entry looks like this:

```json
{"id":"r1","floor":"f1","type":"living","type_name":"Living room","walls":["w1","w7","w6","w4"],"closed":true,"area":23.0706,"label":{"x":4.15,"y":5.06}}
```

- `type` is the type id, or `null` when the room has none. `type_name` is its readable name, or "Room" when there is no type.
- `walls` are the walls of the area the room was made from.
- `closed` is false if a wall of the room has been removed or its ring no longer closes. `area` is then 0.
- `area` is the floor inside the walls in square metres, rounded to 4 decimals. It is the centre line area minus the band each wall covers, so a 4 m by 4 m square of 0.2 m walls gives 14.44. It is not the area between the centre lines.
- `label` is the spot where the app writes the name and area.

### room find

Lists the closed areas on a floor, whether or not a room exists for them. It changes nothing, and it works while the app is editing the project.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |

```
plynth room find
```

```json
{"ok":true,"command":"room find","result":{"floor":"f1","areas":[{"walls":["w1","w7","w6","w4"],"centre_line_area":26.5,"inside":{"x":3.75,"y":4.5},"room":null}]}}
```

`centre_line_area` is measured between the wall centre lines, because no room exists yet to measure the floor of. `inside` is a position that is surely inside the area, ready to pass to `room add`. `room` is the id of the room that holds the area, or `null`.

Walls that only dangle into an area are not part of it. A wall that crosses another without a shared point does not split an area, so draw walls with `wall draw` and `--snap` to get shared points.

### room add

Makes a room from the closed area around a position.

| Option | Meaning |
|---|---|
| `--x <metres>` `--y <metres>` | Required. A position inside the area. |
| `--type <id>` | Optional. A room type id, see `room types`. |
| `--floor <id>` | Default: the first floor. |

```
plynth room add --x 2.5 --y 3 --type living
```

The answer is a room entry. A position outside every closed area gives `not_found`. A position inside an existing room gives `already_exists`. An unknown type gives `invalid_value` and lists the known ids.

### room set

Changes the type of a room. It is one step.

| Option | Meaning |
|---|---|
| `<id>` | Required. The room. |
| `--type <id\|none>` | Required. A type id, or `none` to clear the type. |

```
plynth room set r1 --type none
```

The answer is a room entry. The example gives `type` null and `type_name` "Room". No `--type` is `bad_arguments`. `--dressing` is `bad_arguments` too, with the message "Set dressing was removed in 0.6.0: Plynth no longer adds props. Place furniture with place or item add." An unknown room is `not_found` and an unknown type `invalid_value`. Nothing changes after a refusal.

### room remove

Removes a room. Its walls stay.

```
plynth room remove r1
```

```json
{"ok":true,"command":"room remove","result":{"removed":{"items":[],"detached":[],"openings":[],"rooms":["r1"],"walls":[],"points":[]}}}
```

### room list

Lists the rooms of a floor, with `--floor <id>` (default: the first floor).

```
plynth room list
```

```json
{"ok":true,"command":"room list","result":{"floor":"f1","rooms":[]}}
```

The example is a plan with no rooms yet. Each room in the list is a room entry.

### room furnish

Fills a room with a preset set of furniture from the library in one step. The planner picks assets that are measured and in the categories the preset asks for, and puts each one where it fits: against a wall face, in a corner, in front of another piece, with free floor in front of it. It keeps clear of the room's walls and openings (the 0.9 m in front of a door, and the 0.4 m in front of a window for anything taller than its sill) and of everything already standing in the room. Everything it places is an ordinary item, so each one can be moved, turned, swapped or removed with `item`, and the whole step undoes at once.

```
plynth room furnish r1
plynth room furnish r2 --preset bedroom
plynth room furnish r1 --preset living_room --seed 3
```

- The room is the positional argument. `--preset` names a preset; without it the one that suits the room's type is used. A room with no type, or a type no preset suits, needs `--preset`.
- `--seed` starts the choice of assets at another one of the same kind. The same seed always gives the same result. The default is 0, which takes the first fitting asset of each kind by id.
- `--library <folder>` names the library. Without it the settings decide. The command needs a library with measured assets.

```json
{"ok":true,"command":"room furnish","result":{"room":"r1","floor":"f1","preset":"living_room","placed":[{"id":"i1","slot":"tv","asset":"tv_a","x":3.0,"y":3.13,"rotation":0.0,"width":1.23,"depth":0.06,"height":0.71}],"skipped":[{"slot":"sofa","reason":"No place in the room fits the sofa with its free space."}]}}
```

`placed` lists the new items with the preset slot each one fills. `skipped` lists the required slots that could not be filled and why: the library has no asset of that category, or nothing fits. Slots that only suit a bigger room, such as the desk of the bedroom preset, are left out of a small room without a note. A room that gets nothing at all is `invalid_value` with the reasons in the message, and nothing changes. An unknown room or preset is `not_found`, a room whose walls do not close is `invalid_value`, and a missing library is `no_library`.

### room presets

Lists the furnishing presets with their slots. It needs no project.

```
plynth room presets
```

```json
{"ok":true,"command":"room presets","result":{"presets":[{"id":"bedroom","name":"Bedroom","room_type":"bedroom","slots":[{"id":"bed","categories":["bed"],"where":"wall","target":null,"count":1,"required":true,"min_room_area":0.0}]}]}}
```

The four built-in presets are `bedroom` (a bed on the longest wall, a wardrobe in a corner, and in a bigger room a desk with its chair), `living_room` (a TV on the longest wall, a sofa facing it, a coffee table, and in a bigger room an armchair and a shelf), `kitchen` (a row of kitchen units on the longest wall, a fridge in a corner, and in a bigger room a table with chairs) and `office` (a desk away from the door with its chair, a shelf and a cabinet). `where` says how a slot is placed: `wall`, `corner`, `in_front`, `beside` or `centre`.

### room types

Lists the room types. With a library set, this is the library's list, including room types you added (see `assets room add`). Without one, it is the built-in list. It needs no project, so it does not take `--project`.

```
plynth room types
```

```json
{"ok":true,"command":"room types","result":{"room_types":[{"id":"living","name":"Living room"},{"id":"bedroom","name":"Bedroom"},{"id":"kitchen","name":"Kitchen"},{"id":"bathroom","name":"Bathroom"},{"id":"hall","name":"Hall"},{"id":"dining","name":"Dining room"},{"id":"office","name":"Office"},{"id":"storage","name":"Storage"},{"id":"other","name":"Other"}]}}
```

A plan from another machine can hold a type id that is not in this list. It still loads, and the room shows its id as the name. Only new values typed into `room add` and `room set` are checked.

### False ceilings and ceiling fixtures

A false ceiling hangs below a room's ceiling: a flat drop, a stepped edge, a cove with a hidden light strip, or coffers. Ceiling fixtures are sets of downlights, bare bulbs, vents, diffusers, sprinklers, smoke detectors or access panels laid out on a room's ceiling. They hang from the false ceiling when the room has one, and the fixtures that need it cut a hole in it. Downlights and bare bulbs light the room: a downlight shines down in a 60 degree cone, a bare bulb almost all round. The false ceiling and the fixtures can each be swapped for a library asset (roles `false_ceiling` and `fixture` in `part roles`), with Plynth's own as the fallback.

### ceiling set

Gives a room a false ceiling, changes it, or removes it. Values you leave out keep what the room has, or the defaults for a new one.

| Option | Meaning |
|---|---|
| `<room>` | Required. The room. |
| `--style <id>` | `flat`, `stepped`, `cove` or `coffered`. See `ceiling styles`. Default `flat`. |
| `--drop <metres>` | How far it hangs below the ceiling, above 0 and at most 2, leaving at least 1.8 m above the floor. Default 0.3. |
| `--border <metres>` | Width of the lower band along the walls, 0 to 10. Default 0.6. |
| `--step <metres>` | How much higher the middle is than the band, 0 to 1, at most the drop less 0.02. Default 0.1. |
| `--cove-light <on or off>` | The hidden light strip of a cove. Default `on`. |
| `--coffer-size <metres>` | Size of each square recess, 0.3 to 10. Default 1.2. |
| `--material <id or none>` | A library material. `none` uses the room's ceiling material. |
| `--asset <id or none>` | A library asset for the whole false ceiling. Only rectangular rooms take one. |
| `--none` | Remove the false ceiling. It takes no other option. |
| `--library <folder>` | The library the material and the asset are checked in. |

```
plynth ceiling set r1 --style cove --drop 0.35
plynth ceiling set r2 --style coffered --coffer-size 1.0 --material painted_wood
plynth ceiling set r1 --none
```

```json
{"ok":true,"command":"ceiling set","result":{"room":"r1","floor":"f1","false_ceiling":{"style":"cove","drop":0.35,"border":0.6,"step":0.1,"cove_light":true,"coffer_size":1.2,"material":null,"asset":null},"underside":2.65,"problems":[]}}
```

`false_ceiling` is `null` when the room has none. `underside` is the height of the lowest face above the floor: the ceiling height less the drop, or the ceiling height without a false ceiling. `problems` lists what the build would report.

Refusals, with nothing changed:

| Code | When |
|---|---|
| `invalid_value` | An unknown style (the message lists the styles), a value out of range, a step that leaves the middle at or above the ceiling, or a drop that leaves less than 1.8 m above the floor. |
| `not_found` | An unknown room, material or asset. |
| `bad_arguments` | No option, or `--none` with another option. Exit code 2. |

**False ceiling problem codes.**

| Code | Severity | Meaning |
|---|---|---|
| `false_ceiling_room_open` | warning | The room's walls do not close, so its false ceiling is left out. |
| `false_ceiling_style_unknown` | warning | The style is not registered, so a flat drop is built. |

An asset on a room that is not a rectangle cannot fit, and Plynth's false ceiling is built with a warning.

### ceiling show

Shows the false ceiling of a room, in the shape of the `ceiling set` answer.

```
plynth ceiling show r1
```

An unknown room is `not_found`.

### ceiling styles

Lists the false ceiling styles and the values each uses. It needs no project.

```
plynth ceiling styles
```

```json
{"ok":true,"command":"ceiling styles","result":{"styles":[{"id":"flat","name":"Flat drop","uses":["drop"]},{"id":"stepped","name":"Stepped edge","uses":["drop","border","step"]},{"id":"cove","name":"Cove","uses":["drop","border","step","cove_light"]},{"id":"coffered","name":"Coffered","uses":["drop","border","step","coffer_size"]}]}}
```

### fixture add

Adds a set of ceiling fixtures to a room. Options you leave out take the defaults.

| Option | Meaning |
|---|---|
| `--room <id>` | Required. The room whose ceiling holds the fixtures. |
| `--kind <id>` | `downlight`, `bare_bulb`, `supply_vent`, `return_vent`, `linear_diffuser`, `sprinkler`, `smoke_detector` or `access_panel`. See `fixture kinds`. Default `downlight`. |
| `--layout <grid, edge, count or point>` | `grid`: spacing apart, keeping the edge offset from the walls. `edge`: along the walls. `count`: the count spread evenly. `point`: one fixture at `--at`. Default `grid`. |
| `--spacing <metres>` | Distance between fixtures, 0.1 to 20. Default 1.2. |
| `--count <n>` | Number of fixtures for the count layout, 0 to 500. Default 4. |
| `--edge-offset <metres>` | Distance in from the walls, 0 to 10. Default 0.6. |
| `--at <x,y or none>` | The place of the one fixture of the point layout. `none` is the middle of the room. |
| `--rotation <degrees>` | The turn of each fixture, clockwise on the plan. Default 0. |
| `--power <watts or default>` | LED watts of each downlight, 0 to 500, about 100 lumens a watt. More than 16 W adds no light. `default` uses the kind's own. Each fixture gives at most its share of the room at 150 lumens a square metre, from 200 to 1600 lumens. |
| `--material <id or none>` | A library material. `none` uses the neutral look. |
| `--asset <id or none>` | A library asset that stands at every fixture. |
| `--library <folder>` | The library the material and the asset are checked in. |

```
plynth fixture add --room r1
plynth fixture add --room r1 --kind supply_vent --layout count --count 2
plynth fixture add --room r2 --kind smoke_detector --layout point
```

```json
{"ok":true,"command":"fixture add","result":{"id":"cf1","floor":"f1","room":"r2","kind":"smoke_detector","layout":"point","spacing":1.2,"count":4,"edge_offset":0.6,"at":null,"rotation":0.0,"power":null,"power_used":0.0,"lumens_each":0.0,"material":null,"asset":null,"fixtures":1,"positions":[[2.0,1.5]],"problems":[]}}
```

| Field | Meaning |
|---|---|
| `id` | The set's id, `cf1`, `cf2` and so on. |
| `power` | The power you set, or `null` for the kind's own. |
| `power_used` | The watts each fixture gives: the power you set, the kind's own for a downlight, 0 for a kind that does not light. |
| `lumens_each` | The light each fixture really gives: its watts at about 100 lumens a watt, within its share of the room (150 lumens a square metre shared by the fixtures, from 200 to 1600) and never more than 16 W gives. 0 for a kind that does not light. The app shows the same number in the Fixtures row. |
| `fixtures`, `positions` | How many fixtures the layout places, and where, on the plan. |
| `problems` | What the build would report for this set. |

Refusals, with nothing changed: `invalid_value` for an unknown kind (the message lists the kinds) or a value out of range, `not_found` for an unknown room, material or asset, `bad_arguments` for `--at` or `--power` that cannot be read.

**Fixture problem codes.**

| Code | Severity | Meaning |
|---|---|---|
| `fixture_kind_unknown` | warning | The kind is not registered, so the set is left out. |
| `fixture_room_missing` | warning | The room is not on the set's floor, so the set is left out. |
| `fixture_places_capped` | warning | A grid or edge layout reached 500 places, so the set stops there. |

### fixture set

Changes a fixture set as one step. Give its id and at least one option of `fixture add`. What you leave out stays.

```
plynth fixture set cf1 --spacing 1.5 --power 10
plynth fixture set cf1 --layout edge --edge-offset 0.4
plynth fixture set cf1 --power default --asset none
```

The answer is the set entry, as for `fixture add`. An unknown id is `not_found`.

### fixture remove

Removes a fixture set.

```
plynth fixture remove cf1
```

```json
{"ok":true,"command":"fixture remove","result":{"removed":"cf1"}}
```

### fixture list

Lists the fixture sets of every floor. `--floor <id>` lists one floor, `--room <id>` one room.

```
plynth fixture list
plynth fixture list --room r1
```

```json
{"ok":true,"command":"fixture list","result":{"fixtures":[{"id":"cf1","floor":"f1","room":"r1","kind":"downlight","layout":"grid","spacing":1.2,"count":4,"edge_offset":0.6,"at":null,"rotation":0.0,"power":null,"power_used":8.0,"lumens_each":216.0,"material":null,"asset":null,"fixtures":6,"positions":[[0.8,0.9],[2.0,0.9],[3.2,0.9],[0.8,2.1],[2.0,2.1],[3.2,2.1]],"problems":[]}]}}
```

### fixture kinds

Lists the fixture kinds with their size in metres, whether they light, their power and whether they cut a hole in a false ceiling. It needs no project.

```
plynth fixture kinds
```

```json
{"ok":true,"command":"fixture kinds","result":{"kinds":[{"id":"downlight","name":"Downlight","size":{"width":0.1,"depth":0.1,"height":0.02},"lights":true,"default_power":8.0,"cuts_false_ceiling":true},{"id":"bare_bulb","name":"Bare bulb","size":{"width":0.07,"depth":0.07,"height":0.2},"lights":true,"default_power":10.0,"cuts_false_ceiling":false},{"id":"supply_vent","name":"Supply vent","size":{"width":0.6,"depth":0.6,"height":0.03},"lights":false,"default_power":0.0,"cuts_false_ceiling":true},{"id":"return_vent","name":"Return vent","size":{"width":0.6,"depth":0.6,"height":0.03},"lights":false,"default_power":0.0,"cuts_false_ceiling":true},{"id":"linear_diffuser","name":"Linear diffuser","size":{"width":1.2,"depth":0.15,"height":0.03},"lights":false,"default_power":0.0,"cuts_false_ceiling":true},{"id":"sprinkler","name":"Sprinkler head","size":{"width":0.06,"depth":0.06,"height":0.05},"lights":false,"default_power":0.0,"cuts_false_ceiling":false},{"id":"smoke_detector","name":"Smoke detector","size":{"width":0.12,"depth":0.12,"height":0.05},"lights":false,"default_power":0.0,"cuts_false_ceiling":false},{"id":"access_panel","name":"Access panel","size":{"width":0.6,"depth":0.6,"height":0.01},"lights":false,"default_power":0.0,"cuts_false_ceiling":true}]}}
```

### Light markers

A light marker is where the build puts a point light. A plain marker builds no lamp: a lamp you want to see is a catalog asset placed with `place`, or a fixture the light plan gives it (see Light plan below). A plain export holds no light markers. The Unreal Engine link sends them as lights and lists them in the gameplay data (see `export gameplay`). A light keeps the room it stands in up to date, like an item.

A light entry looks like this:

```json
{"id":"l1","floor":"f1","kind":"ceiling","room":"r1","x":3.0,"y":5.0,"z":2.9}
```

- `kind` is `ceiling`, `wall` or `standing`. A ceiling light gives 50 lumens for each square metre of its room, from 800 to 1600; a wall light 400 and a standing lamp 800.
- `room` is the room the light stands in, or `null` outside every room. In Unreal Engine a light in a room reaches no further than the room's far corner and casts shadows.
- `x` and `y` are plan metres. `z` is the height above the floor, from 0 to the floor's ceiling height.

The light commands follow the edit rules of every command that changes the plan: they take an edit session and are `locked` while the app has the project open without one. `light list` only reads.

### light add

Places a light marker.

| Option | Meaning |
|---|---|
| `--x <metres>`, `--y <metres>` | Required. The position on the plan. |
| `--z <metres>` | The height. Default: 0.1 below the ceiling for a ceiling light, 1.8 for a wall light, 1.4 for a standing lamp. |
| `--kind ceiling\|wall\|standing` | Default: `ceiling`. |
| `--floor <id>` | Default: the first floor. |

```
plynth light add --x 3 --y 5
```

```json
{"ok":true,"command":"light add","result":{"id":"l1","floor":"f1","kind":"ceiling","room":"r1","x":3.0,"y":5.0,"z":2.9}}
```

An unknown kind and a height below 0 or above the ceiling are `invalid_value`. An unknown floor is `not_found`. A position that is not a number is `bad_arguments`.

### light set

Moves a light, changes its kind or height, or swaps it for a lamp asset. What you leave out stays. Give at least one of `--x`, `--y`, `--z`, `--kind` and `--asset`. Changing the kind keeps the height. All changes are one step.

`--asset <id>` swaps the marker for a lamp asset of the library: the build puts the asset with its first bulb (see `assets light`) at the marker's place. A lamp that carries lights gives its own lights, of its own type, power and colour, in place of the marker's point light; a lamp that carries none keeps the marker's light as it is. `--asset none` goes back to the plain light. An asset that is not in the library is refused with `not_found` (`--library <folder>` names another library; the default is the one in the settings). If the asset later goes missing or cannot be built, the Plynth light is built alone and the build reports `missing_asset`. The light entry has an `asset` key. Ceiling fixture sets are swapped with `part asset <set> --asset <id>`: their lights keep their power and angle and move to the asset's bulb.

```
plynth light set l1 --x 4 --kind wall --z 2.0
```

The answer is the light entry. An unknown light is `not_found`, a bad kind or height `invalid_value`, no option `bad_arguments`.

### light remove

```
plynth light remove l1
```

```json
{"ok":true,"command":"light remove","result":{"removed":"l1"}}
```

An unknown light is `not_found`. `item remove` and `opening remove` refuse a light id with `invalid_value` and point to `light remove`.

### light list

Lists the lights of a floor, with `--floor <id>` (default: the first floor).

```json
{"ok":true,"command":"light list","result":{"floor":"f1","lights":[{"id":"l1","floor":"f1","kind":"ceiling","room":"r1","x":3.0,"y":5.0,"z":2.9}]}}
```

### Light plan

`light plan` lights a room, a floor or the whole building the way a lighting designer plans it, in three layers: main light for the whole room, task light where something is done (a table, a counter, a mirror, a bed) and accent light on walls, shelves and paths, plus the low lights that stay on at night. It places ordinary light markers, each with a fixture, a role, an output in lumens, a colour temperature, an IES profile and a level in each light scene, marked `planned`. Every one of them can be moved, changed or removed like any light, and `light clear` takes the planned ones away again. Lights you placed yourself are never touched.

The rules follow residential lighting practice. Downlights are spaced at half the ceiling height (0.9 to 1.8 m apart), half a spacing from the walls, and share the room's light level by the lumen method (lux times floor area, divided by 0.5). Pendants hang with their shades 0.80 m over a table or kitchen island (a little higher under a ceiling above 2.44 m), 0.75 m apart, one for a table under 1.5 m long, two under 2.4 m and three above. Wall sconces sit at 1.65 m, mirror lights either side of a sink at 1.60 m, bedside reading lights at 1.35 m, step lights at 0.30 m, all clear of doors and windows. Outside the ground floor the plan adds entrance lights at 1.65 m beside each outer door, uplights every 3 m along the outer walls and bollards every 4.5 m along site paths.

| Room type | Light level | Colour | What it gets |
|---|---|---|---|
| `living` | 150 lux | 2700 K | downlights (one ceiling light in a room up to 6 m²), a floor lamp by each sofa and armchair, spots on shelves and decor |
| `kitchen` | 300 lux | 3000 K | downlights, pendants over a table or an island, a light bar over each unit against a wall |
| `dining` | 200 lux | 2700 K | pendants over the table, softer downlights, spots on a sideboard or decor |
| `bedroom` | 100 lux | 2700 K | one ceiling light, a reading light each side of the bed head, a spot on the wardrobe |
| `bathroom` | 200 lux | 3000 K | downlights, a light either side of the mirror or sink, a downlight over the shower or bath |
| `hall` | 100 lux | 2700 K | downlights and low step lights along the walls |
| `office` | 300 lux | 4000 K | downlights, a downlight over each desk, spots on shelves |
| `storage` | 100 lux | 4000 K | one ceiling light |
| `utility`, `laundry`, `garage` | 300 lux | 4000 K | downlights |
| any other | 150 lux | 3000 K | downlights |

Furniture is found by the catalog categories of its assets, so the library is read when there is one. A lamp of the library in the `lamp` category, tagged with a fixture's id (for example `pendant`), stands in for Plynth's own fixture, preferring one that also has the room's interior style as a tag. Without one Plynth builds its own fixture round the light.

Light scenes: each planned light has a level from 0 to 1 in the scenes `day`, `evening` and `night`. By day only the main light of a room without a window is on; in the evening the main light is at 0.6 and every task and accent light is on; at night only accent lights stay on, at 0.2. Outside lights are off by day, on in the evening and low at night. `light scene` chooses the scene the build and the exports use; the evening caps every colour temperature at 2700 K and the night at 2200 K.

### light plan

Plans the lights of the building, as one step. Planning a room again replaces its planned lights.

| Option | Meaning |
|---|---|
| `--room <id>` | Only this room. |
| `--floor <id>` | Only this floor, and its outside when it is the ground floor. |
| `--no-outside` | Leave the outside of the ground floor unplanned. |
| `--library <folder>` | The library whose furniture categories and lamps are used. Default: the one in the settings; without one the plan still works with Plynth's own fixtures. |

```
plynth light plan --room r1
```

```json
{"ok":true,"command":"light plan","result":{"rooms":[{"floor":"f1","room":"r1","rule":"living","lights":[{"id":"l3k8x2m1q","floor":"f1","kind":"ceiling","room":"r1","x":1.85,"y":3.85,"z":3.0,"rotation":0.0,"fixture":"downlight","role":"main","lumens":481.3,"kelvin":2700.0,"ies":"downlight_wide","ies_brightness":false,"scenes":{"day":0.0,"evening":0.6,"night":0.0},"asset":null,"planned":true}]}],"placed":9,"replaced":0,"library":false}}
```

`placed` counts the new lights and `replaced` the planned lights they replaced. Giving both `--room` and `--floor` is `bad_arguments`; an unknown room or floor is `not_found`.

### light clear

Removes the planned lights of a room (`--room <id>`), a floor (`--floor <id>`) or the whole building, as one step. Lights placed by hand stay. When there are none to clear the answer is `not_found`.

```
plynth light clear --room r1
```

```json
{"ok":true,"command":"light clear","result":{"removed":9}}
```

### light scene

Chooses the light scene the build and the exports use: `day`, `evening`, `night`, or `none` for every light at full. The plan keeps it as `light_scene`.

```
plynth light scene evening
```

```json
{"ok":true,"command":"light scene","result":{"scene":"evening"}}
```

### light look

Changes how one light shines. What you leave out stays; give at least one option. The answer is the light entry with every light plan value.

| Option | Meaning |
|---|---|
| `--fixture <type>\|none` | A fixture type (`light fixtures`). Plynth builds its body round the light unless a lamp asset stands in. The light's kind follows the fixture. |
| `--role main\|task\|accent\|none` | The light's layer. |
| `--rotation <degrees>` | Clockwise on the plan, the way a wall fixture faces, as an item's front. |
| `--lumens <lumens>\|default` | The output, 0 to 100000. `default` takes the usual output of its kind and room. |
| `--kelvin <kelvin>\|default` | Colour temperature from 1000 to 12000. `default` is Plynth's warm white. |
| `--ies <profile>\|none` | The IES profile that shapes the beam (`ies list`). |
| `--ies-brightness on\|off` | `on` takes the brightness from the profile instead of the lumens. |
| `--scene <scene=level>` | The level from 0 to 1 in a scene. Repeatable. |

```
plynth light look l1 --kelvin 2200 --scene night=0.2
```

A bad value is `invalid_value`, an unknown light or profile `not_found`.

### light fixtures

Lists the fixture types: id, name, mount (`ceiling`, `hanging`, `wall`, `standing`), role, marker kind, beam (`down`, `up`, `forward`, `all`), light type, beam angle, lumens and IES profile. Built in: `downlight`, `accent_spot`, `wall_washer`, `ceiling_light`, `pendant`, `wall_sconce`, `bedside_light`, `mirror_light`, `cabinet_strip`, `floor_lamp`, `step_light`, `entrance_light`, `bollard`, `facade_uplight`. Needs no project.

```
plynth light fixtures
```

### light rules

Lists the room lighting rules (id, name, the room types each lights, light level and colour temperature) and the light scenes. Needs no project.

```
plynth light rules
```

### IES light profiles

An IES profile is the shape of a real lamp's beam, as a photometric file in the IESNA LM-63 format. A light (`light look --ies`) or a lamp asset's light (`assets light --ies`) can name one. Exports for the Unreal Engine link write each profile the lights use to `IES/<name>.ies` beside the assembly, and the link imports it into `/Game/Plynth/IES` and gives it to the light as its IES texture. The light's brightness stays its lumens unless it asks for the profile's own.

Plynth makes its own profiles from simple beam shapes, so nothing from a lamp maker or a store is bundled: `downlight_narrow` (a 30 degree beam down), `downlight_wide` (60 degrees down), `wall_washer` (60 degrees tilted 30 degrees toward the wall), `sconce_up_down` (40 degree beams up and down) and `pendant` (a wide beam down with some light up through the shade). Your own `.ies` files go into the library's `ies` folder with `ies import`.

### ies list

Lists Plynth's own profiles and the library's, each with its name, whether it is built in, its file, its peak candela per 1000 lumens and its beam angle.

```
plynth ies list
```

```json
{"ok":true,"command":"ies list","result":{"profiles":[{"name":"downlight_narrow","built_in":true,"file":null,"peak_candela":1213.4,"beam_angle":30.0}]}}
```

### ies import

Copies a `.ies` file into the library after reading it. The profile is named after the file, in lower case with other characters as `_`, unless `--name <name>` gives one. `--replace` replaces a profile of the same name. A file that does not read is `invalid_value`, a name taken by Plynth's own profiles `invalid_value`, a name the library has without `--replace` `already_exists`, a missing file `not_found`.

```
plynth ies import "C:/Lamps/Cove Wash.ies"
```

```json
{"ok":true,"command":"ies import","result":{"name":"cove_wash","built_in":false,"file":"D:/Plynth Library/ies/cove_wash.ies","peak_candela":905.2,"beam_angle":60.0}}
```

### ies remove

Removes an imported profile from the library. Plynth's own stay (`invalid_value`).

```
plynth ies remove cove_wash
```

### Light strips

A light strip is a line of light: an LED strip in a ceiling cove, under a cabinet or a shelf, along a wall or a slab edge, or under the nose of every step of a stair. The build makes a slim housing along the line and area lights in it, with the power spread along its length. The housing is in the exported GLB, and the Unreal Engine link lists every straight piece of them in the gameplay data.

A light strip entry looks like this:

```json
{"id":"ls1","floor":"f1","kind":"cove","points":[{"x":1.2,"y":3.2},{"x":4.8,"y":3.2}],"z":2.95,"stair":null,"power":10.0,"lumens_per_metre":300.0,"max_useful_power":3.0}
```

- `kind` is `cove` (along a ceiling edge, shining up), `soffit` (under a cabinet, shelf or overhang, shining down), `edge` (along a wall or slab edge, shining outward to the right of the line on the plan) or `step` (the steps of a stair).
- `points` is the line in plan metres, at least two points, no two in a row closer than 0.01 m, and at least 0.1 m long in all. A `step` strip has no points: it follows its stair.
- `z` is the height above the floor, from 0 to the floor's ceiling height.
- `stair` is the stair a `step` strip lights, and `null` for every other kind.
- `power` is in LED watts per metre, from 0 to 200, about 100 lumens a watt. The build caps it at 300 lumens a metre for `cove`, `soffit` and `edge` and 100 for `step`, so the default 10 W gives 300 lumens a metre. In Unreal Engine cove, soffit and edge pieces cast shadows and step pieces do not, and each piece reaches no further than the far corner of its room. Unreal Engine sends scale every light to the open level's sun (see "How bright lights are" in the user guide): a sun of 2000 lux or more keeps real lumens, a dimmer one gives sun/2000 of them, a night level (directional light below 3 lux, the moon) gives moon/2.5 of them (a lit room gets about 40 times the moon's light), and a level with no sun counts as a 10 lux day. Plynth's warm white is sent as a warm lamp of about 2800 K, the colour of the lit windows far away. Send again after turning a level from day to night. The send notes give the factor.

The light strip commands follow the edit rules of every command that changes the plan: they take an edit session and are `locked` while the app has the project open without one. `light-strip list` only reads.

### light-strip add

Adds a light strip.

| Option | Meaning |
|---|---|
| `--kind cove\|soffit\|edge\|step` | Required. |
| `--points <x1,y1,x2,y2,...>` | The line, as numbers separated by commas. Needed for every kind but `step`. When the first number is negative, write it with `=`, such as `--points=-1,3,4,3`. |
| `--z <metres>` | The height. Default: 0.05 below the ceiling for `cove`, the ceiling for `soffit`, 0 for `edge` and `step`. |
| `--stair <id>` | The stair a `step` strip lights. Only for `step`. |
| `--power <watts>` | Watts per metre, from 0 to 200. Default: 10. A strip gives at most 300 lm a metre for `cove`, `soffit` and `edge` (3 W) and 100 lm a metre for `step` (1 W), so more watts add no light. |
| `--floor <id>` | Default: the first floor. |

```
plynth light-strip add --kind cove --points 1.2,3.2,4.8,3.2
plynth light-strip add --kind edge --points 1,7,5,7 --z 1 --power 20
plynth light-strip add --kind step --stair s1
```

```json
{"ok":true,"command":"light-strip add","result":{"id":"ls1","floor":"f1","kind":"cove","points":[{"x":1.2,"y":3.2},{"x":4.8,"y":3.2}],"z":2.95,"stair":null,"power":10.0,"lumens_per_metre":300.0,"max_useful_power":3.0}}
```

The answer's `lumens_per_metre` is the light the power really gives and `max_useful_power` the watts a metre at which that stops growing, the same two numbers the app shows in the Light row. A missing `--kind`, a `--points` value that is not a number and an odd count of numbers are `bad_arguments`. An unknown kind, too few points, a line too short, points too close, a height or power out of range, a stair on a strip that is not `step` and a `step` strip without a stair or with points are `invalid_value`. An unknown floor or stair is `not_found`. Nothing changes when a strip is refused.

### light-strip set

Changes a strip's kind, line, height, stair or power. What you leave out stays. Give at least one of `--kind`, `--points`, `--z`, `--stair` and `--power`. Changing the kind keeps the height. Changing to `step` drops the points, and changing from `step` to another kind drops the stair, so give `--stair` or `--points` with it. `--stair none` clears the stair. All changes are one step.

```
plynth light-strip set ls1 --points 1.2,6.8,4.8,6.8 --power 15
plynth light-strip set ls2 --kind step --stair s1
```

The answer is the light strip entry. An unknown strip is `not_found`, a value the strip cannot take `invalid_value`, no option `bad_arguments`.

### light-strip remove

```
plynth light-strip remove ls1
```

```json
{"ok":true,"command":"light-strip remove","result":{"removed":"ls1"}}
```

An unknown strip is `not_found`. `item remove`, `opening remove` and the `--cascade` removes refuse a strip id with `invalid_value` and point to `light-strip remove`. `stair remove` also removes the `step` strips of that stair, in the same step.

### light-strip list

Lists the light strips of a floor, with `--floor <id>` (default: the first floor).

```json
{"ok":true,"command":"light-strip list","result":{"floor":"f1","light_strips":[{"id":"ls1","floor":"f1","kind":"cove","points":[{"x":1.2,"y":3.2},{"x":4.8,"y":3.2}],"z":2.95,"stair":null,"power":10.0,"lumens_per_metre":300.0,"max_useful_power":3.0}]}}
```

### Sun and sky

Every project has one sun and one sky light. The build puts them into `building.glb`, the app's 3D view shows them and `render` draws with them. GLB exports and engine links carry neither, since a game level has its own sun. The settings are saved in `project.json` and can be undone like any other change.

The sun's place is given in one of two ways. In `time` mode it follows the time of day: a simple model of the day of the equinox, in solar time, at the latitude given, with `--north` saying which way north lies on the plan (degrees clockwise from the top of the plan image, so 0 means the top of the image faces north). In `direction` mode `--azimuth` (degrees from north, clockwise, 90 is east) and `--elevation` (degrees above the horizon) give the place directly, and the time and latitude are kept but not used.

### lighting show

```
plynth lighting show
```

```json
{"ok":true,"command":"lighting show","result":{"sun":{"enabled":true,"mode":"time","time":15.0,"latitude":45.0,"north":0.0,"azimuth":225.0,"elevation":40.0,"strength":1.0},"sky":{"enabled":true,"strength":1.0},"resolved":{"azimuth":236.1,"elevation":35.3,"direction":[0.47,0.31,-0.58],"sun_energy":4.0}}}
```

`sun` and `sky` are the saved settings. `resolved` is where the sun stands with them, as the build uses it: `azimuth` and `elevation` in degrees, `direction` the unit vector from the sun toward the building in build coordinates, and `sun_energy` the lamp's strength in watts per square metre (4 times the sun strength).

### lighting set

Changes the sun or the sky. What you leave out stays. Give at least one option. All changes are one step.

| Option | Meaning |
|---|---|
| `--sun on\|off` | Switches the sun. |
| `--mode time\|direction` | How the sun's place is given. Without it, `--time` or `--latitude` switch to `time` and `--azimuth` or `--elevation` switch to `direction`. |
| `--time <hours>` | Solar time, at least 0 and below 24. 12 is noon. In `time` mode the sun must be at least 2 degrees above the horizon at that time and latitude. |
| `--latitude <degrees>` | -66 to 66. |
| `--north <degrees>` | At least 0 and below 360. |
| `--azimuth <degrees>` | At least 0 and below 360. |
| `--elevation <degrees>` | 2 to 90. |
| `--sun-strength <number>` | 0 to 10. 1 is a clear day, 0 gives no sunlight. |
| `--sky on\|off` | Switches the sky light. |
| `--sky-strength <number>` | 0 to 10. |
| `--project <folder>` | The project. Default: the current folder. |

```
plynth lighting set --time 9 --latitude 52 --north 90
plynth lighting set --azimuth 120 --elevation 35 --sun-strength 1.2
plynth lighting set --sun off --sky-strength 2
```

The answer has the shape of `lighting show`. A value out of range, a sun below the horizon in `time` mode ("The sun is below the horizon at 5.0 h.") and an `on` or `off` or mode value that is none of them are `invalid_value`. No option, a `--time` or `--latitude` together with `--azimuth` or `--elevation` without `--mode`, and a value that is not a number are `bad_arguments`. It follows the edit rules of every command that changes the project.

Run `build` again to put the new sun into `building.glb`. `render` and the app's 3D view follow the settings at once.

### The site and the foundation band

The site is what lies round the building at ground level: the ground, paths and other flat surfaces, fences, boundary walls and their gates. The foundation band is a plinth round the bottom of the outer walls of the ground floor. All of it is drawn on the plan of the ground floor (`ground_floor`, or the lowest floor) in plan metres, so these commands take no `--floor`.

They follow the edit rules of every command that changes the plan: they take an edit session and are `locked` while the app has the project open without one. `site list` only reads. Each command is one step in the app's undo list. Every value is checked before anything changes, so a refused command leaves `plan.json` as it was.

**Points.** `--points` takes the points of a line or an outline as `x,y` in metres, apart by spaces or semicolons: `--points 6,-2 10,-2 10,-8` and `--points "6,-2;10,-2;10,-8"` are the same. A point that is not two numbers is `bad_arguments`.

**Materials.** `--material <id>` takes a material of the library, checked as for `stair add` (`--library <folder>` names another library). `--material none` goes back to the project default: `ground` for the ground and a lawn, `paving` for the other surfaces, `fence` for fences and gates, `boundary_wall` for boundary walls and `foundation` for the band (the `materials` defaults of `project.json`, see "File format version 8"). An unknown material is `not_found`.

**Ids.** Fences and boundary walls get `sb1`, `sb2` and so on, gates `g1`, site surfaces `ss1`.

### site list

Lists everything on the site and the foundation band.

```
plynth site list
```

```json
{"ok":true,"command":"site list","result":{"ground":{"enabled":true,"margin":10.0,"material":null},"foundation":{"enabled":true,"height":0.45,"step_out":0.03,"material":null},"boundaries":[{"id":"sb1","kind":"fence","points":[{"x":6.0,"y":-2.0},{"x":10.0,"y":-2.0},{"x":10.0,"y":-8.0}],"closed":false,"height":1.2,"thickness":0.1,"style":"posts_rails","material":null,"length":10.0,"gates":[{"id":"g1","boundary":"sb1","offset":2.0,"width":1.2,"kind":"swing","sliding":false,"material":null}]}],"surfaces":[{"id":"ss1","kind":"path","outline":[{"x":6.0,"y":1.0},{"x":9.0,"y":1.0},{"x":9.0,"y":3.0},{"x":6.0,"y":3.0}],"thickness":0.05,"material":null}]}}
```

`ground` and `foundation` are the entries of `site ground set` and `foundation set`. Each of `boundaries` is the entry of `site fence add` or `site wall add`, each of `surfaces` the entry of `site surface add`.

### site ground set, site ground clear

`site ground set` builds the ground: one flat face at ground level, reaching `--margin` metres past everything built, with holes where the building, the floors below ground, the site surfaces and the ground floor's decks stand.

| Option | Meaning |
|---|---|
| `--margin <metres>` | From 0 to 500. Default: what it was, 10 at first. |
| `--material <id\|none>` | The ground material. |

```
plynth site ground set --margin 15
```

```json
{"ok":true,"command":"site ground set","result":{"enabled":true,"margin":15.0,"material":null}}
```

`site ground clear` stops building the ground and answers the same entry with `"enabled":false`. The margin and material are kept for the next `site ground set`. A margin outside 0 to 500 is `invalid_value`.

### site surface add

Adds a path, driveway, paving or lawn: a flat surface from an outline, laid on the ground. Where a later surface overlaps an earlier one, the later one is built.

| Option | Meaning |
|---|---|
| `--points <x,y> ...` | Required. The outline, at least three points, enclosing more than 0.01 square metres. |
| `--kind path\|driveway\|paving\|lawn` | Default: `path`. |
| `--thickness <metres>` | How far it stands above the ground, from 0 to 0.5. 0 lays a flat face. Default: 0.05. |
| `--material <id\|none>` | The surface material. |

```
plynth site surface add --points 6,1 9,1 9,3 6,3
```

```json
{"ok":true,"command":"site surface add","result":{"id":"ss1","kind":"path","outline":[{"x":6.0,"y":1.0},{"x":9.0,"y":1.0},{"x":9.0,"y":3.0},{"x":6.0,"y":3.0}],"thickness":0.05,"material":null}}
```

Too few points, too small an area and a thickness outside 0 to 0.5 are `invalid_value`. An unknown kind is `bad_arguments`. An outline that crosses itself is added, and the build leaves it out with `site_outline_invalid`.

### site surface set, site surface remove

`site surface set <id>` changes what you give of `--points`, `--kind`, `--thickness` and `--material`, as one step. Give at least one. The answer is the surface entry.

```
plynth site surface set ss1 --kind driveway --thickness 0.1
```

`site surface remove <id>` answers `{"removed":"ss1"}`. An unknown surface is `not_found` for both.

### site fence add

Adds a fence along a line, in a railing style.

| Option | Meaning |
|---|---|
| `--points <x,y> ...` | Required. The line, at least two points. Each piece at least 0.1 m long, the whole line at most 1000 m. |
| `--closed on\|off` | `on` also runs the line from its last point back to its first. It then needs at least three points. Default: `off`. |
| `--style <id>` | A railing style: `posts_rails`, `spindles`, `flat_bars`, `glass`, `cables` or `half_wall`. Default: `posts_rails`. |
| `--height <metres>` | From 0.3 to 4, and within what the style allows (`glass` and `half_wall` at most 1.5). Default: 1.2. |
| `--thickness <metres>` | From 0.02 to 1. Default: 0.1. |
| `--material <id\|none>` | The fence material. |

```
plynth site fence add --points 6,-2 10,-2 10,-8
plynth site fence add --points -4,-4 9,-4 9,9 -4,9 --closed on --style spindles --height 1.0
```

```json
{"ok":true,"command":"site fence add","result":{"id":"sb1","kind":"fence","points":[{"x":6.0,"y":-2.0},{"x":10.0,"y":-2.0},{"x":10.0,"y":-8.0}],"closed":false,"height":1.2,"thickness":0.1,"style":"posts_rails","material":null,"length":10.0,"gates":[]}}
```

| Field | Meaning |
|---|---|
| `kind` | `fence` or `wall`. |
| `style` | The railing style. `null` for a boundary wall. |
| `length` | The length of the whole line, in metres. Gates are placed along it. |
| `gates` | The gate entries, see `site gate add`. |

A short piece, a line too long, an unknown style and a height the style does not allow are `invalid_value`. A fence that crosses the building is added, and the build warns with `site_overlaps_building`.

### site wall add

Adds a solid boundary wall along a line, `--thickness` wide and `--height` tall, with a wider coping on top. It takes the options of `site fence add` except `--style`. The answer is the same entry, with `"kind":"wall"` and `"style":null`.

```
plynth site wall add --points 12,-2 12,6 --height 1.8 --thickness 0.2
```

### site fence set, site wall set

`site fence set <id>` and `site wall set <id>` change what you give of `--points`, `--closed`, `--height`, `--thickness`, `--style` (fences only), `--kind` and `--material`, as one step. Give at least one. The gates stay, so a new line must still hold them. The answer is the entry.

```
plynth site fence set sb1 --style cables --height 1.1
plynth site fence set sb1 --kind wall --height 1.8
```

`--kind fence|wall` turns the fence into a boundary wall or the other way. The id, line and gates stay. With `--kind` either command word takes an id of either kind. Turning a wall into a fence keeps its height within the fence style's range unless you give `--height`, and `--style` goes with `--kind fence`. `--style` with a boundary wall is `bad_arguments`. `site fence add` and `site wall add` take `--kind` too, to add the other kind.

An unknown id is `not_found`. Without `--kind`, an id of the other kind is `invalid_value`, and the message names the right command: "sb2 is a boundary wall. Use site wall set."

### site fence remove, site wall remove

Removes a fence or boundary wall with its gates. An id of the other kind is refused as for `set`.

```
plynth site fence remove sb1
```

```json
{"ok":true,"command":"site fence remove","result":{"removed":"sb1","gates":["g1"]}}
```

### site gate add

Adds a gate to a fence or boundary wall. The fence or wall is left open for the gate's width. It is built as a frame with bars. Without its own material, a gate takes its fence's material, and a gate in a boundary wall the project's `fence` default.

| Option | Meaning |
|---|---|
| `--boundary <id>` | Required. The fence or boundary wall. |
| `--offset <metres>` | Required. The distance along the line from its first point to the gate's centre. |
| `--width <metres>` | From 0.5 to 6. Default: 1. |
| `--kind swing\|slide` | A swinging gate, or a sliding leaf that runs beside the line on a track. Default: `swing`. |
| `--material <id\|none>` | The gate material. |

```
plynth site gate add --boundary sb1 --offset 2 --width 1.2
plynth site gate add --boundary sb1 --offset 7 --width 3 --kind slide
```

```json
{"ok":true,"command":"site gate add","result":{"id":"g1","boundary":"sb1","offset":2.0,"width":1.2,"kind":"swing","sliding":false,"material":null}}
```

The whole gate must lie on one straight piece of the line and must not overlap another gate. On the fence above, whose first piece is 4 m long, `--offset 4` reaches over the corner and is `invalid_value`. An unknown boundary is `not_found`, a missing `--offset` or an unknown kind `bad_arguments`. `sliding` is `true` for `slide`: it is the name in `plan.json`.

### site gate set, site gate remove

`site gate set <id>` changes what you give of `--offset`, `--width`, `--kind` and `--material`, as one step, with the same checks as `site gate add`. Give at least one. The answer is the gate entry.

```
plynth site gate set g1 --offset 7 --kind slide
```

`site gate remove <id>` closes the fence or wall over the gap and answers `{"removed":"g1","boundary":"sb1"}`. An unknown gate is `not_found` for both.

### foundation set, foundation clear

`foundation set` builds the foundation band: a band round the outside of the ground floor's outer walls, from ground level up to `--height`, standing `--step-out` out from the wall faces (at least 5 mm in the model, so its faces never lie on a wall face). It is cut where a door or plain opening with no sill meets the ground, and does not run round courtyards.

| Option | Meaning |
|---|---|
| `--height <metres>` | From 0.05 to 2. Default: what it was, 0.45 at first. |
| `--step-out <metres>` | From 0 to 0.3. Default: what it was, 0.03 at first. |
| `--material <id\|none>` | The band material. |

```
plynth foundation set --height 0.6 --step-out 0.05
```

```json
{"ok":true,"command":"foundation set","result":{"enabled":true,"height":0.6,"step_out":0.05,"material":null}}
```

`foundation clear` stops building the band and answers the same entry with `"enabled":false`. Its sizes and material are kept for the next `foundation set`. A height or step out outside its range is `invalid_value`.

**Site problem codes.** The build and `build --check` report these. The `object` is the surface, fence, wall or gate, and `floor` is empty.

| Code | Severity | Meaning |
|---|---|---|
| `site_outline_invalid` | error | The surface or boundary is left out: an outline that crosses itself, a surface wholly under the building or under later surfaces, or a line with no length. |
| `gate_off_boundary` | error | The gate is left out: it is not on one straight piece of its line, or it overlaps another gate. The commands refuse both, so this comes from a plan written elsewhere. |
| `site_overlaps_building` | warning | A surface reaches under the ground floor, so that part is left out, or a fence or wall crosses the building by more than 5 cm. |
| `railing_style_unknown` | warning | The fence's style is not installed, so it is built with `posts_rails`. |

### Furniture items

An item is an asset from the library placed on a floor. `place` makes one, and the `item` commands list and change them. Everything is in metres and degrees, with positions on the plan (x to the right, y down), not relative to a room.

An item has:

- `x` and `y`: the middle of its footprint, the point where the asset's bottom centre stands.
- `z`: the height of its bottom above the floor. 0 for something on the floor.
- `rotation`: degrees from 0 up to 360, clockwise on the plan. At 0 the front of the asset faces +y, down the plan. 90 turns the front toward the left of the plan.
- `size`: width (the asset's own x), depth (its own y) and height. It is copied from the library when you `place` or `item swap`. The footprint, the fit and the overlap checks then work with no library, so a project opened on another machine, or a script run without `--library`, still gets the same answers.
- `room`: the room the item's position is in, worked out on every change. It is empty when the position is in no room.
- `wall`: the wall a wall item hangs on, otherwise empty. A wall item is always put flat on the face of its wall, facing away from it.
- `on`: the item this one stands on, such as a sofa on a rug or a lamp on a table. Empty for an item on the floor or on a wall. See "Items on items" below.

Only `place` and `item swap` need a library, because they read the asset's size. Every other item command works without one. An item whose asset is gone from the library is kept exactly as it is, and you can still move, turn, swap and remove it.

Place and swap refuse an asset that is not in the library (`not_found`), is broken, or is not measured (`invalid_value`). Check `measured` in the asset entry.

#### Items on items

An item can stand on another item of its floor. Its `z` is then the top of the item below (that item's `z` plus its height), and its `on` names that item.

- A floor item lower than 3 cm, such as a rug, a carpet or a mat, is an underlay. An item placed or moved with its centre over an underlay goes on it by itself, as in the app. This only happens when `--on`, `--z` and `--centre` are all left out.
- `--on <id>` on `place` and `item move` puts the item on any other floor item. Its centre must be over that item's footprint. `--on none` keeps it on the floor, or takes it down to the floor.
- Moving or turning an item moves or turns what stands on it. Changing its height, its size or its asset lifts what stands on it to its new top. Removing it, or hanging it on a wall, lets what stood on it down to where it stood.
- An item moved so that its centre leaves the item it stands on goes back on the floor. An item given another height with `--z` or `--centre` no longer stands on anything.
- Each of these is one change, the items carried along included, so one undo in the app takes it all back.

Refused with `invalid_value`: an item on itself, an item on one that stands on it (at any depth), an item on another floor, and a wall item above or below. An unknown item is `not_found`. Nothing is changed.

#### Warnings and refusals

A command refuses a change that cannot be right: a number that is not finite, a size that is not above zero, `z` below zero, an unknown floor, room or wall, a wall item whose top is above its wall or that is wider than its wall, and turning a wall item. The plan is then not changed.

Problems with fit and overlap never refuse. The command works and the answer has them under `warnings` and in the item's `problems`. A sofa against a radiator is normal in a real room, so these are for you to look at.

| Code | Meaning |
|---|---|
| `no_room` | The centre of the item is inside the house but in no room. Items outside the house, such as planters, bollards or a parked car, need no room and get no warning. |
| `outside_room` | Part of the footprint is outside its room. |
| `overlaps_item` | Its box overlaps another item's box. Footprints must share more than 1 cm by 1 cm, and the heights must overlap too, so a TV above a cabinet is fine. An item and the item it stands on never overlap, and neither do a rug and a floor item over it. `other` is the item. |
| `overlaps_wall` | The footprint overlaps a wall. A wall item's own wall is not counted. `other` is the wall. |
| `overlaps_opening` | A wall item overlaps a door or window on its wall. `other` is the opening. |
| `off_wall` | A wall item is more than 1 cm from the face of its wall, for example after you moved a wall point. Move it along the wall, or attach it again, to put it flat again. |
| `off_ceiling` | A ceiling item's top is more than 1 cm from the underside of its room's ceiling, for example after you moved it into a room with another ceiling by hand. Run `item mount-ceiling` again to put it back. |
| `wrong_mount` | A ceiling or wall item whose asset is fixed by another face than its top (ceiling) or its back (wall), as `assets mount` found it at least 60 percent sure. The message names the command that turns the asset. |
| `too_tall` | A floor item reaches above the ceiling, or a wall item above its wall. |
| `missing_asset` | The asset is not in the library. |
| `size_changed` | The library's size for the asset is different from the size stored in the item. `item swap <id> <same asset>` updates it. |

Add `--strict` to `place`, `item move`, `item rotate`, `item swap` and `item attach` when a script wants to be stopped by any problem. The command is then refused with `invalid_value`, the message names the first problem and counts them, and nothing is changed or saved.

#### The item entry

Every command that shows an item uses this entry:

| Field | Meaning |
|---|---|
| `id`, `floor` | The item (`i1`...) and its floor. |
| `asset`, `asset_name` | The asset id, and its name in the library. `null` when the asset is missing or no library could be opened. |
| `asset_state` | `ok`, `missing`, `size_changed`, or `unknown` when there is no library to ask. |
| `room` | The room id, or `null`. |
| `x`, `y`, `z`, `rotation` | As above. |
| `on` | The item it stands on, or `null`. |
| `wall`, `wall_side`, `wall_offset` | For a wall item: the wall, the face it hangs on (`left` or `right`, see "Left and right") and the distance along the wall to its centre. `null` for a floor item. |
| `centre_height` | The height of the middle of the item above the floor: `z` plus half its height. |
| `size` | `width`, `depth`, `height`. |
| `footprint` | The four corners on the plan, going back right, back left, front left, front right, as seen from behind the item looking toward its front. |
| `problems` | A list of `code`, `message` and `other` (the other item, wall or opening, or `null`). Same codes as the table above. |

### place

Puts an asset on the floor or on a wall.

| Option | Meaning |
|---|---|
| `<asset>` | Required. The asset id in the library. |
| `--x <metres>` `--y <metres>` | The centre on the plan. Give both. |
| `--room <id or type>` | A room id such as `r5`, or a room type such as `living` when exactly one room on the floor has it. Alone it places the item at the room's label point. With `--x` and `--y` it checks that the position is inside that room. |
| `--wall <id>` | Hang the item on this wall. |
| `--rot <degrees>` | Rotation, clockwise. Default 0. Not with `--wall`. |
| `--z <metres>` or `--centre <metres>` | Height of the bottom, or of the centre, above the floor. Not both. Default: 0 on the floor, and the project's wall item centre for a wall item. |
| `--offset <metres>` | With `--wall`: the distance along the wall to the centre. Default: the middle of the wall. |
| `--side left\|right` | With `--wall`: the face to hang on. Default: the side facing `--room` when given, else the side `--x` and `--y` are on, else right. |
| `--snap <metres>` | Floor items only. Snap the centre to the grid, and slide the footprint flush against walls within this distance, as the app does. Default: no snapping. |
| `--on <id>` or `--on none` | Floor items only. Stand on this item, at its top. Without `--x` and `--y` the item goes to the middle of that item. `none` keeps it on the floor, even over a rug. Default: on the rug under its centre, if there is one. `--on <id>` not with `--z` or `--centre`. |
| `--ceiling` | Hang the item from the ceiling of its room: its top goes to the underside of the ceiling, the false ceiling included. Give `--x` and `--y` or `--room`. Not with `--wall`, `--on`, `--z` or `--centre`. |
| `--tilt-x <degrees>` `--tilt-y <degrees>` | Lean the item about its own left to right axis and its own front to back axis, from -180 to 180. Default 0. See `item tilt`. |
| `--floor <id>` | Default: the first floor. |
| `--strict` | Refuse when the item would have any problem. |
| `--library <folder>` | Default: the library in the settings. |

One place is needed: `--x` with `--y`, `--room`, `--wall` or `--on`.

```
plynth place sofa --room living --rot 180
```

```json
{"ok":true,"command":"place","result":{"item":{"id":"i1","floor":"f1","asset":"sofa","asset_name":"Sofa","asset_state":"ok","room":"r5","x":14.41,"y":9.88,"z":0.0,"on":null,"rotation":180.0,"wall":null,"wall_side":null,"wall_offset":null,"centre_height":0.425,"size":{"width":2.0,"depth":0.9,"height":0.85},"footprint":[{"x":15.41,"y":10.33},{"x":13.41,"y":10.33},{"x":13.41,"y":9.43},{"x":15.41,"y":9.43}],"problems":[]}}}
```

The values are shortened here. `living` was the type of room `r5`, and with no position the sofa went to the room's label point.

A second item that overlaps the first still works. The answer carries the warning twice, in the item and at the top level:

```
plynth place table --room living --snap 0.3
```

```json
{"ok":true,"command":"place","result":{"item":{"id":"i2","floor":"f1","asset":"table","asset_name":"Table","asset_state":"ok","room":"r5","x":14.5,"y":10.0,"z":0.0,"on":null,"rotation":0.0,"wall":null,"wall_side":null,"wall_offset":null,"centre_height":0.375,"size":{"width":1.2,"depth":0.8,"height":0.75},"footprint":[{"x":13.9,"y":9.6},{"x":15.1,"y":9.6},{"x":15.1,"y":10.4},{"x":13.9,"y":10.4}],"problems":[{"code":"overlaps_item","message":"Table i2 overlaps Sofa i1.","other":"i1"}]}},"warnings":[{"code":"overlaps_item","message":"Table i2 overlaps Sofa i1."}]}
```

With `--strict` the same command is refused and the plan is not changed:

```
plynth place table --room living --x 14.5 --y 10 --strict
```

```json
{"ok":false,"command":"place","error":{"code":"invalid_value","message":"Table i5 overlaps Sofa i1. 2 problems in all."}}
```

A TV on a wall. Its centre is at the project's wall item centre, 1.2 m unless you changed it. It faces into the room:

```
plynth place tv --wall w6 --room living
```

```json
{"ok":true,"command":"place","result":{"item":{"id":"i4","floor":"f1","asset":"tv","asset_name":"Tv","asset_state":"ok","room":"r5","x":14.455,"y":12.67,"z":0.845,"on":null,"rotation":180.0,"wall":"w6","wall_side":"left","wall_offset":4.395,"centre_height":1.2,"size":{"width":1.23,"depth":0.06,"height":0.71},"footprint":[{"x":15.07,"y":12.7},{"x":13.84,"y":12.7},{"x":13.84,"y":12.64},{"x":15.07,"y":12.64}],"problems":[]}}}
```

Refusals:

```json
{"ok":false,"command":"place","error":{"code":"not_found","message":"There is no asset sofa_01 in the library."}}
{"ok":false,"command":"place","error":{"code":"invalid_value","message":"The place (14, 10) is not inside room r1."}}
{"ok":false,"command":"place","error":{"code":"bad_arguments","message":"--rot cannot be used with --wall. A wall item faces away from its wall."}}
{"ok":false,"command":"place","error":{"code":"invalid_value","message":"The item would reach 3.25 m, but the wall is 3.00 m high."}}
```

A lamp on a table. With no position it goes to the middle of the table, and its `z` is the table's top:

```
plynth place lamp --on i2
```

```json
{"ok":true,"command":"place","result":{"item":{"id":"i6","floor":"f1","asset":"lamp","asset_name":"Lamp","asset_state":"ok","room":"r5","x":14.5,"y":10.0,"z":0.75,"on":"i2","rotation":0.0,"wall":null,"wall_side":null,"wall_offset":null,"centre_height":1.0,"size":{"width":0.3,"depth":0.3,"height":0.5},"footprint":[{"x":14.35,"y":9.85},{"x":14.65,"y":9.85},{"x":14.65,"y":10.15},{"x":14.35,"y":10.15}],"problems":[{"code":"overlaps_item","message":"Lamp i6 overlaps Sofa i1.","other":"i1"}]}},"warnings":[{"code":"overlaps_item","message":"Lamp i6 overlaps Sofa i1."}]}
```

The lamp stands on the table, so it does not overlap it, but it does reach into the box of the sofa beside it. A sofa put down over a rug goes on the rug by itself: its `on` is the rug's id and its `z` the rug's top. Add `--on none` to leave it on the floor.

```json
{"ok":false,"command":"place","error":{"code":"not_found","message":"There is no item i9."}}
{"ok":false,"command":"place","error":{"code":"invalid_value","message":"The centre (12, 10) is not over the item i2. Give --x and --y inside its footprint."}}
```

`bad_arguments` (exit 2) also covers `--x` without `--y`, `--z` with `--centre`, `--offset` or `--side` without `--wall`, `--snap` with `--wall`, `--on` with `--wall`, `--on <id>` with `--z` or `--centre`, and no place at all. `--room hall` when two rooms are halls is `invalid_value` and the message lists their ids, so name one by its id.

### item list

Lists the items of a floor with their problems.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |
| `--room <id>` | Only the items in this room. |
| `--wall <id>` | Only the items mounted on this wall. |
| `--library <folder>` | Used to fill `asset_name`, `asset_state`, `missing_asset` and `size_changed`. Without a library the state is `unknown` and those two problems are not checked. |

```
plynth item list --room r1
```

```json
{"ok":true,"command":"item list","result":{"items":[{"id":"i3","floor":"f1","asset":"bed","asset_name":null,"asset_state":"missing","room":"r1","x":7.8,"y":5.6,"z":0.0,"on":null,"rotation":0.0,"wall":null,"wall_side":null,"wall_offset":null,"centre_height":0.5,"size":{"width":1.6,"depth":2.1,"height":1.0},"footprint":[{"x":7.0,"y":4.55},{"x":8.6,"y":4.55},{"x":8.6,"y":6.65},{"x":7.0,"y":6.65}],"problems":[{"code":"missing_asset","message":"Bed i3 uses asset bed, which is not in the library.","other":null}]}],"count":1}}
```

The bed's asset folder had been taken out of the library. The item is still listed with its stored size.

### item show

Shows one item: its entry, with `on` and its problems, as `item list` gives it.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--library <folder>` | As for `item list`. |

```
plynth item show i6
```

```json
{"ok":true,"command":"item show","result":{"item":{"id":"i6","floor":"f1","asset":"lamp","asset_name":"Lamp","asset_state":"ok","room":"r5","x":14.5,"y":10.0,"z":0.75,"on":"i2","rotation":0.0,"wall":null,"wall_side":null,"wall_offset":null,"centre_height":1.0,"size":{"width":0.3,"depth":0.3,"height":0.5},"footprint":[{"x":14.35,"y":9.85},{"x":14.65,"y":9.85},{"x":14.65,"y":10.15},{"x":14.35,"y":10.15}],"problems":[{"code":"overlaps_item","message":"Lamp i6 overlaps Sofa i1.","other":"i1"}]}}}
```

The lamp stands on the table i2. An unknown id is `not_found`.

### item move

Moves an item. What you leave out stays as it was.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--x <metres>` `--y <metres>` | The new centre on the plan. Give both. A wall item slides to the nearest place along its wall and stays flat on it. |
| `--offset <metres>` | Wall items only: the new distance along the wall to the centre. |
| `--z <metres>` or `--centre <metres>` | The new height of the bottom, or of the centre. Not both. |
| `--snap <metres>` | With `--x` and `--y`, floor items only: snap as `place --snap` does. |
| `--on <id>` or `--on none` | Floor items only. Stand on this item, at its top, or come down to the floor. The centre, new or as it is, must be over that item. Default: on the rug under the new centre, if there is one. Not with `--offset`, and `--on <id>` not with `--z` or `--centre`. |
| `--strict`, `--library` | As for `place`. |

Give at least one of `--x` and `--y`, `--offset`, `--z`, `--centre` and `--on`. `--x` and `--y` cannot be combined with `--offset`. The move and the change of what the item stands on are one change.

```
plynth item move i2 --x 11 --y 10 --snap 0.3
```

The table was wanted at x 11, and it stopped at x 10.72 because that puts its side flat against a wall face within 0.3 m. The answer is `{"item": ...}` as for `place`, with `problems` empty now. Raising a TV:

```
plynth item move i4 --offset 2 --centre 1.5
```

This answer's `problems` holds `overlaps_opening`, because the opening o3 is on the same wall at that place, and `warnings` repeats it.

Putting the lamp on the sofa, taking it down again, and moving the table:

```
plynth item move i6 --x 14.41 --y 9.88 --on i1
plynth item move i6 --on none
plynth item move i2 --x 15 --y 10
```

The first answer has `"on":"i1"` and `z` 0.85, the top of the sofa. The second has `"on":null` and `z` 0. In the third, anything standing on the table moves along with it by the same amount.

Refusals. The second is a loop: the lamp i6 stands on the table i2, so the table cannot go on the lamp.

```json
{"ok":false,"command":"item move","error":{"code":"not_found","message":"There is no item i9."}}
{"ok":false,"command":"item move","error":{"code":"invalid_value","message":"The item i6 stands on i2, so i2 cannot stand on it."}}
{"ok":false,"command":"item move","error":{"code":"invalid_value","message":"The item i6 cannot stand on itself."}}
{"ok":false,"command":"item move","error":{"code":"invalid_value","message":"The item i7 is on floor f2, not on floor f1."}}
```

### item rotate

Turns a floor item about its centre.

| Option | Meaning |
|---|---|
| `<id>` | Required. |
| `--to <degrees>` or `--by <degrees>` | Exactly one. The rotation is kept between 0 and 360, so `--by -90` on a rotation of 0 gives 270. |
| `--strict`, `--library` | As for `place`. |

```
plynth item rotate i1 --by 90
```

The sofa was at 180, and the answer has `"rotation":270.0`. A wall item cannot be turned, because it faces away from its wall:

```json
{"ok":false,"command":"item rotate","error":{"code":"invalid_value","message":"The item i4 hangs on a wall and faces away from it. Take it off the wall first."}}
```

### item swap

Puts another asset in an item's place. The position, rotation, id and room stay. A wall item stays flat on its wall and keeps its centre height.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `<asset>` | Required. The asset id in the library. |
| `--strict`, `--library` | As for `place`. |

```
plynth item swap i2 sofa
```

Swapping to the same asset the item already has copies the library's size again. That is the fix for `size_changed`. Swapping to an asset that is not in the library is refused with `not_found` and the item stays as it is.

### item attach

Hangs an item flat on a wall. Its height stays when it already has one, and when its bottom is on the floor the height of the project's wall item centre is used.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--wall <id>` | The wall. Left out: the nearest wall within `--snap` of the item. |
| `--snap <metres>` | Without `--wall`: how far a wall may be from the item. Default 0.3. |
| `--strict`, `--library` | As for `place`. |

```
plynth item attach i4 --wall w6
```

The item goes on the face of the wall that its position is on. With no wall near, and no `--wall`, the command is refused with `not_found` and says "There is no wall within 0.3 m of i4. Give --wall."

### item detach

Takes an item off its wall. It keeps its place, rotation and height, and becomes a floor item.

```
plynth item detach i4
```

### item mount-ceiling

Hangs an item from the ceiling of the room its centre is in. Its top goes to the underside of the ceiling, the false ceiling included, so a pendant, a chandelier or a ceiling fan needs no typed height. It stops being a wall item and stops standing on anything, and what stood on it comes down. From then on its height follows the ceiling: `floor set --ceiling-height` and `ceiling set` move it in the same undo step.

```
plynth item mount-ceiling i7
```

The answer is the item entry with `"mount":"ceiling"`. An item in no room, or taller than the space under the ceiling, is refused with `invalid_value`. An unknown item is `not_found`. While an item hangs from the ceiling, `item move --z` and `--centre` are refused with `invalid_value`; take it off first.

### item unmount-ceiling

Takes an item off the ceiling. It keeps its place, rotation and height and becomes a floor item.

```
plynth item unmount-ceiling i7
```

### item tilt

Leans an item about its own axes, after its turn on the plan. `--x` sets the lean about the item's left to right axis (positive tips the top toward the front), `--y` the lean about its front to back axis (positive tips the top toward its right), both in degrees from -180 to 180. `--by-x` and `--by-y` add to the lean instead. What you leave out stays. Give at least one option, and `--x`/`--y` or `--by-x`/`--by-y`, not both kinds. It works for floor, wall and ceiling items, for example a spot light aimed down at a painting or a pendant at an angle. A tilted item turns about its middle (about the middle of its top for a ceiling item), and the build, the 3D view, the GLB export and the Unreal link all use it.

```
plynth item tilt i7 --x 20
plynth item tilt i7 --by-y -5
```

In the app the same lean is set with the two tilt handles on the plan or the inspector fields. The answer is the item entry with `"tilt_x"` and `"tilt_y"`. A tilt beyond 180 is `invalid_value`, no option is `bad_arguments`.

The item entry also has `"mount"`, which is `"none"`, `"wall"` or `"ceiling"`.

### item set

Gives an item its own size, so one imported asset can be used at another length, breadth or height in each project. `--width` is the length along the item's own left to right axis, `--depth` the breadth from its back to its front and `--height` the height, all in metres; what you leave out stays. `--scale <factor>` scales all three together from the library size of the asset, so `--scale 1` is the library size and running it twice gives the same size. `--reset-size` puts the library size back. Give at least one option; `--scale` and `--reset-size` cannot be used with the three sides or with each other. Each side must be from 0.01 to 100 metres.

```
plynth item set i7 --height 2.4
plynth item set i7 --width 1.6 --depth 0.8 --height 0.9
plynth item set i7 --scale 1.25
plynth item set i7 --reset-size
```

The asset is scaled to the size along its own axes in the build, the 3D view, the GLB export and the Unreal link, and footprints, overlap and clearance checks, wall mounting, stacking, furnishing and the lights at a lamp's bulbs all use the item's size. A wall item keeps its centre height and stays flush, an item hanging from the ceiling stays under it, and what stands on the item is lifted to its new top. The answer is the item entry, with `"size"` the size the item has and `"asset_size"` the library size it was scaled from, or null when it has the library size. An item at its own size is not `size_changed`: that problem compares the library with `"asset_size"`. `plynth item swap` to another asset drops the size, and `plynth item swap` to the same asset (or the Update size button) takes the library's new size as `"asset_size"` and keeps the size you chose. A generator item gets `invalid_value` (its size comes from its values), no option is `bad_arguments`.

### item put-under

`item put-under <dropped> <other>` puts the other item on the dropped one, as dropping an item "under it" does in the app. The dropped item stays where it is. The other item stands on its top and comes along with what stands on it.

```
plynth item put-under i1 i2
```

The answer is the entry of `<other>` as `item` and the entry of `<dropped>` as `dropped`. If the dropped item stood on the other one, it first takes the other item's place (what it stands on and its height), so the two change places. Both items must be on the same floor and the other item must not hang on a wall. An unknown id is `not_found`, the same id twice, another floor, a loop or a wall item is `invalid_value`. Nothing is changed when it is refused, and `item move --on` does the same one item at a time.

### item params

Changes the values of a generator item, as the generator's fields in Properties do. An item that places an asset has no values and is refused with `invalid_value`.

```
plynth item params i4 --param steps=14 --param width=1.1
plynth item params i4 --reset
plynth item params i4 --fit
```

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--param <id>=<value>` | One value. Repeat for more. `generator info` lists the ids, kinds and ranges. A material value must be a material of the library that is not broken, as in the app's material picker, or empty for the neutral look. |
| `--reset` | Put every value back to the generator's default ("Reset to defaults" in the app). |
| `--fit` | Keep the values that still fit the generator, for example after the generator file changed, and default the rest. |
| `--strict` | Refuse when the item would have any problem. |
| `--library <folder>` | Default: the library in the settings. |

The answer is the item entry, as `item list` gives it, with its new `size`.

### item look

Shows how a placed asset looks: each material slot of the asset with the library material set on it, and each part with whether it is hidden. These are the same slots, parts and settings as the Look group in Properties. With `--reset` it takes every material and every hidden part off the item in one step ("Reset look"). Only items that place an asset have a look: a generator item is refused with `invalid_value`.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--reset` | Take every material and every hidden part off the item. Needs no library when the asset is gone from it. |
| `--library <folder>` | Default: the library in the settings. The slots and parts are read from the asset's entry in it. |

```
plynth item look i1
```

```json
{"ok":true,"command":"item look","result":{"item":"i1","asset":"sofa","parts_known":true,"slots":[{"slot":"Fabric","material":"red_brick","in_asset":true},{"slot":"Wood","material":null,"in_asset":true}],"parts":[{"part":"sofa_01","hidden":false,"materials":["Fabric"],"in_asset":true},{"part":"sofa_02","hidden":false,"materials":["Wood"],"in_asset":true},{"part":"sofa_03","hidden":true,"materials":["Fabric"],"in_asset":true}],"customised":true}}
```

- `slots`: the asset's material slots. `material` is the library material id set on the slot, or `null` when the slot shows the asset's own material.
- `parts`: the asset's parts, with the slots each one uses in `materials` and whether it is `hidden`. `parts_known` is false for an asset imported before parts were listed: `parts` is then empty (or holds only the parts the item hides), and `item hide` is refused until the asset is refreshed in the Assets window.
- `in_asset` is false for a slot or part the item mentions but the asset no longer has. It stays listed so you can clear it, and the answer carries a warning `item_slot_missing` or `item_part_missing`. The build ignores it.
- `customised` is true when the item has any material or hidden part.

An unknown item is `not_found`; an asset that is not in the library is `not_found` too.

### item material

Puts a library material on one material slot of an asset item, or takes it off again with `--material none`, so the slot shows the asset's own material. The answer is the look, as `item look` gives it. A swap to another asset or a generator clears the looks.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--slot <name>` | Required. A material slot of the asset, as `item look` lists it. Names are case sensitive. |
| `--material <id\|none>` | Required. A material of the library that is not broken, or `none`. |
| `--library <folder>` | Default: the library in the settings. |

```
plynth item material i1 --slot Fabric --material red_brick
```

```json
{"ok":true,"command":"item material","result":{"item":"i1","asset":"sofa","parts_known":true,"slots":[{"slot":"Fabric","material":"red_brick","in_asset":true},{"slot":"Wood","material":null,"in_asset":true}],"parts":[{"part":"sofa_01","hidden":false,"materials":["Fabric"],"in_asset":true},{"part":"sofa_02","hidden":false,"materials":["Wood"],"in_asset":true},{"part":"sofa_03","hidden":false,"materials":["Fabric"],"in_asset":true}],"customised":true}}
```

A slot the asset does not have is `not_found` and the message lists the slots it has. A material that is not in the library or is broken is refused as it is for any material. Setting the material a slot already has changes nothing and adds no undo step.

### item hide

Hides one part of an asset item, or shows it again with `--show`. A hidden part is left out of the build, with its collision. The answer is the look, as `item look` gives it.

| Option | Meaning |
|---|---|
| `<id>` | Required. The item. |
| `--part <name>` | Required. A part of the asset, as `item look` lists it. |
| `--show` | Show the part again. A part the asset no longer has can still be shown. |
| `--library <folder>` | Default: the library in the settings. |

```
plynth item hide i1 --part sofa_03
plynth item hide i1 --part sofa_03 --show
```

A part the asset does not have is `not_found` and the message lists its parts. An asset whose parts are not known is `invalid_value` with the advice to refresh it in the Assets window. Hiding a hidden part, or showing a shown one, changes nothing.

### item remove

Removes an item. What stood on it goes down to where it stood: onto the item it stood on, or onto the floor. The answer is the extended `removed` shape described under `point remove`.

```
plynth item remove i2
```

```json
{"ok":true,"command":"item remove","result":{"removed":{"items":["i2"],"detached":[],"openings":[],"rooms":[],"walls":[],"points":[]}}}
```

Removing a room does not remove the items in it. They stay and lose their room. Adding a room gives it the items that stand in it and have none.

### detect

Looks at the plan image of a floor and proposes walls, rooms, and doors, windows and gaps. It needs a plan image and a scale. Without `--apply` it only reads: nothing in the project changes, and it works while the app is editing the project. With `--apply` it adds the new walls, openings and rooms to the plan and saves.

The built-in detector (`orthogonal`, "Straight walls") finds horizontal and vertical walls. Walls a few degrees off, such as a slightly crooked scan, are found and drawn straight. Diagonal and curved walls are not found. Draw those with `wall draw`. It works best on a clean plan with dark, solid walls. Thin lines (text, dimension lines, door arcs, window lines, furniture) are ignored.

The second detector, `area` ("Wall area"), fills walls that are drawn as two thin outlines first and then finds the straight walls from the solid area, so such a wall is found as one wall. Use `--detector area` for plans drawn that way. `plynth detect symbols` finds furniture, railings and stairs instead. See the next section.

The `detect` word is a command, so a project folder named `detect` has to be given as `--project .\detect`.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |
| `--detector <id>` | Which detector to use, for example `orthogonal` or `area`. Default: `orthogonal`. An unknown id is `invalid_value`, and the message lists the ids. |
| `--min-thickness <metres>` | Dark strokes thinner than this are not walls. Default: 0.08. |
| `--max-thickness <metres>` | Dark areas thicker than this are not walls, for example a filled block. Default: 0.5. Must be above `--min-thickness`. |
| `--sensitivity <0..1>` | Higher counts lighter grey as ink. Default: 0.5. |
| `--min-length <metres>` | Wall pieces shorter than this are dropped. Default: 0.3. |
| `--max-opening-width <metres>` | A gap up to this wide in a wall is closed with wall and listed as an opening. Default: 2.5. 0 closes no gaps. |
| `--no-rooms` | Propose no rooms, and add none with `--apply`. |
| `--no-openings` | Find no openings, and add none with `--apply`. The walls are then closed across the gaps. |
| `--apply` | Add the new walls, openings and rooms to the plan, as one undoable step, and save. |

```
plynth detect --project D:\Plans\MyApartment
```

This is a real answer for `samples\plans\apartment-01.png` at 100 pixels per metre. The lists are cut short: the real answer has all 12 points, 16 walls, 9 openings and 5 rooms.

```json
{"ok":true,"command":"detect","result":{"floor":"f1","detector":"orthogonal","detectors":["orthogonal"],"pixels_per_metre":100.0,"image":{"width":2400,"height":1600},"params":{"min_thickness":0.08,"max_thickness":0.5,"sensitivity":0.5,"min_length":0.3,"max_opening_width":2.5,"rooms":true,"openings":true},"elapsed_ms":20.9,"counts":{"points":12,"walls":16,"new_walls":16,"existing_walls":0,"overlapping_walls":0,"rooms":5,"new_rooms":5,"openings":9,"new_openings":9,"existing_openings":0},"points":[{"index":0,"x":5.15,"y":3.15},{"index":1,"x":10.06,"y":3.15}],"walls":[{"index":0,"from":0,"to":1,"thickness":0.3,"length":4.91,"state":"new"}],"openings":[{"index":0,"wall":0,"type":"window","offset":2.35,"width":2.0,"hinge":"start","swing":"right","state":"new","x":7.5,"y":3.15}],"rooms":[{"index":0,"walls":[0,10,11,3,8],"inside":{"x":7.605,"y":5.5751},"centre_line_area":23.8147,"state":"new"}]}}
```

The answer has these fields.

- `floor`, `detector`, `detectors` (every detector that is installed), `pixels_per_metre`, `image` (width and height in pixels) and `params` (the settings that were used, including `rooms` and `openings`).
- `elapsed_ms` is the time spent finding walls, in milliseconds. Loading the image is not counted.
- `counts` says how many proposals there are. `walls` is the total. `new_walls` are the ones `--apply` would add. `existing_walls` are already in the plan. `overlapping_walls` run partly along a wall that is already there. `new_rooms` are rooms not yet in the plan. `openings` is the total number of openings found, `new_openings` the ones `--apply` would add, and `existing_openings` the ones the plan already has.
- `points` are the proposed corners and junctions, in metres, numbered by `index`.
- `walls` join two points by their `index` (`from` and `to`). `thickness` and `length` are in metres. `state` is `new`, `existing` or `overlaps`.
- `openings` sit on a wall (`wall` is a wall `index`). `type` is `door`, `window` or `plain`. `fill` is the opening fill the symbol showed, for example `sliding_door` for two overlapping panels, or `null` for the type's own fill. `offset` is the distance from the wall's `from` point to the centre of the opening, `width` is its width, and `x` and `y` are its centre in metres. `hinge` and `swing` say how a door is hung, relative to the proposed wall: the jamb the leaf hangs on (`start` or `end`) and the side it opens toward (`left` or `right`, see "Left and right"). Windows and plain openings carry the default values. `state` is `new` or `existing`.
- `rooms` are the closed areas of the proposed walls. `walls` lists wall `index` numbers. `inside` is a position surely inside the area. `centre_line_area` is measured between the wall centre lines, in square metres, rounded to 4 decimals. `state` is `new` or `existing`.
- `applied` appears only with `--apply`. See below.

**States and running it twice.** Detection compares what it found with the walls and rooms the floor already has. A proposed wall that lies on a wall that is already there is `existing`. One that lies partly along an existing wall is `overlaps`. A proposed room is `existing` when a room already holds its `inside` position. A proposed opening is `existing` when an opening of the plan already covers its centre. Only `new` proposals are added. So running `detect --apply` again does not double anything, and walls you drew by hand are not drawn twice. A proposal that is `overlaps` is left out and counted, never trimmed. Draw the missing piece yourself.

**`--apply`.** The new walls, then the new openings, then the new rooms are added as one undoable step. Ends of new walls snap to points and walls that are already in the plan, so detected walls join hand drawn ones, and a wall that a new one ends on is split there. The answer then also has:

```json
"applied":{"walls":["w1","w2"],"points":["p1","p2"],"split_walls":[],"openings":["o1","o2"],"rooms":["r1"],"skipped_walls":0,"skipped_openings":0,"skipped_rooms":0}
```

The ids are the ones that were created. `split_walls` lists existing walls that were cut at a T junction. `openings` lists the new openings. `skipped_walls`, `skipped_openings` and `skipped_rooms` count proposals the plan refused. The `points`, `walls` and `rooms` lists above it show the states from before applying. When no wall, opening or room is new, `--apply` changes and saves nothing, and answers ok with empty `applied` lists.

**Openings are added.** Each new opening goes on the plan wall that holds its centre, with the hinge and swing the detector found, turned round when that wall runs the other way. Its height and sill come from the project's default sizes (see `project set`): a door gets the door height and no sill, a window the window height and sill, and a plain opening the door height. The shape is `rectangle`. An opening that hangs over the free part of its wall by at most 5 cm is moved, and narrowed if needed, so it fits. One that still does not fit is skipped and counted in `skipped_openings`. The wall is closed across the gap while detecting, so rooms stay separate, and the opening then cuts it again. After `--apply`, run `opening list` to see them. `problems` should be 0.

The script order for a new project:

```
plynth project new --image plan.png --project D:\Plans\MyApartment
plynth scale set --pixels-per-metre 100 --project D:\Plans\MyApartment
plynth detect --project D:\Plans\MyApartment
plynth detect --apply --project D:\Plans\MyApartment
plynth opening list --project D:\Plans\MyApartment
plynth room set r1 --type living --project D:\Plans\MyApartment
```

On `apartment-01.png` the first `detect` finds 9 openings (`new_openings` 9). After `--apply`, `opening list` shows 9 openings and `problems` 0, and a second `detect` shows `existing_openings` 9 and `new_openings` 0.

Errors:

| Code | When |
|---|---|
| `not_found` | The floor does not exist, or has no plan image, or the image file is missing. |
| `invalid_value` | The plan has no scale ("Set the scale first. Run 'scale from-points' or 'scale set'."), the detector id is unknown, or a setting is out of range: a number that is not finite, a thickness or length of 0 or less, a negative opening width, `--min-thickness` not below `--max-thickness`, or `--sensitivity` outside 0 to 1. |
| `image_error` | The image cannot be decoded, or is too large to process. |
| `locked` | With `--apply` only: the project is open in the app and no edit session is active. Plain `detect` is never refused. |

### detect symbols

Looks at the plan image of a floor and proposes furniture, railings and stairs. It is `detect` with the word `symbols` after it. It needs a plan image and a scale. Without `--apply` it only reads: nothing in the project changes. With `--apply` it adds the chosen proposals to the plan and saves, as one undoable step.

It finds symbols by their drawn shapes, with no learning: beds, sofas, tables with chairs, toilets, basins, baths, showers, kitchen counters, stoves and fridges, plain footprints for closed shapes inside rooms that match nothing, thin lines along the open edges of balconies and decks (railings), and evenly spaced tread lines (stairs).

Every proposal has an id: `f1`, `f2` for furniture, `r1` for railings and `s1` for stairs, numbered in the order listed. The ids belong to one run. They change when the plan image, the scale or the options change, so list again before choosing.

| Option | Meaning |
|---|---|
| `--floor <id>` | Default: the first floor. |
| `--kinds <list>` | What to look for: any of `furniture`, `railings`, `stairs`, separated by commas. Default: all three. |
| `--min-score <0..1>` | The lowest match that is listed. Default: 0.55. |
| `--sensitivity <0..1>` | Higher counts lighter grey as ink. Default: 0.5. |
| `--railing-height <metres>` | The height proposed railings get, 0.3 to 3. Default: 1. |
| `--no-footprints` | Do not list closed shapes that match no furniture symbol. |
| `--no-assets` | Do not pick library assets for the furniture. |
| `--library <folder>` | The library to pick assets from. Default: the one in the settings. Without a library, furniture is listed with no asset. |
| `--asset <id=asset>` | With a library: the asset for one piece of furniture, for example `f2=sofa_01`. Its size replaces the detected size. Repeat for more. |
| `--only <ids>` | With `--apply`: accept only these proposals, for example `f1,f3,s1`. |
| `--skip <ids>` | With `--apply`: leave these proposals out. |
| `--apply` | Add the new, accepted proposals to the plan and save. |

```
plynth detect symbols --project D:\Plans\MyApartment
plynth detect symbols --kinds stairs,railings --project D:\Plans\MyApartment
plynth detect symbols --apply --skip f4 --project D:\Plans\MyApartment
plynth detect symbols --apply --only f1,f2,s1 --asset f2=sofa_01 --project D:\Plans\MyApartment
```

The answer has these fields.

- `floor`, `pixels_per_metre`, `image`, `params` (the settings that were used), `library` (true when assets were picked from a library) and `elapsed_ms`.
- `counts`: `furniture`, `new_furniture`, `footprints`, `furniture_with_asset` (new, accepted and with an asset), `railings`, `new_railings`, `stairs` and `new_stairs`.
- `furniture`: `id`, `kind` (`bed`, `sofa`, `table`, `toilet`, `basin`, `bath`, `shower`, `kitchen_counter`, `stove`, `fridge` or `footprint`), `symbol`, the centre `x` and `y` in metres, `width`, `depth` and `height`, `rotation` in degrees, `score` from 0 to 1, `asset` (an asset id or `null`), `state` and `accepted`.
- `railings`: `id`, `points` in metres, `closed`, `length`, `height`, `style`, `double_line`, `dashed`, `posts`, `score`, `state` and `accepted`.
- `stairs`: `id`, the start `x` and `y` (the middle of the bottom step), `rotation`, `width`, `length`, `treads`, `going`, `arrow`, `direction_known` (false when the climb direction is a guess to check), `score`, `state` and `accepted`.
- `state` is `new` or `existing`. A proposal is `existing` when the floor already has an item within 0.25 m, a railing along the same line, or a stair starting within 0.5 m. `--apply` adds only new ones, so running it twice adds nothing the second time.
- `applied` appears only with `--apply`: `items`, `railings` and `stairs` (the ids created), `skipped_furniture`, `skipped_railings` and `skipped_stairs` (proposals the plan refused), and `needs_asset`, the ids of new, accepted furniture that has no asset.

**Furniture needs an asset.** A piece of furniture becomes an item of a library asset. One with no asset, because the library has none of that kind or because it is a plain footprint, is not added. It is named in `needs_asset`. Pick one with `--asset f2=<asset id>` (find ids with `asset list`) or leave it out with `--skip`. Railings are added with no deck and the style `posts_rails`. Stairs are added as straight stairs; set the type, turn and rise afterwards with `stair set`. A stair proposal on the top floor is refused as when placed by hand and counted in `skipped_stairs`.

Errors:

| Code | When |
|---|---|
| `not_found` | The floor does not exist, has no plan image, or the image is missing, or an `--asset` id is not in the library. |
| `invalid_value` | No scale is set, a setting is out of range, `--kinds` names something else, `--only`, `--skip` or `--asset` names a proposal that is not in the list, or an asset is broken or not measured. |
| `no_library` | `--asset` is used and there is no library. |
| `image_error` | The image cannot be decoded, or is too large to process. |
| `locked` | With `--apply` only: the project is open in the app and no edit session is active. |

### material set

Sets or clears the material of one wall face, one room surface or one project default. The material is an id from the materials catalog. Rules for editing are the same as for every command that changes the plan: the command takes an edit session, and is `locked` while the app has the project open without one.

```
plynth material set r3.floor oak_planks
plynth material set w5.outside red_brick
plynth material set hall.floor grey_tile
plynth material set default.ceiling none
```

The first argument is the **target**:

| Target | Sets |
|---|---|
| `w3.inside` | The material of the faces of wall `w3` that look into a room. |
| `w3.outside` | The faces of wall `w3` that look into no room. |
| `r1.floor` | The floor of room `r1`. |
| `r1.wall` | The wall faces that look into room `r1`, unless a wall names its own inside material. |
| `r1.ceiling` | The ceiling of room `r1`. |
| `s2` | The material of the steps of stair `s2`. |
| `rf1` | The covering material of roof entry `rf1`. |
| `dk1` | The floor and sides of deck `dk1`. |
| `dk1.skirt` | The skirt of deck `dk1`. Without its own material it takes the project default for decks. |
| `default.<surface>` | A project default. The surfaces are `wall_inside`, `wall_outside`, `wall_top`, `floor`, `ceiling`, `door`, `frame`, `glass`, `handle`, `roof` (pitched roofs), `flat_roof`, `stair`, `trim` (skirting boards, cornices, casings and sills), `railing` (stair railings and guards), `deck`, `foundation`, `ground`, `paving`, `fence` and `boundary_wall`. The last six are kept in the project for building parts the build does not make yet, so they are not in `used`. |

For a room, the part before the dot may also be a room type when exactly one room has it, such as `hall.floor`. With two halls the command is refused and names both ids.

A stair or a roof entry has one material. A roof entry exists only after `roof set` has given a section its own settings, so `rf1` is `not_found` until then. `none` clears the stair's or the entry's own material, and the project default for that surface applies again. A deck has two: `dk1` for its floor and sides and `dk1.skirt` for its skirt, the same values `deck set --material` and `--skirt-material` change. An unknown deck is `not_found`.

The second argument is a material id, or `none` to clear the setting. `none` needs no library. Any other id is checked against the materials catalog of the library (`--library` or the one in the settings), and the check is why the library is needed.

```json
{"ok":true,"command":"material set","result":{"target":"r3.floor","material":"oak_planks","previous":null,"resolved":{"material":"oak_planks","origin":"room","from":"r3"}}}
```

`material` is what you set (`null` for none), `previous` is what the target named before, and `resolved` is what the target shows now after the rules are applied. `origin` is `wall`, `room`, `stair`, `roof`, `default` or `none`, and `from` is the wall or room that names it, or `null` for a default or none. Clearing `w3.outside` shows `red_brick` with origin `default`.

Refusals:

| Code | When |
|---|---|
| `invalid_value` | The target is malformed ("default.nonsense"), a room type matches no room or several rooms, or the material is broken. |
| `not_found` | The wall or room does not exist, or the material is not in the library. |
| `no_library` | A material (not `none`) was given and no library is set. |
| `locked` | The project is open in the app with no edit session. |

Nothing changes after a refusal. Material choices are part of the plan, so Undo in the app undoes them.

### material list

Shows the defaults, what every wall face, room surface, stair, deck and roof section gets now, and every material the build would use.

```
plynth material list
```

```json
{"ok":true,"command":"material list","result":{"defaults":{"wall_inside":"white_paint","wall_outside":"red_brick","wall_top":"white_paint","floor":"oak_planks","ceiling":null,"door":"painted_wood","frame":"white_paint","glass":"clear_glass","handle":"brushed_steel"},"walls":[{"id":"w3","floor":"f1","inside":[{"material":"grey_tile","origin":"room","from":"r2","room":"r2"}],"outside":{"material":"red_brick","origin":"default","from":null}}],"rooms":[{"id":"r2","floor":"f1","type":"bathroom","materials":{"floor":{"material":"grey_tile","origin":"room","from":"r2"},"wall":{"material":"grey_tile","origin":"room","from":"r2"},"ceiling":{"material":null,"origin":"none","from":null}}}],"used":["brushed_steel","clear_glass","grey_tile","oak_planks","painted_wood","red_brick","white_paint"],"missing":[],"library":"D:/Demo/Library"}}
```

The lists are shortened. `walls` has one entry per wall with an `inside` entry for each room the wall belongs to, and `rooms` one entry per room. `stairs` has one entry per stair, `{"id", "floor", "material"}`, `decks` one per deck, `{"id", "floor", "material", "skirt"}`, and `roofs` one per roof section, `{"floor", "index", "section", "material"}`, each material resolved as `{material, origin, from}`. `defaults` also has `roof`, `flat_roof`, `stair`, `trim`, `railing`, `deck`, `foundation`, `ground`, `paving`, `fence` and `boundary_wall`, 20 surfaces in all. `used` is sorted and has no repeats. `missing` lists the used ids the library does not have. With no library, `library` is `null` and `missing` is empty. Both commands take `--project` and `--library`.

### Trim

The build adds trim to every closed room: skirting boards along the bottom of the walls, cornices at the top, casings around doors and windows, sills under windows, and railings on stairs. Each kind has a switch, a profile (the cross section) and a size. The settings are part of the project, like the default materials. The trim material is the `trim` default and the railing material the `railing` default (see `material set`).

### trim show

```
plynth trim show
```

```json
{"ok":true,"command":"trim show","result":{"skirting":{"enabled":true,"profile":"classic","profile_found":true,"height":0.1,"depth":0.015},"cornice":{"enabled":true,"profile":"cove","profile_found":true,"height":0.08,"depth":0.08},"casing":{"enabled":true,"profile":"bevel","profile_found":true,"height":0.07,"depth":0.018},"sill":{"enabled":true,"profile":"rounded","profile_found":true,"height":0.03,"depth":0.04},"railing":{"enabled":true,"profile":"round","profile_found":true,"height":0.05,"depth":0.05},"railing_height":0.9}}
```

`height` is the size up the wall (across the wall face for a casing) and `depth` how far it stands out, in metres. `profile_found` is false when the profile is not registered on this machine, for example a custom profile of another library. The build then warns with `trim_profile_missing`. `railing_height` is the height of the top of a stair railing above the steps. `trim show` only reads and is never refused by the lock.

### trim profiles

Lists the trim profiles. It needs no project.

```
plynth trim profiles
plynth trim profiles --library D:\Plynth\Library
```

```json
{"ok":true,"command":"trim profiles","result":{"profiles":[{"id":"square","name":"Square","built_in":true},{"id":"bevel","name":"Bevel","built_in":true},{"id":"rounded","name":"Rounded","built_in":true},{"id":"classic","name":"Classic","built_in":true},{"id":"cove","name":"Cove","built_in":true},{"id":"round","name":"Round","built_in":true}]}}
```

The built-in profiles come first, among them `shadow_gap` (a flush lining with a dark channel under the ceiling), `shadow_gap_base` (a flush skirting on a dark channel), `weathered` (an outside sill falling 10 degrees with a drip groove) and `slab_edge`, then the custom ones of the library: every `Library\shapes\<id>.profile.json` file (see [GENERATORS.md](GENERATORS.md)). Without `--library` the library in the settings is used when there is one. A `--library` folder that is not a library is `no_library`.

### trim set

Changes one kind of trim. What you leave out stays.

| Option | Meaning |
|---|---|
| `<kind>` | Required. `skirting`, `cornice`, `casing`, `sill` or `railing`. |
| `--on`, `--off` | Build this kind, or leave it out. |
| `--profile <id>` | A profile from `trim profiles`. |
| `--height <metres>`, `--depth <metres>` | From 0.005 to 0.5. |
| `--railing-height <metres>` | From 0.5 to 1.5. Only with `railing`. |
| `--library <folder>` | The library whose custom profiles `--profile` may name. Default: the one in the settings. |

```
plynth trim set cornice --off
plynth trim set skirting --profile square --height 0.12
plynth trim set railing --railing-height 1.0
```

The answer has the shape of `trim show`. An unknown kind and a size out of range are `invalid_value`, an unknown profile `not_found`. No option, both `--on` and `--off`, and `--railing-height` with another kind are `bad_arguments`. Nothing changes after a refusal. `trim set` follows the edit rules of every command that changes the project.

### Architectural details

Details are the small parts that make a building look finished. The trim above is one family of them. The others are copings on flat roof parapets and a band over the slab edge at every floor line. A new project has copings on. A plan from an older release has them off, so it builds as before.

- Copings sit on top of each parapet. They are 50 mm thick and reach 50 mm past each face, so rain drips clear of the wall. Their corners are mitred and each is one closed solid.
- A slab edge band runs round the outside walls at every floor line above the ground. It is a facade band lowered over the slab's edge, so its corners are mitred and it stops at openings.
- Skirting and cornices follow rules per room type. Bathrooms, washrooms, toilets, showers, en suites, laundries, utility rooms, plant rooms, storage and garages get none, because tiles run to the floor there or the room is a service space. `details room-type` changes that for any type.
- Edges are rounded by material. Metal and glass stay sharp (0.5 mm and 0.3 mm), timber gets 2 mm, plaster and brick 3 mm, tile 1 mm, and stone and concrete 5 mm. Trim profiles take the trim material's rounding, up to 3 mm, on their outer corners. A coping takes the full rounding of its material.
- Every detail can be swapped for a catalog asset on the part `details`, with the roles `skirting`, `cornice`, `casing`, `sill`, `coping` and `slab_edge`. Use `part roles details`, `part asset details --role <role> --asset <id>` and `part look`. Skirting, cornices, sills, copings and slab edges repeat the asset along every straight piece. A piece shorter than half the asset's width keeps Plynth's own profile, so no copy is squashed. A casing stretches the asset round each face of each door. When the asset is missing or cannot fit, Plynth's own detail is built and the build says why.
- The style presets set details too: `modern` turns on slab edge bands and copings, `cottage` uses copings with a 60 mm overhang, and `industrial` turns both off.

### details show

```
plynth details show
```

```json
{"ok":true,"command":"details show","result":{"coping":{"enabled":true,"thickness":0.05,"overhang":0.05,"material":null},"slab_edge":{"enabled":false,"profile":"slab_edge","profile_found":true,"height":0.25,"depth":0.025,"material":null},"part":"details","assets":{"skirting":null,"cornice":null,"casing":null,"sill":null,"coping":null,"slab_edge":null},"room_types":[{"room_type":"living","skirting":true,"cornice":true,"own":false},{"room_type":"bathroom","skirting":false,"cornice":false,"own":false}]}}
```

`room_types` lists every room type in use, then any type the plan names that is not in the list, with whether its rooms get skirting and cornices and whether the plan sets its own rule (`own`). The list is shortened here. `material` null means the project's outside wall material. `details show` only reads and is never refused by the lock.

### details set

Turns copings and slab edge bands on or off, or changes them. What you leave out stays.

| Option | Meaning |
|---|---|
| `--coping on\|off` | Copings on flat roof parapets. |
| `--coping-thickness <metres>` | From 0.02 to 0.3. |
| `--coping-overhang <metres>` | Past each face of the parapet, from 0 to 0.3. |
| `--coping-material <id\|none>` | A material id, or `none` for the outside wall material. |
| `--slab-edge on\|off` | A band over the slab edge at every floor line above the ground. |
| `--slab-edge-profile <id>` | A profile from `trim profiles`. Default `slab_edge`. |
| `--slab-edge-height <metres>` | From 0.05 to 1. |
| `--slab-edge-depth <metres>` | How far it stands out, from 0.005 to 0.3. |
| `--slab-edge-material <id\|none>` | A material id, or `none` for the outside wall material. |
| `--library <folder>` | The library whose custom profiles `--slab-edge-profile` may name. |

```
plynth details set --coping on --coping-overhang 0.06
plynth details set --slab-edge on --slab-edge-height 0.3
```

The answer has the shape of `details show`. No option, or a switch other than `on` or `off`, is `bad_arguments`; a size out of range `invalid_value`; an unknown profile `not_found`. Nothing changes after a refusal.

### details room-type

Chooses whether rooms of one type get skirting and cornices. `default` goes back to the built-in rule for that kind.

```
plynth details room-type bathroom --skirting on
plynth details room-type garage --skirting default --cornice off
```

The answer has the shape of `details show`. Neither option, or a value other than `on`, `off` or `default`, is `bad_arguments`; a room type that is not a valid name `invalid_value`.

### Style presets

A style preset changes the look of the whole house with one choice: the default materials for walls, floors, ceilings, roofs and the rest, the trim profiles and sizes, the roof type and its shape, the style of every drawn railing and fence, the frames of every window, the project's weathering, decals laid by rule on every floor and the wear, dirt and random values of the Unreal link. Three ship with Plynth, `modern`, `cottage` and `industrial`, as files in `samples/styles/`. You can save the look of a project as your own style and apply it to other projects. A style is one file, `<id>.style.json`, described by `schema/style.schema.json` (version 2; version 1 files still read). Whatever a style leaves out stays as it is.

By default applying a style also clears the material set on single walls, rooms, roof sections, stairs, decks and railings for the surfaces the style sets, so the whole house follows it. `--keep-overrides` changes only the project defaults. The whole change is one undo step in the app.

### style list

Lists the styles: the ones that ship with Plynth, then the ones saved in the library (`<library>/styles/`). It needs no project.

```
plynth style list
```

```json
{"ok":true,"command":"style list","result":{"styles":[{"id":"cottage","name":"Cottage","description":"Red brick outside, painted wood and oak inside.","materials":{"wall_inside":"white_paint"},"trim":{"skirting":{"enabled":true,"profile":"classic","height":0.145,"depth":0.018}},"roof":{"type":"gable","pitch":40,"overhang":0.5},"railing":{"style":"spindles"},"windows":{"frame":true,"casing":true,"sill":true,"casing_profile":"bevel"},"sample":true,"usable":true,"problem":null}],"refused":[]}}
```

A style that has them also lists `weathering` (an object with `amount`, `dirt_height`, `streaks`, `edge_wear` and `seed`, or null when the style turns weathering off), `decals` (a list of `{"rule", "decal", "seed"}`; an empty list only removes the decals an earlier style laid) and `variation` (`wear`, `dirt` and `random`, each 0 to 1). `sample` is true for the styles that ship. `usable` is false and `problem` says why when the style names a roof type, railing style or trim profile this machine does not have. `refused` lists style files that could not be read or reuse an id, each with `file`, `code` and `message`. `--library <folder>` names the library.

### style show

Shows one style, in the shape of one entry of `style list`.

```
plynth style show modern
```

An unknown id is `not_found`.

### style apply

Puts a style on the whole project as one undo step.

```
plynth style apply modern
plynth style apply cottage --keep-overrides
```

```json
{"ok":true,"command":"style apply","result":{"style":"cottage","name":"Cottage","cleared_overrides":true,"materials_set":11,"trim_kinds_set":5,"roof_type":"gable","railing_style":"spindles","windows_changed":4,"railings_changed":2,"weathering":"set","decals_added":2,"decals_removed":0,"variation_applied":true}}
```

`windows_changed` and `railings_changed` count the windows and drawn railings of the project the style reached. `weathering` is `"set"` when the style set the project's weathering, `"off"` when it turned it off and null when it left it alone. `decals_added` is how many decals the style laid (0 when the style has no `decals` key) and `decals_removed` how many decals an earlier style had laid that this style took away. `variation_applied` is true when the style changed the variation of the Unreal link in `export-options.json` (`links.unreal.variation`); the link's tint is kept.

Decals laid by a style carry the id of the style (the `style` key of the decal in `plan.json`). Decals you add with `decal add` or `decal place` have none and stay when a style is applied. Editing a style's decal (`decal set`, or in the app) makes it yours: it loses the key and the next style keeps it. A style with `"decals": []` only removes the decals an earlier style laid. The style's roof type and numbers go on the default roof and on every roof section entry. A style that names a roof type, railing style or trim profile that is not registered is `not_found`, a value out of range is `invalid_value`, and the project is left as it was.

### style save

Saves the look of the project as a style in the library: every default material, all five trim kinds, the default roof type with its pitch, overhang and parapet, the style of the first drawn railing, the frame settings of the first window that has any, the project's weathering and the Unreal link's wear, dirt and random values (when above 0). Decal rules are not saved, because placed decals cannot be turned back into rules.

```
plynth style save my_house --name "My house" --description "Brick and slate, deep eaves."
plynth style save my_house --overwrite
```

The id is the positional argument: lower case letters, digits and `_`, starting with a letter. `--name` defaults to the id. To write a style file by hand, use version 2, at most 16 decal rules, each rule an id from `plynth decal rules`, `decal` an optional library id and `seed` optional. The answer is the saved style, in the shape of `style show`, with the `file` that was written. An id that ships with Plynth, or one you saved before without `--overwrite`, is `already_exists`. It needs a library, so without one it is `no_library`.

### style remove

Removes a style you saved in the library. The ones that ship with Plynth cannot be removed (`invalid_value`). An id that is not saved is `not_found`.

```
plynth style remove my_house
```

### Interior styles

An interior style sets the inside look of one room, the rooms of one floor, or every room and the building, with one choice: the floor, wall and ceiling materials, a false ceiling, ceiling fixtures, a light level, the colour and fixtures of the planned lights, and the furniture it prefers. A style can set other values for each room type, so a bathroom gets tiles while the living room gets oak. Put on the whole building, it also sets the trim, skirting and cornices on or off per room type, the weathering, the ruin amount and a window fill. Eight ship with Plynth, as files in `samples/styles/interiors/`:

| Id | Look |
|---|---|
| `modern_minimal` | White walls and ceilings over concrete, shadow gaps at the floor and ceiling instead of mouldings, recessed downlights in neutral white (3000 K, 4000 K in kitchens and studies). |
| `scandinavian` | Light oak floors, white walls, a simple square skirting and no cornice, warm white light (2700 K) from simple ceiling lights. |
| `industrial` | Brick walls, concrete floors and ceilings, no skirting or mouldings, surface ceiling lights with warm filament light. Bedrooms get oak and white walls. |
| `classic` | Oak floors, painted walls, a tall moulded skirting, a cove cornice and moulded casings, warm ceiling and wall lights. |
| `luxury` | Stone tiles, wood panelled walls, a cove ceiling with a hidden light strip, downlights, tall skirting and a deep crown moulding. |
| `plain` | Painted plaster walls and ceiling, oak floors, simple square skirting and no cornice. |
| `poor` | Bare plaster, worn and stained concrete floors, no skirting or cornice, and one bare bulb in the middle of each room. |
| `shack` | Walls of mixed boards, a bare concrete floor, rough wood boards on the ceiling, boarded up windows, rubble, heavy weathering and one bare bulb in each room. |

In the four new styles every bathroom gets tile floors and walls and no skirting or cornice, and studies get cooler light.

A style is one file, `<id>.interior.json`, described by `schema/interior-style.schema.json`. Adding a style is adding a file; no code changes. Your own are saved in the library's `styles/interiors/` folder. The style writes plain values into the plan, so every material, false ceiling and fixture set it makes can be changed afterwards like any other, and the false ceilings and fixtures keep their asset swap.

Version 2 of the file adds three keys. Version 1 files still read (`schema/interior-style.v1.schema.json`), and every file is written as version 2.

| Key | Meaning |
|---|---|
| `light` | `kelvin`: the colour temperature of the room's planned lights. `swaps`: fixture types of the light plan turned into others, for example `{"downlight": "ceiling_light"}`. A swap is only made between fixtures that hang the same way. |
| `furniture` | Library asset ids that furnishing tries first, in order. |
| `rooms` | Values per room type id, over the style's own: `materials`, `details` (`skirting` and `cornice` true or false, building only), `light` and `furniture`. |

Applying a style keeps what you set by hand. A value counts as the style's when it is empty, or when it is what the room's earlier style gave it. A planned light's colour counts as the style's when it is the light plan's own for the room type. Anything else is yours and stays, and the answer lists it in `kept`. Lights you placed yourself are never changed. Furnishing a styled room tries the style's furniture for the room type first, then library assets tagged with the style id, then Plynth's own items, then the rest of the library.

### interior styles

Lists the interior styles: the ones that ship with Plynth, then the ones saved in the library. It needs no project. `--library <folder>` names the library.

```
plynth interior styles
```

```json
{"ok":true,"command":"interior styles","result":{"styles":[{"id":"plain","name":"Plain","description":"Painted plaster walls and a flat painted ceiling, oak floors, simple square skirting and no cornice.","materials":{"floor":"oak_planks","wall":"white_paint","ceiling":"white_paint"},"trim":{"skirting":{"enabled":true,"profile":"square","height":0.08,"depth":0.012},"cornice":{"enabled":false}},"light_level":1.0,"weathering":0.0,"ruin":0.0,"window_fill":null,"sample":true}],"refused":[]}}
```

Each entry has the values of the style file, and `sample` is true for the styles that ship. `false_ceiling` and `fixtures` are there when the style sets them. A `dressing_tags` list in a style file is still read but does nothing. `refused` lists style files that could not be read or reuse an id, each with `file`, `code` and `message`.

### interior show

Shows one interior style, in the shape of one entry of `interior styles`.

```
plynth interior show luxury
```

An unknown id is `not_found`.

### interior apply

Puts an interior style on one room, the rooms of one floor, or every room and the building, as one undo step. Values you set by hand stay.

| Option | Meaning |
|---|---|
| `<id>` | Required. The style. |
| `--room <id>` | Only this room. |
| `--floor <id>` | Only the rooms of this floor. Without `--room` and `--floor`, every room and the building. |
| `--replace-hand-set` | Put the style on every value, also the ones you set by hand. |
| `--furnish` | Also furnish every room of the scope that has no items yet, from the library, in the same undo step. Needs a library. |
| `--library <folder>` | The library the style and the furniture are looked up in. |

```
plynth interior apply scandinavian
plynth interior apply classic --floor f2
plynth interior apply shack --room r3 --replace-hand-set
plynth interior apply modern_minimal --furnish
```

```json
{"ok":true,"command":"interior apply","result":{"style":"classic","name":"Classic","room":null,"floor":"f2","rooms":["r4","r5"],"fixture_sets":0,"building":false,"windows_filled":0,"kept":[{"id":"r4","what":"wall_material"}],"lights_changed":6,"furnished":[],"items_placed":0}}
```

`rooms` lists the rooms the style reached. `fixture_sets` counts the fixture sets those rooms have now. `windows_filled` counts the windows that have the style's window fill, for a building style that sets one: `shack` boards up every window. `kept` lists what stayed as you set it: `id` is a room, a light or a room type, and `what` is one of `floor_material`, `wall_material`, `ceiling_material`, `false_ceiling`, `fixtures`, `light` or `details`. `lights_changed` counts the planned lights that got the style's colour or fixture; plan the lighting first (`plynth light plan`) to see them. `furnished` lists the rooms that got furniture and `items_placed` counts the items. An unknown style, room or floor is `not_found`, and the project is left as it was.

### interior save

Saves the inside look of a room, or of the building, as an interior style in the library, to apply to other rooms and projects.

| Option | Meaning |
|---|---|
| `<id>` | Required. The new style's id: lower case letters, digits and `_`, starting with a letter. |
| `--room <id>` | Take the look of this room only. Without it, the first styled room and the building's trim and look. |
| `--name <text>` | The name shown to people. Default: the id. |
| `--description <text>` | One or two sentences about the style. |
| `--overwrite` | Replace a style of the same id that you saved before. |

```
plynth interior save my_flat --room r1 --name "My flat" --description "Oak floors and a cove ceiling."
plynth interior save my_flat --overwrite
```

The answer is the saved style, in the shape of `interior show`, with the `file` that was written. An id that ships with Plynth, or one you saved before without `--overwrite`, is `already_exists`. An unknown room is `not_found`. It needs a library, so without one it is `no_library`.

### select list

Lists the walls, openings, items or rooms that match a rule, so a whole group of parts can be found before it is changed. It does not change the project.

```
plynth select list --kind opening --side south
plynth select list --kind opening --type window --floor f1
plynth select list --kind wall --side west
plynth select list --kind item --room r1 --asset sofa_a
plynth select list --kind wall --floor f1 --rect 0,0,6,4
```

| Option | Meaning |
|---|---|
| `--kind` | What to select: `wall`, `opening`, `item` or `room`. Required. |
| `--floor <id>` | Only parts of this floor. |
| `--room <id>` | Walls and openings on a wall of the room, items standing in it, or that room itself. |
| `--side <side>` | Walls and openings on this side of the house: `north`, `north_east`, `east`, `south_east`, `south`, `south_west`, `west` or `north_west`. Not for items and rooms. |
| `--type <type>` | Openings: `door`, `window` or `plain`. Rooms: the room type. |
| `--asset <id>` | Items: the asset id. Openings: the asset id of the door or window. |
| `--id <id>` | Only these parts. Repeat it for more. |
| `--rect <x0,y0,x1,y1>` | Only parts of the `--floor` (default: the first floor) that lie wholly inside this rectangle, in metres. Write `--rect=-1,-1,6,4` when it starts with a minus. A rectangle that holds none of the kind selects nothing; `select set` then refuses with `not_found`. `select set` takes it too. |

The side of the house uses the project's north (the sun's `north` in the project's lighting settings): the plan direction `north` degrees clockwise from the top of the plan image points north, so with 0 the top of the image is north. A wall is on a side when its outward face points that way, which means the face that looks into no room, on a wall with a room on one side only. A wall between two rooms, or one that stands free, has no side. An opening is on the side of its wall. A cardinal side takes bearings within 45 degrees of it and an intercardinal side within 22.5 degrees, both ends included.

```json
{"ok":true,"command":"select list","result":{"kind":"opening","north":0.0,"count":1,"parts":[{"id":"o2","floor":"f1","wall":"w3","type":"window","shape":"rectangle","width":1.2,"height":1.2,"sill":0.9,"asset":null,"bearing":180.0,"side":"south"}]}}
```

Each part has its `id` and `floor` and the values of its kind. Walls and openings also have `bearing` and `side` (the nearest of the eight sides), or `null` when the wall faces no side. A filter that does not fit the kind, such as `--side` for items, is `invalid_value`. An unknown floor, room or id is `not_found`.

### select set

Changes every part a rule selects in one undo step. The filter options are those of `select list`; the change options say what to set, and each one belongs to some kinds only.

```
plynth select set --kind opening --side south --type window --width 1.8 --sill 0.6
plynth select set --kind opening --type window --to-asset window_b
plynth select set --kind wall --side north --material-outside brick --thickness 0.3
plynth select set --kind room --type living --floor-material oak_planks
plynth select set --kind item --asset sofa_a --to-asset sofa_b
plynth select set --kind opening --side west --width 1 --dry-run
```

| Option | Kinds | Meaning |
|---|---|---|
| `--thickness`, `--height`, `--clear-height` | wall | Thickness and height in metres, or the height back to the floor's ceiling height. |
| `--material-inside`, `--material-outside` | wall | A materials catalog id. Empty text clears it. |
| `--width`, `--height`, `--sill` | opening | Size in metres. The opening keeps its centre. |
| `--to-type` | opening, room | Opening: `door`, `window` or `plain`. Room: the room type. |
| `--shape` | opening | An opening shape, for example `rectangle`. |
| `--to-asset` | opening, item | The catalog door or window of an opening (empty text clears it) or the asset of an item (its size comes from the library). |
| `--floor-material`, `--wall-material`, `--ceiling-material` | room | A materials catalog id. Empty text clears it. |
| `--dry-run` | all | Only list what would change. Nothing is changed or saved. |

Every part changes through the same rules as its own command, so a change that one part refuses, for example a window that no longer fits its wall, refuses the whole step and nothing is changed or saved. The answer is the selection of `select list` plus `changed`, with the values after the change. A change that sets nothing, or one the kind does not take, is `bad_arguments`. A rule that matches nothing is `not_found`. A material or asset that is not in the library is `not_found`, and without a library `no_library`.

### objects list

Lists plan objects with their `kind` (`point`, `wall`, `room`, `opening`, `item`, `stair`, `light`, `light_strip`, `canopy`, `deck`, `railing`, `dormer`, `site`, `cladding`, `slat_screen`, `column`, `pergola`, `awning`, `band`, `light_well`, `bay_window`, `floor_void`, `fixture_set` or `shell`) and a plain `label` such as `Wall`, `Door` or the room's name. It does not change the project. Every `objects` command takes the objects in one of three ways, and exactly one of them is needed:

```
plynth objects list --id w1 --id o1
plynth objects list --floor f1 --rect 0,0,6,4
plynth objects list --all
```

| Option | Meaning |
|---|---|
| `--id <id>` | The id of a plan object. Repeat it for more. |
| `--rect <x0,y0,x1,y1>` | Every object of the floor whose whole outline lies inside this rectangle, in metres, edges included: a wall's centre line, a room's walls, an opening's span on its wall, an item's turned footprint, every point of a line or outline, a marker's place. A point is listed only when no listed wall uses it. Write `--rect=-1,-1,6,4` when it starts with a minus. |
| `--all` | Every object of the floor. |
| `--floor <id>` | The floor for `--rect` and `--all`. Default: the first floor. |

Objects come in the order of their kind as listed above, each kind in its list order. Site objects (fences, boundary walls, gates, paths, paving, driveways and lawns) belong to the ground level floor and are listed last on it. The answer has `count` and `objects`, each with `id`, `kind`, `floor` and `label`.

### objects move

Moves plan objects by an offset in metres, as one undo step. A wall moves its points and a room the points of its walls; a point moves once however many listed objects use it, and other walls on a moved point follow it. An opening, slat screen, awning, bay window, cladding zone or wall item whose wall does not move slides along that wall by the part of the offset that runs along it, kept on the wall. An item standing on a moved item stays on it, and a moved item that leaves the item below it goes back on the floor. If the result breaks a rule, for example a door that no longer fits its wall, the move is refused with `invalid_value` and nothing changes.

```
plynth objects move --id w1 --offset=0,-1
plynth objects move --floor f1 --rect 0,0,6,4 --offset 0.5,0
```

The options are those of `objects list`, and `--offset <dx,dy>` (required) is how far to move along x and along y. Write `--offset=-1,0` when it starts with a minus. The answer has `offset`, `count` and `moved`.

### objects delete

Deletes plan objects and everything that would be left pointing at nothing, as one undo step, by the rules of `wall remove` and the other remove commands.

```
plynth objects delete --id o1
plynth objects delete --floor f1 --rect 0,0,6,4
```

The options are those of `objects list`. The answer has `count` and `removed`, the ids removed by group.

### objects copy

Copies plan objects into a clip: the objects with what they need (a wall brings its two points, a room its walls and their points). Objects that need something that is not copied, such as a door whose wall was not chosen, keep it in the clip as an anchor. It does not change the project.

```
plynth objects copy --id w1 --id w2 --out clip.json
plynth objects copy --floor f1 --rect 0,0,6,4 --out clip.json
plynth objects copy --id o1
```

The options are those of `objects list`, and `--out <file>` writes the clip to a file (without it the clip is in the answer as `clip`). The clip is described by `schema/clip.schema.json`. The answer has `count`, `from_floor`, `anchors` and `file` or `clip`.

### objects paste

Pastes a clip onto a floor, in this project or another one, as one undo step. Every pasted object gets a new id and references between them follow the new ids. An object that needs an anchor goes on the object with the same id on the target floor, or is left out and named in `skipped`. Site objects are pasted only on the ground level floor. Pasted items and lights get the room they stand in.

```
plynth objects paste --clip clip.json
plynth objects paste --clip clip.json --floor f2 --offset 1,0
```

| Option | Meaning |
|---|---|
| `--clip <file>` | The clip file made by `objects copy`. Required. A clip made by a newer Plynth is refused with `unsupported_version`. |
| `--floor <id>` | The floor to paste onto. Default: the first floor. |
| `--offset <dx,dy>` | Move the copies by this many metres. Default: 0.5,0.5 in the project the clip came from, else 0,0 so a clip keeps its place in another project. |

The answer has `offset`, `count`, `pasted` (the new objects) and `skipped` (one sentence for each object left out).

### objects duplicate

Copies plan objects and pastes them on the same floor in one step, 0.5 m along x and y unless `--offset` says otherwise.

```
plynth objects duplicate --id i1
plynth objects duplicate --floor f1 --rect 0,0,6,4 --offset 1,0
```

The options are those of `objects list`, and `--offset <dx,dy>` (default 0.5,0.5). The answer is the same as for `objects paste`.

### surface list

Lists the surfaces a texture can be placed on: wall sides, room floors and ceilings, roof planes and the other part slots, each with its texture placement. Slots that depend on materials appear after the first build. `--kind` keeps one kind: `wall_face`, `wall_top`, `threshold`, `fill`, `room_floor`, `room_ceiling`, `slab`, `stair`, `railing`, `roof`, `trim` or `build_part`.

```
plynth surface list
plynth surface list --kind wall_face
```

### surface uv list

Lists the texture placements of single surfaces.

```
plynth surface uv list
```

### surface uv set

Moves, turns or rescales the texture on one surface, named by its part slot such as `Wall_w3_Left` or `Floor_r2`. It applies after the material's own placement. What you leave out stays.

| Option | Meaning |
|---|---|
| `--offset <u,v>` | Move the texture by these metres along U and V. Write `--offset=-0.25,0.5` when it starts with a minus. |
| `--rotation <degrees>` | Turn the texture counter clockwise, -360 to 360. |
| `--tile-size <metres>` | Metres per repeat along U on this surface, 0.01 to 100. 0 gives back the material's. |
| `--reset` | Take the surface's own placement off. |

```
plynth surface uv set Wall_w3_Left --offset 0.25,0.5 --rotation 15
plynth surface uv set Floor_r2 --tile-size 0.6
plynth surface uv set Wall_w3_Left --reset
```

The same placement for every surface of a material is `materials set <id> --uv-offset <u,v> --uv-rotation <degrees>`. For many walls or rooms at once use `select set` with `--uv-offset`, `--uv-rotation`, `--tile-size`, `--uv-reset` and `--uv-surface left|right|floor|ceiling`.

### Variations

A seed varies a copy of the plan when it is built, never the plan you marked. Seed 0 builds the plan exactly as marked. Another seed may swap furniture for another asset of the same category and a similar size, and swap floor, wall and outside materials for others of the same material group. Doors and windows set to `auto` are picked in the same pass. The build never adds props of its own. `variation preview` shows all of it before a build, and the build then uses exactly that.

### variation show

```
plynth variation show
```

```json
{"ok":true,"command":"variation show","result":{"seed":0,"furniture":true,"materials":true}}
```

### variation set

| Option | Meaning |
|---|---|
| `--seed <number>` | A whole number from 0 to 4294967295. |
| `--furniture on\|off` | Whether the seed may swap furniture. |
| `--materials on\|off` | Whether the seed may swap materials. |

```
plynth variation set --seed 7 --materials off
```

The answer has the shape of `variation show`. A seed that is not a whole number in range is `invalid_value`. No option, and a switch value other than `on` or `off`, are `bad_arguments`. It follows the edit rules of every command that changes the project.

### variation preview

Shows what a build would make of the plan. It writes nothing and is never refused by the lock. The Variation group of the app's inspector shows the same preview.

| Option | Meaning |
|---|---|
| `--seed <number>` | The seed to try. Default: the project's seed. The project is not changed. |
| `--library <folder>` | The library to choose from. Default: the one in the settings. Without a library nothing is swapped or picked. |

```
plynth variation preview --seed 7
```

```json
{"ok":true,"command":"variation preview","result":{"seed":7,"furniture":true,"materials":true,"library":"D:/Plynth/Library","changes":[{"target":"item","object":"i1","from":"sofa_grey","to":"sofa_blue"},{"target":"room_floor","object":"r1","from":"oak_planks","to":"grey_tile"}],"frames":[{"opening":"o1","asset":"oak_door"}]}}
```

- `changes` lists what the seed swapped. `target` is `item`, `room_floor`, `room_wall`, `wall_inside` or `outside`. `object` is the item, room or wall, or `null` for `outside`, which is one choice for every outside face. `from` and `to` are asset or material ids.
- `frames` lists the catalog doors and windows the build picks for openings set to `auto`. Openings set to an asset of their own are built with it and are not listed.

A seed that is not a whole number is `invalid_value`. A `--library` folder that is not a library is `no_library`.

### variation copies

Saves a copy of the project for each seed, to fill a street quickly. Each copy is a folder `<out>\<Name>_v<seed>` with that seed set, the name `<name> v<seed>`, the plan images and `export-options.json`. The copies point to the library assets by id and copy none. The project itself is not changed. It is never refused by the lock, since it only reads the project.

```
plynth variation copies --seeds 1,2,3 --out D:\Plans\Street
plynth variation copies --seeds 1-5,9 --out D:\Plans\Street
```

`--seeds` is a list of whole numbers and ranges such as `1-5`, separated by commas, as the app's Variations dialog takes it. Spaces around each part are allowed, so `"1-5, 9"` works too. Each seed may appear once, in the order given.

```json
{"ok":true,"command":"variation copies","result":{"folders":[{"seed":1,"folder":"D:/Plans/Street/MyApartment_v1"},{"seed":2,"folder":"D:/Plans/Street/MyApartment_v2"},{"seed":3,"folder":"D:/Plans/Street/MyApartment_v3"}]}}
```

| Code | When |
|---|---|
| `already_exists` | One of the folders is already there. Nothing is written. |
| `invalid_value` | A seed is not a whole number from 0 to 4294967295, a range has its first number above the second ("The range '5-2' must be two whole numbers ..."), a seed is given twice ("The seed 2 is given twice."), or there are more than 100 seeds. Nothing is written. |
| `bad_arguments` | `--seeds` or `--out` is missing. |
| `cannot_write` | A copy could not be saved. |

### build

Builds the project with the native engine, which runs inside Plynth and needs no Blender: the walls with their thickness, every opening cut in its exact shape, a door or window fitted in each door and window opening, a floor and a ceiling in every closed room, a slab between the floors, every stair, a roof on every part of a floor with nothing above it, every surface with its material, and every placed item as a copy of its asset. It saves `build\building.glb`, which the 3D view and the export read. The app's Build button does the same thing, so both give the same result.

```
plynth build
plynth build --project D:\Plans\MyApartment
plynth build --check
plynth build --quiet --library D:\Demo\Library
plynth build --no-sync
```

`build` never changes the plan or the project settings. It only writes into the project's `build` folder, so it runs while the app has the project open, with no edit session. It uses the plan as saved in the project folder.

The `build` word is a command, so a project folder named `build` has to be given as `--project .\build`.

| Option | Meaning |
|---|---|
| `--project <folder>` | The project. Default: the current folder. |
| `--library <folder>` | The library the items come from. Default: the one in the settings. With none, or a folder that is not a library, the build still runs and every item is left out with the `no_library` problem. |
| `--blender <exe>` | Use this Blender instead of the one the setup check chooses. The build only uses Blender to convert a library asset that is a `.blend` file, once. |
| `--engine native` | Accepted and ignored, so older scripts keep working. The native engine is the only build engine. `--engine blender` is refused with `bad_arguments`: "The Blender build engine was removed in 0.7.0. The native engine is the only build engine." |
| `--quiet` | Write no progress lines to standard error. |
| `--check` | List the problems without building and without writing anything. |
| `--no-sync` | Do not update the linked game engine editors after the build (see "Sync after the build"). |

**Progress.** Unless you give `--quiet` or `--check`, `build` writes one JSON line to standard error for each stage and each build step, and then one answer on standard output as for every command. A script can read standard error line by line to show a progress bar, and read standard output once at the end.

```
{"progress":{"stage":"preparing","step":"","index":0,"count":0,"message":"Checking the plan"}}
{"progress":{"stage":"building","step":"walls","index":1,"count":17,"message":"Building: walls"}}
{"progress":{"stage":"building","step":"openings","index":2,"count":17,"message":"Building: openings"}}
{"progress":{"stage":"finishing","step":"","index":0,"count":0,"message":"Writing the report"}}
{"progress":{"stage":"done","step":"","index":0,"count":0,"message":"Done"}}
```

The stages are `preparing`, `building` (one line per step, `index` counting from 1 up to `count`), `finishing` and `done`. The steps are the native build steps, in order, and the last one is `write_glb`. Adding a step adds a line.

**The answer.** An example, shortened. The real lists hold every step and every problem.

```json
{"ok":true,"command":"build","result":{"format":"plynth-build-report","version":1,"ok":true,"error":null,"job_id":"build-3f9a07c1","started_at":"2026-11-22T10:42:07Z","elapsed_ms":4210,"plan_fingerprint":"9c41d0e27ab35f18","outputs":{"glb_file":"D:/Plans/MyApartment/build/building.glb"},"objects":42,"triangles":18200,"counts":{"wall_solids":1,"openings_cut":8,"fills":8,"rooms":5,"items":4},"steps":[{"step":"check","ms":14},{"step":"walls","ms":120}],"problems":[{"code":"missing_asset","severity":"error","message":"Item i5 uses the asset chair, which is not in the library.","floor":"f1","object":"i5","step":"check"}],"error_count":1,"warning_count":0},"warnings":[{"code":"missing_asset","message":"Item i5 uses the asset chair, which is not in the library."}]}
```

- The `result` is the build report, the same text that is saved as `build\build.json` (`schema/build-report.schema.json`). Paths are absolute with forward slashes.
- The `ok` inside the report means the build ran and finished. It does not mean there were no problems. Problems with severity `error` can still be listed next to `"ok":true`, so a script that needs a clean building must also test `error_count`.
- `counts` says how many wall solids, openings, doors and windows, rooms, items, slabs, stairs, roofs and materials were made. `slabs` is the number of floors that got a slab, `stairs` the number of stairs and `roofs` the number of roof sections. A report from before floors, stairs and roofs still reads, with those three at 0. `materials` is how many catalog materials were built into the file (neutral looks are not counted). A report from before materials still reads, with `materials` 0. `collision` is the number of collision meshes (`<object>_Collision_<NN>`) made, and a report from before collision reads with `collision` 0. The collision meshes are left out of the plain export.

`openings_cut` and `fills` count what was built, so an opening that did not fit is not in them. `objects` and `triangles` are what went into `building.glb`.
- `steps` lists the time of each step in milliseconds. `check` is the work core does before the steps start.
- `plan_fingerprint` changes when the plan or the project settings change. The app uses it to say "The plan changed since this build".
- `problems` lists core's problems first, then the ones the build steps found, each in its own order. The top level `warnings` list has one entry (`code` and `message`) for every problem, whatever its severity. The `object` of a problem is a plan id: a point, wall, opening, room, item, canopy or floor. It is `null` when the problem is not about one object.

**Problem codes.** A problem of severity `error` means the object was left out or is incomplete. A problem of severity `warning` means it was built and should be checked.

| Code | Severity | Meaning |
|---|---|---|
| `opening_does_not_fit` | error | The opening reaches past its wall or the wall's height. It is not cut. The message says how far. |
| `opening_on_open_wall` | warning | The opening is on an open wall (`wall set --kind open`), so it is left out. The `object` is the opening. |
| `column_inside_wall`, `column_unknown_shape`, `open_wall_beam_too_deep` | warning | The column and open wall problems listed under `column list`. |
| `pergola_outline_invalid`, `pergola_too_many_parts` | error | The pergola problems listed under `pergola list`. The pergola is left out. |
| `pergola_post_shape_unknown` | warning | The pergola has no posts. See `pergola list`. |
| `room_not_closed` | error | The room's walls do not close a shape, so it gets no floor and no ceiling. |
| `outline_failed` | error | An outline of the floor could not be worked out, so its slab or roof would be wrong. The `object` is empty. Report the plan. |
| `missing_asset` | error | The item's asset is not in the library. The item is left out. |
| `asset_broken` | error | The library lists the asset, but it is marked broken or its folder or `asset.blend` is gone. The item is left out. |
| `no_library` | error | No usable library. Every item is left out. When the plan has no items and only uses materials, it is a warning and every surface gets its neutral look. |
| `missing_material` | warning | A wall, room or project default names a material that is not in the library. The surface gets its neutral look. The `object` is the wall or room that names it, or empty for a project default. One problem for each material and object. |
| `material_broken` | warning | The material is in the library but marked broken. The surface gets its neutral look. `object` as for `missing_material`. |
| `material_failed` | warning | One image of a material would not load while building. The surface gets its neutral look. |
| `cut_failed` | error | The opening could not be cut into its wall. The wall is left as it was. |
| `fill_failed` | warning | The opening was cut, but the door or window could not be made, for example because the opening is too small for a frame. The hole stays empty. |
| `asset_load_failed` | error | The asset's model could not be loaded. The item is left out. |
| `fill_asset_failed` | warning | The model of a catalog door or window could not be read or converted. The opening gets the door or window Plynth builds. |
| `bevel_failed` | warning | The wall edges could not be rounded, so they stay sharp. |
| `stair_overlaps_wall`, `stair_outside_floor`, `stair_arrival_outside_room`, `stair_no_floor_above`, `stair_type_unknown` | warning, error for the last two | The stair problems listed under `stair add`. The `object` is the stair. |
| `ramp_too_steep`, `ramp_too_long` | error, warning | The ramp problems listed under `stair add`. The `object` is the stair. |
| `below_ground_no_walls` | warning | A floor below ground has no walls, so nothing holds back the ground round it. The `floor` is that floor and the `object` is empty. See `floor ground`. |
| `roof_type_fallback`, `roof_type_unknown`, `roof_section_unused` | warning | The roof problems listed under `roof types`. The `object` is the roof entry, when there is one. |
| `canopy_outline_invalid`, `canopy_type_fallback`, `canopy_unsupported` | error for the first, warning for the others | The canopy problems listed under `canopy list`. The `object` is the canopy. |
| `floor_overhang` | warning | An upper floor reaches more than 3 m past the walls of the floor below. See "Overhanging upper floors". The `floor` and `object` are the upper floor. |
| `dormer_type_unknown`, `dormer_not_on_roof`, `dormer_window_too_big`, `dormer_too_big`, `dormer_overlap` | error | The dormer problems listed under `dormer add`. The dormer is left out and the main roof is not cut for it. The `object` is the dormer. |
| `slab_failed`, `stair_failed`, `roof_failed` | error | The build could not make that slab, stair or roof from its outline, so it is left out. The `object` is the floor, stair or roof entry. The rest of the building is built, but `build_complete` fails and the export is blocked. |
| `site_outline_invalid`, `gate_off_boundary`, `site_overlaps_building`, `railing_style_unknown` | error for the first two, warning for the others | The site problems listed under "The site and the foundation band". The `object` is the surface, fence, wall or gate. |
| `no_room`, `outside_room`, `overlaps_item`, `overlaps_wall`, `overlaps_opening`, `off_wall`, `off_ceiling`, `too_tall`, `size_changed` | warning | The furniture warnings of the item (see "Furniture items"). They are shown again here because the build marks them on the plan. |
| `cladding_outside_wall` | warning | The cladding zone reaches past the end or top of its wall, so it is cut to fit, or it lies wholly off the wall and is left out. The `object` is the zone. |
| `fill_unknown` | warning | The opening's fill is not registered or does not fit its type, so the type's own fill is built. The `object` is the opening. |
| `corner_glass_mismatch` | warning | Two glass walls would meet as corner glass, but their sills or heights differ, so the corner post stays. Reported once for the pair, on the opening with the lower id. |
| `wall_above_storey` | warning | A wall set taller than its storey has the floor above over it, so it is built only up to the floor's ceiling. |
| `roof_face_skipped` | warning | Some faces of a roof section could not be built, so the roof is built without them. The message names them. |
| `part_piece_skipped` | warning | Some pieces of a part could not be built, so the part is built without them. The message names them. |
| `canopy_cut_by_roof` | warning | The canopy would run into a roof, so it is cut back there and is shorter than its outline. |
| `bay_window_roof_flattened` | warning | The bay window's roof would reach into the roof above it, so it is built flat. |
| `bay_window_roof_in_roof` | warning | The bay window's roof reaches into the roof above it even when flat. Lower the bay window or its header. |

If an asset's folder was removed or renamed by hand, the code depends on what the catalog says. While the catalog still lists the asset, it is `asset_broken`. When the catalog does not know the asset at all, it is `missing_asset`.

**`--check`.** Works out the same problems without building and without touching `build`. It is fast, so a script can run it before a build. It is the same check as Check build in the app's Build menu: the library's assets, materials and generators are looked up, so a material that is missing or broken gives `missing_material` or `material_broken` here as in the build.

```
plynth build --check
```

```json
{"ok":true,"command":"build","result":{"problems":[{"code":"opening_does_not_fit","severity":"error","message":"Window o4 does not fit its wall: it reaches 0.12 m past the corner.","floor":"f1","object":"o4","step":"check"}],"error_count":1,"warning_count":0,"plan_fingerprint":"9c41d0e27ab35f18"}}
```

`--check` also gives the facade warnings `cladding_outside_wall`, `fill_unknown` and `corner_glass_mismatch`, so a script can fix a cladding zone or a glass wall before it builds.

The build can find more problems while it runs (`cut_failed`, `fill_failed`, `asset_load_failed`, `fill_asset_failed`, `bevel_failed`, `material_failed`, `slab_failed`, `stair_failed`, `roof_failed`), so a clean `--check` does not promise a clean build.

**Every build makes everything.** The native build takes a few seconds, so it keeps nothing from the last build and has no partial build. A `build.json` from 0.6.2 or earlier has `blend_file` in its outputs and is no longer read; build again.

**Sync after the build.** After a good build, every engine link that has a linked project (see "link unreal send") and `sync_after_build` (Auto sync) on syncs that project, sending only what changed (see "link unreal sync"), when its editor is open, the same as the app does after its Build button. `--no-sync` leaves it out. When no link has a linked project, nothing is looked for and the answer is the build report alone. Otherwise the result also has a `links` list with one link report for each link that was run, in the shape of `link unreal send`:

```json
{"ok":true,"command":"build","result":{"format":"plynth-build-report","version":1,"ok":true,"job_id":"build-3f9a07c1","links":[{"format":"plynth-link-report","version":1,"link":"unreal","job_id":"","status":{"code":"ok","message":""},"skipped":true,"skipped_reason":"Unreal Engine is not open, so the building was not updated.","target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"}}]},"warnings":[{"code":"link_skipped","message":"Unreal Engine is not open, so the building was not updated."}]}
```

The example is shortened and written by hand from the code and the tests. It was not run.

- A sync never makes the build fail: the exit code stays 0. A link whose editor is not open, or is open with another project, is `skipped` and adds a `link_skipped` warning with the reason. A link that ran and failed, for example because a check blocked its export, adds a `link_failed` warning with the message, and its report has the error in `status`.
- The sync waits 1.5 seconds for the editor to answer. It uses the build's library.
- Unless you give `--quiet`, the sync writes progress lines after the build's own, with the stages `link_finding`, `link_preparing`, `link_delivering` and `link_done`.
- `build.json` holds the build report only, without `links`. The link report of a sync that ran is in `build\links\unreal\link_report.json`.

**Refusals.** All have exit code 1 and write nothing, except where said.

| Code | When |
|---|---|
| `not_a_project` | The folder has no `project.json`. |
| `invalid_value` | The plan has no walls: "The plan has no walls to build." |
| `in_use` | Another build of this project is running. |
| `cannot_write` | A file of the build could not be written. `build\build.json` is written with `"ok":false` and the `error`. The `building.glb` of the last good build stays in place. |

**Files.** A build writes into `<project>\build\`:

| File | What it is |
|---|---|
| `building.glb` | The whole building, with the extras Plynth needs. The 3D view and the export read it. It is written under a temporary name and renamed at the end. |
| `meshes\` | The shapes of the bigger library items, one file for each. `building.glb` names them, so keep the two together when you copy a build. A build writes only the ones that are not there yet and removes those no longer used. |
| `textures\` | Small constant images for surfaces with no material, such as `Wall_Outside_base_color.png`. |
| `build.json` | The report of the last build. |
| `built-plan.json`, `used-items.json` | The plan of the last good build and the library items it used, for the export checks and the license report. |
| `part-slots.json` | The objects of the last good build with their material slots, which `surface list` and the texture placements name the surfaces from. |
| `build.lock` | Exists only while a build runs. |

A build that fails or is stopped leaves the last good `building.glb` untouched. `build\` can be deleted at any time.

Two builds of one project at the same time are not allowed: the second gets `in_use`. A build that was killed leaves a `build.lock` behind. The next build takes it over when the process in it has ended or the lock is older than 30 minutes.

`plynth build` has no stop signal of its own. Ctrl+C ends the process at once, and the lock file is left for the next build to take over by the process check or the timeout. The app's Cancel button, which does stop a build cleanly, is the way to stop one from the window.

### export

Exports the last build as plain GLB files for any tool (FBX export was removed in 0.7.0): runs the quality checks, then writes the files, `export\Textures\` and `export\export_report.json`. A single project writes `export\<Name>.glb`. A grouped project writes one file for each group, `export\<Name>_<Group>.glb` (see "export groups"). It never writes the modular kit or the gameplay data, which belong to the Unreal Engine link (see "export kit"). The app's Export window does the same thing, so both give the same result. `export` never builds. It uses `build\building.glb` as it is and never changes the plan, the project settings or `building.glb`. It runs while the app has the project open, with no edit session.

```
plynth export
plynth export --check
plynth export --force
plynth export --project D:\Plans\MyApartment --quiet
plynth export --format glb
plynth export --embed-textures
plynth export --lods off
plynth export format
plynth export format glb
plynth export options show
plynth export options set --atlas on --split-interior off
plynth export report
plynth export slots
plynth export budget
plynth export budget set --materials 12 --texture-size 1024
plynth export performance
```

| Option | Meaning |
|---|---|
| `--project <folder>` | The project. Default: the current folder. |
| `--library <folder>` | The library the Unreal Engine link's kit takes its material slot names from. Default: the library in the settings. A plain export does not use it. A folder you name here must be a library with a materials catalog, or the export is refused and `export\` is not changed. |
| `--check` | Run the quality checks and write no files and no textures. The report is still written. |
| `--force` | Write the files even when a check failed. The report records it. |
| `--no-reuse` | Export everything again, even when nothing changed since the last export. Without it, an export of an unchanged building and unchanged settings reuses the files it wrote and gives the same result, and an export after a small change copies each file and picture whose content did not change instead of writing it again. |
| `--quiet` | Write no progress lines to standard error. |
| `--pack-orm` | Pack each material's occlusion, roughness and metallic maps into one ORM image, without loss, for this export. See "export --pack-orm". |
| `--keep-hidden-faces` | Keep the faces nobody can see. Without it the export removes them. See "export --keep-hidden-faces". |
| `--atlas` | Put the pictures of small fittings and props on shared atlas pages, for this export. See "export --atlas". With `export options set`, `on` or `off`. |
| `--trim-sheets` | Put the pictures of skirtings, sills, casings, cornices, railings and guards on shared trim sheets, for this export. See "export --trim-sheets". With `export options set`, `on` or `off`. |
| `--bake-wear` | Write the vertex colour layer `Plynth_Shape` (occlusion, edge, thickness) for this export. See "export --bake-wear". With `export options set`, `on` or `off`. |
| `--split-interior` | Cut the building into the faces that look into rooms and the rest, as separate meshes. See "export --split-interior". With `export options set`, `on` or `off`. |
| `--exterior-version on\|off` | Only for `export options set`: also make the outside only version of the building. One export uses `--exterior-only`. |
| `--shell-only` | Write nothing but the outside of the building, with pictures of its rooms in the windows, for this export. See "export --shell-only". With `export options set`, `on` or `off`. |
| `--exterior-only` | Also write `<Name>_Exterior`, the outside only version of the building. See "export --exterior-only". |
| `--engine native` | Accepted and ignored. The native engine is the only one; `--engine blender` is refused with `bad_arguments`. |
| `--format glb` | The file format of this export. `fbx` is refused with `bad_arguments` and a message that says FBX export was removed; scripts that passed it must drop the option. A saved choice of `fbx` from an older project is read as `glb`. With `export sheets`, `--format` still means `pdf` or `svg`. |
| `--embed-textures [on\|off]` | Put every texture inside the file, so the export is one file and no `Textures` folder is written. Given alone it means `on`. A GLB always holds its textures. Default: the project's saved choice. |
| `--lods [on\|off]` | Write simpler distance versions of the meshes that are worth it into each file as an LOD group, for engines that do not draw with Nanite. Given alone it means `on`. On by default. See "export --lods". Default: the project's saved choice. |

`--format`, `--embed-textures` and `--lods` belong to `export` itself, `export format` (`--embed-textures` and `--lods` only) and, for `--format`, `export sheets`. Any other form refuses them with `bad_arguments`. A value other than `glb` is `bad_arguments` and the answer names the choice. `--embed-textures` with a format that cannot hold its textures is `invalid_value`.

The options `--materials`, `--texture-size`, `--small-texture-size`, `--triangles`, `--item-triangles`, `--draw-calls`, `--texture-memory-mb`, `--lights`, `--shadow-lights` and `--reset` belong to `export budget set` only. Any other form of `export` refuses them with `bad_arguments`.

`<Name>` is the project name with spaces and odd characters turned into `_`, for example `My_Flat_2`. The GLB files hold their textures, so the `export` folder can be moved. `Textures` holds only the textures the export uses, named `<Material>_<Channel>`, for example `OakPlanks_BaseColor.jpg`. Materials are named by slot, for example `Living_Floor` and `Exterior_Wall`. Objects have plain names such as `f1_Walls`, `f1_r1_Floor` and `sofa_i1`. `<Name>_materials.json` lists the materials, their classes and settings and the material of every slot, for any engine to read (see "Materials in Unreal Engine" in the User guide). A plain export has no collision shapes, and the Unreal rules (`SM_` meshes, `UCX_` collision, `T_` textures) belong to the Unreal Engine link (see "link unreal send"). See "Exporting" and "Material slot names" in the [User guide](USER_GUIDE.md).

**Progress** is written to standard error as for `build`, with the stages `preparing`, `building`, `finishing` and `done`. The steps are the export steps in order, ending with `write_glb`.

**The answer** is the export report, the same text that is saved as `export\export_report.json` (`schema/export-report.schema.json`). An example, shortened:

```json
{"ok":true,"command":"export","result":{"format":"plynth-export-report","version":1,"ok":true,"error":null,"exported":true,"checked_only":false,"forced":false,"overridden":[],"job_id":"export-3f9a07c1","elapsed_ms":9100,"exporter":"single","profile":"plain","objects":58,"triangles":21400,"collision_objects":0,"outputs":{"files":[{"group":"building","file":"MyApartment.glb","objects":58,"triangles":21400}],"textures_folder":"D:/Plans/MyApartment/export/Textures","texture_count":14,"report_file":"D:/Plans/MyApartment/export/export_report.json"},"quality":{"passed":true,"fail_count":0,"warning_count":0,"checks":[{"id":"naming","name":"Naming","phase":"scene","status":"pass","message":"All names are valid.","findings":[]}]}},"warnings":[]}
```

- `format` is the file format, `glb`. It is always `glb`. `embedded` is true when the textures are inside the file, and is written only when true. `format_notes` is a list of plain sentences on the files, for example a picture that could not be read or made smaller. It is written only when it has entries.
- `weight` is written when the export measured it. `before` and `after` each have `meshes`, `objects`, `stored_triangles`, `slots`, `textures`, `texture_bytes` and `texture_memory`: before is what the export would have been without the lossless cuts, after is what was written. `cuts` counts them: `shared_meshes`, `merged_slots`, `constant_textures`, `grey_textures`, `opaque_alpha_dropped`, `duplicate_textures`, `duplicate_faces`, `unused_uv_layers`, `unused_colour_layers` and `packed_orm`. `file_bytes` is the size of every file of the export. The cuts are on for every export and have no option.
- `profile` is the export profile, `plain` for `export` and the app's Export window. A report written before 0.2.0 reads as `unreal`.
- `exported` is true when the files were written. `checked_only` is true for `--check`. `forced` is true when `--force` was used, and `overridden` lists the ids of the failed checks it went past.
- `quality.checks` has one entry for each check, in the order they ran. `status` is `pass`, `warning`, `fail`, `skipped` or `error`. `error` means the check itself could not run. Its message names the check and the log. It never blocks an export or a send and it is not counted as a fail. The materials check with the neutral look and `texel_density` far below the median are `warning`, never `fail`. `findings` holds at most 50 entries, and each one may name a plan id in `plan_id`.
- The thirteen checks of a plain export are `build_current`, `build_complete`, `triangles`, `naming`, `transforms`, `uvs`, `texel_density`, `topology`, `materials`, `groups`, `scale`, `fbx_scale` and `budget`. `fbx_scale` is the check that the written files match: it reads every written GLB back and kept its id from the time the files were FBX. The engine checks `collision`, `kit_file` and `part_collision` belong to the Unreal Engine link. `build_current` fails when the plan or the project settings changed since the last build, and `build_complete` when the last build had an error, so `export`, `link unreal send` and `link unreal sync` never write an old or broken building without `--force`. They are explained in "The quality gate" in the [User guide](USER_GUIDE.md).
- With `--check`, a failed check does not make the command fail. The answer is ok, and the top level `warnings` list has one entry with the code `quality_failed` for each failed check, for example "The check 'naming' failed." A script can read it to know what to fix.
- `budget` is the measure of the export against the project's game budget (see "export budget"): unique building materials, slots, textures with their sizes, drawn and unique triangles, items, instanced meshes and placements. The check `budget` only ever passes or warns, so it never blocks an export. Every finding of it is also in the top level `warnings` list with the code `over_budget`, for example "chair_oak has 160000 triangles."
- `budget.performance` holds the cost per building and per floor (see "export performance") and `budget.limits` the performance limits when the project sets any.
- `budget_line` is one sentence that sums the measure up, for example "12 of 16 materials, 240 slots, 1.2 of 3 million triangles, 14 instanced meshes". The part about instanced meshes is left out when there are none. It is `null` for a report written before the budget. `export report` and `link unreal send` have it too. It is in the answer only, not in `export_report.json`.
- A blocked export replaces nothing. The files of the last good export stay, and the report says `exported` is false.
- `reused_files` and `reused_textures` say how many files and pictures were copied from the last export instead of written. They are 0 for a first export, an export after a change that touches everything, and `--no-reuse`. The native engine still reads the building and runs every step, and a kept file is byte for byte what a full export writes. In `export_report.json` each kept file in `outputs.files` and each kept picture in `budget.textures` has `reused`, and `reused_files` and `reused_textures` are at the top, each only when set. For the link (`link unreal send`, `link unreal sync`) `reused_files` counts the mesh files its out folder already held.
- `lightmap_meshes` is how many meshes got a UV map for baked light, the last UV map of the mesh. Every mesh of a plain export gets one. A send gives one to every opaque mesh of the building and its kit, but not to glass or to the meshes of the shared library.
- `collision_objects` counts the simple collision shapes of the building's own meshes in a send. A plain export has none.
- `lod_meshes` is how many meshes got an LOD group and `lod_triangles` the triangles of the meshes that have each level, level 0 (the full meshes, never changed) first, for example `[144200, 72100, 36050]`. `lod_triangles` is written only when some mesh got levels. See "export --lods".
- `outputs.files` has one entry for each GLB file, with the `group` id, the group's `name` as people see it, the `file`, and its `objects` and `triangles`. A single project has one entry, with the group `building`. The kit file is not in this list. It is under `kit`.
- `groups` has two lists. `empty` holds the ids of groups that got no object, so no file was written for them. `notes` holds the group edits that no longer fit the plan and were skipped, the same sentences `export groups` shows.
- `assembly_file` is the path of `<Name>_assembly.json`, the engine neutral description of the whole building (`schema/export-assembly.schema.json`). Only the Unreal Engine link's export writes it, so it is in the answer of `link unreal send` under `export`, and a plain export has none. Each entry of `outputs.files[].meshes` has the mesh's `hash` (40 hex digits, the same while its data does not change), its `slot_names` in slot order and its `collision` (`ucx`, `box`, `convex` or `none`).
- `budget.no_collision` lists the part models and meshes left without collision because they are tiny props or are walked through (doors and windows). It is written only when it is not empty.
- `kit` says what happened to the modular kit. The kit belongs to the Unreal Engine link, so a plain export always has `asked` and `written` false. `asked` is true when the kit was asked for. `written` is true when the kit files are now in `export`. `skipped` is a sentence when the kit was asked for and not made, for example "No library is set, so the kit was left out." or "The plan has no walls, so there is no kit to make.", and `null` otherwise. `file` and `layout_file` are the two files, `pieces` and `placements` are counts, and `triangles` counts the kit file. `bundle` is true when the export is native: the pieces are meshes of the link bundle and no kit file is written. A skipped kit does not fail the export: the exit code is still 0.
- `gameplay` says what happened to the gameplay data file (see `export gameplay`): `enabled`, the `file` (or `null`), and how many `rooms`, `doors` and `lights` it lists. The gameplay data belongs to the Unreal Engine link, so a plain export always has `enabled` false.
- The groups and the kit are worked out from the last build and from `export-options.json`. The previous report lists the files it wrote. A new export removes those first, so a renamed group leaves no old file behind, and switching the kit off removes the old kit files. A blocked export keeps all of them.

| Code | When |
|---|---|
| `not_a_project` | The folder has no `project.json`. |
| `not_found` | There is no `build\building.glb`. The message is "Build the project first." as in the app's Export window. |
| `bad_file` | `export-options.json` is there but cannot be read, or holds a group name that is not allowed (for example one edited by hand). Nothing runs. `plynth export groups reset` repairs it. |
| `in_use` | A build or another export of the project is running: "A build or an export of this project is running." |
| `quality_failed` | A check failed and `--force` was not given. Exit 1. The message names the failed checks, for example "The export was blocked because these checks failed: Build is up to date. Nothing in the export folder was changed. The findings are in the export report: run "plynth export report" to read them." The report is written. |
| `path_too_long` | The export folder is so deep that a file in it would have a path longer than Windows allows. Nothing runs. Move the project to a shorter folder. |
| `cancelled` | The export was stopped. Nothing is kept. |

#### export report

Answers with the last report of the project, read from `export\export_report.json`, in the same shape. It is `not_found` when the project has never been exported or checked. It takes only `--project`.

When the report comes from an older build than the last good one, the answer has an `out_of_date` warning, as the app's Export window marks it: "This export was made from an older build. Export again to bring the files up to date." The report is out of date when its `build_fingerprint` differs from the last successful build, or when it is older than `build\building.glb`. A failed build leaves the old `building.glb`, so it never makes a report out of date. An example, shortened:

```json
{"ok":true,"command":"export","result":{"format":"plynth-export-report","version":1,"ok":true,"exported":true},"warnings":[{"code":"out_of_date","message":"This export was made from an older build. Export again to bring the files up to date."}]}
```

#### export slots

Lists the part slots of the last export, read from `export\export_report.json`. A part slot is a material slot for one part of the building, for example one side of one wall. It takes only `--project`. It is `not_found` when the project has never been exported or checked, and has the same `out_of_date` warning as `export report`.

```
plynth export slots
```

```json
{"ok":true,"command":"export","result":{"count":1,"slots":[{"name":"Wall_w3_Left","label":"Wall w3 Left","base":"Exterior_Wall","object":"f1_Walls"}],"materials_file":"D:/Plans/MyApartment/export/MyApartment_materials.json","materials":{}},"warnings":[]}
```

- `name` is the part slot, `base` is the shared slot whose material it shows, and `object` is the exported object it is on. Parts of a link export that are exact copies of each other share one mesh and its shared slots, so they are not listed one by one.
- `label` is the slot name with spaces for underscores.
- `materials_file` is the materials file the export wrote, or `null` when it wrote none. `materials` holds its contents, or `null` when there is no file or it cannot be read.
- `export` and `export report` also have `part_slot_count`, the number of part slots, next to the saved report fields.

#### export budget

Shows the game budget of the project and what the last export measured against it. The budget is five numbers that every export is measured against. It only warns: an export over the budget still succeeds. The one thing it does is cap the textures, since an export never writes a texture with a side larger than its size. Since 0.4.2 the texture sizes are `none` by default, so textures keep their full size, and the examples below that show 2048 and 1024 are from an earlier version. `export budget` only reads, takes only `--project`, and is never refused by the edit lock. `--json` is accepted and changes nothing, since every answer is JSON.

```
plynth export budget
```

```json
{"ok":true,"command":"export budget","result":{"budget":{"materials":16,"texture_size":2048,"small_item_texture_size":1024,"building_triangles":3000000,"item_triangles":150000},"defaults":{"materials":16,"texture_size":2048,"small_item_texture_size":1024,"building_triangles":3000000,"item_triangles":150000},"is_default":true,"last_export":{"exported":true,"checked_only":false,"measure":{"limits":{"materials":16,"texture_size":2048,"small_item_texture_size":1024,"building_triangles":3000000,"item_triangles":150000},"materials":12,"furniture_materials":9,"slots":240,"max_mesh_slots":61,"max_slots_mesh":"SM_Flat_f1","textures":[],"texture_bytes":0,"drawn_triangles":1200000,"unique_triangles":400000,"items":[],"instance_meshes":14,"placements":96,"hidden_faces_removed":1340},"within_budget":true,"same_limits":true},"line":"12 of 16 materials, 240 slots, 1.2 of 3 million triangles, 14 instanced meshes"}}
```

The example is shortened and written by hand from the code and the tests. It was not run.

- `budget` is what the project has now, saved in `project.json`. `defaults` are the numbers a new project starts with, and `is_default` says whether the project still has them.
- `last_export` is `null` when the project was never exported, or when the last report was written before the budget. Otherwise `measure` is the `budget` of the export report, `within_budget` is false when the check `budget` warned, and `same_limits` is false when the budget has been changed since that export. `exported` and `checked_only` say whether the files were written.
- `line` is the same sentence as `budget_line` in `export report`, or `null`.
- `materials` counts the unique materials of building parts, the ones you pick in Plynth. Furniture materials come with the assets and are listed in `furniture_materials`, not counted. `slots` counts every material slot on every written mesh, `max_mesh_slots` the most on one mesh and `max_slots_mesh` that mesh. `drawn_triangles` counts every placement of an instanced mesh, `unique_triangles` counts each instanced mesh once.
- `measure.textures` lists each texture file with its size and the size of the picture it came from (`source_width`, `source_height`), so a resized texture shows. `measure.items` lists the items largest first, with `triangles` for one placement.
- Warnings: `over_budget` for each finding of the check, for example a material count above the budget, a drawn triangle count above `building_triangles`, or an item with more than `item_triangles` in one placement. `budget_changed` when the last export was measured against other limits, and `out_of_date` as for `export report`. `report_unreadable` when `export_report.json` is there and cannot be read; the budget is still shown.

#### export performance

Shows what the last export costs an engine, for the whole building and for each floor: triangles, draw calls (meshes times material slots), texture memory, lights and lights that cast shadows. Use it before a send to see whether the building fits a game, and read the `over` list to see which limit of the project's budget is passed. It only reads, takes only `--project`, and is never refused by the edit lock. The same numbers are in `export report` under `budget.performance`.

```
plynth export performance
plynth export performance --project D:\Plans\MyApartment
```

```json
{"ok":true,"command":"export performance","result":{"building":{"meshes":182,"triangles":1200000,"draw_calls":740,"textures":31,"texture_memory":96468992,"lights":6,"shadow_lights":2},"floors":[{"id":"f1","name":"Ground","counts":{"meshes":120,"triangles":800000,"draw_calls":500,"textures":28,"texture_memory":90177536,"lights":4,"shadow_lights":1}},{"id":"f2","name":"Upper","counts":{"meshes":62,"triangles":400000,"draw_calls":240,"textures":20,"texture_memory":60817408,"lights":2,"shadow_lights":1}}],"over":[{"limit":"draw_calls","value":740,"budget":500,"message":"The building makes 740 draw calls and the budget is 500."}],"limits":{"materials":16,"texture_size":null,"small_item_texture_size":null,"building_triangles":3000000,"item_triangles":150000,"draw_calls":500},"line":"740 draw calls, 92 MB of textures, 6 lights (2 cast shadows), 1.2 million triangles"},"warnings":[{"code":"over_budget","message":"The building makes 740 draw calls and the budget is 500."}]}
```

The example is shortened and written by hand from the code and the tests. It was not run.

- `building` and every floor `counts` have `meshes`, `triangles`, `draw_calls`, `textures`, `texture_memory` (bytes in an engine before compression, a third more for the smaller copies), `lights` and `shadow_lights`. An instanced mesh counts once for each placement.
- A floor's textures are the pictures its meshes show, so a picture two floors share counts on both and the floors can add up to more than the building. The building counts every picture the export wrote.
- A mesh that joins several floors (a group joined without splitting by floor, in the Unreal Engine export) gives each floor its triangles. Its meshes, draw calls and textures go to a last row with an empty `id` and the name "Not on one floor", which also holds what was built outside every floor. That row is only there when it holds something.
- The plain export has no lights, so its report counts none. The Unreal Engine link keeps them.
- Library asset placements are counted. With the Unreal Engine link the assets of the library are placed by the parts file, and each placement is a real draw call and its triangles in the engine, so a placement adds one mesh, its material slots as draw calls, its triangles and its pictures to the floor it stands on. The numbers are measured on the asset in the build. A row or the building says `library_placements` (how many of its meshes are such placements). When a number could not be measured the placement is still counted: `triangles_partial` is `true` when some triangles are missing (the figure is at least that) and `memory_partial` is `true` when a picture could not be sized. Both are written only when true. A result with only a placement count counts one draw call each and sets both.
- `kit` is written only when the export holds the modular kit (Unreal Engine link with the kit on). Kit pieces are counted as they are placed: every placement adds its piece's mesh, triangles, draw calls and pictures, at the detail of the kit file (LOD0 only, the distance versions are never counted). They are already inside `building` and the floors; `kit` says how much of it they are. The kit is a second way to build the same building, so with it on the totals hold the shell and the placed pieces.
- `over` is only there when something is over. The limits are those of the project now, set with `export budget set`. A limit that is not set is never over. Each one is also a warning with the code `over_budget`, and the check `budget` of the export report warns for the same limits.
- `NotFound` when the project was never exported, or the last export report was written before this measure (export again). `out_of_date` as for `export report`.

#### export budget set

Changes the budget of the project. What is left out stays. The change is saved in `project.json` and is one undo step in the app. It follows the rules of the edit commands and is refused with `locked` while the app has the project open without a session. It changes nothing else and never starts an export.

```
plynth export budget set --materials 12
plynth export budget set --texture-size 1024 --small-texture-size 512
plynth export budget set --triangles 2000000 --item-triangles 80000
plynth export budget set --draw-calls 2000 --texture-memory-mb 512
plynth export budget set --lights 12 --shadow-lights 4
plynth export budget set --draw-calls none
plynth export budget set --reset
plynth export budget set --reset --materials 20
```

| Option | Meaning |
|---|---|
| `--materials <count>` | Most unique building materials. 1 to 1000. Default 16. |
| `--texture-size <pixels>` | Largest side of any texture an export writes. A power of two from 128 to 8192, or `none` for full size. Default `none`. |
| `--small-texture-size <pixels>` | The largest side for textures only small items use, assets whose largest side is at most 0.5 m. A power of two, not above `--texture-size`, or `none` for no cap of its own. Default `none`. |
| `--triangles <count>` | Most triangles drawn in one export, each placement of an instanced mesh counted. 1000 to 1000000000. Default 3000000. `--building-triangles` is the same option. |
| `--item-triangles <count>` | Most triangles in one placement of one item. 100 up to `--triangles`. Default 150000. |
| `--draw-calls <count>` | Most draw calls (meshes times material slots) in the building, 1 to 1000000, or `none` for no limit. Default `none`. |
| `--texture-memory-mb <megabytes>` | Most texture memory in megabytes before compression, 1 to 1048576, or `none`. Saved in bytes as `texture_memory_bytes`. Default `none`. |
| `--lights <count>` | Most lights an export holds, 0 to 100000, or `none`. Default `none`. |
| `--shadow-lights <count>` | Most lights that cast shadows, 0 to 100000 and not above `--lights`, or `none`. Default `none`. |
| `--reset` | Put every number back to its default first, then apply the other options. |

The four performance limits are saved in `project.json` only when set, and `budget` and `previous` in the answer show them only when set. Going over one adds a finding to the check `budget` and a warning `over_budget`, and `export performance` lists it.

At least one option is needed, or the answer is `bad_arguments`. The numbers must be whole numbers. Anything else, and any number outside its range, is `invalid_value` with a sentence that names the limit, and nothing is written. The answer has `budget` (now), `previous`, `defaults` and `is_default`.

```json
{"ok":true,"command":"export budget set","result":{"budget":{"materials":12,"texture_size":2048,"small_item_texture_size":1024,"building_triangles":3000000,"item_triangles":150000},"previous":{"materials":16,"texture_size":2048,"small_item_texture_size":1024,"building_triangles":3000000,"item_triangles":150000},"is_default":false,"defaults":{"materials":16,"texture_size":2048,"small_item_texture_size":1024,"building_triangles":3000000,"item_triangles":150000}}}
```

The example is shortened and written by hand from the code and the tests. It was not run.

### budget choices

Four choices keep an engine export light. Every one is off by default and changes nothing then: no texture is made smaller, lights keep their shadows and range, nothing is culled and plain exports make no far version (a send to Unreal Engine does, see `budget far`). They are part of the game budget, saved in `project.json` under `budget` only when set, one undo step in the app, and refused with `locked` while the app has the project open without a session. `export budget` shows them when set, `export budget set --reset` clears them with the numbers, and picking a quality target keeps them. The commands below show the current values when given no option, and each changing command answers with the section now, `previous`, `defaults` and `is_default`.

#### budget show

Shows the four choices and what the last export did with them: the lights that lost their shadows, the props that got a cull distance, the far version and the pictures a part cap applied to. Each light that lost its shadows is also a warning with the code `shadow_lost`.

```
plynth budget show
```

#### budget parts

Sets a largest texture size for the textures that only one kind of part uses: `item`, `door`, `window`, `railing`, `stair` or `part`. A picture a wall or any kind without a size also shows keeps its size. The surfaces you mark with `--hero` always keep their full size: their pictures never get a part cap and never the small item cap. `--streaming on` also tells the engine to import the capped pictures with mipmaps and streaming (the export report names them with `part_kind`). Nothing is lowered unless you set a size.

```
plynth budget parts
plynth budget parts --size item=1024 --size door=512
plynth budget parts --hero brick_red --streaming on
plynth budget parts --clear door --unhero brick_red
plynth budget parts --reset
```

| Option | Meaning |
|---|---|
| `--size <kind>=<pixels>` | Cap the pictures only that kind of part uses. A power of two from 128 to 8192. Repeat for more kinds. |
| `--clear <kind>` | Take the cap off a kind. Repeat for more. |
| `--hero <id>` | Mark a catalog material as a hero surface. Repeat for more. |
| `--unhero <id>` | Take a material off the hero list. |
| `--streaming on\|off` | Import the capped pictures with mipmaps and streaming. |
| `--reset` | Put every part texture choice back to its default first. |

A kind that is not one of the six, a size that is not a power of two from 128 to 8192 and a missing `=` are `invalid_value`, and nothing is written. The general `--texture-size` of `export budget set` still applies on top.

#### budget lights

The light budget of the project. Off, every light keeps today's shadows and range. On, a light casts shadows only when `--shadows on` or its own choice says so, its range is fitted to its room (the distance to the far corner of the room, at least 1 m, so a light does not shine through the whole building), and a room keeps at most `--room-shadow-limit` lights that cast shadows. Light markers keep their shadows first, then the strongest lights, then by id; the others are sent without shadows and listed in the report and in `budget show`. A light outside every room keeps the engine's range. The result reaches the export (Blender light shadow and a `plynth_range` property), the gameplay file (`shadow` and `range` on each light) and the Unreal link. In an Unreal Engine send with the budget on, main lights keep their shadows first, then light markers, then the strongest, and accent lights stay glow only (see `budget light`); with the budget off the link's shadows per room decide (`link unreal set --shadows-per-room`).

```
plynth budget lights
plynth budget lights --enabled on --room-shadow-limit 2
plynth budget lights --shadows on --fit-range off
plynth budget lights --room-shadow-limit none
plynth budget lights --reset
```

| Option | Meaning |
|---|---|
| `--enabled on\|off` | Turn the light budget on or off. Default off. |
| `--shadows on\|off` | Whether lights without their own choice cast shadows. Default off. |
| `--fit-range on\|off` | Fit each range to its room. Default on. |
| `--room-shadow-limit <n>\|none` | The most lights in one room that cast shadows, 0 to 1000, or `none`. Default `none`. |
| `--reset` | Put every choice back to its default first, the choices of single lights too. |

#### budget light

One light's own choice, over the project's. The id is a light marker, a light strip, an item such as a lamp, or a ceiling fixture set; any other id is `not_found`. `--range` is 0.5 to 500 metres. `default` goes back to the project's choice. A shadow or range choice made while the light budget is off is saved and answers with the warning `budget_off`.

Every light also has a role: `main` lights the room, `task` lights a place in it, `accent` only shows. Without a choice of its own a light strip (cove, soffit, edge, step) is an accent, a ceiling marker and the downlights of a ceiling fixture set are main, and wall and standing markers and lamp items are task. In an Unreal Engine send an accent light is glow only: no light is made for it, and its strip glows at the brightness its lumens give over its area (scaled like the lights, see "How bright lights are"), so Lumen's bounce light still lights the cove. `--real-light on` gives an accent a real light, without a shadow unless `--shadow on`; `--real-light off` makes any light glow only. The role and the real light choice count whether the light budget is on or not, and only in Unreal Engine sends; other exports keep every light.

```
plynth budget light l1
plynth budget light l1 --shadow on --range 6.5
plynth budget light l1 --shadow default --range default
plynth budget light ls2 --real-light on
plynth budget light l4 --role accent
```

```json
{"ok":true,"command":"budget light","result":{"light":{"id":"ls2","shadow":null,"range":null,"role":null,"real_light":true},"previous":{"id":"ls2","shadow":null,"range":null,"role":null,"real_light":null},"budget_on":false}}
```

| Option | Meaning |
|---|---|
| `--shadow on\|off\|default` | Whether this light casts shadows. |
| `--range <metres>\|default` | This light's reach. |
| `--role main\|task\|accent\|default` | What the light is for. `default`: the role its kind gives. Saved as `role`. |
| `--real-light on\|off\|default` | Whether an Unreal Engine send makes a real light for it. `default`: on for main and task, off (glow only) for accent. Saved as `real_light`. |

#### budget cull

Small props stop drawing beyond a distance, by size class of their largest side: `tiny` up to 0.15 m (default 10 m), `small` up to 0.5 m (25 m) and `medium` up to 1.5 m (60 m). Bigger props are never culled. In Unreal the distance is set on the instanced components; in the GLB files each prop carries it as the property `plynth_cull_distance`. Off by default.

```
plynth budget cull
plynth budget cull --enabled on
plynth budget cull --distance tiny=5 --distance medium=never
plynth budget cull --distance tiny=default
plynth budget cull --reset
```

| Option | Meaning |
|---|---|
| `--enabled on\|off` | Turn culling on or off. |
| `--distance <class>=<metres>` | 1 to 10000 metres, `never` for no culling of that class, or `default`. Repeat for more classes. |
| `--reset` | Put every choice back to its default first. |

#### budget far

The far version of each building: one merged, simplified mesh with one baked picture. A send to Unreal writes it as the mesh `SM_<Name>_Far` in the link bundle with its picture in `Textures`. A plain export writes it as a file of its own beside the building, `<Name>_Far.glb`, with the picture inside and a copy of it in `Textures`; the building's own files never hold it, and `budget.far_proxy` of the report names it. In Unreal it is built under `Meshes/Far` for the building to swap to at `--distance`. The full building is never changed. Only the outside is in it: the inside walls, floors and ceilings are left out. A front with more separate parts than `--triangles` allows, such as a glass tower of many panes, becomes flat sheets with the panes and bars in the picture, so no side is left open. In Unreal, the building's Blueprint holds it as the component `FarVersion`, which draws only from the swap distance on, exactly where every part of the building and the door and window leaves stop, so the two never draw at the same time. It casts no shadow and takes no part in distance field lighting, Lumen or ray tracing, so it never darkens the rooms up close. With an HLOD layer the HLOD mesh is the far version alone. There is no option for this.

Without a saved choice, a send to Unreal Engine makes the far version (swapping at 200 m, with the numbers below) and a plain GLB export does not, so a plain export keeps giving the full building only. `--enabled on` makes it for every export; `--enabled off` turns it off for the Unreal sends too and is kept in the project; `--reset` clears the choice, so Unreal sends make it again. A send takes longer with it, because the build bakes the far mesh and its picture. Nothing changes up close. In a test of 500 visible buildings in the Unreal 5.8 editor it took the fixed camera from 36 to 53 frames a second, draw calls from 23,000 to 12,800 and GPU time from 8.7 to 6.75 ms.

```
plynth budget far
plynth budget far --enabled on
plynth budget far --enabled on --texture-size 2048 --triangles 5000 --distance 300
plynth budget far --reset
```

| Option | Meaning |
|---|---|
| `--enabled on\|off` | `on` makes the far version on every export, plain exports too. `off` makes it on none, Unreal sends included. Without either, Unreal sends make it and plain exports do not. |
| `--texture-size <pixels>` | Side of the baked picture, a power of two from 128 to 8192. Default 1024. |
| `--triangles <n>` | The most triangles of the far mesh, 100 to 200000. Default 3000. |
| `--distance <metres>` | Metres from where the engine swaps to it, 10 to 100000. Default 200. |
| `--reset` | Put every choice back to its default first, which also clears an `on` or `off`. |

The answer has `enabled` (what a plain export does), `unreal_sends` (what a send to Unreal Engine does) and `chosen` (whether `on` or `off` is saved), beside the three numbers.

```json
{"ok":true,"command":"budget cull","result":{"cull":{"enabled":true,"classes":[{"name":"tiny","max_side":0.15,"distance":5.0},{"name":"small","max_side":0.5,"distance":25.0},{"name":"medium","max_side":1.5,"distance":0.0}]},"previous":{"enabled":true,"classes":[{"name":"tiny","max_side":0.15,"distance":10.0},{"name":"small","max_side":0.5,"distance":25.0},{"name":"medium","max_side":1.5,"distance":60.0}]},"is_default":false,"defaults":{"enabled":false,"classes":[{"name":"tiny","max_side":0.15,"distance":10.0},{"name":"small","max_side":0.5,"distance":25.0},{"name":"medium","max_side":1.5,"distance":60.0}]}}}
```

The example is shortened and written by hand from the code and the tests. It was not run.

### quality targets

Lists the quality targets a project can export for, the full one first, with the texture caps, counts, Nanite, distance versions, collision and packing of each. `full` is the default and makes nothing smaller. The others are `pc_high`, `console` and `mobile`. Pick one with `project set --quality-target`.

```
plynth quality targets
```

| Target | Texture sizes | Materials, triangles | Nanite | Collision | Packed maps |
|---|---|---|---|---|---|
| `full` | full size | 16, 3 million | yes | simple | no |
| `pc_high` | 8192, small items 4096 | 32, 10 million | yes | detailed | yes |
| `console` | 4096, small items 2048 | 24, 5 million | yes | simple | yes |
| `mobile` | 1024, small items 512 | 8, 500 000 | no | simple | yes |

`mobile` also gives every mesh distance versions. Run `quality targets` for every number.

The answer has every number as JSON, and `default` names the target a project has when none was picked. A target writes its texture caps and counts into the game budget when you pick it. The sizes are the largest side of a texture in pixels. You can still change a number with `export budget set`. Decal pictures are never made smaller by any texture cap, and the sample decals are drawn at 2048 pixels on the longer side. `export budget set --texture-size none` and `--small-texture-size none` go back to full size, which is also what an old project gets for the old automatic caps of 2048 and 1024.

### check

Scores the last export from 0 to 100 against the project's quality target, or the one `--target` names: texture memory, materials, draw calls, triangles, missing maps, material values and lightmap UVs. Each finding says what to fix, lossless fixes first. Full size textures are never a problem for a target without a texture cap. Export first: it reads `export\`.

```
plynth check
plynth check --target mobile
```

`--target` with no id uses the project's target. The answer has the score, a plain summary, `target_name`, `project_target`, `export_target` and the findings. This is a different command from `build --check` and `export --check`, which check the plan.

The findings `material_albedo`, `material_metallic` and `material_roughness` are warnings about plain material values no real material has: a base colour under level 30 or over 240 for a non-metal (under 180 for a metal), a metallic value between 0.1 and 0.9, a roughness under 0.02. Channels that have a texture are not checked, because the export does not measure a picture's average.

### export format

Shows or saves the file format of the plain export. With no word it shows the saved choice and every format. With `glb` it saves the format in `export-options.json` under `plain`; `fbx` is refused (`bad_arguments`) because FBX export was removed in 0.7.0, and a saved `fbx` shows as `glb`. A GLB always holds its textures. `--lods on` or `off` saves whether the files carry LOD groups (see "export --lods"). The app's File format menu, Textures inside the file box and Distance versions box are the same settings. A game engine link sends its own bundle, whatever is saved here. The command does not need a build and does not run Blender.

```
plynth export format
plynth export format glb
plynth export format --embed-textures off
plynth export format --lods off
```

```json
{"ok":true,"command":"export format","result":{"format":"glb","embed_textures":false,"lods":true,"embedded":true,"format_notes":["..."],"formats":[{"id":"glb","name":"GLB (binary glTF)","extension":".glb","description":"...","always_embeds":true,"can_embed":false}]}}
```

`embedded` is what the next export does: true for a GLB. The command refuses `--embed-textures on` for a format that cannot hold its textures (`invalid_value`), and an unknown format (`bad_arguments`). The edit is refused while an edit session of another tool is open, like other project changes.

### export options

Shows or saves the six export choices that the plain export and the Unreal Engine link share: the texture atlas, trim sheets, the wear layer, rooms as separate meshes, the outside only version and shell only. They are saved with the project as `shared` in `export-options.json` (export options version 7), written only for the choices that are on, and every `export` and every `link unreal send` uses them. The app's Export page has the same Export options block. The command does not need a build and does not run Blender.

```
plynth export options show
plynth export options set --atlas on --trim-sheets on
plynth export options set --split-interior off
```

```json
{"ok":true,"command":"export options show","result":{"shared":{"atlas":true,"trim_sheets":false,"bake_wear":false,"split_interior":false,"exterior_version":false,"shell_only":false},"note":"..."}}
```

`export options set` needs at least one of `--atlas`, `--trim-sheets`, `--bake-wear`, `--split-interior`, `--exterior-version` and `--shell-only`, each `on` or `off`; any other value or none is `bad_arguments` and nothing changes. `export options show` takes none of them. One `export` can still switch a choice on for that export only with `--atlas`, `--trim-sheets`, `--bake-wear`, `--split-interior`, `--shell-only` or `--exterior-only`; `--atlas off` on a plain `export` is `bad_arguments`, because a saved choice is switched off with `export options set`. A project quality target that names an extra still forces it on. `link unreal set --atlas`, `--trim-sheets`, `--bake-wear`, `--split-interior`, `--exterior-version` and `--shell-only` are still accepted and write the same shared values; their answer says so in `note`. The edit is refused while an edit session of another tool is open, like other project changes.

Behaviour change in 0.6.2: a project whose Unreal link had the atlas, trim sheets, wear, rooms or outside only version on now applies them to plain GLB exports too, because they moved from the link into the shared choices (see COMPATIBILITY).

### export --lods

`plynth export --lods off` leaves the LOD groups out of one export. They are on by default. For each mesh of the plain export that is worth it, the file also holds a half and a quarter version of its triangles, so an engine that does not draw with Nanite can switch to them by distance. The full mesh is never changed and the export without LODs holds exactly the same full meshes.

```
plynth export --lods off
plynth export --lods
plynth export format --lods off
```

- Each object is one node with its full mesh, and its simpler levels are listed on that node with the glTF extension `MSFT_lod`, nearest first. The level meshes are named `<name>_lod1` (about 50 percent of the triangles) and `<name>_lod2` (about 25 percent) and share the full mesh's points. A viewer that does not know the extension shows the full mesh alone. The file has no switching distances, so the engine uses its own defaults.
- The simpler levels keep the UV maps, normals and material slots. Points on the border of a material slot, such as the rim of a door or window opening, are held in place, so openings and silhouettes keep their shape. A level is kept only when it has 85 percent of the triangles of the level before or fewer.
- Solid meshes get them whatever the quality target says about Nanite, because the tool that reads the file may have none.
- Meshes under 200 triangles, decals, glass panes, meshes that hold glass and solid faces together, collision and lights get none. Repeats that share a mesh share its levels.
- `lod_meshes` and `lod_triangles` of the export report say what was made. A mesh with a very small triangle count or too many held points can end up with only one level or none.
- The Unreal Engine link does not use this: a send keeps every mesh whole for Nanite.

The switch is saved with `export format --lods on|off` in `export-options.json` under `plain`, and the app's export panel has the same box. A saved `off` is overridden by `--lods` and the other way round, for that export only.

### export --pack-orm

`plynth export --pack-orm` packs each material that has two or more of its occlusion, roughness and metallic maps into one image, `Textures/<Material>_ORM.png`, without loss, for that export: occlusion in red, roughness in green, metallic in blue, as wide and tall as the widest and tallest map, 16 bits a channel when a map has more than 8, and the material's own roughness or metallic value where a map is missing. The separate maps are then left out of `Textures`. `budget.orm_saved_bytes` says how much texture memory it saves. A quality target other than `full` packs them too.

```
plynth export --pack-orm
```

### export --keep-hidden-faces

An export removes the faces nobody can see: wall ends buried in other walls, wall tops under a roof, the foot of a stair on a floor, the underside of furniture standing on a floor and the back of an item flush on a wall. A face goes only when something opaque of the building covers all of it, so the building looks the same and has fewer triangles. Glass and cut-out materials cover nothing. Doors, windows and other fitted parts keep every face, and so do walls and slabs where they lie against each other. A mesh that is placed more than once loses only the faces that are hidden in every place, so it is still stored once. The answer's budget (`plynth export report`, `plynth export budget`) lists `hidden_faces_removed` and `hidden_triangles_removed`, counted for every placement.

A send to Unreal Engine removes them too, except on library assets, which go as shared files.

`plynth export --keep-hidden-faces` keeps every one of them for that export. Use it when the file is edited in another program and needs closed shapes. It belongs to `export` itself.

```
plynth export --keep-hidden-faces
```

### export --atlas

`plynth export --atlas` puts the pictures of the small fittings and props of the building on shared atlas pages, for that export. A small item is a placed library asset whose largest side is at most the small item size of the game budget (0.5 m by default). The materials that look the same apart from their pictures share one material for each page, so the engine draws them in fewer calls.

Nothing is made smaller. Each picture is copied into a page at its own size, with its own edge repeated around it, so the texel density is the same as before. A page grows to the next power of two, up to 8192 pixels on a side; more pictures go on more pages. An atlas never costs memory: when a page would use more pixels than the pictures it replaces, counted as an engine keeps them (each side rounded up to a power of two), the page is not made and the separate pictures stay. Plynth first tries the full edge padding, then a thin one. Pictures that already fill their power of two sizes, such as 1024 by 1024 ones, therefore stay separate; the atlas pays off for pictures that are not on a power of two or are small next to it. A trim sheet follows the same rule. The answer lists those materials in `skipped` with the reason "a page would use more memory than the pictures it replaces", and `pixels_before` and `pixels_after` show the totals. A material is left as it is when its faces repeat the picture across a face, when its pictures differ in size, when it is one colour kept as a value, when it is see-through, or when any object that is not a small item shows it. The originals stay in the library and in the project; only the export changes. In a send to Unreal the library parts go as their own shared files, so the atlas leaves them and says so in `note`. A quality target whose extras name `atlas` turns it on too, and the default `full` target never does.

```
plynth export --atlas
```

The answer's `result.budget.sheets.atlas` lists the pages (`carrier`, `members`, `width`, `height`, `files`), `materials_before` and `materials_after`, `pictures_before` and `pictures_after`, `pixels_before` and `pixels_after`, and `skipped` with the reason for each material left alone. It is missing when the flag is off.

### export --trim-sheets

`plynth export --trim-sheets` puts the pictures of the trims (skirtings, cornices, casings, sills, railings and guards) on shared trim sheets, for that export. A sheet is as wide as the pictures on it, so the texture still repeats along the length of a trim exactly as before, and each picture is cut to the rows its faces use, with the rows next to it kept so filtering never reads another picture. Only pictures of one width share a sheet, and nothing is made smaller. A material is left as it is when its faces repeat the picture more than once across the height, or when anything but a trim shows it.

```
plynth export --trim-sheets
```

The answer's `result.budget.sheets.trim_sheet` has the same fields as the atlas. A quality target whose extras name `trim_sheet` turns it on too.

### export --bake-wear

`plynth export --bake-wear` gives every mesh of the building a vertex colour layer named `Plynth_Shape`, baked from the real shape of the whole building: red is ambient occlusion (1 open, 0 closed in: corners, under sills, behind frames), green is the edge (0.5 flat, up to 1 on a sharp convex edge that sticks out, down to 0 in a sharp concave corner), blue is thickness (0 paper thin, 1 at 0.5 m or more) and alpha is 1. An engine material reads the one layer to put dirt in the real corners and wear on the real edges. Meshes the bake cannot read in place (a mesh placed more than once, kit pieces, the far version, and the library parts of a send to Unreal) get the neutral values, so a joined mesh never has the layer on only part of it. The layer is the vertex attribute `_PLYNTH_SHAPE` (four floats) of each mesh in the GLB. It is not `COLOR_0`, because glTF viewers multiply the base colour by that one and the building would look tinted. Glass does not shade the meshes behind it.

```
plynth export --bake-wear
```

The answer's `result.budget.sheets.bake_wear` gives the `layer`, the `objects` baked, the `neutral` ones, the `vertices` and the `rays` cast. A quality target whose extras name `bake_wear` turns it on too.
### export --split-interior

A game that wants to hide the rooms while the player is outside needs them as separate meshes. `plynth export --split-interior` tells every face of the building inside or outside and cuts each mesh that has both kinds into two objects. The outside faces stay in the object under its name and the inside faces go into `<name>_Inside`. No triangle is lost: the two halves together hold exactly the triangles of an export without it. It belongs to `export` itself.

In the native export a face is inside when a ray straight out of it along its normal meets another face of the building before it gets away, the same test the far version uses to tell what can be seen. The faces of an opening's reveal count as outside. Mixed meshes become `<name>` and `<name>_Inside`.

Furniture and set dressing are inside. A door or window is inside when no face of it can be seen from outside. The faces of floors, ceilings, slabs, roofs and stairs are told from both sides. Every other part is outside. No triangle is lost: the two halves add up to the building.

```
plynth export --split-interior
```

The answer's `interior_split` holds `inside_triangles`, `outside_triangles`, `split_objects` (meshes that were cut) and `inside_openings` (the ids of the doors and windows in inside walls). The inside pieces are the instances whose object name ends in `_Inside`. The same choice for the Unreal link is `link unreal set --split-interior on`.

### export --exterior-only

Most buildings of a big map are never entered. `plynth export --exterior-only` also writes `<Name>_Exterior.glb` and `<Name>_exterior.json` beside the other files. It is one mesh made of the outside faces of every written mesh, with the rooms, the inside walls and the furniture left out. Every window and door opening in an outside wall is closed by a flat back plane at the depth of its inside edge, in its own material slot, `Window_Back`, so a window shows a flat back where the room was and a fake interior can take the slot later. The mesh has no collision. The building's own files are exactly what they are without the switch. It belongs to `export` itself.

```
plynth export --exterior-only
```

The answer has an `exterior` object with `file`, `triangles` and `back_planes` (the openings that were closed). The data file lists each mesh with its hash and slot names. With the Unreal Engine link the same choice is `link unreal set --exterior-version on`: a send then also makes `BP_<Name>_Exterior` beside `BP_<Name>`.

### export --shell-only

For a game whose buildings are never entered at all. Where `--exterior-only` adds a second file, `--shell-only` makes the outside the only thing there is: `<Name>.glb` holds what somebody outside can see from any place, at its full detail, and nothing else. Furniture, inside walls, inside doors, inside lamps and every picture only they used are left out. What a library asset shows outside is kept whole. Each door and window is closed by a flat back plane just behind it, in the material slot `Window_Back`, which shows a picture of one of the building's rooms with their furniture and glows by itself, so the windows look lit without any lamp. A closed opening hides everything behind it, also what would show through a gap round a door leaf, while an open passage without a door shows what is behind it. Fixed glass in front of a room, such as a curtain wall or a glazed roof, counts as closed in the same way, and neighbouring panes share a back plane. Glass with no room behind it, such as a railing, a canopy or a garden screen, stays clear. The pictures come by themselves, without `--fake-interiors`. A building with no room large enough to picture gets dark back planes.

```
plynth export --shell-only
plynth export options set --shell-only on
```

The answer has a `shell_only` object with `triangles`, `meshes`, `textures` (the pictures in the `Textures` folder), `back_planes` and `left_out_triangles`, without the far version. `--split-interior` and `--exterior-only` do nothing in such an export. To get the whole building back, switch the choice off and export again.

With the Unreal Engine link the same choice is `link unreal set --shell-only on`, or `link unreal send --shell-only on` for one send.

### look show

Shows the project's look settings: weathering, bevel width, weighted normals and tiling breakup. `changes_build` says whether they change what the build makes. Everything is off at first.

```
plynth look show
```

### look set

Changes how the build is finished. What you leave out stays. Weathering, bevel and weighted normals take effect at the next build, tiling breakup at the next export. Give at least one option.

| Option | Meaning |
|---|---|
| `--weathering <amount or none>` | Dirt at the foot of outside walls, streaks under sills and openings and wear on outside corners, painted into the vertex colour layer `Plynth_Weathering` (red dirt, green streaks, blue wear), which is the vertex attribute `_PLYNTH_WEATHERING` in a GLB. It shows in the 3D view, in `render` and in Unreal. An amount from 0.05 to 1, or `none` to turn it off. |
| `--dirt-height <metres>` | Dirt up from the foot of outside walls, 0 to 3. |
| `--streaks on\|off`, `--edge-wear on\|off` | The streaks and the corner wear. |
| `--seed <number>` | Seed of the weathering pattern, 0 to 2147483647. The same seed gives the same pattern. |
| `--bevel <metres or none>` | Bevel width on wall corners, slab edges, sills and frames, 0.002 to 0.05. `none` for the build's own bevel, 0.01 on wall corners. Where the width does not fit, such as the end of a thin wall, the edge gets a narrower one. The edges where a wall stands on or under a slab stay sharp. |
| `--weighted-normals on\|off` | Weighted normals on hard edges, so flat faces stay flat and bevels catch the light. Off, every face is shaded flat, except curved walls, domes and the rounded fronts of thatch. |
| `--tiling-breakup on\|off` | Colour variation and a detail normal in the engine materials of large tiled surfaces, driven by world position, so repeats do not show. |

A weathering option other than `--weathering` turns weathering on with its defaults when it is off. `--weathering none` cannot go with the other weathering options.

```
plynth look set --weathering 0.5 --streaks on
plynth look set --bevel 0.01 --weighted-normals on
plynth look set --tiling-breakup on
plynth look set --weathering none
```

### export sheets

Writes each floor as a measured plan sheet, as PDF or SVG: the walls with their doors and windows cut out, the stairs, every room's name with its floor area (and its width and depth when it is a plain rectangle), dimension lines along the top and the left, and a title block with the project name, the floor, the scale and the list of rooms. It needs no build and no Blender, only reads the project, and so works while the app has the project open and during an edit session. The app's **Build > Export plan sheets** does the same thing.

```
plynth export sheets
plynth export sheets --floor f1 --format svg
plynth export sheets --paper a4 --out D:\Plans\Sheets
plynth export sheets --floor f1 --out sheets\ground.pdf
```

| Option | Meaning |
|---|---|
| `--floor <id>` | The floor to write. Default: every floor, one file each. |
| `--format pdf\|svg` | The file type. Default: `pdf`. |
| `--paper a3\|a4` | The paper. Default: `a3`. The sheet is turned to portrait or landscape and the scale is picked from the usual 1:10 to 1:5000 so the whole floor fits. |
| `--out <path>` | A folder, or with one floor a file name that ends in the format's extension. A relative path is inside the project. Default: `export\sheets`. It may not be inside `plans`, `build` or `pack`. |
| `--no-dimensions` | Leaves the dimension lines out. |
| `--project <folder>` | The project. Default: the current folder. |

Files in a folder are named `<Name>_<floor>.<format>`, for example `My_Flat_2_f1.pdf`. Every floor and the output path are checked and every sheet is drawn before the first file is written, so a refusal changes nothing, and a file is replaced through a temporary file. A floor with no walls cannot be drawn, so the command is refused when it is among the floors asked for. The PDF is one page with vector lines and the standard Helvetica fonts, and the SVG is in millimetres, so both print at the scale written in the title block.

```json
{"ok":true,"command":"export sheets","result":{"files":[{"floor":"f1","name":"Floor 1","file":"D:/Plans/MyApartment/export/sheets/MyApartment_f1.pdf","format":"pdf","paper":"a3","paper_mm":{"width":420.0,"height":297.0},"scale":"1:50","rooms":[{"id":"r1","name":"Living room","area":14.44,"width":3.8,"depth":3.8}],"total_area":14.44,"dimensions":2,"bytes":9120}]}}
```

`scale` is the sheet's scale. `rooms` lists the rooms with closed walls: `area` is the floor inside the walls in square metres, `width` and `depth` are the sides of its bounding box in metres. `dimensions` counts the dimension lines drawn. The numbers in the example are shortened and vary with the plan.

| Code | When |
|---|---|
| `not_a_project` | The folder has no `project.json`. |
| `not_found` | The plan has no floor with the `--floor` id. |
| `invalid_value` | The format is not `pdf` or `svg`, the paper is not `a3` or `a4`, a floor has no walls, the output breaks the rules above, or a file name was given for several floors. |
| `bad_arguments` | `--check`, `--force`, `--blender`, `--library` or a group option was given. Exit 2. The sheet options are also refused on the other forms of `export`. |
| `cannot_write` | A sheet file or its folder could not be written. |

### export groups

Shows the files a grouped export would write, before you export. It changes nothing and is never refused by the edit lock. The same list is in the app's Export window.

```
plynth export groups
```

```json
{"ok":true,"command":"export groups","result":{"exporter":"grouped","reviewable":true,"from_build":true,"groups":[{"id":"structure","name":"Walls","file":"MyApartment_Walls.glb","rest":true,"automatic":true,"members":[{"kind":"walls","id":"f1","label":"Walls, Floor 1"},{"kind":"door","id":"o1","label":"Door o1"}]},{"id":"surfaces","name":"Floors","file":"MyApartment_Floors.glb","rest":false,"automatic":true,"members":[{"kind":"floor","id":"r1","label":"Floor of Living r1"},{"kind":"slab","id":null,"label":"Every slab"}]},{"id":"furniture_r1","name":"Furniture Living","file":"MyApartment_Furniture_Living.glb","rest":false,"automatic":true,"members":[{"kind":"item","id":"i1","label":"sofa i1"}]}],"notes":[],"kit":{"enabled":true}}}
```

The example is shortened and written by hand from the code and the tests. It was not run.

- `exporter` is `single` or `grouped`, the project's export mode.
- `reviewable` is true when the groups can be edited, which is only so in grouped mode. A single project answers with its one group, `building`, and `reviewable` false.
- `from_build` is true when the groups were made from the plan of the last successful build (`build\built-plan.json`). It is false when there is no build yet, and the project's own plan is used.
- Each group has an `id`, a `name`, the `file` it would write, `rest` (it takes anything no other group takes), `automatic` (false for a group you made) and its `members`.
- A member is a `kind` and an `id`: `walls` for a floor, `floor` and `ceiling` for a room, `door` and `window` for an opening, `item` for a furniture item that places an asset, `generator` for an item a generator makes (an item has one of the two, never both), and `thresholds`, `slab`, `stair`, `roof` and `light`. `id` is `null` for a member that takes every object of its kind. `label` is a plain sentence for people.
- `notes` lists the edits that were skipped because they no longer fit the plan.
- `kit.enabled` is the modular kit switch of the Unreal Engine link (see "export kit").

The automatic groups are `structure` ("Walls"), `surfaces` ("Floors") and one `furniture_<room id>` for each room that holds items ("Furniture Living"), with `furniture` for items that are in no room. A group with no members is listed, but its file is not written by an export.

The group edits below all take the same options as `export groups`, plus their own. They write `export-options.json` in the project folder. They never write `plan.json` or `project.json`, never change the build's fingerprint, and answer with the new list, in the same shape. They follow the rules of the edit commands: they are refused with `locked` while the app has the project open without a session. They also need the export mode to be grouped. On a single project every edit except `reset` is `invalid_value`: "Groups can only be edited in grouped export mode. Run plynth project set --export grouped first."

### export groups rename

Renames a group. The file is renamed with it, and the next export removes the old file.

```
plynth export groups rename furniture_r1 --name "Lounge props"
```

`--name <text>` is required. A name has 1 to 64 characters after the spaces at its ends are removed. It may hold only A to Z, a to z, 0 to 9, spaces, hyphens and underscores, with at least one letter or digit. A name another group has, compared without regard to capitals, is refused. A second rename of the same group replaces the first. The answer's group `furniture_r1` now has the name "Lounge props" and the file `MyApartment_Lounge_props.glb`.

### export groups merge

Moves everything in one group into another and removes the first.

```
plynth export groups merge furniture_r2 --into furniture_r1
```

`--into <group>` is required. A group cannot be merged into itself.

### export groups move

Moves one member to another group. The member is written `<kind>:<id>`. `<kind>:*` is the member that takes every object of the kind.

```
plynth export groups move item:i3 --to structure
plynth export groups move slab:* --to structure
```

`--to <group>` is required. Moving a member to the group it is already in is allowed and changes nothing. A second move of the same member replaces the first. The group can be one you made with `export groups new`.

### export groups new

Makes an empty group. The answer has the new group's id as `new_group`, for example `group_1`. Move members into it with `export groups move`.

```
plynth export groups new --name Hero
```

```
{"ok":true,"command":"export groups new","result":{"exporter":"grouped","reviewable":true,"from_build":true,"groups":[...],"notes":[],"kit":{"enabled":true},"new_group":"group_1"}}
```

`--name <text>` is required, with the rules of `rename`.

### export groups reset

Removes every group edit, so the automatic groups come back. On a single project it only repairs a bad options file (the answer has `repaired.backup`); with a good file it is refused with `invalid_value` and nothing changes. The kit switch stays as it is. It takes no other option. It also repairs a bad `export-options.json`, whether the file is not JSON or breaks a rule such as a group name. The old file is copied to `export-options.json.bad`, and its path is in `result.repaired.backup`. All group edits are dropped, and the kit switch is kept when the old file still has a readable one. A file written by a newer Plynth is not touched: `reset` answers `unsupported_version` and leaves it as it is.

```
plynth export groups reset
```

**Refusals** of the group edits. All change nothing. They have exit code 1, except `bad_arguments`, which is 2.

| Code | When |
|---|---|
| `not_found` | The group or the member is not in the list, or the group named by `--to` or `--into` is not. |
| `invalid_value` | A bad name, a merge of a group into itself, a member not written `kind:id` (the message shows the form), or a single project (for `reset`, only when the options file is good). |
| `already_exists` | Another group already has that name. |
| `bad_file` | `export-options.json` is there but cannot be read, or holds a group name the rules above refuse. The file is left as it is. `export groups reset` is the one command that repairs it (see above), also on a single project. |
| `unsupported_version` | `export-options.json` was written by a newer Plynth. It is left as it is, and `reset` does not touch it either. |
| `bad_arguments` | A missing or an extra option, such as `rename` with no `--name`, or `--name` given to `merge`. |
| `locked` | The project is open in the app and no edit session is active. |

### export kit

Shows or changes the modular kit switch. The kit belongs to the Unreal Engine link, so the switch is saved as `links.unreal.kit` in `export-options.json`, and plain export does not write the kit. The switch is on for a new project and for a project whose file never set it. Only an explicit off is saved: `export kit off` writes `"kit": false`, and `export kit on` goes back to the default and takes the kit setting out of the file again.

```
plynth export kit
plynth export kit on
plynth export kit off
```

```json
{"ok":true,"command":"export kit on","result":{"enabled":true,"note":"The modular kit belongs to the Unreal Engine link. This switch is saved as links.unreal.kit in export-options.json, and plain export does not write it. 'link unreal set --kit' changes the same switch."}}
```

`note` is in every answer of `export kit`.

The kit is matched by shape alone, so buildings of one project share pieces in Unreal: the pieces go to `Content/Plynth/Kit/`, a send imports only pieces that are not there yet, and it never deletes one. A piece with the same name and another shape stops the send with `import_failed`, and so does one without Plynth's fingerprint. Pieces of the content version 3 (the tag `PlynthKitContent`, since 0.7.0) have names that end in `_c3`, so a piece an older send made, under the plain name or one that ends in `_c2`, stays untouched for the buildings that still use it, and a building sent again gets its own `_c3` piece. `link unreal clean` removes the older pieces once no building uses them. When the kit replaces the walls, its pieces hold no doors, windows or glass: the building sends each door and window itself, as a part or a library asset, so every opening has one frame and one pane. The kit holds the wall pieces, the floor and ceiling tiles of the rooms (kinds `floor` and `ceiling`, one slot `S0`, cut on the project grid) and the flights of stairs made of steps (kind `stair`). The `link unreal send` files then leave those walls, floors, ceilings and stairs out of the building's own meshes: the kit places them. In `export.kit`, `pieces` counts the different shapes and `placements` the copies, so `placements` divided by `pieces` is the reuse of that building. The layout file `<Name>_Kit_layout.json` is version 2: every piece has `hash` and `slots` (`S0`, `S1`, ...), and every placement has `slots` and `materials` for those slots. Equal grid, heights, thicknesses and opening sizes raise reuse (see "One kit for every building" in the [User guide](USER_GUIDE.md)).

`export kit` only reads the switch and is never refused by the lock. `on` and `off` write it, with the rules of the other edit commands. `export kit maybe` is `bad_arguments`. `link unreal set --kit on` and `off` change the same switch. When the switch is on, which it is unless you turned it off, the Unreal Engine link sends the kit. The kit needs a library with a materials catalog: `link unreal send` takes `--library` or the library in the settings. Without one it carries on without the kit and says why in the answer (`kit.skipped`). A configured library that is broken still sends, and `kit.skipped` says "The library materials could not be opened, so the kit was left out." An explicit `--library` that is not a usable library is refused instead. The kit uses the custom opening shapes of its library. When an opening cannot be built, the kit is left out with a reason in `kit.skipped` (for example "The kit was left out because opening o3 cannot be built.") and the send still succeeds. These are under `export.kit` of the `link unreal send` answer.

### export gameplay

Shows or changes the gameplay data switch. The gameplay data belongs to the Unreal Engine link, so the switch is saved as `links.unreal.gameplay` in `export-options.json`, and plain export does not write the file. With it on, the Unreal Engine link sends `<Name>_gameplay.json` with the room volumes, the door positions and the light positions of the last build, for game logic in Unreal. Every downlight of a ceiling fixture set is listed as a light of kind `spot` with its facing, cone angle, power and colour, and the Unreal Engine link places one spot light for each. Plynth writes it from the built plan, with no extra Blender step.

```
plynth export gameplay
plynth export gameplay on
plynth export gameplay off
```

```json
{"ok":true,"command":"export gameplay on","result":{"enabled":true,"note":"The gameplay data file belongs to the Unreal Engine link. This switch is saved as links.unreal.gameplay in export-options.json, and plain export does not write it. 'link unreal set --gameplay' changes the same switch."}}
```

`note` is in every answer of `export gameplay`.

`export gameplay` only reads the switch and is never refused by the lock. `on` and `off` write it, with the rules of the other edit commands. `export gameplay maybe` is `bad_arguments`. A plain export removes an old gameplay file from `export`, and a blocked export leaves it. The export report lists it under `gameplay`.

### export licenses

Shows or changes the license report switch, which is saved in `export-options.json`. With it on, `export` also writes `export\<Name>_licenses.json` and `export\<Name>_licenses.txt`, which list every asset and material the last build used with its source, author and license. An asset whose own files named a title, author or license (`source_notes` in `assets info`) has those words in the report too, as `source_notes` in the JSON and under "From the source's own files" in the text, so the credit a license asks for can be copied from it. `export licenses` also prints that report, looked up in the library (the `--library` value, or the settings).

```
plynth export licenses
plynth export licenses on
plynth export licenses off
```

```json
{"ok":true,"command":"export licenses","result":{"enabled":true,"report":{"format":"plynth-license-report","version":1,"project":"Flat","plan_fingerprint":"9c1e...","items":[],"warnings":[]},"reason":null}}
```

The report describes the last build, read from `build\used-items.json`, so build again after you change the plan. Without a build, `report` is null and `reason` says "Build the project first."; the export still works and writes no report. Warnings in the report are `unknown_license`, `missing_item`, `missing_author` (a CC BY item with no author) and `personal_use`. They never block an export. A file name stands in for a local source path, so the report never shows your folders. `on` and `off` follow the rules of the other edit commands. The report lists what Plynth knows about each item. It is not legal advice.

### export-options.json

The file in the project folder that holds the group edits, the license report switch and the settings of the Unreal Engine link, including the kit and gameplay data switches. It only exists once you change something, and writing the default settings removes it again. It is separate from `plan.json` and `project.json`, so editing it never makes the build out of date. Its shape is in `schema/export-options.schema.json`, version 7:

```json
{
  "format": "plynth-export-options",
  "version": 7,
  "plain": {"format": "glb", "embed_textures": false, "lods": false},
  "shared": {"atlas": true, "split_interior": true},
  "groups": {
    "added": [{"id": "group_1", "name": "Hero"}],
    "renames": [{"group": "furniture_r1", "name": "Lounge props"}],
    "merges": [{"group": "furniture_r2", "into": "furniture_r1"}],
    "moves": [{"kind": "item", "id": "i1", "to": "group_1"}, {"kind": "slab", "id": null, "to": "structure"}]
  },
  "licenses": {"enabled": false},
  "links": {"unreal": {"kit": true, "gameplay": false, "send": ["shell", "props"], "door_class": "/Game/Gameplay/BP_MyDoor", "spatially_loaded": false}}
}
```

`shared` holds the six choices the plain export and every link use (`atlas`, `trim_sheets`, `bake_wear`, `split_interior`, `exterior_version`, `shell_only`), each written only when on and the whole object left out when all are off (see "export options"). A version 6 file kept them under `links.unreal` and reads them into `shared`; a version 7 file that still has them under `links.unreal` is `bad_file`. The Unreal link settings added in version 6 are written only when they are not the default. `send` lists what a send or sync delivers, from `shell` (walls, floors, slabs, ceilings, roofs), `openings` (doors and windows) and `props` (furniture and props), at least one; the default is all three. `door_class`, `window_class` and `light_class` are Unreal class paths such as `/Game/Gameplay/BP_MyDoor` for the doors, windows and lights of the building; left out, Plynth's own classes are used. `spatially_loaded` (default `true`) and `hlod_layer` (default none, an asset path) are the World Partition settings of the building. `nanite` (default `true`), `lods` (default `true`) and `light_distance` (default 40 metres, 0 for never) are the draw cost settings of `link unreal set --nanite`, `--lods` and `--light-distance`; `openings` (default `near`, or `always`) and `openings_radius` (default 30 metres) are those of `--openings` and `--openings-radius`. `light_scale` (default `auto`, else a number above 0 and up to 100) is that of `--light-scale`; `shadows_per_room` (default 1, 0 to 16) and `light_shadows` (`room` or `all`) are those of `--shadows-per-room` and `--light-shadows`. They stay in version 6 and are written only when changed. Command line options for these arrive with the Unreal sync commands; until then they are set by editing the file. `grouped` is still read and kept, but the Unreal link ignores it from this version on.

A version 1 file, written before the gameplay switch, reads with that switch off. A version 1 or 2 file, written before the license report, reads with it off. A version 3 file had the kit and gameplay switches at the top, and they read as `links.unreal.kit` and `links.unreal.gameplay`. A version 3 or older file that has no kit switch, and a version 4 or 5 file with no `links.unreal.kit`, read with the kit on. An explicit `false` stays off. A version 4 file, written before the file format, reads with the format `fbx` and the textures beside the file. `plain` is written only when it is not the default (`fbx`, textures not inside). A version 5 file, written before the send set, the class paths and the World Partition settings, reads with all three parts sent, Plynth's own classes, spatial loading on and no HLOD layer. Any of them is written as version 6 the next time it changes, and the old copy stays in `backup\` as `export-options.v5.json` (or the version it had).

The edits are applied to the automatic groups in this order: `added`, `merges`, `moves`, `renames`. An edit that names a group or a plan id that is gone is skipped, and the skip is listed under `notes`. You can edit the file by hand. An unreadable file is `bad_file`, and until `export groups reset` repairs it (the old file is kept as `export-options.json.bad`) every other group and kit command answers `bad_file`. A file with a newer `version` is `unsupported_version` and is never changed. Deleting the file goes back to the automatic groups with the modular kit on and the other Unreal link switches off.

### link list

Lists the game engine links. Each link is a registry entry, and the Unreal Engine link is the first. Run in a project folder, or with `--project`, each entry also has that project's settings for the link, in the shape `link unreal set` answers with. Elsewhere `settings` is `null`.

```
plynth link list
plynth link list --project D:\Plans\MyApartment
```

```json
{"ok":true,"command":"link list","result":{"links":[{"id":"unreal","name":"Unreal Engine","description":"Puts the building into the project open in Unreal Engine and updates it after every build.","profile":"unreal","settings":{"pack_materials":true,"grouped":null,"grouped_now":false,"kit":true,"gameplay":false,"sync_after_build":true,"auto_sync":true,"live_sync":true,"send":["shell","openings","props"],"split_interior":false,"exterior_version":false,"shell_only":false,"target":null}}]}}
```

The commands of each link are `link <id> status`, `send`, `sync`, `set`, `unlink`, `remove` and `report`. Below they are shown for `unreal`, which also has `link unreal plugin`.

The Unreal Engine link sends to the Unreal editor you have open through the Plynth Link plugin in its project. Plynth finds the open editors from the running `UnrealEditor.exe` programs and the project each one has open, and talks to the plugin on this computer only (127.0.0.1), with the secret of that Unreal session. Install the plugin once for each project with `plynth link unreal plugin install` (or **Install Plynth Link** in the app), then restart Unreal once. Nothing has to be switched on in Unreal. A send never installs the plugin: without it, or before Unreal has loaded it, the send stops with `engine_plugin_missing` before anything is imported. See "Unreal Engine link" in the [User guide](USER_GUIDE.md).

### link unreal plugin

Shows whether the Unreal project has the Plynth Link plugin, or with `install` puts it in. The project is the one open in Unreal; when several editors are open it is the one the building was sent to last, and with none open the linked project. `--uproject` names another one. Install copies the plugin into the project's `Plugins\PlynthLink` folder, with the prebuilt plugin for the project's Unreal version when Plynth ships one (5.9 today; other versions are built from source by Unreal when it opens the project, which needs Visual Studio with the C++ tools), and switches Plynth Link and Unreal's Python plugin on in the `.uproject` file. It changes nothing else, and a second install of the same plugin changes nothing. Unreal loads a plugin when it starts, so restart Unreal once after an install.

```
plynth link unreal plugin
plynth link unreal plugin install
plynth link unreal plugin install --uproject "D:\Unreal\MyGame\MyGame.uproject"
```

```json
{"ok":true,"command":"link unreal plugin install","result":{"uproject":"D:/Unreal/MyGame/MyGame.uproject","engine_version":"5.9.0","state":"installed","installed_version":"0.7.0","shipped_version":"0.7.0","build":"prebuilt","plugin_enabled":true,"python_enabled":true,"editor_open":true,"loaded":false,"changed":{"copied":true,"enabled_plugins":["PlynthLink","PythonScriptPlugin"]},"restart_needed":true},"warnings":[{"code":"restart_needed","message":"Unreal has this project open. Restart Unreal once so it loads Plynth Link."}]}
```

The example is written by hand from the code and the tests. It was not run.

| Option | Meaning |
|---|---|
| `install` | Put the plugin into the project and switch it on. Without it the command only shows the state. |
| `--uproject <path>` | The Unreal project: its folder or its `.uproject` file. Default: the project open in Unreal (the linked one when several are open), else the linked project. |
| `--project <folder>` | The Plynth project whose linked Unreal project is used. Default: the current folder. |

- `state` is `installed` (the plugin this Plynth ships, switched on with Unreal's Python plugin), `old` (an older copy: run `install` to update it), `off` (copied but switched off in the project file) or `missing`.
- `build` is `prebuilt` when Plynth ships the plugin built for the project's Unreal version, else `source`.
- `editor_open` says whether an editor has the project open. `loaded` is `true` when that editor has the current plugin loaded, `false` when it has not (restart Unreal), and `null` with no editor open.
- `changed` (only with `install`) says whether the files were copied and which plugins were switched on. `restart_needed` is true when an editor has the project open and must be restarted to load the plugin, with a `restart_needed` warning.
- With no editor open and no linked project it fails with `not_found`; with several editors open and none linked it fails with `invalid_value` and names them. A read only project file is `cannot_write`.

### link unreal status

Shows which Unreal editors are open, the link's settings for the project, whether the linked project is open, and the last link report. It changes nothing and is never refused by the edit lock. It waits up to 3 seconds for the Plynth Link plugin of each editor to answer.

```
plynth link unreal status
```

```json
{"ok":true,"command":"link unreal status","result":{"link":"unreal","name":"Unreal Engine","settings":{"pack_materials":true,"grouped":null,"grouped_now":false,"kit":true,"gameplay":false,"sync_after_build":true,"auto_sync":true,"live_sync":true,"send":["shell","openings","props"],"split_interior":false,"exterior_version":false,"shell_only":false,"target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"}},"editors":[{"id":"18244","project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.9.0","user":"","machine":"","is_target":true}],"search_problem":null,"target_open":true,"last_report":null,"report_problem":null}}
```

The example is written by hand from the code and the tests. It was not run.

- `editors` lists every running Unreal editor with a project open. `id` is its process id, the one to give to `send --editor`. `is_target` is true for the editor that has the linked project open.
- `settings.target` is the linked project, or `null` before the first send and after `unlink`.
- `search_problem` is `null`, or the sentence that says why the editors could not be looked for.
- `last_report` is the last link report (see `link unreal report`), or `null` when there is none. `report_problem` says why a report that is there could not be read.

### link unreal send

Sends the last build to the project open in Unreal Engine. It finds the editor, runs the export with the Unreal profile into `build\links\unreal\out\` (with `SM_` meshes, `UCX_` collision, `T_` textures, and the kit and gameplay data when they are on), then runs the Plynth script inside the editor, which imports the building under `Content/Plynth/<Name>/`, makes or updates its one Blueprint `BP_<Name>` and places one copy of it in the open level the first time. Everything shared goes once into `Content/Plynth/Library/` (see "The shared library in Unreal" in the [User guide](USER_GUIDE.md)): one master material, the materials, every library asset a building places and every texture. A second building of the same project finds them there and sends only what is new. The first send links the building to that project, so later builds update it (see "Sync after the build" under `build`). `--what` picks the parts of the building to send (see the table), so a big building can arrive in steps. A send reuses what did not change: an unchanged export is not made again, a library asset or material already in Unreal is not sent again, and Plynth keeps a fingerprint of every mesh, material and texture it sent (`build\links\unreal\sent.json`), so a later send tells the editor which ones changed and only those are imported again, in place, so asset paths and references stay (see `link unreal sync`). The Blueprint is updated in place, so every copy you placed, in any level, shows the change and stays where it is. It never builds and never changes the plan, the project settings or `building.glb`. It runs while the app has the project open, with no edit session.

```
plynth link unreal send
plynth link unreal send --editor 18244
plynth link unreal send --force --quiet
plynth link unreal send --library D:\Demo\Library
plynth link unreal send --self-check --screenshot D:\Shots\flat.png
```

| Option | Meaning |
|---|---|
| `--project <folder>` | The project. Default: the current folder. |
| `--editor <id>` | The editor to send to, by the `id` that `link unreal status` lists. Default: the editor with the linked project open, or the only editor open. |
| `--force` | Send even when a check of the link's export failed. |
| `--what <list>` | What to send this time: a comma separated list of `shell` (walls, floors, slabs, ceilings and roofs), `openings` (doors and windows) and `props` (furniture and everything else), for example `--what shell,openings`. Default: the list stored with `link unreal set --send`, which is all three until you change it. It applies to this run only. An unknown name is `bad_arguments`. |
| `--part shell\|parts\|all` | The older form of `--what`, kept for one more release, with a `flag_renamed` warning. `shell` is `--what shell`, `parts` is `--what openings,props`, `all` is all three. Giving it together with `--what` is `bad_arguments`. |
| `--no-reuse` | Export the building again and send everything, even what did not change since the last send. |
| `--shell-only on\|off` | For this send only: `on` sends nothing but the outside of the building, with pictures of its rooms in the windows, `off` the whole building. Default: the choice saved with `link unreal set --shell-only`. A later send or sync uses the saved choice again. |
| `--self-check` | Let the editor check the import afterwards and add `checks` to the report. Made for tests. |
| `--screenshot <file>` | With `--self-check`: the editor saves a picture of the level to this file. Without `--self-check` it is `bad_arguments`. |
| `--engine native` | Accepted and ignored. The send always uses the native engine: it hands the building to the Plynth Link plugin as `<Name>_link.json` with one mesh file for each unique mesh (`link_bundle_file` in the export report); an unchanged building then builds no mesh in Unreal. `--engine blender` is refused with `bad_arguments`. |
| `--library <folder>` | The library the kit takes its material slot names and custom opening shapes from. Default: the one in the settings. A folder you name here must be a library with a materials catalog, or the send is refused and nothing is sent. |
| `--swap-probe <slot>` | With `--self-check`: before the import, the editor puts its own default material on this slot, as a user would, and the check `user_slots` passes only when the slot still has it afterwards. Made for tests. Without `--self-check` it is `bad_arguments`. |
| `--quiet` | Write no progress lines to standard error. |

**Progress** is written to standard error as for `build`, with the stages `finding`, `preparing` (with one more line for each step of the export), `delivering` (with one more line when the building is in Unreal before its furniture) and `done`.

**The answer** is the link report, the same text that is saved as `build\links\unreal\link_report.json` (`schema/link-report.schema.json`). An example, shortened:

```json
{"ok":true,"command":"link unreal send","result":{"format":"plynth-link-report","version":2,"link":"unreal","job_id":"link-3f9a07c1","status":{"code":"ok","message":""},"started_at":"2026-11-27T10:42:07Z","elapsed_ms":14200,"skipped":false,"skipped_reason":"","target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"},"content_path":"/Game/Plynth/MyApartment","pack_materials":true,"grouped":false,"blueprint":"/Game/Plynth/MyApartment/BP_MyApartment","changed_meshes":2,"unchanged_meshes":7,"export":{"format":"plynth-export-report","profile":"unreal","exported":true},"assets":[{"path":"/Game/Plynth/MyApartment/Meshes/SM_MyApartment","kind":"static_mesh","action":"created"}],"actors":[{"label":"MyApartment","asset":"/Game/Plynth/MyApartment/BP_MyApartment","action":"spawned"}],"screenshot":null,"report_file":"D:/Plans/MyApartment/build/links/unreal/link_report.json","log_file":"D:/Plans/MyApartment/build/links/unreal/editor.log"}}
```

The example is written by hand from the code and the tests. It was not run.

**The building first, then its furniture.** The first send of a building whose library furniture is not in the Unreal project yet, and would take more than about 10 seconds to make there, shows the building first. Walls, floors, roof, doors, windows, lights and their materials are the real ones, and each missing piece of furniture is a plain box of its size. The same command then builds the real furniture, with its materials and pictures, in place of the boxes, and only then answers. Nothing in the Blueprint or the level has to change for it, and the result is the same as that of a send in one go. In between, the progress has one more line with the stage `delivering`: "The building is in MyGame. The furniture is still coming." A library asset used as a door, a window or another part of the building is never a box. Later sends, and sends whose furniture is there already, are one job as before. When the send is stopped or fails in between, the building stays in Unreal with its boxes, the message says so, and the next send of any building that uses the same furniture builds the real one. Live changes (`link unreal live`) need a finished send, so they start after the furniture is in. There is no setting for it.

**The first send of 0.5.0.** The library export cache moved to version 2, so every library asset is exported again once, in one Blender session, and that send takes longer. Later sends reuse the saved exports. A door and window Blueprint left half made by 0.4.4 is found broken and made again.

- `export` is the report of the link's export, in the shape of `export` with `profile` `unreal`. Its `kit` and `gameplay` say what happened to the kit and the gameplay data, as described under `export`. A kit that was left out, for example with no library ("No library is set, so the kit was left out.") or with a broken one, does not stop the send, and `kit.skipped` says why. Switching the kit off removes the old kit files from `build\links\unreal\out\` at the next send.
- `blueprint`, `changed_meshes`, `unchanged_meshes`, `removed`, `old_actors_elsewhere` and `used_elsewhere` (link report version 2) are there only when set. `blueprint` is the building's Blueprint in the editor, for example `/Game/Plynth/MyApartment/BP_MyApartment`. `changed_meshes` and `unchanged_meshes` count the meshes the run imported and the ones it left as they were. `removed` is `true` when the run took the building out of the editor (`link unreal remove`). `old_actors_elsewhere` lists the levels that are not open and still hold actors of an older send: the first send of 0.5.3 replaces the loose actors of a 0.5.2 send in the open level with one copy of the Blueprint where the old building stood, and keeps the old meshes these other levels still use. Open each one in Unreal and sync to replace its actors too. `used_elsewhere` lists, after a remove, the levels and assets that still use the building, so it and what it needs were kept. A report of version 1 still reads, with these left out. The older version 1 shape is in `schema/link-report.v1.schema.json`.
- `interior` is there only when the send split the inside off (`link unreal set --split-interior on`): `{"blueprint", "data_layer"}`, the interior Blueprint `BP_<Name>_Interior` and the data layer its copies are on. `data_layer` is null when the open level has no World Partition. Each placed copy of the building gets one interior copy named like it plus `_Interior`, at the same place and not attached to it. In a World Partition level they are on the data layer `/Game/Plynth/DataLayers/DL_Plynth_Interiors`. Furniture that the export did not mark as made for the outside, and the inside walls, floors, ceilings and the doors and windows in inside walls, sit in the interior Blueprint. Lights stay in the building Blueprint. A send moves an interior copy to its building copy when the building copy was moved. The interior copies carry the tags `Plynth:<Building>:Interior` and `Plynth.Interior`. The self check `interior` reports the Blueprint, the copies and the data layer. With `--interior-floors on` and 4 floors or more, each floor also has a Blueprint `BP_<Name>_Interior_<floor>` and copies named `_Interior_<floor>` with the tag `Plynth.Floor:<floor>`; `blueprint` names the shared one and `data_layer` is null.
- `assets` lists each asset in the editor with its `kind` (`static_mesh`, `texture`, `material`, `material_instance`, `blueprint` or `file`) and its `action` (`created`, `updated`, `unchanged` or `removed`). `actors` lists the copies of the building's Blueprint in the open level with `spawned` (the first send) or `kept`. `notes` says how many components of `BP_<Name>` the send added, changed, removed and kept.
- `checks` is there after `--self-check`, and after any send that made materials Unreal cannot compile (`materials_compile`, which also gives the warning `materials_broken` with their names): one entry for each check, with `pass`, `warning`, `fail` or `error` (the check could not run; it never blocks and adds no `check_failed` warning). Each failed one also adds a `check_failed` warning. The check `light_budget` only warns: it reports a Blueprint that holds more lights, or more lights that cast shadows, than the project's budget allows (`export budget set --lights` and `--shadow-lights`). They do not make the command fail.
- `export.shell_only` is there only after a shell only send: `triangles`, `meshes` and `textures` of the shell without its far version, `back_planes` and `left_out_triangles`.
- `export.interiors` is there only with fake interiors on, or in a shell only send: `rooms` (how many pictures the atlas holds, 0 when no room is large enough), `atlas` (`Textures/T_<Name>_Interiors.png`, or `null`) and, with pictures, `columns`, `rows`, `room_size` (width, height and depth in metres) and `file` (`<Name>_interiors.json`).
- `export.materials_file` names the materials file (`export\<Name>_materials.json`) the editor made its materials from: the classes, every material with its textures, blend and settings, and every slot with its material. The job file names it in `materials_file`, which is `null` with `--pack-materials off`.
- `user_slots` lists the slots that hold the user's own material in the editor: `mesh`, `slot`, `material` and `state`, `kept` when the slot is still in the building and keeps it, `gone` when its wall or part no longer exists. Each `gone` one also adds a `user_slot_gone` warning. Without a swap it is empty, and with `--swap-probe` it holds the probe slot.
- `log_file` holds what the editor printed while it ran the script. After a send that showed the building first it has the lines of both jobs.
- `notes` is a list of plain sentences about limits of the engine version, such as "The master material has no displacement output on Unreal Engine 5.8." Each limit is said once for a send, and it is not a warning. The key is written only when there is a note, so a send with no limit has no `notes`. With materials packed, `notes` also has one line such as "This send uses 4 shader permutations of M_Plynth_Master over 12 material instances."
- Since 0.6.1 `notes` also says, as one line, which components of the building's Blueprint keep values the user changed in Unreal, for example "BP_House: 1 components keep values you changed in Unreal, which the plan would have changed: Light_l1 (intensity).". A send writes a value the plan changed only while the component still holds what Plynth wrote last time; the values Plynth wrote are noted on the Blueprint asset in the metadata tag `PlynthComponentValues`. A line that starts with `Error:` names material slots that ended on Unreal's default material, or on a Plynth instance without any of the pictures its material has, for example "Error: 1 material slots are wrong: SM_Planter slot Planter_flowerBox_001 shows Unreal's default material."; the check `slot_materials` (after `--self-check`) fails on the same list. The building's glass mesh, which holds the glass of every placed library asset, is written to a file of its own (`<Building>_Glass.fbx` beside `<Building>.fbx`), so moving, turning or adding an item imports only that file again and leaves the walls, floors and ceilings as they are. A send of the props alone (`--what props`) leaves the doors and windows that are in the project as they are. `notes` says how many meshes of the building and of the parts were imported and how many were skipped as unchanged, for example "Meshes of the building: 1 imported, 9 skipped as unchanged.".
- `shader_permutations` is how many different combinations of switches, blend, shading model and two sided setting the material instances of the send use. Unreal Engine compiles one set of shaders for each, so a lower number loads and compiles faster. It is written only when above 0, so it is missing with `--pack-materials off`. With `--self-check`, the check `shader_budget` fails when the master has a static switch, or the send keeps a master material, that is not on Plynth's agreed list with a reason. The check `master` fails when the master or a far version's material is not saved marked for static meshes, Nanite meshes, instanced components and baked lighting, naming the material and the missing uses, because a packaged game would show the engine's default material there; the far version's material is checked even with `--pack-materials off`.
- `budget_line` is the one sentence about the link's export against the game budget, as under `export`, taken from the export report the send wrote, or `null` when that report holds no measure. Each finding of the check `budget` is also a warning with the code `over_budget`.

| Code | When |
|---|---|
| `not_a_project` | The folder has no `project.json`. |
| `not_found` | There is no `build\building.glb` ("Build the project first."), or the Plynth scripts for Unreal are missing. |
| `engine_not_found` | No Unreal editor with a project open answered, the editor named by `--editor` is not open, several are open and none was chosen, or Unreal closed while the building was prepared. The message names them with their ids. Nothing is sent and no report is written. |
| `quality_failed` | A check of the link's export failed and `--force` was not given. Nothing is sent. The report is written. |
| `engine_failed` | The editor ran the import and it failed. The message gives the editor's reason, for example that `Content/Plynth/<Name>` belongs to another Plynth project. |
| `no_library` | `--library` names a folder that is not a library with a materials catalog. Nothing is sent. |
| `in_use` | A build or an export of the project is running. |
| `bad_file` | `export-options.json` cannot be read. |
| `cancelled` | The send was stopped. |
| `bad_arguments` | `--screenshot` or `--swap-probe` without `--self-check`, or an unknown option. Exit 2. |

### link unreal sync

Updates the project the building is linked to, sending only what changed. It is the same run as `link unreal send` with the stored target and the parts stored with `link unreal set --send`, so it needs a first `send` (without one it is `not_found` and says so). Plynth keeps a fingerprint of every mesh, material and texture the last good send put in the editor, works out what is different now and tells the editor. The editor imports only those over the same asset paths, so references to them stay, and leaves the rest alone. A moved wall changes only the shell mesh of its floor, and a colour change only that material. When anything is unsure (no record, another Unreal project, a mesh the export gave no fingerprint for, or `--no-reuse`) everything is sent, so the result is always the same as a full send. A failed run keeps the last record, so the next sync still sends what that run was meant to.

```
plynth link unreal sync
plynth link unreal sync --no-reuse
```

It takes `--project`, `--editor`, `--force`, `--no-reuse`, `--library` and `--quiet`, as for `send`. It has no `--what`: use `link unreal set --send` to change what it delivers. The answer is the link report, with two keys that say what happened:

- `sync` has `everything` (`true` when there was nothing to compare with) and, for `meshes`, `materials` and `textures`, how many were `changed` and how many `unchanged`.
- `timing` has the milliseconds each phase took: `export_ms` (the whole export), `worker_ms` (the export steps, 0 when the last export was kept), `library_ms` (the shared library), `editor_ms` (the import inside Unreal) and `deliver_ms` (the whole delivery). After a send that showed the building before its furniture (see "link unreal send") it also has `building_ms`, the time from the start of the command until the building was in Unreal. It shows where a slow sync spends its time.

The same errors as `send` apply. `engine_not_found` is also given when the linked project is not open; unlike the sync after a build, a sync by hand never skips quietly.

### link unreal live

Shows the saved plan's furniture, light, paint, wall, door and window changes in the linked editor, without a build. It needs one good `link unreal send` of the whole building first, and the editor open with that project.

```
plynth link unreal live
```

```json
{"ok":true,"command":"link unreal live","result":{"link":"unreal","changed":1,"needs_build":false,"skipped":false,"message":"","ms":92.4}}
```

- What goes live: items moved, turned or removed, another copy of an item that was already sent, and light markers moved or removed. Each call compares the plan with the last full send, so it can be repeated, and undone changes go back too.
- Paint goes live too: another library material on the walls, floor or ceiling of a room, on the outside walls, or as a project default. The material must have been in an earlier send of this project with the same settings. When every surface that shares its material slot changes with it (all rooms of one type share a slot) it shows at once; paint of only some of them is handled like a changed wall. Glass and see-through materials and materials picked by variation wait for a build. A material the user put on the part in Unreal stays.
- Walls, doors and windows that were moved, added, resized or removed go live too. Plynth makes the floors round the change again and sends only the meshes that differ, so this takes longer than furniture, and the first time after a send the longest. It needs the library folder, from `--library` or the settings. It waits when the number of floors, their heights, the stairs, the roof, the site or the project's settings changed, when variation picks materials, when the export uses an atlas, trim sheets, baked wear, a split interior, rooms floor by floor (`--interior-floors`) or an exterior version, and when a part or material was not sent before. The warning says which. Doors and windows open in Play where they were at the last send until the next sync.
- New paint and changed walls show near the building only. The version seen from far away keeps the old look until the next sync, so `needs_build` stays true after them, and the warning says when that is all that is left.
- `changed` is how many parts changed in the editor. `needs_build` is true, with a `needs_build` warning, when the plan also holds changes that do not go live (floor heights, stairs, roofs, paint that has to wait, the far version, new assets, new lights, settings): run `plynth build` and `plynth link unreal sync`.
- `skipped` is true when nothing was done: no full send yet, or the editor is not open.
- The building is not saved in the editor; only material instances and meshes made for the change are, and the next send deletes those meshes. The next `link unreal sync` sets everything exactly.

### link unreal set

Changes the link's settings for the project. Only the options you give change. They are saved under `links.unreal` in `export-options.json` and never touch `plan.json` or `project.json`. The command follows the rules of the edit commands: it is refused with `locked` while the app has the project open without a session.

```
plynth link unreal set --pack-materials off
plynth link unreal set --send shell,openings
plynth link unreal set --kit on --gameplay on
plynth link unreal set --auto-sync off
plynth link unreal set --split-interior on --exterior-version on
plynth link unreal set --door-class /Game/Gameplay/BP_MyDoor --light-class none
plynth link unreal set --spatially-loaded on --hlod-layer /Game/Plynth/HLOD_Plynth_Buildings
plynth link unreal set --building-type "Corner shop"
```

| Option | Meaning |
|---|---|
| `--pack-materials on\|off` | On (the default): the materials and textures go to Unreal as ready material assets on the meshes. Off: meshes only, with their named material slots and no texture or material asset. |
| `--kit on\|off` | Send the building as a modular kit too. On unless the project turned it off. The same switch as `export kit`. |
| `--gameplay on\|off` | Send the gameplay data file. The same switch as `export gameplay`. |
| `--auto-sync on\|off` | On (the default): every good build syncs the linked project when its editor is open, sending only what changed. |
| `--live-sync on\|off` | On (the default): while the plan is edited in the app, furniture, light, paint, wall, door and window changes show in the linked editor, without a build. Off: nothing changes there while the plan is edited. It has no effect on `link unreal live`, which runs when you ask for it. |
| `--send <list>` | What `send`, `sync` and the sync after a build deliver: a comma separated list of `shell`, `openings` (doors and windows) and `props` (furniture and everything else). Default: all three. At least one name is needed; an unknown name is `bad_arguments`. The same three boxes as in the app's Send options. |
| `--split-interior on\|off` | Off by default. On: the rooms of the building are separate meshes, `SM_<Name>_<floor>_Inside`, so the engine can hide them while the player is outside. The same cut as `export --split-interior`. Saved as a shared export choice of the project (see "export options"), so plain exports use it too. In Unreal the inside is also put into `BP_<Name>_Interior`, with one interior copy for each placed copy of the building (see the `interior` entry of the send answer). |
| `--exterior-version on\|off` | Off by default. On: a send also makes `BP_<Name>_Exterior` next to `BP_<Name>`, the outside only version of the building for buildings the player never enters. It holds one mesh with every window closed by a back plane (slot `Window_Back`), the doors and windows and parts made for the outside, the footprint line and the front door marker, shares the kit pieces, materials and door and window Blueprints of the full building, and is never placed in the level. The full building is not changed. Switching it off removes the Blueprint and its mesh at the next send. Saved as a shared export choice of the project (see "export options"). |
| `--shell-only on\|off` | Off by default. On: every send makes nothing but the outside of the building, for buildings the player never enters. `BP_<Name>` itself becomes the shell, so the copies already placed in your levels show it where they stand, and the meshes, materials and textures of the inside are removed from the building's folder. The windows show pictures of the rooms and light up at night as with `--fake-interiors on`, which needs `--pack-materials on`. Collision stays on the outside, and the far version works as before. The modular kit, the gameplay data, the rooms apart and the outside only Blueprint are left out. Values you changed on a component that goes, such as the brightness of a lamp, are noted on the Blueprint and come back with it when you switch the choice off and send again; a change made on one placed copy only, or in `BP_<Name>_Interior`, does not come back. Live changes of walls, windows, doors, furniture and lights wait for the next build and sync. Saved as a shared export choice of the project (see "export options"). |
| `--sync on\|off` | The older form of `--auto-sync`, kept for one more release, with a `flag_renamed` warning. |
| `--grouped` | Unreal Engine keeps the building's groups as parts of one Blueprint, so this switch is refused with `invalid_value` for the Unreal link. |
| `--atlas on\|off` | Put the pictures of small fittings and props on shared atlas pages in every send, as `export --atlas` does. Off by default. Saved as a shared export choice of the project (`shared.atlas`, see "export options"), so plain exports use it too. |
| `--trim-sheets on\|off` | Put the pictures of trims on shared trim sheets in every send, as `export --trim-sheets` does. Off by default. Saved as `shared.trim_sheets`. |
| `--bake-wear on\|off` | Write the vertex colour layer `Plynth_Shape` in every send, as `export --bake-wear` does. Off by default. Saved as `shared.bake_wear`. With it on, the master material puts the variation's dirt in the real corners and its wear on the real edges. |
| `--tint <r,g,b>` | The colour every placed copy of the building is multiplied by, three numbers from 0 to 4; `1,1,1` (the default) changes nothing. With `--copy`, for that placed copy only. Saved as `links.unreal.variation`. |
| `--wear <0..1>` | Worn edges, from 0 (none, the default) to 1. With `--copy`, for that placed copy only. |
| `--dirt <0..1>` | Dirt in corners, from 0 (none, the default) to 1. With `--copy`, for that placed copy only. |
| `--random <0..1>` | How much each placed copy varies by where it stands in the level, from 0 (not at all, the default) to 1, so copies placed by hand or by PCG differ without any setting of their own. With `--copy`, for that placed copy only. |
| `--copy <label>` | The label of a placed copy in the open Unreal level that `--tint`, `--wear`, `--dirt` and `--random` change instead of the whole Blueprint. It starts from the defaults the first time. Saved under `links.unreal.copy_variations`; the next send or sync sets it on that copy while its level is open. Needs one of the four. |
| `--copy-clear <label>` | Forgets the variation of that placed copy; `not_found` when it has none. The copy keeps the values the last send gave it until you change them in Unreal. |
| `--far-glass <metres>\|on\|off` | From this distance on, window glass shows as a cheap opaque glass, and up close it stays see-through. `on` is 60 m and is the default, `off` keeps see-through glass at every distance. Saved as `links.unreal.far_glass_distance`, only when it is not 60, so a saved `0` is an off that stays off and a project without it gets 60 m. `link unreal status` shows `far_glass_distance` and `far_version`, the far version a send makes (change it with `budget far --enabled`). |
| `--fake-interiors on\|off` | The windows show pictures of rooms that move with the view instead of glass, for a building nobody enters. Off by default. The export renders the pictures; the real rooms are still sent. Saved as `links.unreal.fake_interiors`. |
| `--interiors-folder <folder>\|rooms` | Where the room pictures of `--fake-interiors` come from: a folder of PNG or JPEG pictures of your library (the first eight by name), or `rooms` (the default) for renders of the building's own largest rooms. A folder that does not exist is `not_found`, also at a send, as is one with no pictures in it. A picture that cannot be read is `bad_file` at the send. |

```json
{"ok":true,"command":"link unreal set","result":{"link":"unreal","settings":{"pack_materials":false,"grouped":null,"grouped_now":false,"kit":true,"gameplay":false,"sync_after_build":true,"auto_sync":true,"live_sync":true,"send":["shell","openings"],"split_interior":false,"exterior_version":false,"shell_only":false,"target":null}}}
```

`send` lists the parts that are on, `auto_sync` is the same value as `sync_after_build`. `atlas`, `trim_sheets`, `bake_wear`, `split_interior`, `exterior_version` and `shell_only` show the project's shared export choices; setting any of them adds a `note` that says so. With no option it is `bad_arguments`, and so is a value other than the ones listed. Either way nothing changes.
| `--door-class <path>\|none` | Your own door Blueprint, for example `/Game/Gameplay/BP_MyDoor`. It is placed in place of Plynth's door class at each door's hinge, and gets the same values when it has variables of those names: `LeafMesh`, `OpenAngle`, `Opening`, `RoomFront`, `RoomBack`. `none` (the default): Plynth's own `BP_PlynthDoor`. |
| `--window-class <path>\|none` | The same for windows. `none`: Plynth's own `BP_PlynthWindow`. |
| `--light-class <path>\|none` | Your own light Blueprint, placed in place of each light with `Intensity` (lumens, scaled to the level's sun like Plynth's lights), `LightColor`, `AttenuationRadius`, `CastShadows` and `Room` when it has those variables. `none`: Plynth's light components and the building's light switch. |
| `--spatially-loaded on\|off` | World Partition: on (the default), placed copies stream in and out with the grid. Off: always loaded. It only matters in a World Partition level. |
| `--hlod-layer <path>\|none` | World Partition: the HLOD layer that merges far copies into one cheap mesh, for example `/Game/Plynth/HLOD_Plynth_Buildings`. Plynth makes the layer when it is missing. `none` (the default): no layer. |
| `--building-type <text>\|none` | The kind of building, for example `House` or `"Corner shop"`: up to 40 letters, digits, spaces, `_` or `-`. It reaches Unreal as the actor tag `Type.Corner_shop`, next to the size, floor and style tags, so PCG rules and game code can pick buildings by it. `none` (the default): no type tag. |

```json
{"ok":true,"command":"link unreal set","result":{"link":"unreal","settings":{"pack_materials":false,"grouped":null,"grouped_now":false,"kit":true,"gameplay":false,"sync_after_build":true,"auto_sync":true,"live_sync":true,"send":["shell","openings"],"door_class":null,"window_class":null,"light_class":null,"spatially_loaded":true,"hlod_layer":null,"building_type":null,"target":null}}}
```

`send` lists the parts that are on, `auto_sync` is the same value as `sync_after_build`. The classes, the HLOD layer and the building type are `null` when Plynth's own is used or none is set. A class or layer path that does not start with `/` is `bad_arguments`. With no option it is `bad_arguments`, and so is a value other than the ones listed. Either way nothing changes.

#### Variation, far glass and fake interiors

These shape how the building looks in Unreal without a mesh or material of its own, and all are off until you set them, except far glass, which is on at 60 m.

- Variation: every placed copy of `BP_<Building>` shows the Blueprint's tint, wear and dirt, read by the one master material from each component's custom primitive data (six numbers: tint red, green, blue, wear, dirt, random). `--random` lets each copy differ by where it stands, which is how 500 copies placed by PCG stop looking the same. A copy you name with `--copy` gets its own values, kept in the level as that copy's settings; you can also change them by hand on any copy in Unreal, under Custom Primitive Data of its components.
- Far glass: on by default at 60 m. Each part of the building with glass gets a twin, `<name>_Far`, that shows from the distance on with an opaque, reflective glass in the mean colour of the rooms behind it and no shadow; the part itself stops at that distance, so the two never draw at once. The distance counts from the front of the glass, also on a tall or wide building. Only the glass slots of the twin change: every other slot keeps the part's own material, also on a library asset with many slots. Up close nothing changes. `--far-glass off` turns it off and keeps see-through glass at every distance. Together with the far version of the building (also on for Unreal sends) it took a test of 500 visible buildings from 36 to 53 frames a second.
- Fake interiors: the export renders a picture of each of the building's largest rooms (at most eight, seen from outside their long wall) into one atlas, `Textures/T_<Building>_Interiors.png`, with `<Building>_interiors.json` beside it. The windows show those rooms with depth that follows the view, each window cell picking a room of its own. A room less than 1.2 m across is not pictured, and a building with none that is larger keeps its glass, which `notes` says. Plynth takes the pictures itself, with the furniture, the lamps and the daylight of the building, at 1024 pixels for each room. That takes a while for a furnished building, and an unchanged building is not pictured again. With fake interiors on, far glass has nothing left to do for that building.

```
plynth link unreal set --tint 1,0.97,0.93 --wear 0.3 --dirt 0.4 --random 1
plynth link unreal set --copy My_Flat_3 --tint 0.85,0.9,1 --dirt 0.8
plynth link unreal set --far-glass 60
plynth link unreal set --fake-interiors on --interiors-folder D:/Library/Rooms
```

#### Many copies in one level: Nanite, distance versions and light distance

A city of 500 copies of three buildings showed that each copy cost about 145 draw calls, most of them the visibility test the engine runs for every ordinary mesh. A send now keeps that cost low without changing how a building looks up close:

- Every opaque or masked mesh uses Nanite, kit pieces, parts, door leaves and library items too, with all its triangles and a fallback built at full detail. Glass and other see-through meshes stay ordinary meshes.
- Meshes that do not use Nanite (glass, or every mesh with `--nanite off`) get two distance versions Unreal Engine makes at half and a quarter of their triangles, shown from a quarter and half of the screen down. The mesh itself is never changed. A mesh under 1000 triangles, a mesh that has distance versions of its own and a mesh the export sent versions for are left as they are.
- Components that show the same mesh with the same materials join into one instanced component.
- In a project without baked lighting (Unreal 5.8's own templates), the parts that never move are static, so Unreal keeps their shadows cached. Door and window leaves and lights stay movable. A project that allows baked lighting keeps everything movable, so nothing needs a lighting build.
- Small props in the rooms, up to 0.5 m on their longest side, cast no shadow. Walls, roofs, furniture and anything outside still do.
- Props without a cull distance of their own get the one of their size class: the project's cull budget when it is on, else 10 m up to 0.15 m, 25 m up to 0.5 m and 60 m up to 1.5 m. Bigger props are never culled.
- Every light fades out at the light distance, lights outside the rooms at twice that. A room light stays fully on until the windows glow on their own at night: up to the far glass twin's distance, or the far version's when it comes first, plus how far the light stands from the building's origin, and then fades over the same quarter of the light distance. With the defaults a room light of a small house fades from about 70 to 80 m instead of 30 to 40 m, and one of a tower farther out.
- Since 0.6.0 a building whose lights all fade out gets a component `NearLights` of Plynth's class `BPC_PlynthNearLights`. While the game runs it looks twice a second how far the first player's camera (or its `Watcher` actor) is from the building's origin, and beyond `FarDistance` it hides the building's Plynth lights in the game (Hidden in Game), which takes them out of the scene; within `NearDistance` they come back. `NearDistance` is the farthest any light could still show (its fade distance, plus its distance from the origin and its attenuation radius) plus 20 m, so the picture never changes; `FarDistance` is 5 m more. Both grow with `r.LightMaxDrawDistanceScale` above 1. `KeepNear` keeps the lights in the scene. In the editor it does nothing. With `--light-distance off` no building gets it, and a user's light class is left alone. The light switch still works, since it uses the lights' visibility.
- A building with a far version whose copies stream with World Partition and no HLOD layer goes into Plynth's own two step chain: `/Game/Plynth/Classes/HLOD_Plynth_Far` places each far version as it is up to the far layer's range (512 m by default), and its parent `HLOD_Plynth_Far1` draws one simplified mesh with baked textures for each 1 km cell, loaded up to 4 km and part of Lumen's far field. Interiors, props and lights stay out of both. The simplified mesh bakes the far version's glow times the night amount of `MPC_Plynth`. The far version carries its own window glow (see the night section of the user guide), so far cells light up at night too when the engine can bake the night into them. Name your own layer with `--hlod-layer` and Plynth leaves that layer and its parents exactly as they are. Build HLODs in the editor (Build, Build HLODs) to see the chain. Plynth changes no project setting; for Lumen's far field turn on hardware ray tracing and `r.LumenScene.FarField 1` in the project.

| Option | Meaning |
|---|---|
| `--nanite on\|off` | On (the default): every opaque or masked mesh uses Nanite as above. Off: no mesh uses Nanite. A quality target without Nanite (`mobile`) turns it off too. Saved as `links.unreal.nanite`, written only when off. |
| `--lods on\|off` | On (the default): meshes without Nanite get the distance versions above. Off: Plynth makes none and takes away the ones it made. Saved as `links.unreal.lods`, written only when off. |
| `--light-distance <metres>\|off` | The distance at which each light fades out, from above 0 to 10000 metres; 40 by default. `off` (saved as 0): lights never fade out. Saved as `links.unreal.light_distance`, written only when not 40. |

```
plynth link unreal set --nanite off
plynth link unreal set --lods on --light-distance 60
```

```json
{"ok":true,"command":"link unreal set","result":{"link":"unreal","settings":{"pack_materials":true,"kit":true,"nanite":false,"lods":true,"light_distance":40.0,"target":null}}}
```

The answers of `link unreal status` and `link unreal set` carry `nanite`, `lods` and `light_distance` among the settings. A send's notes say when a building's lights leave the scene far from the camera, for example "BP_House: its 8 lights leave the scene in the game while the camera is more than 124.5 m away.", and its check `near_lights` fails when a light could still show beyond that distance or the component holds other distances than planned, and warns when the class could not be made (the lights then stay in the scene). The send's check `nanite` says how many meshes use Nanite, for example "Nanite is on for 182 of 190 meshes; the other 8 have a see-through slot." Nanite needs shader model 6: a project whose Windows shaders are SM5 only (Project Settings, Platforms, Windows, D3D12 Targeted Shader Formats) draws the full detail fallback of every Nanite mesh instead, and the send says so in its notes. Unreal 5.8's own templates have SM6.

#### How bright lights are

Every Plynth light carries real lumens. By default a send scales them to the sun of the open level, or its moon at night, as the user guide's "How bright lights are" says. `--light-scale` sets a fixed scale instead:

| Option | Meaning |
|---|---|
| `--light-scale auto\|<number>` | `auto` (the default): the lights follow the level's sun, sun/2000 of their lumens below a 2000 lux sun, and moon/2.5 at night. A number above 0 and up to 100 multiplies the real lumens of every light, Plynth's own and your light class's `Intensity`, by day and by night, and the level's sun is not read. 1 keeps real lumens. Saved as `links.unreal.light_scale`, written only when it is a number. Anything else is refused with `bad_arguments`. |

```
plynth link unreal set --light-scale 0.005
plynth link unreal set --light-scale auto
```

#### Shadows and reach of lights

Virtual Shadow Maps draw at most 16 lights that cast shadows on one pixel; past that Unreal draws blocky shadow patches. So a send lets only a few lights cast shadows: in each room the main light (the strongest when there are several, the strongest task light when the room has none), at most `--shadows-per-room` of them; outside the rooms only main lights. Lights below 100 lumens never cast one, and accent lights are glow only (`budget light`). A light's own `--shadow` choice always wins, and a project light budget that is on (`budget lights --enabled on`) decides instead of the link.

Every light's reach stops at the far corner of its room. A light outside every room reaches at most 4 m and no further than 0.3 m past the nearest wall face in front of it (any wall face for a light that shines every way), so a garden or gate lamp lights a patch of the wall instead of the whole wall. A wall lamp outside every room (a wall marker or a lamp's point light within 0.4 m of a wall) becomes a spot light that shines away from its wall, tilted 30 degrees down. A user light class (`--light-class`) gets the same shadow choice as its `CastShadows` variable.

The send's check `light_budget` warns when more than 16 lights that cast shadows reach one place, from the assembly's `shadow_overlap`.

| Option | Meaning |
|---|---|
| `--shadows-per-room <n>` | 0 to 16. Default 1. Saved as `links.unreal.shadows_per_room`, written only when not 1. Anything else is `bad_arguments`. |
| `--light-shadows room\|all` | `all`: every real light casts shadows with no limit, as before 0.6.1. Default `room`. Saved as `links.unreal.light_shadows`, written only when `all`. |

```
plynth link unreal set --shadows-per-room 2
plynth link unreal set --light-shadows all
```

```json
{"ok":true,"command":"link unreal set","result":{"link":"unreal","settings":{"pack_materials":true,"kit":true,"shadows_per_room":2,"light_shadows":"room","target":null}}}
```

```json
{"ok":true,"command":"link unreal set","result":{"link":"unreal","settings":{"pack_materials":true,"kit":true,"light_scale":0.005,"target":null}}}
```

The answers of `link unreal status` and `link unreal set` carry `light_scale`: `"auto"` or the number. The job file gets `light_scale` only when it is a number. The send notes say the share of the real lumens the lights got, for example "The building's 14 lights give 0.5% of their real lumens, the light scale 0.005 the link sets; set it to auto to follow the level's sun or moon."

#### Doors and windows near the player

A city of 500 copies held about 30,500 door and window actors, one for each leaf and sash, and the editor needed about 14 GB for them. A send now shows every door leaf and window sash as a still mesh of the building, closed, and makes the real door and window actors only around the player:

- Each leaf is a still mesh component of the building's Blueprint, named `Static_<leaf>` and tagged `Plynth.StaticLeaf`, of the same kind as the real leaf, with the same mesh, materials, place, draw distance and shadows, so it looks the same.
- The real doors and windows, the same classes with the same values and tags as before, move into `BP_<Building>_Openings` (and `BP_<Building>_Interior_Openings` or `BP_<Building>_Exterior_Openings` for those Blueprints). It is never placed in the level.
- The building gets a child actor component `OpeningsHolder` and a component `Openings` of Plynth's class `BPC_PlynthNearOpenings` (since 0.6.0; buildings sent before used `BPC_PlynthOpenings`, which stays in the project, and the next send moves them to the new class). Twice a second it measures how far the player's pawn is from the building. When any door or window is within the radius, the holder makes the real doors and windows; each takes the place of its still leaf, which hides and loses its collision. 5 m beyond the radius, once every door and window is shut, they go again and each still leaf takes the place of its door; while one stands open they stay. The swap shows no change on screen.
- Since 0.6.0 a still leaf is a copy of the leaf without its glass, `<leaf>_Still` in the Openings folder, drawn with Nanite, and the leaf's panes are in the building's glass mesh, marked in its second UV map. While the real doors are there, `Openings` sets the custom primitive data `PlynthLeafGlass` (index 22) of the building's glass components (tagged `Plynth.LeafGlass`) to 1, which hides those panes, since the real leaves carry their own glass; it sets 0 when the still leaves show again. Interior windows (fake interiors) are made masked instead of opaque for this, so they hide the panes too and look the same. With `--openings always` the glass components hide the panes for good. The openings file gives each such leaf a `still` entry (mesh, hash, slots, triangles, collision); its version is 3 since 0.6.0, which adds the building's room ids under `rooms` (versions 1 and 2 are still read). A sash of glass alone, as a Plynth window's is, has no still copy: its entry says `"glass_only": true`, its panes in the building's glass are all that shows away from the player, and its still leaf is the sash's own mesh hidden for good (hidden in game, no shadow, distance field or HLOD, left out of the packed level), kept only for its collision, so a shut window still stops shots, traces and bodies. A building in the city then has one or two components without Nanite (its glass, and the glass of the rooms' side when the inside is split), plus their far glass twins beyond 60 m.
- A user's door or window class needs a static mesh component tagged `PlynthLeaf` that shows the leaf. A class without one stays a real actor everywhere, and the link report says so.

| Option | Meaning |
|---|---|
| `--openings near\|always` | near (the default): doors and windows are still meshes and become real actors only near the player, as above. always: every door and window is a real actor everywhere, as before 0.5.4. Saved as `links.unreal.openings`, written only when always. |
| `--openings-radius <metres>` | How near the player a door or window must be to become a real actor, from above 0 to 10000 metres; 30 by default. Saved as `links.unreal.openings_radius`, written only when not 30. |

```
plynth link unreal set --openings-radius 20
plynth link unreal set --openings always
```

```json
{"ok":true,"command":"link unreal set","result":{"link":"unreal","settings":{"pack_materials":true,"kit":true,"openings":"near","openings_radius":20.0,"target":null}}}
```

The answers of `link unreal status` and `link unreal set` carry `openings` and `openings_radius` among the settings. The send's check `near_openings` says how many doors and windows are still meshes, and fails when a still leaf, the holder Blueprint or the `Openings` component is missing.

#### Lighter small props, night windows and shared materials

- `--cheap-small-props on|off`: on (the default) keeps props up to 0.5 m out of Lumen's distance field lighting and gives props up to 0.15 m no collision. Off keeps both for every prop. Walls, floors, ceilings, roofs, stairs, railings, doors and windows are never changed. Saved as `links.unreal.cheap_small_props`, written only when off, and sent in the Unreal job as `cheap_small_props: false` only when off. `link unreal status` shows it as `settings.cheap_small_props`.
- `--merge-parts on|off`: on (the default) joins the small parts that never move into one mesh for each floor and the placed kit pieces into the shell's walls, floors and ceilings meshes (see the list below). Off keeps a component for each part and each placed kit piece, as before 0.6.0, for games that look up trims or kit pieces one by one; the look is the same either way. `link unreal status` shows `merge_parts` in the settings, and the Unreal job carries `merge_parts: false` only when off. Saved as `links.unreal.merge_parts`, written only when off.
- `--packed-level on|off`: on also sends the building as a packed level, `LV_<Building>_Packed`, a level of its still meshes (shell, parts, library props, still leaves), and `BPP_<Building>`, the Packed Level Actor made from it, in the building's folder. One copy is placed beside the building's. It is meant for static buildings nobody enters and has no lights, real doors or windows, splines or interior Blueprint. Default off. `link unreal status` shows `packed_level` in the settings; the send, sync and report answers carry `"packed": {"blueprint", "level"}` only when it was made. If the engine has no Python route for a Packed Level Actor, the send still succeeds: the notes and the `packed` check say so in one sentence and nothing is made. Turning it off takes the placed packed copies out and the next send deletes both assets. `link unreal remove` deletes them with the folder. Saved as `links.unreal.packed_level`, written only when on.
- `--interior-floors on|off`: on sends the inside of a building with 4 floors or more as one Blueprint for each floor, `BP_<Building>_Interior_<floor>`, or for a few floors when there are more than 20. It sets the inside apart like `--split-interior on`, without changing that choice. Stairs and their shafts stay in `BP_<Building>_Interior`; the outside, its glass and the lights stay in `BP_<Building>`. The rooms of a floor stop drawing at the distance the notes name, where its windows are closed by far glass or fake interiors; with `--far-glass off` and no fake interiors they draw at any distance. In a World Partition level the floors are always spatially loaded and on no data layer; the User Guide says how to set up a grid that loads them floor by floor. Live changes wait for a build and sync. Default off. `link unreal status` shows `interior_floors` in the settings. Saved as `links.unreal.interior_floors`, written only when on.

```
plynth link unreal set --cheap-small-props off
plynth link unreal set --merge-parts off
plynth link unreal set --packed-level on
plynth link unreal set --interior-floors on
```

Other changes to what a send makes, with no option to set:

- Furniture and other library assets use their simple collision for everything, like the building itself: a shot or a trace hits the box or the shapes the asset brought, not its triangles. This saves a lot of memory. A part with no collision shapes, such as the leaf of a library door, still answers traces with its triangles.
- Sending a building again saves its own level, `L_<Building>`, at the end when that level was open with no unsaved changes, so the next send can close it and free its memory. A level with changes of yours, and any other level, is never saved for you.
- One glass mesh for the whole building, `SM_<Building>_Glass`, and one more for the rooms' side, `SM_<Building>_Glass_Inside`, when the inside is split off, instead of one for each floor. Since 0.6.0 the glass of every part that never moves is in it too: Plynth-made windows, doors, railings and other parts, library assets the parts file places (the library mesh is the asset without its glass) and the kit pieces a send places when the kit replaces the walls. So parts, library meshes and placed kit pieces are opaque and draw with Nanite, and the building has one or two glass components instead of one for each piece with glass. The panes of the door leaves and window sashes that swing are in it too, marked in its second UV map `Plynth_Leaf`; the leaves themselves keep their glass for the real doors near the player (see the near openings above). Plain GLB exports keep the glass in each part.
- The shell of each floor is cut into walls, floors and ceilings: `SM_<Building>_<floor>_<Walls|Floors|Ceilings>`, with `_Inside`, `_Glass` or a number added where they apply (in the Blueprint `Shell_f1_Walls`, `Shell_f1_Floors`, `Shell_f1_Ceilings`; slabs go with floors, roofs with ceilings). The faces, UVs and materials are the same. Files written for other engines and the plain export are unchanged.
- Since 0.6.0 the small parts that never move are joined for each floor, unless `--merge-parts off`. Trims, bands, frames, surrounds, rails, guards, posts, rafters, beams, thresholds, slat screens, the still frames of Plynth doors and windows and every other Plynth-made part up to 4 m on its longest side become `SM_<Building>_Merged_<floor>`, with `_2`, `_3` when a floor has more than four materials, so every material keeps its own colour lane (see the shared colours below). Each floor's merged meshes are meshes of their own in the link bundle, so a change to one part builds only that floor's again. In the Blueprint each is one mesh component tagged `Plynth.Part` and `Part.Kind:merged`; every part keeps the simple collision it had on its own as `UCX_` meshes of the merged mesh. Props (items), stairs, gates, decals, lights, glowing parts, larger parts such as canopies, decks and site pieces, library assets you swapped in, and the door leaves and window sashes that open keep components of their own. With a kit that replaces the walls, the wall, corner, opening, floor and ceiling pieces it places join the `Walls`, `Floors` and `Ceilings` meshes of their floor with the materials each placement names, instead of one instanced component for each piece and set of materials; stairs stay placed kit pieces. The kit's report lists the joined pieces as `merged_pieces`. Plain GLB exports are unchanged.
- The send's notes name the walls thinner than 0.10 m, floor by floor, for example "Floor 1 has 3 walls thinner than 0.10 m (w4, w7, w9, thinnest 0.06 m): light may leak through them in Unreal Engine. Make them at least 0.10 m thick." A floor whose slab is thinner than 0.10 m gets its own sentence after that, for example "Floor 1 has a slab 0.06 m thick above it, thinner than 0.10 m: light may leak through it in Unreal Engine. Make it at least 0.10 m thick." Nothing is changed. The fix is `plynth wall set <id> --thickness 0.1` or `plynth select set --thickness 0.1 ...` for walls and `plynth floor set --floor <id> --slab-thickness 0.1` for a slab. The notes come back in the send answer and in `link unreal report` under `notes`.
- Since 0.6.0 no component is marked to skip the occlusion test: the settings 0.5.5 used (`treat_as_background_for_occlusion`, `use_as_occluder`) do not stop Unreal's occlusion queries, so the first send after updating puts them back to the engine's defaults. Each mesh without Nanite (glass, or a piece with a see-through slot) costs one hardware occlusion query each frame it is in view while the project keeps Unreal's default `r.HZBOcclusion 0`; Nanite meshes never do. In such a project the send's notes say, when the building has more than 8 of them (more than its glass meshes and their far twins give), how many of the building's mesh components draw without Nanite and that `r.HZBOcclusion=1` under `[SystemSettings]` in `Config/DefaultEngine.ini` tests them all in one pass instead, with the same picture. Plynth changes no project setting.
- Glass no longer draws a second time in the refraction pass. Plynth glass is flat, so the look stays the same.
- Far versions glow at night. `link unreal send` with a far version writes and imports a glow picture beside the far picture (`Name_Far_Glow.png`, imported as `T_Name_Far_Glow`) and the far material lights lit windows with `NightAmount`; no new option or report key, and none when the building has no glass.
- Windows light up at night. Interior windows (fake interiors) and the far glass pick a lit or dark room for each window from the copy and the window's place. Set the scalar `NightAmount` of the material parameter collection `/Game/Plynth/Classes/MPC_Plynth` (0 day, 1 night; `LitShare`, default 0.6, is the share of lit windows among glass with no room) from a level Blueprint, a sequence or a game. Since 0.6.0 a window with a room glows only while a light of its room is on (visible and brighter than 0), and a room without lights stays dark: the building's glass carries each pane's room index in its third UV map (`Plynth_Room`), the far glow picture in blue, and the glass components and the far version the lit rooms in custom primitive data `PlynthRoomKnown` (index 23, 1 when set), `PlynthRoomBits` (indices 24 to 27, bit (n - 1) % 24 of number (n - 1) // 24 for room n) and `PlynthRoomLamps` (index 28, the rooms with lights at the send); all of them are tagged `Plynth.RoomGlass`. The far version lights every window of a room and dims them together by the share of the rooms with lights that are lit, rather than room by room. The openings file (version 3) lists the room ids in index order under `rooms`. `NearLights` keeps them in step with the lights, every look near the camera and every 16th far from it, and has the calls `SetRoomLights(Room, On)`, `SetBuildingLights(On)`, `UpdateRooms` and `FindParts`. At 0 everything looks as in 0.5.4. A send with materials makes the collection when it is missing and never changes values you set in it.
- A building's material instance and its textures are made once in `/Game/Plynth/Shared/Materials` (`MI_<material>_<8 characters>`) and `/Game/Plynth/Shared/Textures` and used by every building that shows the material the same way. Far glass and kit versions follow the same rule. Library materials stay in `/Game/Plynth/Library`. `send` lists the shared instances and textures in its `assets` with their path; `remove` never lists or deletes them. An instance you changed in the editor stays and is listed as changed. Materials that use the building's own room pictures stay in the building's folder. The first send after updating moves each building's instances and textures to the shared folder once and removes the old copies, except an instance you changed.
- Materials that differ only in colour and roughness share one instance too: a slot of a component that stays out of the HLOD mesh shows `MI_<material>_Copy_<8 characters>`, whose `CopyLane` names a lane of the component's Custom Primitive Data (indices 6 to 21 after the six of the variation, four for each lane: colour red, green, blue and roughness) that holds the material's own colour and roughness, so it looks exactly as before. A material that shows the same content under another name, such as an equal trim sheet whose first trim has another name, uses the instance and textures already there. Not with `--packed-level on`, and not for far glass, interior windows, kit versions, library materials, an instance you changed or a slot that shows your own material. The send's notes say how many materials do so; the `looks` check says how many components carry them.

New checks in the send's `checks` list (after `--self-check`): `pieces` (how many props stay out of Lumen's distance fields and how many tiny props have no collision; a warning when the Unreal version lacks one of these settings, never a failure), `night` (`MPC_Plynth` is there with `NightAmount` and `LitShare` and every far glass and interior window material has its night switch on), `hlod` (pass when the chain is set, the job names its own layer or no layer is used; warning when the engine lacks a setting or a layer was changed in the editor; fail when a setting Plynth just made did not hold), `far_ranges` (since 0.6.1: fails when a part of the building still draws where the far version starts, when the far version or a far glass twin draws up close, when a part with glass still draws where its twin starts, or when the far version casts a shadow or has distance field lighting, Lumen or ray tracing on) and `packed` (the packed level and actor are there, or the reason they are not). The send notes also include one "HLOD chain:" line.

### link unreal unlink

Forgets the Unreal project the building is linked to, so later builds no longer update it. The assets and actors already in Unreal stay as they are. The next send links the building again. It follows the rules of the edit commands.

```
plynth link unreal unlink
```

```json
{"ok":true,"command":"link unreal unlink","result":{"link":"unreal","unlinked":true,"target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"},"settings":{"pack_materials":true,"grouped":null,"grouped_now":false,"kit":true,"gameplay":false,"sync_after_build":true,"auto_sync":true,"live_sync":true,"send":["shell","openings","props"],"split_interior":false,"exterior_version":false,"shell_only":false,"target":null}}}
{"ok":true,"command":"link unreal unlink","result":{"link":"unreal","unlinked":true,"target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"},"settings":{"pack_materials":true,"grouped":null,"grouped_now":false,"kit":true,"gameplay":false,"sync_after_build":true,"auto_sync":true,"live_sync":true,"send":["shell","openings","props"],"door_class":null,"window_class":null,"light_class":null,"spatially_loaded":true,"hlod_layer":null,"building_type":null,"target":null}}}
```

`unlinked` is false, and `target` is `null`, when the building was not linked.

### link unreal remove

Takes the building out of the level open in Unreal: every copy of `BP_<Name>` and any loose actors an older Plynth left there, in one undo step. The level is not saved, so it can still be undone in Unreal until it is saved. Then the building is unlinked, as with `unlink`, and `build\links\unreal\sent.json` is deleted, so the next send places the building again and sends everything. Nothing is built or exported, so it needs neither a build nor Blender.

With `--with-folder` it also deletes the building's own assets in `Content/Plynth/<Name>/` (its Blueprint, meshes, materials, textures, door and window Blueprints and starter level) and then each kit piece in `Content/Plynth/Kit/` that no other building uses. That cannot be undone, so `--with-folder` needs `--yes`. The shared library is never deleted, and neither is the open level, an asset in the folder that Plynth did not make, or anything another level or asset still uses: that is kept with everything it needs, and `used_elsewhere` lists the users with a `kept_in_use` warning.

```
plynth link unreal remove
plynth link unreal remove --with-folder --yes
plynth link unreal remove --editor 2f6d0b14-a1b2 --quiet
```

```json
{"ok":true,"command":"link unreal remove","result":{"format":"plynth-link-report","version":2,"link":"unreal","job_id":"link-0c1d2e3f","status":{"code":"ok","message":""},"started_at":"2026-12-10T10:42:07Z","elapsed_ms":2100,"skipped":false,"skipped_reason":"","target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"},"content_path":"/Game/Plynth/MyApartment","pack_materials":true,"grouped":false,"removed":true,"export":null,"assets":[],"actors":[{"label":"MyApartment","asset":"/Game/Plynth/MyApartment/BP_MyApartment","action":"removed"}],"user_slots":[],"screenshot":null,"report_file":"D:/Plans/MyApartment/build/links/unreal/link_report.json","log_file":"D:/Plans/MyApartment/build/links/unreal/editor.log"}}
```

The example is written by hand from the code and the tests. It was not run. With `--with-folder` each deleted asset is in `assets` with the action `removed`, and a kept one with `unchanged`.

| Code | When |
|---|---|
| `engine_not_found` | No Unreal editor with a project open answered, the editor named by `--editor` is not open, or another project is open than the linked one. Nothing is changed. |
| `engine_failed` | The editor could not remove the building. The message gives its reason. |
| `in_use` | A build or an export of the project is running. |
| `bad_arguments` | `--with-folder` without `--yes`, or `--screenshot` without `--self-check`. Exit 2. |

### link unreal clean

Cleans the shared folder of the project open in Unreal. Buildings share material instances and textures in `Content/Plynth/Shared`, and a send or a remove never deletes them, so ones nothing uses any more pile up. Without `--yes` the command only lists what would go and deletes nothing. With `--yes` it deletes it, which cannot be undone.

The editor's own reference lookup decides. An instance or texture is kept when anything outside the shared folder uses it (a building's Blueprint, a level, any other asset, or something the lookup could not answer for), and so is every shared asset a kept instance needs. Anything in the folder that Plynth did not make is left alone. No building is touched, the link is not changed, and `sent.json` stays. Nothing is built or exported, so it needs neither a build nor Blender. It is a link run like the others: it holds the project's build lock, so it is refused while a build, an export or a send of the project runs, and a sync never runs it. Use `--editor` when several editors are open.

`--yes` deletes what the editor finds unused when it runs, which can be more than an earlier list showed. `--only <paths>` (with `--yes`) limits the delete to the package paths a dry run listed, separated by commas: an asset that is not on the list stays, and so does one on the list that something uses by now. A front end should list, let the user confirm, and delete with `--only` and the same `--editor`. `--only` without `--yes`, or with no path, is `bad_arguments`.

```
plynth link unreal clean
plynth link unreal clean --yes
plynth link unreal clean --yes --only /Game/Plynth/Shared/Materials/MI_slate_1a2b3c4d,/Game/Plynth/Shared/Textures/T_slate_C_5f6a7b8c
plynth link unreal clean --editor 2f6d0b14-a1b2 --quiet
```

```json
{"ok":true,"command":"link unreal clean","result":{"format":"plynth-link-report","version":2,"link":"unreal","job_id":"link-5a6b7c8d","status":{"code":"ok","message":""},"started_at":"2026-12-12T09:15:31Z","elapsed_ms":1800,"skipped":false,"skipped_reason":"","target":{"project_name":"MyGame","project_root":"D:/Unreal/MyGame/","engine_version":"5.8.0"},"content_path":"/Game/Plynth/MyApartment","pack_materials":true,"grouped":false,"shared_clean":"dry_run","export":null,"assets":[{"path":"/Game/Plynth/Shared/Materials/MI_brick_0a1b2c3d","kind":"material_instance","action":"unchanged"},{"path":"/Game/Plynth/Shared/Materials/MI_slate_1a2b3c4d","kind":"material_instance","action":"would_remove"},{"path":"/Game/Plynth/Shared/Textures/T_slate_C_5f6a7b8c","kind":"texture","action":"would_remove"}],"actors":[],"user_slots":[],"screenshot":null,"report_file":"D:/Plans/MyApartment/build/links/unreal/link_report.json","log_file":"D:/Plans/MyApartment/build/links/unreal/editor.log"}}
```

The example is written by hand from the code and the tests. It was not run. `shared_clean` is `dry_run` or `done`. Each shared instance and texture is in `assets`: `would_remove` in the dry run, `removed` after `--yes`, `unchanged` when kept. The `content_path` is the building's folder, which this command does not touch. The report replaces the last link report of the project.

| Code | When |
|---|---|
| `engine_not_found` | No Unreal editor with a project open answered, or the editor named by `--editor` is not open. |
| `engine_failed` | The editor could not clean. The message gives its reason. |
| `in_use` | A build, an export or a send of the project is running. |

### link unreal report

Answers with the last link report of the project, read from `build\links\unreal\link_report.json`, in the shape of `link unreal send`. Of the export it keeps the outcome, the job id, the profile, the files, the textures and the log, not the checks. It is `not_found` when nothing has been sent yet, and `bad_file` when the file cannot be read. A sync that was skipped writes no report, so the last real one stays. It takes only `--project`.

```
plynth link unreal report
```

### render

Saves a picture of the last build as a PNG. It is drawn by Plynth's own real-time 3D view, the same scene as the app's 3D page, so it looks the way the 3D preview does. It never starts Blender, never builds and writes nothing but the picture. It only reads the project, so it works while the app has the project open and during an edit session. The app's Build menu entry "Save 3D picture..." does the same thing with the view, roofs and cut it shows.

```
plynth render
plynth render --view top --out renders/top.png
plynth render --size 1920x1080 --yaw 200 --pitch 35 --out renders/back.png
plynth render --floor f1 --view top
plynth render --no-roofs
plynth render --time 9 --out renders/morning.png
plynth render --sun-azimuth 120 --sun-elevation 35 --out renders/low-sun.png
plynth render --target f1:4.2,3,1.2 --distance 3 --yaw 30 --out renders/corner.png
plynth render --frame o2 --yaw 0 --out renders/front-door.png
plynth render --inside r1 --yaw 180 --out renders/living-room.png
plynth render --inside r1 --at 2.5,4 --eye-height 1.5 --fov 90
plynth render --isolate i4 --yaw 60
```

| Option | Meaning |
|---|---|
| `--out <file>` | The PNG to write. It must end in `.png`. A relative path is inside the project folder. It may not be inside the project's `plans`, `build`, `export` or `pack` folders. Default: `renders/three-quarter.png` or `renders/top.png`. |
| `--size <WxH>` | Width and height in pixels, 64 to 4096 each. Default: `1280x720`. |
| `--view <name>` | `three-quarter` (from the front right, yaw 45, pitch 25, the default) or `top` (straight down, yaw 0, pitch 89.9). |
| `--yaw <degrees>` | Turns the camera around the building, at least 0 and below 360. 0 looks from the front of the plan, 90 from the right. Default: the view's. |
| `--pitch <degrees>` | How far the camera looks down, 2 to 89.9. Default: the view's. |
| `--floor <id>` | Cuts the building at this floor: it and the floors below are shown, the floors above and this floor's roofs and slab are not. The id is looked up in the last build. |
| `--no-roofs` | Hides every roof. |
| `--floors <ids>` | Shows only these floors, a comma separated list such as `f1,f3`. Every other floor is left out of the picture with everything on it. It works with `--floor`, which still cuts above its floor. Not with `--hide-floor`. |
| `--hide-floor <ids>` | Leaves these floors out, a comma separated list such as `f1`. Not with `--floors`. At least one floor must stay. |
| `--time <hours>` | Lights this picture with the sun at this solar time, 0 up to below 24, using the project's latitude and north, with the sun switched on. The project is not changed. |
| `--sun-azimuth <degrees>` | Lights this picture with the sun at this azimuth from north, 0 up to below 360. Goes with `--sun-elevation`. |
| `--sun-elevation <degrees>` | The sun's height above the horizon for this picture, 2 to 90. Goes with `--sun-azimuth`. |
| `--target <floor>:<x>,<y>,<z>` | Looks at one point instead of the whole building: `x` and `y` on that floor's plan in metres, `z` above the floor's level. For example `f1:4.2,3,1.2`. The camera stands `--distance` away at `--yaw` and `--pitch`. |
| `--distance <metres>` | How far the camera stands from what it looks at, 0.3 to 1000. Goes with `--target`, `--frame` or `--isolate`. Default: 6 for a target, close enough to fill about two thirds of the picture for a frame. |
| `--frame <id>` | Looks at one item or opening of the last build (`i4`, `o2`) at `--yaw` and `--pitch`. |
| `--inside <room>` | Stands inside the room and looks around. `--yaw` turns the camera and `--pitch` tilts it below level, -60 to 60 (default 0). The floors above and the roofs stay, so the ceiling closes the view. |
| `--at <x>,<y>` | With `--inside`: where to stand, on the plan in metres and inside the room. Default: the point of the room farthest from its walls. |
| `--eye-height <metres>` | With `--inside`: the camera's height above the room's floor, above 0 and below the ceiling height. Default 1.6. |
| `--fov <degrees>` | The camera's field of view up and down, 10 to 120. Default 45, or 75 with `--inside`. |
| `--isolate <item>` | Shows only this item, with the walls and the floor faces of its floor. Framed like `--frame` unless `--target` or `--inside` is also given. |
| `--project <folder>` | The project. Default: the current folder. |

Without `--time` or the two sun options the picture uses the project's sun and sky (`lighting show`). `--time` cannot be combined with `--sun-azimuth` and `--sun-elevation`.

Without `--target`, `--frame`, `--inside` or `--isolate` the camera frames the whole building, or what is left of it after the cut, as tightly as the picture allows. Give at most one of `--target`, `--frame` and `--inside`. The camera options go with the build, not with `--plan`.

When a floor is left out with `--floors` or `--hide-floor`, the answer also has `hidden_floors`, the list of floor ids left out, in build order. Without one the field is not there. Neither option goes with `--plan`.

With a camera option the answer also has `camera`, `{"position": [x, y, z], "target": [x, y, z], "field_of_view": 75.0}` in build coordinates (null when the camera frames the whole building), and `show_only`, the list of objects drawn (empty for everything).

```json
{"ok":true,"command":"render","result":{"file":"D:/Plans/MyApartment/renders/three-quarter.png","width":1280,"height":720,"view":"three-quarter","yaw":45.0,"pitch":25.0,"floor":null,"roofs":true,"current":true}}
```

`current` is false when the plan or the project settings changed since the last build. The picture is still saved and shows the last build, and the answer has the warning `build_out_of_date`:

```json
{"ok":true,"command":"render","result":{"file":"D:/Plans/MyApartment/renders/top.png","width":1280,"height":720,"view":"top","yaw":0.0,"pitch":89.9,"floor":"f1","roofs":true,"current":false},"warnings":[{"code":"build_out_of_date","message":"The plan changed since the last build. The picture shows the last build."}]}
```

An existing picture is replaced only by a good new one. When a render fails or is stopped, the old file stays as it was.

| Code | When |
|---|---|
| `not_found` | The project has never been built ("Build the project first."), or the last build has no floor with the `--floor` id or in `--floors` or `--hide-floor`, no floor in `--target`, no item or opening with the `--frame` id, no room with the `--inside` id or no item with the `--isolate` id. |
| `in_use` | A build or an export of the project is running. Render when it ends. |
| `invalid_value` | The size, yaw, pitch, sun time, sun direction or output file is out of range, or the sun is below the horizon at the `--time`, or `--distance` or `--fov` is out of range, or `--distance` is given with nothing to look at, or more than one of `--target`, `--frame` and `--inside` is given, or the `--at` point is not in the room, or the eye height is not below the ceiling, or `--size` is not two whole numbers such as `1280x720`, or `--floors` and `--hide-floor` are both given, or every floor would be left out. |
| `bad_arguments` | `--view` is not `three-quarter` or `top`, or `--yaw`, `--pitch` or a sun option is not a number, `--sun-azimuth` or `--sun-elevation` is given without the other, or `--time` is given with them, or `--target` is not `<floor>:<x>,<y>,<z>`, or `--at` is not `<x>,<y>`, or `--at` or `--eye-height` is given without `--inside`, or a camera option, `--floors` or `--hide-floor` is given with `--plan`. Exit 2. |
| `cannot_write` | The picture or its folder could not be written. |
| `graphics_unavailable` | The 3D view cannot start on this machine. |
| `render_failed` | The 3D view gave no usable picture within the time limit of 60 seconds, or `--isolate` found none of the objects to show in the last build. |

A graphics driver that hangs cannot always be stopped from inside Plynth, so a script that renders unattended should set its own time limit around the command.

### render --plan

Saves a picture of one floor's plan with the marks drawn on top, so the result of `detect` and every edit can be checked against the drawing without the app. It needs no build and no graphics driver. It only reads the project, so it works while the app has the project open and during an edit session.

```
plynth render --plan
plynth render --plan --floor f2 --out renders/upstairs.png
plynth render --plan --size 1200 --grid
plynth render --plan --no-image
```

What the picture shows, in the colors of the plan view:

- The floor's plan image, dimmed so the marks stand out. It is drawn only once the plan has a scale, since the marks are in metres.
- Walls as signal blue bands of their real thickness. Each opening cuts its band, so the drawing shows through the gap.
- Doors with their leaf and swing arc, windows with two thin glass lines, plain openings with their two jambs.
- Points as blue dots, rooms filled light blue, stairs with their steps and climb arrow, item footprints with a tick on the front edge, and light markers as small rings.
- Labels with the ids the other commands take: `w3`, `o5` with its type, `i4` with its asset, `s1` with its stair type, and `r2` with its room type and floor area, such as `r2 bedroom` over `15.20 m2`. The top left label names the floor and the picture's pixels per metre. Point labels are left out where they would cover another label.

| Option | Meaning |
|---|---|
| `--plan` | Draws the plan picture instead of a picture of the build. |
| `--floor <id>` | The floor to draw. Default: the first floor. |
| `--out <file>` | The PNG to write, with the same rules as above. Default: `renders/plan-<floor>.png`. |
| `--size <pixels>` | One whole number: the pixels on the long side, 64 to 4096. The other side follows the plan's shape. Default: `2000`. |
| `--no-image` | Leaves the plan image out and draws the marks only. |
| `--no-labels` | Leaves the labels out. |
| `--grid` | Adds a 1 m grid, stronger every 5 m, and a scale bar in the bottom left corner. The grid steps up to 5 m or 25 m when 1 m lines would sit too close. |
| `--project <folder>` | The project. Default: the current folder. |

`--view`, `--yaw`, `--pitch`, `--no-roofs`, `--time`, `--sun-azimuth` and `--sun-elevation` belong to pictures of the build and are refused with `--plan`, and `--no-image`, `--no-labels` and `--grid` are refused without it.

```json
{"ok":true,"command":"render","result":{"file":"D:/Plans/MyApartment/renders/plan-f1.png","width":2000,"height":1412,"scale":181.818,"origin":{"x":-0.55,"y":-0.55},"floor":"f1","image":true,"labels":[{"id":"f1","kind":"floor","x":7,"y":7,"width":141,"height":43},{"id":"r2","kind":"room","x":1380,"y":690,"width":128,"height":43}]}}
```

`scale` is the picture's pixels per metre and `origin` is the plan position, in metres, of the top left pixel, so a plan position (x, y) is at pixel ((x - origin.x) * scale, (y - origin.y) * scale). `image` says whether the plan image is under the marks. `labels` lists every label with its id, its kind (`floor`, `room`, `wall`, `opening`, `stair`, `item`, `light` or `point`) and its box in pixels.

Warnings, with the picture still saved:

| Code | When |
|---|---|
| `no_scale` | The floor has a plan image but the plan has no scale yet, so the image is not drawn. Set it with `plynth scale set`. |
| `image_missing` | The floor's plan image could not be found or read. The marks are drawn on the plain sheet. |

| Code | When |
|---|---|
| `not_found` | The plan has no floor with the `--floor` id. |
| `invalid_value` | The size is not one whole number from 64 to 4096, or the output file breaks the rules above. |
| `bad_arguments` | An option of the other kind of picture was given. Exit 2. |
| `cannot_write` | The picture or its folder could not be written. |

### overlaps

Reads a built building and lists the faces of different parts that lie in one plane, face the same way and cover the same ground. Such faces flicker through each other when drawn (z-fighting) in the 3D view and in an engine.

```
plynth overlaps D:\Plans\MyApartment\build\building.glb
```

The answer has `triangles`, `overlapping_triangle_pairs`, `area` in square metres, `kinds` (the area for each pair of part kinds, largest first) and `pairs` (the largest pairs of parts with their area, height, whether the faces are flat, and `bounds`, the box the overlapping faces lie in as min x, y, z then max x, y, z). Library items and lights are left out, since an asset is its maker's own geometry.

### build report, build cancel, export cancel

`plynth build report` answers with the last build report, read from `build\build.json`, in the same shape as `build`. It reads only, so it works during a session and while the app has the project open. `not_found` when the project was never built. The warning `out_of_date` says the build was made by a Plynth before 0.7.0 and has no `building.glb`: build again before an export.

`plynth build cancel` and `plynth export cancel` stop a build or an export that runs on the project, started from the app or from another command. Both stop whichever of the two runs, because a build and an export never run at the same time. The running command then answers `cancelled`, and nothing it was making is kept.

```
plynth build cancel
```

```json
{"ok":true,"command":"build","result":{"requested":true}}
```

`requested` is false when nothing was running. It takes only `--project`.

### pack

Copies the library items the project uses into the project's `pack` folder, so the project can move to another machine and be unpacked into the library there. The project keeps pointing to its items by id, as it always does.

```
plynth pack
plynth pack --check
```

| Option | Meaning |
|---|---|
| `--check` | Say what the pack would hold, and write nothing. |
| `--library <folder>` | Default: the library in the settings. |
| `--project <folder>` | Default: the current folder. |

What goes into the pack:

| Item | In the pack |
|---|---|
| Assets and materials you imported yourself | Copied: `info.json`, the model, the preview model, the thumbnail and the textures and maps `info.json` lists. Nothing else in the item folder is copied. |
| Items with the license `unknown` | Copied, with the warning `license_unknown`. Check that you may share them. |
| Items from a store (BlenderKit, Fab, and any store an integration adds) | Only named: id, name, source and license. No file of them is copied. A material taken from a store asset with `materials from-asset` counts as a store item too. |
| Items with the license `royalty_free` or `personal_use` | Only named, reason `license`. |
| Items whose origin is not known, such as one indexed from a bare `asset.blend` | Only named, reason `unknown_origin`. |
| Custom opening shapes | Copied. |
| Generators | Only named, reason `script`. Scripts are never copied. |
| Items the library lacks or that are broken | Listed as missing, with the warning `item_missing`. The pack is still written and `complete` is false. |

The pack is made in a hidden folder and then swapped in, so a failed or stopped pack leaves the old one. Copies keep their file times, so the other library renders nothing again.

```json
{"ok":true,"command":"pack","result":{"folder":"D:/Plans/MyApartment/pack","checked_only":false,"complete":true,"bytes":5820412,"copied":1,"references":1,"missing":0,"room_types":[{"id":"gaming","name":"Gaming room"}],"entries":[{"kind":"asset","id":"sofa","name":"Sofa","state":"copied","license":"own_work","source":{"kind":"local_file","reference":"sofa.fbx","imported_at":"2026-11-20T10:00:00Z"},"files":["assets/sofa/asset.blend","assets/sofa/info.json"]},{"kind":"asset","id":"chair","name":"Chair","state":"reference","reason":"store","license":"royalty_free","source":{"kind":"blenderkit","reference":"https://www.blenderkit.com/get/abc","imported_at":"2026-11-20T10:00:00Z"},"files":[]}]}}
```

`pack\pack.json` holds the same entries, described by `schema/pack.schema.json`, with no absolute path. Share the project folder with its `pack` folder, but not `build` and `export`: they can hold store models and textures.

| Code | When |
|---|---|
| `unsaved_changes` | The app has unsaved changes in the project. Save first. |
| `no_library` | No library is set. |
| `not_a_project` | The folder holds no project. |
| `cannot_write` | The pack could not be written. The old pack is kept. |

### unpack

Copies the items of the project's pack into this machine's library and indexes them. It never overwrites an item and never downloads anything.

```
plynth unpack --check
plynth unpack
plynth unpack --keep-library
```

| Option | Meaning |
|---|---|
| `--check` | Say what unpack would do, and write nothing. |
| `--keep-library` | When the library has a different item with the same id, keep the library's item and go on. |
| `--library <folder>` | Default: the library in the settings. |
| `--project <folder>` | Default: the current folder. |

Each entry gets an `action`:

| Action | Meaning |
|---|---|
| `add` | It is copied into the library. |
| `present` | The library already has the same item: the same files, or for a named item the same source. |
| `conflict` | The library has a different item with this id. Without `--keep-library` nothing at all is written and the answer is `already_exists` naming the ids. |
| `needs_download` | A named item the library lacks. `command` is the command that gets it, and a `needs_download` warning repeats it. A store address is imported as it is, for example `plynth assets import "https://www.blenderkit.com/get/abc"`. A store file has to be downloaded again first; the command names its file and its importer, for example `plynth assets import "Table_pack.zip" --importer fab_zip`, run in the folder you downloaded it to. |
| `missing` | Neither the pack nor the library has it. |

```json
{"ok":true,"command":"unpack","result":{"added":1,"complete":false,"entries":[{"kind":"asset","id":"sofa","name":"Sofa","state":"copied","license":"own_work","source":{"kind":"local_file","reference":"sofa.fbx","imported_at":"2026-11-20T10:00:00Z"},"files":["assets/sofa/asset.blend","assets/sofa/info.json"],"action":"add"},{"kind":"asset","id":"chair","name":"Chair","state":"reference","reason":"store","license":"royalty_free","source":{"kind":"blenderkit","reference":"https://www.blenderkit.com/get/abc","imported_at":"2026-11-20T10:00:00Z"},"files":[],"action":"needs_download","command":"plynth assets import \"https://www.blenderkit.com/get/abc\""}],"checked_only":false},"warnings":[{"code":"needs_download","message":"Get chair on this machine: plynth assets import \"https://www.blenderkit.com/get/abc\""}]}
```

A pack comes from someone else, so unpack checks all of it before it writes anything: the format and version, every path (relative, inside its item's folder, no `..`, no drive or network path, no name Windows reserves, a known file type), no links, no file that is not listed, every listed file present, and each copied item's own `info.json` against `pack.json`, so a store item cannot be passed off as copied. Any of these gives `bad_file` and the library is unchanged. Unpack is all or nothing: when a step fails halfway, what it added is removed again. The custom room types of the pack are added when the library lacks them. Nothing from a pack is ever run.

### session begin

Starts an edit session. See the next section.

| Option | Meaning |
|---|---|
| `--tool <name>` | A name shown in the app while the session is active. 1 to 64 characters. Default: `plynth`. |

```
plynth session begin --tool my-script
```

```json
{"ok":true,"command":"session begin","result":{"state":"active","tool":"my-script","pid":4242,"started":"2026-11-21T10:00:00Z","last_activity":"2026-11-21T10:00:00Z","expires_at":"2026-11-21T10:05:00Z","already_active":false,"app_open":true,"app_modified":false}}
```

The project goes to the top of the recent list (`project recent`). Running it again while a session is active keeps `started`, refreshes `last_activity` and gives `already_active: true`. Times are UTC. `app_open` says whether the app has the project open. `app_modified` says whether the app has unsaved changes.

### session end

Ends the session and lets the app edit again.

```
plynth session end
```

```json
{"ok":true,"command":"session end","result":{"ended":true}}
```

`ended` is false when there was no active session. The command works in any state.

### session status

Reports the session without changing it. It does not count as activity, so a script can poll it.

```
plynth session status
```

```json
{"ok":true,"command":"session status","result":{"state":"none","tool":null,"pid":null,"started":null,"last_activity":null,"expires_at":null,"app_open":false,"app_modified":false}}
```

`state` is `none`, `active` or `expired`. The other fields are filled in when a session exists.

## Help pages, About and samples

### about

Shows the version, the licenses of Plynth and of its samples, the copyright line, where the third party notices and the license texts are, and the public sponsors this version thanks. The licenses folder is found beside the program, or where `PLYNTH_LICENSES` points.

```
plynth about
```

```json
{"ok":true,"command":"about","result":{"version":"0.0.1","copyright":"Copyright 2026 the Plynth authors (see AUTHORS)","source_license":"GPL-3.0-or-later","program_license":"GPL-3.0-only","sample_license":"CC0-1.0","notices_file":"D:/Plynth/licenses/THIRD_PARTY_NOTICES.md","license_files":["D:/Plynth/licenses/texts/CC0-1.0.txt"],"sponsors":[{"name":"Ada Lovelace","login":"ada","url":"https://github.com/ada"}],"sponsor_url":"https://github.com/sponsors/ManideepKadambari-Dev"}}
```

Without the licenses folder the answer is still ok, with `notices_file` null and a `not_found` warning. `sponsors` is empty when nobody was sponsoring when the version was made.

### docs list

Lists the help pages, the same Markdown files the app's Help window shows. The docs folder is found beside the program, or where `PLYNTH_DOCS` points. `found` is false for a page whose file is missing. `listed` is false for the setup page, which the Help list leaves out. `section` is `Using Plynth` or `For developers`, the group the Help contents shows the page in.

```
plynth docs list
```

```json
{"ok":true,"command":"docs list","result":{"folder":"D:/Plynth/docs","pages":[{"id":"getting-started","title":"Getting started","file":"GETTING_STARTED.md","listed":true,"section":"Using Plynth","found":true}]}}
```

### docs show

Prints one page as Markdown with its headings. Each heading has the anchor a link uses, made the way GitHub makes it.

```
plynth docs show getting-started
```

An unknown id or a missing file is `not_found`.

### docs search

Finds every word of a text in the help pages, ignoring case. Hits in a heading come first, then the others in page order. `--limit` caps the list (default 50).

```
plynth docs search stairs
plynth docs search "roof section" --limit 5
```

```json
{"ok":true,"command":"docs search","result":{"text":"stairs","count":1,"hits":[{"page":"user-guide","title":"User guide","heading":"Stairs","anchor":"stairs","snippet":"Stairs"}]}}
```

### samples list

Lists what comes in the `samples` folder beside the program (or where `PLYNTH_SAMPLES` points): the sample projects, models and materials, and their license, `cc0`.

```
plynth samples list
```

Each project has `id`, `name`, `description`, `folder`, `image` (the picture shown on the home screen) and `plan_image`: the plan image of its first floor that has one, as an absolute path, or `null` when the sample has no plan image.

### samples open

Copies a sample project into a new folder, so you can change it and the sample stays as it was. The copy goes into the projects folder of the settings, or into the folder `--to` names, under the sample's name: "Apartment", then "Apartment (2)". Only the project files and the plan images are copied, never build output. The copy also gets an `AGENTS.md`, see `agent-guide`.

```
plynth samples open apartment
plynth samples open house --to D:\Work
```

```json
{"ok":true,"command":"samples open","result":{"id":"apartment","project_folder":"D:/Work/Apartment"}}
```

The copy goes to the top of the recent list (`project recent`). An unknown sample is `not_found`. A `--to` folder inside the samples folder is `invalid_value`.

### agent-guide

Writes `AGENTS.md` into a project. The file holds the rules and the check loop for a tool that works on the project: what the folder holds, the session, the command order, checking before placing, the render loop and how to read errors. Many tools read a file of this name when they start in a folder. `project new` writes it for a new project. This command writes it into a project that has none, or refreshes it after an update of Plynth. The master copy is the file `docs/templates/project-agents.md` beside the program.

| Option | Meaning |
|---|---|
| `--project <folder>` | The project. Default: the current folder. |
| `--force` | Replace an `AGENTS.md` that is already there. Without it the file is kept as it was. |

```
plynth agent-guide
plynth agent-guide --project D:\Plans\MyApartment --force
```

```json
{"ok":true,"command":"agent-guide","result":{"file":"D:/Plans/MyApartment/AGENTS.md","agent_guide":"written"}}
```

`agent_guide` says `written`, or `kept` when an `AGENTS.md` was already there and `--force` was not given. A kept file is left as it was and the answer has an `already_exists` warning. A folder with no project is `not_a_project`. A missing master copy is `not_found`. The command changes nothing but `AGENTS.md`, so it needs no edit session.

### skill install

Writes the Plynth skill file into a skills folder, as `<folder>/plynth/SKILL.md`. The file is in the open Agent Skills format: a tool that reads skills from that folder learns how to start a Plynth project from a plan image in an empty folder, the command order, the safety rules and the render check loop. Once a project exists, its `AGENTS.md` takes over, see `agent-guide`. The app's Settings has a button that does the same. The master copy is the file `docs/templates/SKILL.md` beside the program; the installer also leaves a copy in the Plynth folder.

| Option | Meaning |
|---|---|
| `--out <folder>` | The skills folder. It must exist. The `plynth` folder inside it is made when needed. Required. |
| `--force` | Replace a `SKILL.md` that is already there, for example after an update of Plynth. |

```
plynth skill install --out D:\Tools\skills
plynth skill install --out D:\Tools\skills --force
```

```json
{"ok":true,"command":"skill install","result":{"file":"D:/Tools/skills/plynth/SKILL.md","skill":"written"}}
```

`skill` says `written`, or `kept` when a `SKILL.md` was already there and `--force` was not given. A kept file is left as it was and the answer has an `already_exists` warning. A skills folder that does not exist, or a file given as `--out`, is `not_found`. A missing master copy is `not_found`. A file that cannot be written is `cannot_write`. The command touches no project, so it needs no edit session.

### samples add

Adds the samples to the library: every sample model and material, imported with license `cc0`, and copies of the sample shapes and generators. An item the library has already is skipped and keeps its own license. The sample files are never changed. It runs Blender for the models and materials.

```
plynth samples add
plynth samples add --library D:\Library
```

```json
{"ok":true,"command":"samples add","result":{"added":[{"kind":"asset","id":"sofa"}],"skipped":[{"kind":"generator","id":"column.py"}],"failed":[]}}
```

An item that fails is listed under `failed` with its code and message, and the rest are still added. No Blender is `blender_not_found`.

## Machine settings, the library and the assets catalog

These commands are about your computer, not about one project. They never open a project, so they do not take `--project` and the edit lock never refuses them. They work while the app has a project open.

All of them read the machine settings file. `settings show` tells you where it is. By default it is `%APPDATA%\Plynth\settings.json`. Set the environment variable `PLYNTH_CONFIG_DIR` to a folder to use another settings file, which is how scripts and tests keep away from the real one. `PLYNTH_BLENDER` names a `blender.exe` (or the folder that holds it).

**Which Blender is used.** Plynth takes the first of these that is set: the `--blender <exe>` option, the `PLYNTH_BLENDER` variable (when not empty), the Blender saved in the settings, and last the search of the usual install places. A Blender you name with the option or the variable is the only one that is started. If it is missing or cannot be used, the command says so and stops. It does not fall back to another install. An empty path, `--blender ""`, also counts as given: a command that runs Blender answers `blender_not_found` before it does any work, and `doctor` and `library integrations` report Blender as missing and BlenderKit as `not_checked`.

Commands that use the library take `--library <folder>` to use another library than the one in the settings. Commands that run Blender (`assets import`, `assets inbox`, `assets rescan`, `assets thumbnail`, `materials import`, `materials inbox`, `materials thumbnail`, `library rescan`, `library integrations`, `build` and `doctor`) take `--blender <exe>` to use another Blender than the one the setup check chooses. Ids (`chair`, `living`) use lower case letters, digits and `_`, start with a letter, and are at most 64 characters. Tags use lower case letters, digits, `_` and `-`.

The examples below ran against a fresh library in `D:\Demo`, with the sample chair from `samples\models\chair`.

### doctor

Checks the machine: Blender, the library and projects folders, the graphics driver and the signed-in BlenderKit add-on. It only looks. It installs nothing, downloads nothing and changes no setting. The same check is the Setup check screen in the app, and [Setting up Plynth](SETUP.md) explains each item.

```
plynth doctor
plynth doctor --no-addons
plynth doctor --blender "C:\Program Files\Blender Foundation\Blender 5.2\blender.exe"
```

Options:

- `--no-addons`: skip the BlenderKit probe, so your saved preferences are not read. The BlenderKit item then says `not_checked`, and `probed` is false. This is faster. Blender is still started briefly with `--version` to read its version.
- `--blender <file>`: check this `blender.exe` and no other. It beats `PLYNTH_BLENDER` and the saved setting. Nothing is saved.

Without `--no-addons`, doctor starts Blender once in the background, which takes a few seconds. That run uses Blender's factory settings and a private folder of Plynth's, so it does not load your add-ons or touch your Blender folders. To tell you whether BlenderKit is on and has a sign-in, the check reads your saved Blender preferences file (`userpref.blend`) as plain data, and only reads it. When BlenderKit is on and that file holds no key, it may also read BlenderKit's `config\preferences.json`, only to see whether a sign in exists. It never starts an add-on, never changes or copies the file, and never shows the key. It only learns whether a key exists. If the preferences file cannot be understood (for example a Blender version Plynth does not know), the BlenderKit item says `not_checked`. The answer always has `ok` true and exit code 0, even when something is missing. A script reads `ready`, which is true when no required item is missing or too old.

```json
{"ok":true,"command":"doctor","result":{"ready":true,"first_run":false,"updated":true,"probed":false,"items":[{"id":"blender","name":"Blender","required":true,"state":"found","version":"5.2.0","path":"C:/Program Files/Blender Foundation/Blender 5.2/blender.exe","detail":"Blender 5.2.0 LTS (hash fbe6228777e7 built 2026-07-14 01:35:40) found.","action":"","link":"","affects":[]},{"id":"library_folder","name":"Library folder","required":true,"state":"found","version":null,"path":"D:/Demo/Library","detail":"The library is ready.","action":"","link":"","affects":[]},{"id":"graphics_driver","name":"Graphics driver","required":true,"state":"not_checked","version":null,"path":null,"detail":"Checked by the app when it starts the 3D preview.","action":"","link":"","affects":[]},{"id":"addon_blenderkit","name":"BlenderKit add-on","required":true,"state":"not_checked","version":null,"path":null,"detail":"Add-ons were not checked this time.","action":"","link":"https://www.blendkit.com/","affects":["importing assets from BlenderKit"]}],"blender_installs":[{"path":"C:/Program Files/Blender Foundation/Blender 5.2/blender.exe","version":"5.2.0","version_text":"Blender 5.2.0 LTS (hash fbe6228777e7 built 2026-07-14 01:35:40)","support":"supported","sources":["program_folder","registry"],"selected":true,"problem":null}]}}
```

The example is shortened. The real answer lists every item, in this order: `blender`, `blender_version`, `library_folder`, `projects_folder`, `graphics_driver`, then `addon_blenderkit`.

Each item has:

| Field | Meaning |
|---|---|
| `id`, `name` | Which item it is. |
| `required` | True when the item blocks importing, Build and Export until it is found. The library and projects folders, the graphics driver and `addon_blenderkit` are required. Blender and its version are not required, because a build and an export need no Blender; they matter for importing from BlenderKit and `.blend` files. BlenderKit not signed in is `missing` and blocks. |
| `state` | `found`, `missing`, `too_old`, `needs_attention` or `not_checked`. |
| `version`, `path` | What was found. `null` when unknown. |
| `detail` | One sentence on what was found. |
| `action` | One sentence on what to do. Empty when nothing is needed. |
| `link` | An official page, or an empty string. |
| `affects` | What stays switched off without it. |
| `offer_download` | Only on the `blender` item, and only when no usable Blender was found: `plynth blender get` can fetch the official portable Blender. Left out otherwise. |

`first_run` is true when no settings file exists yet. `updated` is true when the last passing setup check was made by another Plynth version. `blender_installs` lists every Blender found, newest first, with `support` (`supported`, `too_old` or `untested`) and where it was found. The shape is in `schema/setup-report.schema.json`.

### blender get

Gets the official portable Blender, the Windows zip from blender.org, for a computer that has no usable Blender. Without `--yes` it only says what it would download. It then downloads nothing and changes no setting.

```
plynth blender get
plynth blender get --yes
plynth blender get --yes --if-missing
```

Options:

- `--yes`: download it, check it, unpack it and choose it in the settings. Asking with `--yes` is the consent, so nothing more is asked.
- `--if-missing`: do nothing when a usable Blender is already found, the same way a build picks one (`PLYNTH_BLENDER`, the settings, then the search). The answer then has `state` `skipped`, and nothing is sent to blender.org.
- `--quiet`: write no progress lines.

The command reads blender.org's release folder for the Blender series Plynth is tested with and takes the newest Windows zip, with the SHA-256 checksum blender.org publishes beside it. Requests go only to `download.blender.org` over HTTPS. With `--yes` it downloads the zip, checks it against that checksum, unpacks it and runs the new Blender once to read its version. Then it saves it as the Blender in the settings, the same as `settings set --blender`. Each version gets its own folder in `Blender` inside the Plynth install folder, or in `%LOCALAPPDATA%\Plynth\Blender` for a copy that was not installed. A failed or stopped download keeps nothing. A version that was downloaded before is used as it is. Blender is never inside the Plynth installer. The installer's tick box runs `plynth blender get --yes --if-missing` after the install.

Progress lines go to standard error as `{"progress":{"stage","done","total","message"}}` with the stages `look` (only with `--if-missing`), `find`, `downloading`, `checking`, `unpacking`, `inspecting` and `select`. While downloading, `done` and `total` are bytes, and `total` is 0 when the size is not known.

```json
{"ok":true,"command":"blender get","result":{"state":"offer","version":"5.2.3","size":381234567,"source":"https://download.blender.org/release/Blender5.2/blender-5.2.3-windows-x64.zip","sha256":"a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f90","target":"<LocalAppData>/Plynth/Blender/blender-5.2.3-windows-x64","next":"plynth blender get --yes","note":"Nothing was downloaded. The command in next downloads this Blender from blender.org, checks it against blender.org's SHA-256 checksum, unpacks it into target and chooses it in the settings."}}
```

Without `--yes` the answer is the offer. `size` is the size of the zip in bytes, or `null` when blender.org does not list it. `target` is the folder it would be unpacked into. `next` is the command that goes on.

```json
{"ok":true,"command":"blender get","result":{"state":"installed","version":"5.2.3","path":"<LocalAppData>/Plynth/Blender/blender-5.2.3-windows-x64/blender.exe","folder":"<LocalAppData>/Plynth/Blender/blender-5.2.3-windows-x64","source":"https://download.blender.org/release/Blender5.2/blender-5.2.3-windows-x64.zip","sha256":"a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f90","reused":false,"selected":true}}
```

With `--yes` the answer says where the new Blender is. `reused` is true when that version was already downloaded, so nothing was sent for the zip. `selected` is true: it is now the Blender in the settings. When `PLYNTH_BLENDER` is set, the top level `warnings` has `blender_variable_set`, because commands use the Blender it names first. Clear the variable to use the new one.

```json
{"ok":true,"command":"blender get","result":{"state":"skipped","reason":"A usable Blender is already on this computer, so nothing was downloaded.","blender":{"path":"C:/Program Files/Blender Foundation/Blender 5.2/blender.exe","version":"5.2.0"}}}
```

With `--if-missing` and a usable Blender found, the answer names it and nothing else happens.

Refusals:

| Code | When |
|---|---|
| `network_failed` | blender.org could not be reached or gave a bad answer, its listing has no Windows zip or no checksum for it, or the download broke off. Nothing is kept. |
| `checksum_failed` | The zip did not match blender.org's SHA-256 checksum. It was deleted and not used. |
| `cancelled` | Ctrl+C stopped it. Nothing is kept. |
| `bad_file` | The zip holds a name that is not safe to unpack, or no `blender.exe`. Nothing is kept. |
| `cannot_write` | The folder could not be written, or the disk has too little free space. Plynth wants about four times the size of the zip free: the zip and the unpacked Blender. |
| `blender_failed` | The new Blender did not run, so it was removed. |

### settings show

Shows the machine settings and where the file is.

```
plynth settings show
```

```json
{"ok":true,"command":"settings show","result":{"file":"D:/Demo/config/settings.json","exists":true,"settings":{"library":"D:/Demo/Library","projects":"D:/Demo/Projects","blender":null,"keep_imported_zips":false,"triangle_warning":500000,"update_check":true,"setup_checked_version":null,"recent_projects":[],"side_panel":{"open":true,"width":0,"tab":"selection","folds":{}},"bottom_panel":{"open":false,"height":0,"tab":"problems"},"rail":{"pinned":false},"export_page":{"own_window":false},"windows":{},"interface_scale":100,"autosave_seconds":30}}}
```

`recent_projects` is the list `project recent` prints, with its own `path`, `name` and `last_opened`. `side_panel`, `bottom_panel`, `rail`, `export_page` and `windows` are where the app left its inspector, bottom panel, tool rail, Export page and its own windows; only the app changes them. `side_panel.tab` is `selection`, `project`, `floor` or `terminal`, and `side_panel.folds` lists the inspector sections you opened or closed. `bottom_panel.tab` is `problems` or `build_log` (a file from before the terminal moved to the side panel reads `terminal` as `problems`), and a `height` of 0 means the standard height. `rail.pinned` is true when the tool rail is kept open with its labels. `export_page.own_window` is true when the Export page opens in a window of its own. `interface_scale` is the size of everything in the app in percent and `autosave_seconds` is how often the open project is autosaved. `exists` is false until something has been saved, and the settings then show their defaults. `library`, `projects` and `blender` are `null` when not set. `blender` null means Plynth uses the newest supported Blender it finds.

### settings set

Changes one or more settings. Each option is checked before anything is saved. If one is refused, nothing is saved.

```
plynth settings set --projects D:\Demo\Projects
plynth settings set --keep-zips true --triangle-warning 800000
plynth settings set --blender none
```

Options (give at least one):

- `--library <folder|none>`: the library folder. It must already be a library, so run `library init` first. `none` clears it.
- `--projects <folder|none>`: where new projects go and where the built-in terminal starts. The folder must exist.
- `--blender <file|none>`: the `blender.exe` to use. It must run and be version 4.2 or newer. `none` goes back to the newest one found.
- `--keep-zips <true|false>`: keep a zip after its asset was imported instead of moving it to the Recycle Bin.
- `--update-check <true|false>`: whether the app looks for a newer Plynth when it starts. The default is true. The installer has a tick box that turns it off for the installing user; setup never turns it on, and an update leaves your choice alone. Asking by hand with `update --check` works either way.
- `--triangle-warning <n>`: imports with more triangles than this get the `high_polycount` warning.
- `--interface-scale <100|125|150>`: the size of everything in the app, in percent. The app applies it the next time it starts.
- `--autosave-seconds <n>`: how often the app autosaves the open project, from 10 to 600 seconds. The default is 30.

The answer is the same as `settings show`. The checks and their sentences are the ones the app's setup check and Settings use, so both refuse the same values:

| Code | When |
|---|---|
| `no_library` | "<folder> is not a Plynth library. Run plynth library init there, or pick another folder." |
| `not_found` | "The projects folder <folder> does not exist." |
| `blender_not_found` | "<file> is not a file.", or "<file> cannot be used: <why>" for a Blender that does not start, whose version cannot be read, or that is older than 4.2. |
| `invalid_value` | "The triangle warning must be at least 1.", "The interface scale must be 100, 125 or 150.", or "The autosave interval must be 10 to 600 seconds." |

There is no thumbnail engine setting any more. Thumbnails are always drawn with Eevee, and `--thumbnail-engine` is refused as an unknown option (`bad_arguments`). A settings file from an older Plynth that still has `thumbnail_engine` is read, and saved again as version 3 without it.

```json
{"ok":false,"command":"settings set","error":{"code":"blender_not_found","message":"C:/nope/blender.exe is not a file."}}
```

### update

Updates Plynth to the newest signed release, or only looks for one. It works only in a copy that was installed with `PlynthSetup.exe`.

```
plynth update
plynth update --check
plynth update --status
```

Options (`--check` and `--status` cannot be used together):

- `--check`: ask GitHub for the newest release and say what it found. When GitHub cannot be reached, the mirror's note of the newest release is used. Nothing is downloaded.
- `--status`: show what is known on this machine. It sends nothing.

Without an option the command checks, downloads the installer, verifies it and starts it. It then ends, because the installer must replace the program files and cannot do that while the command runs. The command itself is the consent, so it asks nothing. Progress lines go to standard error as `{"progress":{"stage","done","total","message"}}` with the stages `check`, `download` and `start`. A `download` line comes about once a second and also has `bytes_per_second`, `source` (`mirror` or `github`) and `host`, the server it comes from:

```json
{"progress":{"stage":"download","done":41943040,"total":84934656,"message":"Downloading Plynth 0.5.1 from the Cloudflare mirror (pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev)","bytes_per_second":13107200,"source":"mirror","host":"pub-caedf9e5942e4ab1a2b305de23b4a221.r2.dev"}}
```

The installer is downloaded from a Cloudflare mirror of the releases first and from GitHub when the mirror fails. A cut download goes on from where it stopped. A server that sends nothing for 15 seconds, or starts very slowly, is left for the other one, and a few attempts are made in all. Ctrl+C stops the download. Whatever server the installer comes from, its signature is checked last, before anything runs, and a file that fails is deleted. The installer shows its own progress window. The answer is printed before the installer starts.

A new terminal is needed afterwards to see the new version. The command does not open the app.

A check sends one request for the release list and then, for versions newer than this one, one for each signature file, newest first, until one verifies. Each signature file is asked of the mirror first and of GitHub when the mirror does not have it or its copy does not verify. When the release list cannot be read, one request goes to the mirror's `latest.json` instead. It sends no version, user, machine or project information. The setting `update_check` (see `settings set`) only controls the check the app makes by itself at start. A check or update asked for by hand always works.

Only a release whose installer signature verifies with the keys built into the program is offered. A release is never offered when it is older than the highest signed one this machine has seen.

```json
{"ok":true,"command":"update","result":{"state":"available","current":"0.1.0","latest":"0.2.0","early_preview":true,"release_url":"https://github.com/ManideepKadambari-Dev/plynth/releases/tag/v0.2.0"}}
```

```json
{"ok":true,"command":"update","result":{"state":"up_to_date","current":"0.1.0","latest":"0.1.0","early_preview":false,"release_url":null}}
```

`update --check` gives these two. `state` is `available` or `up_to_date`. `latest` equals `current` when nothing newer was found. `early_preview` is true for a release below 1.0, which Plynth calls an alpha. The field keeps its name. A release whose signature was bad is skipped and named in the top level `warnings`.

```json
{"ok":true,"command":"update","result":{"state":"started","from":"0.1.0","to":"0.2.0","log":"<LocalAppData>/Plynth/updates/update.log"}}
```

`update` gives this once the verified installer runs, or the `up_to_date` answer when there is nothing newer. `log` is the installer's log file.

```json
{"ok":true,"command":"update","result":{"install":"installed","version":"0.1.0","check_at_start":true,"last":null,"key_ids":["A1B2C3D4E5F60718"]}}
```

`update --status` gives this. `install` is `installed` or `not_installed`. `check_at_start` is true only for an installed copy with the setting on. `last` is `null`, or `{"result","from","to","log"}` where `result` is `succeeded` or `not_finished`. `not_finished` means an installer started and did not report success, so run the installer again. `key_ids` are the ids of the public keys built into the program.

Refusals:

| Code | When |
|---|---|
| `update_not_installed` | This copy was not installed: a build folder, a developer build, a stage or a copy of an installed folder. Nothing is sent, downloaded or started. `update --status` still answers. |
| `update_not_available` | This installed copy has no public key built in, so it cannot check a signature. |
| `update_blocked` | Something prevents the install, such as an active edit session, another Plynth window or command running from the install folder, or an installer that cannot leave the job it was started in. The message says what to close. Nothing is closed for you. |
| `update_in_progress` | An update is being installed. Any command answers this until it ends. |
| `signature_invalid` | The installer or its signature did not verify. Nothing was started. |
| `network_failed` | Neither GitHub nor the mirror could be reached, or the download failed on every attempt or was too large. Nothing was started. |

```json
{"ok":false,"command":"update","error":{"code":"update_not_installed","message":"This copy of Plynth was not installed, so it cannot update itself. Build it again from the source, or install Plynth with PlynthSetup.exe from the Releases page. https://github.com/ManideepKadambari-Dev/plynth/releases"}}
```

### library init

Makes a folder into a library: it creates the folders and the two catalog databases, and fills the lists of room types, categories and licenses. It never removes or changes anything already there, so it is safe to run on an existing library.

```
plynth library init D:\Demo\Library --use
```

Option: `--use` also saves the folder as the library in the settings.

```json
{"ok":true,"command":"library init","result":{"root":"D:/Demo/Library","free_bytes":440542654464,"assets":{"db":"D:/Demo/Library/assets/assets.db","items":0,"uncategorized":0,"inbox_waiting":0},"materials":{"db":"D:/Demo/Library/materials/materials.db","items":0},"shapes":[]}}
```

### library add-sample-shapes

Copies the sample opening shapes, such as `keyhole.shape.json`, into the library's `shapes` folder. `library init` already does this for a new library, so this command is for a library made before. A file that is already there is never replaced.

```
plynth library add-sample-shapes
plynth library add-sample-shapes --from D:\MyShapes
```

Options: `--library <folder>`, and `--from <folder>` for another folder of `.shape.json` files. The default is the `samples\shapes` folder next to the program.

```json
{"ok":true,"command":"library add-sample-shapes","result":{"folder":"D:/Demo/Library/shapes","copied":["keyhole.shape.json"],"skipped":[]}}
```

`copied` lists the files added and `skipped` the ones already there. A `--from` folder that does not exist is `not_found`. A shape added this way is listed by `opening shapes` the next time a command runs.

### library add-sample-materials

Imports the sample materials that ship with Plynth (`samples\materials`), with the same requests as the app's "Add the sample items": each material gets the license of the samples (`cc0`), and the sample files are kept. Materials the library already has keep their ids and license and are skipped. It runs Blender in the background.

```
plynth library add-sample-materials
```

```json
{"ok":true,"command":"library add-sample-materials","result":{"folder":"C:/Program Files/Plynth/samples/materials","added":["oak_planks","red_brick"],"skipped":["concrete"]}}
```

It takes `--library`, `--blender` and `--quiet`. `not_found` when the samples, or their `samples.json`, are not next to the program.

### library add-sample-generators

Copies the sample generators that come with Plynth into the library's `generators` folder, as Catalog > Add the sample generators does. Files that are already there are kept.

```
plynth library add-sample-generators
```

The answer lists `copied` and `skipped` file names. `--from <folder>` copies from another folder.

### library info

Describes the library: its folder, free space, how many assets it holds, and the custom opening shapes found in `shapes/`.

```
plynth library info
```

The answer has the same shape as `library init`. `uncategorized` counts assets with no category. `inbox_waiting` counts files waiting in the inbox. `shapes` lists the ids of custom opening shapes loaded from `Library\shapes\`.

Option: `--library <folder>`.

### library rescan

Rebuilds the asset index from the folders in `assets\items\`, then measures again every asset whose `asset.blend` changed. It is the same as `assets rescan` with the answer wrapped in `assets`. Add `--no-blender` to list the changed assets without starting Blender.

```
plynth library rescan --no-blender
```

```json
{"ok":true,"command":"library rescan","result":{"assets":{"added":4,"updated":0,"removed":0,"unchanged":0,"needs_refresh":[],"refreshed":[],"refresh_failed":[],"broken":[],"inbox_waiting":0}}}
```

That answer is from a library whose `assets.db` was deleted by hand: all four assets came back from their folders. The room types you added and the categories you made yourself are kept only in `assets.db`, so they went back to the built-in lists (plus any category an `info.json` names).

### library convert

Converts library assets to a cached GLB with its textures, once, so a build, an export and a send never open a `.blend`. The result is `asset.glb`, `asset-glb.json` and `textures\` in the asset's folder. The source file is never removed. Only `.blend` and `.usd` assets need Blender; `.fbx`, `.glb`, `.gltf` and `.obj` assets convert without it.

```
plynth library convert chair
plynth library convert --all
plynth library convert --all --quiet --library D:\Demo\Library
```

Options: an asset id, or `--all` for every asset that is missing or out of date (give one of the two, not both), `--library <folder>`, `--blender <exe>` and `--quiet`. Without `--quiet`, `--all` writes a progress line to standard error for each asset: `{"progress":{"stage":"convert","done":3,"total":40,"message":"Converted 3 of 40"}}`.

```json
{"ok":true,"command":"library convert","result":{"converted":38,"current":2,"failed":[],"steps":[{"step":"convert","ms":91340}]}}
```

For one asset the result has `asset`, `manifest` (the contents of `asset-glb.json`) and `steps`. With `--all`, an asset that fails is listed in `failed` with its `asset` and `message`, each also as a `convert_failed` warning, and the others are still converted. One asset that fails answers with the error itself, for example `blender_not_found` for a `.blend` asset when no Blender can be used.

### library cache clean

Removes the cached exports of library items that are gone or have changed, from `cache\` in the library. A send to a game engine makes one cached export for each library asset and material a building uses, and never removes one. This command is the only thing that does. A removed export is made again the next time a building needs it. An export is kept when it fits the settings of any engine link and the project's texture budget.

```
plynth library cache clean --dry-run
plynth library cache clean
```

Options: `--library <folder>`, `--project <folder>` (the project whose texture budget is used, default the project in the current folder) and `--dry-run` (say what would be removed and remove nothing).

The answer has `dry_run`, `removed` (the number of cached exports removed, or that would be), `kept`, `bytes` (their size) and `folders` (the removed folders).

### assets import

Imports a model file, a zip or a folder into the library. Blender runs in the background, cleans the model, saves it as `asset.blend`, measures it and renders a thumbnail. This takes a few seconds.

```
plynth assets import D:\Demo\in\chair.obj --category chair --tag oak
plynth assets import D:\Demo\in\chair.zip --name "Zip chair" --keep-original
plynth assets import D:\Demo\in\chair.obj --scale 0.01
```

Options:

- `<path>`: the file, zip or folder, or the address of a BlenderKit item (see "Store imports" below). Files ending `.blend`, `.fbx`, `.glb`, `.gltf`, `.obj`, `.usd`, `.usda`, `.usdc`, `.usdz` and `.zip` are read. A USD file is read with its own units and up axis, so one in centimetres with Y up arrives in metres, standing up. A folder must hold one model. `assets importers` lists the endings.
- `--id <id>`: the asset id. Default: made from the file name (`Red Chair (2).obj` becomes `red_chair_2`). Ids stay lower case ASCII: an accented Latin letter becomes its plain letter (`café` gives `cafe`), and a name with no Latin letters or digits at all (for example Japanese or Telugu) gets `asset_` and eight hex digits made from the name, so two such names get two different ids. The name keeps the original text. A taken default gets `_2`, `_3` and so on. An id you give that is taken is `already_exists`.
- `--name <text>`: the name. Default: made from the file name.
- `--category <id>`: a category. Repeat for several. An unknown one is `not_found`, and nothing is imported.
- `--tag <tag>`: a tag. Repeat for several.
- `--license <id>`: a license from `assets licenses`. It wins over any license an importer gives and over what the model's own files say. Default: the importer's license, otherwise the license the model's own files name when it is exactly one of the catalog (see "License and author from the source" below), otherwise `unknown`. See "Which license a Fab zip gets" below.
- `--scale <number>`: multiply the size of the model. Use it when the file has other units, for example `--scale 0.01` for a model drawn in centimetres.
- `--rotate <0|90|180|270>`: turn the model about the vertical axis. Use it when the front of the model does not face the way Plynth expects (see the user guide).
- `--rotate-x <0|90|180|270>`, `--rotate-y <0|90|180|270>`: turn the model about the X axis and then the Y axis, before `--rotate`. Use them for a model that lies on its back or its side, such as one made with Y up. Default: 0. `assets orient` does the same for an asset already in the library.
- `--bake-size <pixels>`: the width of a material map that Blender makes by baking, 0 or a power of two from 256 to 8192. Default: 0, which makes each baked map as large as the largest image the material reads (4K stays 4K, 8K stays 8K), and at least 2048 for a material with no image. Only a new import changes an item already in the library.
- `--no-surface-bake`: a material whose nodes use object or generated coordinates is normally baked over the model's own surface, so the maps look like the material did on the model. With this flag it is baked over the material's own UV square instead, which can look different and gives the warning `material_approximated`. A material that multiplies its colour by the model's vertex colours (a glTF `COLOR_0`) is drawn into the maps the same way, so with `--no-surface-bake` its warning says the colour layers were not drawn. The colour layers stay on the mesh in `asset.blend`, in `building.blend` and in the plain FBX of an export, behind the `Plynth_` layers; the GLB export leaves them out (they are in the base color map), and the Unreal Engine file leaves them out when any mesh carries a `Plynth_` layer, since Unreal reads only the first colour layer.
- `--normal <auto|opengl|directx>`: how the model's normal maps are read. `directx` flips the green channel of every normal map of the model. Use it when bumps look pushed in, which is common for an FBX made for Unreal. `opengl` leaves every map as it is. `auto`, the default, goes by each image's file name: `dx` or `directx` is flipped, `gl`, `ogl` or `opengl` is not. When the name says nothing and the material has a height map, the slopes of the height tell the convention. When nothing tells, the map is read as OpenGL, and an FBX, OBJ, `.blend` or zip gets one `normal_convention` warning for the whole model that names this option. A glTF or USD model gets none, because those formats are OpenGL by their own rules, and neither does a BlenderKit model. The maps Plynth keeps are always OpenGL, so `assets orient` and `assets thumbnail` never flip a map again. For a Fab zip the value replaces the importer's own `normal` option.
- `--allow-missing-images`: go on when an image a material uses cannot be found. The missing image's channel gets a neutral value (mid grey base color, a flat normal, the shader's own value for every other channel) and the warning `image_missing` names the image and the material. Without it the import stops, nothing is added to the library, and the error lists every missing image, so you can find the files and import again. A model is never left with pink surfaces. The app's **Import anyway** button does the same.
- `--keep-original`: keep a zip after the import. Without it, an imported zip goes to the Windows Recycle Bin. Files and folders you point at are never touched, only zips.
- `--keep-orientation`: never turn the model to its mounting face. The check still runs and its proposal is in the answer (see `assets mount`).
- `--importer <id>`: use this importer instead of the best match. `assets importers` lists the ids. An unknown id is `not_found`.
- `--option <key=value>`: an option for the importer. Repeat for several. A dotted key makes nested options, so `maps.*.base_color=<entry>` sets one texture. A value that is valid JSON is read as JSON (`max_texture_size=2048`, `formats=["gltf","fbx"]`), anything else is text. A value without `=` is `invalid_value`. Options you do not give come from the saved ones (see `library integration set`). A material name with a dot in it needs the JSON form (see "Fab zips" below).
- `--dry-run`: show the importer, its options and its plan, and import nothing. No Blender runs and the library does not change. See "Store imports" below.

```json
{"ok":true,"command":"assets import","result":{"asset":{"id":"chair","name":"Chair","categories":["chair"],"tags":["oak"],"license":"unknown","source":{"kind":"local_file","reference":"chair.obj","imported_at":"2026-11-21T16:40:56Z"},"size":{"width":0.45,"depth":0.5,"height":0.9},"triangles":72,"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/assets/items/chair/thumb.png","error":null},"folder":"D:/Demo/Library/assets/items/chair"},"importer":"local_file","thumbnail_failed":false,"original_removed":false}}
```

The `asset` is an asset entry (below). `importer` is the importer that was used. `thumbnail_failed` is true when the render failed: the asset is still imported, with `thumbnail.state` `failed` and the reason in `thumbnail.error`. `original_removed` is true when a zip was moved to the Recycle Bin. `orient_command` is only there with the warning `maybe_lying`: the command that stands the model up, `plynth assets orient <id> --x 90`. `source_notes` is only there when the model's own files say where it is from (next section). `mount` is what the mount check found (see `assets mount`), and `mount_preview` the picture of a proposed turn that was not made.

**License and author from the source.** Many models carry their own credit, and the import reads it:

- a glTF or GLB: the `asset` block of the file, its `copyright` and the `title`, `author`, `license` and `source` a model site such as Sketchfab writes into `asset.extras`
- a zip, or a folder you import as a folder: `license.txt`, `LICENSE`, `LICENSE.md` or `COPYING` (Sketchfab's `license.txt` with its `title`, `source`, `author`, `license type` and `requirements` lines is read line by line, any other license file is kept as it is, up to 2000 characters), then the `Author:`, `License:` and `Source:` lines of a `README`. Files up to two folders down are found
- a USD file: `copyright`, `license` and `author` in the custom data of its layer

A single model file is never given a folder to search, so a license that happens to lie beside it is not taken for its own. Fab zips and BlenderKit items keep the license their importer gives.

What was found is kept word for word in the asset's `info.json` and shown as `source_notes` in the answer and in `assets info`:

```json
"source_notes":{"title":"Old Crate","author":"Tessa Maker (https://models.example/tessa)","license_text":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)\nAuthor must be credited. Commercial use is allowed.","license_url":"http://creativecommons.org/licenses/by/4.0/","source_url":"https://models.example/3d-models/old-crate-0123abcd","file":"license.txt"}
```

Every key is optional: `title`, `author`, `license_text`, `license_url`, `source_url`, `copyright`, and `file`, the file that gave the license. The notes fill only what nothing else gave:

- The author, when the importer has none. Line breaks are taken out and a text over 120 characters is cut; the note keeps it whole.
- The license, when you gave no `--license` and the importer has none, and only when the text or its address is exactly a license of the catalog: `cc0` for CC0, CC0-1.0 and `creativecommons.org/publicdomain/zero`; `cc_by_4` for CC-BY-4.0, CC BY 4.0, "CC Attribution" and `creativecommons.org/licenses/by/4.0` (CC BY with no version number counts as 4.0); `royalty_free` for Sketchfab's "Standard" license and "Royalty free".
- Every other license stays `unknown`: CC BY-SA, BY-NC, BY-ND, BY-NC-SA and BY-NC-ND, CC BY before 4.0, "Editorial" and any other text. The catalog has no license that is exactly one of these, so Plynth does not guess. The text is still in `source_notes`, and you can set a license with `assets set <id> --license <id>`.

The license report of an export prints the notes of every asset the build used, so the credit a license such as CC BY asks for can be copied from it.

Problems with the model are warnings in the top level `warnings` list. The import still works. This one is from `--scale 0.01`:

```json
"warnings":[{"code":"scale_suspicious","message":"The largest side is 0.0090 m, which is very small. The file may use other units. Import with a scale (for example --scale 100)."}]
```

**Everything the source has is kept.** Cleanup reads each material of the model, whatever the source is (BlenderKit, Fab or Megascans, glTF, FBX, OBJ with its MTL, or a `.blend`), and keeps these channels as maps in `asset.blend`, at the size of the source: base color, normal, roughness, metallic, opacity, occlusion, and also glow (`emission`), `height`, `specular` and `specular_tint`, `transmission` (glass), `subsurface` and `subsurface_radius`, `sheen`, `sheen_tint` and `sheen_roughness`, and clear coat (`coat`, `coat_roughness` and `coat_normal`). A channel is listed only when the source sets it to something other than the plain default. The numbers that go with them (glow strength, depth of the height map, index of refraction, subsurface scale) are kept too. The build and the export carry them on to Blender's own material and to the engines. A piece that had no material gets one called `Default`, the plain grey surface Blender itself would show, so it looks as it did in the source.

**Sides and cut-outs.** A glTF or GLB file says more about a material than its pictures, and the import keeps it in the asset's `info.json`, in the material's entry of `material_maps`: `"two_sided": true` when the file calls the material double sided, and for a material with an opacity map `"alpha_mode"`, `"mask"` (cut out at the level `"alpha_cutoff"`, 0.5 when the file names none) or `"blend"` (faded). Each key is written only when the file says so. The build and the export carry them on: a double sided material shows both sides in the engine even when it is opaque, a `blend` one is see-through (translucent) and not cut out, and a `mask` one is cut at its own level. The opacity map of a `mask` material keeps the file's own alpha, so the engine cuts it exactly where the file says. Other formats have no word for this, so their materials are as before: a material with an opacity map is a cut-out that shows both sides, cut at 0.5. The export's materials file gives the level of every cut-out of an asset as `opacity_clip`, and the Unreal Engine link sets it on the material instance (Opacity Mask Clip Value).

**The model's own collision.** Convex collision shapes in the file (`UCX_` meshes, the box, sphere and capsule shapes `UBX_`, `USP_` and `UCP_`, and their older `MCD` names) never show as part of the model and are not counted in its size or triangles. They are kept in `asset.blend` as closed convex meshes in a collection named `<id>_collision` that is in no scene, and `info.json` says how many there are in `collision_hulls` (the key is left out when there are none; `plynth assets info` prints 0). The conversion copies them into `asset.glb`, and every place the asset is used takes them as its collision in place of the one Plynth makes, each as a convex shape of its own, placed and turned with the copy: the build, the exports and the library that the Unreal Engine link sends. A stair takes them when there are at least two. An asset converted before version 0.7.0 kept them only in `asset.blend`; it is converted again once, by the next build or `plynth library convert --all`. A `UCX_` shape must be closed and convex; when one is not, or the file holds a hollow triangle shape, all of them are left out, the warning says so, and the asset gets the collision Plynth makes. So does an asset shown without some of its parts.

**Deep normal maps.** A normal map with 16 bits a channel stays 16 bit in the library, also when a DirectX one has its green turned over, and every export copies the file as it is. Unreal Engine keeps normal maps in its two channel normal map format whatever the depth of the file, and makes that from the 16 bit values.

**Look check.** After the rebuild, Blender renders the model with its original materials and again with the rebuilt ones, with the camera and light of the thumbnail. When they differ clearly, the warning `look_changed` names the materials that differ and the import saves `compare.png` in the asset's folder, the original on the left and the result on the right. The app shows it with the **Compare** button in the Assets window. A model whose look matches has no such file. Anything the maps cannot carry exactly, for example anisotropy, thin film or volume, gives the warning `material_not_exact` with the names. Neither warning stops the import.

Cleanup warning codes: `high_polycount` (more triangles than the limit in the settings), `scale_suspicious` (largest side above 30 m or below 0.02 m), `missing_texture` (a texture file could not be found), `image_missing` (with `--allow-missing-images`: the image a neutral value stands in for), `material_not_exact` (something the maps cannot carry exactly), `normal_convention` (the model has normal maps whose names do not say OpenGL or DirectX: they were read as OpenGL, or flipped because the material's height map shows DirectX; the message says which, and `--normal directx` or `--normal opengl` decides it), `look_changed` (the rebuilt look differs from the original, see `compare.png`), `removed_objects` (cameras, lights or empties were removed, and the lower levels of detail of a file made for a game engine, such as `Chair_LOD1`, were left out: only the finest level is kept and Plynth makes its own for every export. The same warning says what became of the file's collision shapes, such as `UCX_Chair`: convex ones are kept as the asset's own collision, and when one of them cannot be used all are left out and Plynth makes the collision), `maybe_lying` (a flat panel 2 cm or more high and at most 4 percent of its shorter side (0.15 to 1.8 m) lies with its thin side up, as a picture lying on its back does; nothing is changed, and the message names the asset and the turn, `assets orient <id> --x 90`; it is left out when `--rotate-x` or `--rotate-y` was given), `unsupported_object`, `fbx_failed` (`asset.fbx`, which the app uses for the live 3D preview of the asset, could not be written; the asset itself is fine).

Refusals: an ending no importer reads is `invalid_value` and names the endings. Text that is neither a file nor a BlenderKit address is `invalid_value` too. A rotation that is not 0, 90, 180 or 270 is `invalid_value`, and so is a `--bake-size` that is not 0 or a power of two from 256 to 8192. A file that Blender cannot turn into a model is `blender_failed` with the reason. No Blender is `blender_not_found`. No library is `no_library`. Nothing is left in the library after a failed import.

```json
{"ok":false,"command":"assets import","error":{"code":"invalid_value","message":"The rotation must be 0, 90, 180 or 270 degrees."}}
```

### assets orient

Sets which side of an asset in the library is its front and which is its top, or turns it in quarter turns, for a model that lies on its back or its side or that faces the wrong way. Nothing is specific to one asset or one project: the sides are the six sides of the model as it is stored now. Blender runs the cleanup again on the asset's own `asset.blend` with these quarter turns, and the new `asset.blend`, `asset.fbx`, textures and thumbnail replace the old ones. The name, categories, tags, license and source stay. The size is measured again.

```
plynth assets orient chair --x 90
plynth assets orient sofa --x 90 --z 180 --update-items --project D:\Demo\Flat
plynth assets orient lamp --front left --top top
```

Options:

- `<id>`: the asset.
- `--x <0|90|180|270>`: turn about the X axis first. Default: 0.
- `--y <0|90|180|270>`: turn about the Y axis second. Default: 0.
- `--z <0|90|180|270>`: turn about the vertical axis third. Default: 0.
- `--front <side>`, `--top <side>`: the side of the model, as it is now, that must become its front, and the side that must become its top. A side is `top`, `bottom`, `front`, `back`, `left` or `right`. The top must be at a right angle to the front, so the same side and the opposite side are refused. Plynth works out the fewest quarter turns that do it. Give both, and no `--x`, `--y` or `--z`. When the model already faces that way, nothing is changed and the answer says `"turned":false`.
- `--update-items`: give every item of this asset in the project its new size, as one undo step. Without it, placed items keep their old size until you run `item swap <id> <asset>` for each. The project is the one `--project` names (the same rule as every project command).

Give `--front` and `--top`, or at least one turn. The model is saved again once (`asset.blend`, `asset.glb`, `asset.fbx`, thumbnail), and every project that uses the asset shows it the new way on its next build. A placed item keeps its own turn, tilt and size in its project, so one lamp can be mounted on another plane in each project. The answer holds the asset entry, the turns that were made, `turned`, `thumbnail_failed` and `items_updated`, the number of items that got a new size (0 without `--update-items`).

```json
{"ok":true,"command":"assets orient","result":{"asset":{"id":"sofa","name":"Sofa","categories":["sofa"],"tags":[],"license":"unknown","source":{"kind":"local_file","reference":"sofa.fbx","imported_at":"2026-11-21T16:40:56Z"},"size":{"width":2.0,"depth":0.9,"height":0.85},"triangles":800,"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/assets/items/sofa/thumb.png","error":null},"folder":"D:/Demo/Library/assets/items/sofa"},"turns":{"x":90,"y":0,"z":180},"thumbnail_failed":false,"items_updated":2}}
```

Refusals: a turn that is not 0, 90, 180 or 270 is `invalid_value`, and so is a side that is not one of the six or a top that is not at a right angle to the front. A missing turn, a `--front` without `--top` and `--front` with a turn are `bad_arguments`. An unknown asset is `not_found`. No Blender is `blender_not_found`. A failed run is `blender_failed` and the asset is left as it was.

An asset with a light (`assets set --light`) keeps it in step: the light's offset and facing turn with the model, so the bulb stays at the same place on it. A mount the import found (see `assets mount`) turns with it too.

### assets mount

Finds the face an asset is fixed by: the plate or canopy at the end of the cable or stem of a ceiling lamp, the flat back plate of a wall lamp, the base of a floor or table lamp. Models from a store keep the orientation of their source file, so a pendant can arrive with its ceiling rose at the bottom, or a wall light with its back plate facing the room. With `--apply` the asset is turned so the face is where Plynth fixes it: up for a ceiling item, at the back for a wall item, down for a standing one.

```
plynth assets mount lamp_rattan
plynth assets mount wall_light --kind wall --apply --update-items --project D:\Demo\Flat
```

Options:

- `<id>`: the asset.
- `--kind <ceiling|wall|stand>`: how the asset is fixed. Default: what an earlier check found, otherwise what its name, categories and tags say (`pendant`, `chandelier` or `ceiling` for a ceiling item, `sconce` or `wall light` for a wall item, `floor lamp` or `table lamp` for a standing one).
- `--apply`: turn the asset with the proposed quarter turns, as `assets orient` does.
- `--update-items`: with `--apply`, give every item of this asset in the project its new size, as one undo step.

The check uses plain geometry, no learning. For a ceiling item it looks along each axis for a long thin stem or cable with a plate or canopy at its far end, and takes the end that glows least. For a wall item the back is the largest flat face that does not glow. For a standing item the bottom is the largest flat face, away from the light. A model with no stem that glows is taken as a flush ceiling light fixed by the side away from its light.

The answer holds the asset entry, `mount`, `turned` and `items_updated`. `mount` has `kind`, `face` (where the mounting face is now: `top`, `bottom`, `back`, `front`, `left` or `right`, as seen from the asset's front, or null when nothing marks one), `confidence` from 0 to 1, `turns` (the quarter turns about X, then Y, then Z that put the face in place, all 0 when it is right), `applied` (the turns the import made itself), `reason` (one plain sentence), `needs_turn` (a turn is proposed and the check is at least 60 percent sure), `unsure` (a turn is proposed but the check is less sure than that) and `turn_command` (the command that makes the proposed turn, null when none is proposed). `mount_preview` is a picture of the asset turned as proposed when a turn is proposed and not made, otherwise null. With `--apply`, `turns` gives the turns that were made and `thumbnail_failed` says whether the new thumbnail failed. The result is kept in the asset's `info.json` as `mount`.

```json
{"ok":true,"command":"assets mount","result":{"asset":{"id":"lamp_rattan","name":"Rattan Pendant","categories":["lamp"],"tags":[],"license":"royalty_free","source":{"kind":"blenderkit","reference":"https://www.blenderkit.com/asset-gallery-detail/0c1d4a2e-1111-2222-3333-444455556666/","imported_at":"2026-12-14T16:09:33Z"},"size":{"width":0.7,"depth":0.7,"height":0.9},"triangles":48000,"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/assets/items/lamp_rattan/thumb.png","error":null},"folder":"D:/Demo/Library/assets/items/lamp_rattan"},"mount":{"kind":"ceiling","face":"bottom","confidence":0.82,"turns":[0,180,0],"applied":[0,0,0],"reason":"A thin stem or cable runs from the bottom to the body of the model.","needs_turn":true,"unsure":false,"turn_command":"plynth assets mount lamp_rattan --apply"},"turned":false,"mount_preview":"D:/Demo/Library/assets/items/lamp_rattan/mount_preview.png","items_updated":0}}
```

Refusals: a `--kind` that is not `ceiling`, `wall` or `stand` is `invalid_value`, and `--update-items` without `--apply` is `bad_arguments`. An unknown asset is `not_found`. No Blender is `blender_not_found`. A failed run is `blender_failed` and the asset is left as it was.

At import the same check runs on every model. When the words of the asset say how it is fixed (the store's category, such as BlenderKit's `ceiling-light`, then `--category`, `--tag` and the name) and the check is at least 60 percent sure, the import turns the model by itself and `mount.applied` says how. Otherwise nothing is turned: the answer's `mount` holds the proposal, `mount_preview` the picture of it, and the warning `mount_not_turned` names the command that turns it. A proposal the check is less than 60 percent sure of gives the warning `mount_unsure` instead, with the same command: look at the picture before turning it. `--keep-orientation` never turns, and neither does an import that gives `--rotate-x` or `--rotate-y`.

An item that hangs from the ceiling or on a wall gets the warning `wrong_mount` when its asset's mounting face was found elsewhere than its top (ceiling) or its back (wall) and the check was at least 60 percent sure of it.

### Store imports

`assets import` and `materials import` also take the address of a BlenderKit item, and Fab zips you downloaded yourself. Each is one more importer, so the answers look the same as for your own files, with `importer` set to `blenderkit` or `fab_zip`. The app does the same from its Sources window, and the user guide explains it for people.

#### BlenderKit addresses

```
plynth assets import https://www.blendkit.com/asset-gallery-detail/0c1d4a2e-1111-2222-3333-444455556666/
plynth materials import asset_base_id:0c1d4a2e-1111-2222-3333-444455556666
plynth assets import 0c1d4a2e-1111-2222-3333-444455556666 --dry-run
```

An address is an `https://` or `http://` address on BlenderKit's site, `www.blendkit.com` or `blendkit.com`, or on its old site, `www.blenderkit.com` or `blenderkit.com`. It can also be the text `asset_base_id:<id>` as the add-on's search box takes it, also with `asset_type:<type>` after it as the add-on copies it, or a bare id. The id is 8-4-4-4-12 hex digits. The address of the item's gallery page, `asset-gallery-detail/<id>/`, is the most reliable form. The fetch searches by base id; when it finds nothing the import fails with the sentence "BlenderKit found no item with this id. Copy the asset ID in BlenderKit inside Blender, or the address of the item's page, and try again." Spaces around the text are ignored. A bare id that is also the name of a file in the current folder is read as that file. These are refused as `invalid_value` before Blender starts: another site ("This is not a BlenderKit address."), a Get link, an address whose path starts with `get-blendkit/` or `get-blenderkit/`, because it holds a version id Plynth cannot look up ("This is a Get link, which holds a version id Plynth cannot look up. Paste the address of the item's page (blenderkit.com/asset-gallery-detail/...) or copy the asset ID in BlenderKit inside Blender."), an address with no id or with two different ids ("The address does not name one BlenderKit item. Copy it from the item's page."), and a copied type other than model or material ("Only models and materials can be imported from BlenderKit.").

Plynth never talks to BlenderKit itself. It starts Blender in the background, and the BlenderKit add-on you installed and signed in to downloads the item. This run uses your own Blender settings and the add-ons you have enabled, not the clean start the other Blender jobs use. Blender never opens a window for it, and there is no option for one. The cleanup that follows is the usual one, with a clean start. The add-on's own download folder is not changed, and Plynth never shows, logs or copies your key. The item's name and license come from the add-on, and the license is filled in where you gave none. The author is not saved yet.

`--dry-run` answers without starting Blender:

```json
{"ok":true,"command":"assets import","result":{"importer":"blenderkit","integration":"blenderkit","options":{"resolution":"2k","wait_seconds":600},"plan":{"file":null,"format":null,"source_kind":"blenderkit","reference":"https://www.blendkit.com/asset-gallery-detail/0c1d4a2e-1111-2222-3333-444455556666/","fetch":{"task":"blenderkit_fetch","kind":"model","params":{"asset_base_id":"0c1d4a2e-1111-2222-3333-444455556666","kind":"model","resolution":"2k","wait_seconds":600}},"details":{"asset_base_id":"0c1d4a2e-1111-2222-3333-444455556666"}}}}
```

The example is shortened to the keys that matter. `file` is null because the download brings it.

The options are `resolution` (`0.5k`, `1k`, `2k`, `4k`, `8k` or `original`, default `2k`) and `wait_seconds` (60 to 3600, default 600). Save them with `library integration set blenderkit`. A single import takes no options: `--option` on a BlenderKit address is `invalid_value`. An older saved `blender_window` value is read and ignored.

Refusals and failures:

- `invalid_value`: the address is not a BlenderKit address (sentences above).
- `blender_failed`: the download did not work, or the item is the other kind. The message gives the reason, and the work folder is kept for the log. Nothing is kept in the library.
- `blender_not_found`: no Blender.

The reasons in a `blender_failed` message:

- The item is the other kind: `assets import` says "This BlenderKit item is a material. Import it in the Materials window or with plynth materials import." and `materials import` says "This BlenderKit item is a model. Import it in the Assets window or with plynth assets import."
- The add-on is missing: "The BlenderKit add-on is not installed. Install it in Blender from Preferences, Get Extensions, and sign in." or "The BlenderKit add-on is installed but not enabled. Open Blender, go to Preferences, Add-ons and enable BlenderKit."
- Not signed in: "Sign in to BlenderKit inside Blender first: open Blender, go to Preferences, Add-ons, BlenderKit, and log in." When the add-on's saved settings file is damaged, Plynth leaves it exactly as it is and adds "The saved BlenderKit settings file could not be read and was left as it is." (or "... is not in the expected form and was left as it is."). Sign in inside Blender to fix it.
- The add-on delivered nothing: "The BlenderKit add-on did not deliver the item", then what the add-on said and "Check the item in BlenderKit inside Blender."
- Nothing arrived in time: "Nothing arrived from BlenderKit after 600 seconds" (the `wait_seconds` in use). Raise `wait_seconds` or check the item inside Blender.
- Another kind of item, for example an HDR: "This BlenderKit item is a hdr. Only models and materials can be imported." naming its kind.

Messages from the add-on name its version, because the add-on is not a published interface and an update can change how it behaves.

#### Fab zips

```
plynth assets import Chair.zip --dry-run
plynth assets import Chair.zip --option quality=high
plynth assets import Pack.zip --option model=Chair/Chair_Medium.fbx
plynth materials import Oak.zip --option max_texture_size=2048
plynth assets import One.zip --importer fab_zip
plynth assets import Chair.zip --option maps.Wood.base_color=Chair/Textures/Wood_BaseColor.png
```

Download the zip from fab.com in your browser first. Plynth reads the zip's file list without unpacking it, then picks one model and the textures that go with it. Blender unpacks only those files. A zip that looks like a Fab download (several versions of one model, a quality or LOD word in a name, or a folder named for a format) goes to `fab_zip` by itself. A plain zip with one model goes to `local_file`, and `--importer fab_zip` reads it as a Fab zip. For `materials import`, a zip of textures that come in several resolutions goes to `fab_zip`. Which way a zip went decides its license, see below.

How the model is picked: the first of `formats` that the zip has. Within it, the `quality` asked for, then the nearest other one (medium tries high, low, then raw). Then the lowest LOD, then the shortest name. Textures come from the folder next to the model, leaving out folders named for another quality or format. When they come in several resolutions, the largest up to `max_texture_size` is taken (the smallest when all are larger, the largest of all when it is `null`). Textures with no resolution in the name are always taken.

`--dry-run` shows the pick. `details.picked` is the model, `details.models` lists every readable model, and the answer also lists the textures taken and every entry left out with its reason:

```json
{"ok":true,"command":"assets import","result":{"importer":"fab_zip","integration":"fab","options":{"formats":["fbx","gltf","obj","blend"],"quality":"medium","max_texture_size":null,"normal":"auto","license":"royalty_free"},"plan":{"format":"fab","source_kind":"fab_zip","reference":"Chair.zip","default_name":"Chair","license":"unknown","original_is_zip":true,"details":{"picked":"Chair/FBX/Medium/Chair_LOD0.fbx","models":[{"entry":"Chair/FBX/Medium/Chair_LOD0.fbx","format":"fbx","quality":"medium","lod":0,"stem":"chair"}],"textures":[],"texture_resolution":null,"metadata":null,"skipped":[],"other_models":[],"unreadable":[],"previews":[]}}}}
```

The example is shortened. `plan.license` is the license the item gets. Here it is `unknown`, because the zip went to `fab_zip` by itself (see below).

The options of a Fab import. The first five can also be saved. The last two are for one import only, and saving them is `invalid_value`.

| Option | Meaning |
|---|---|
| `formats` | The model formats in order of preference: `fbx`, `gltf`, `obj`, `blend`. At least one, no repeats. Default: all four in that order. |
| `quality` | `low`, `medium`, `high` or `raw`. Default `medium`. |
| `max_texture_size` | The largest texture to take, 256 to 16384, or `null` for no limit. Default `null`. |
| `normal` | `auto`, `opengl` or `directx`. Default `auto`, which reads the file name and takes OpenGL when it says nothing. |
| `license` | The license id for zips you import as Fab by hand. Default `royalty_free`. A zip that only looks like a Fab download gets `unknown`. |
| `model` | The zip entry of the model to take. Needed for a pack that holds several models. |
| `maps` | A texture by hand: `maps.<material or *>.<channel>=<zip entry>`. The channels are `base_color`, `normal`, `roughness`, `metallic`, `opacity` and `occlusion`. It wins over the file names. |

**Which license a Fab zip gets.** A zip you name as Fab yourself gets the `license` option, `royalty_free` unless you saved another. You name it with `--importer fab_zip`, or with `--option license=<id>` for that import. A zip that goes to `fab_zip` by itself gets `unknown`, because Plynth only guessed that it comes from Fab. The saved `license` does not apply to it. The same holds for the inbox, and for a second try with `--option model=...` after the several models refusal. `--license <id>` wins in every case.

```
plynth assets import Chair.zip --importer fab_zip
plynth assets import Chair.zip --option license=cc0
```

**Textures by material.** `maps.*.<channel>` sets a texture for every material. `maps.Wood.<channel>` sets it for the material `Wood` only, and the other materials keep their own textures. A material's own pick wins over `*`. A name the model does not have is reported as a warning. Plynth cannot know a model's material names before Blender reads it: import once with `--keep-original`, then `plynth assets info <id>` lists them under `materials`.

A dotted key splits at every dot, so a material name with a dot in it, such as `Wood.001`, needs the JSON form of the option, the whole `maps` value at once:

```
plynth assets import Chair.zip --keep-original --option 'maps={"Wood.001":{"base_color":"Chair/Textures/Wood_BaseColor.png"}}'
```

In Windows PowerShell 5.1, write each `"` inside the single quotes as `\"`. PowerShell 7.3 and later pass them as they are.

Refusals, all `invalid_value`:

- A zip that holds several models: "This zip holds several models: Chair, Table, Lamp. Pick one with the option model." It names at most 10, then "and N more".
- "This zip holds no model Plynth can read (found: .uasset). Download the FBX or glTF version from Fab."
- "This zip holds other zip files. Unzip it and import the zip inside."
- "The zip has no model <entry>." for a `model` that is not a readable model of the zip.
- "The zip has no texture <entry>." for a `maps` entry that is not in the zip.
- "The zip holds <entry>, which cannot be unpacked safely." for an entry whose path leaves the folder, or an encrypted entry.
- "This zip holds no texture images." for `materials import`.
- A bad option, for example "Unknown Fab option: <key>." or "The option quality must be low, medium, high or raw."

After a good import the zip goes to the Recycle Bin unless you give `--keep-original` (`--keep` for materials). Keep it when you may import another model of the same zip or fix its textures later. Models are cleaned up with format `fab`, and the item's source says `fab_zip` with the zip's file name. Fab items are for your own use. Plynth never downloads from Fab.

### assets inbox

Imports everything waiting in the library's `assets\inbox\` folder. The app does this by itself while it runs. Use the command when the app is closed.

```
plynth assets inbox
```

```json
{"ok":true,"command":"assets inbox","result":{"imported":["office_chair"],"imported_details":[{"id":"office_chair","entry":"office_chair.fbx","thumbnail_failed":false,"warnings":[]}],"failed":[{"entry":"broken.obj","code":"blender_failed","message":"The file holds no model with geometry.\nThe work folder was kept for the log: D:/Demo/Library/assets/.staging/broken-2ce374cb"}],"remaining":0}}
```

The answer is ok even when some entries failed. An imported zip goes to the Recycle Bin, or to `inbox\done\` when `keep_imported_zips` is on (as it was for this run). Other imported files and folders move to `inbox\done\`. A failed entry moves to `inbox\failed\` together with a `<name>.error.txt` that holds the reason. `imported` lists the ids. `imported_details` has one record for each imported entry: `id`, `entry` (its name in the inbox), `thumbnail_failed` and its `warnings` (`code` and `message`), and the same warnings are in the answer's top level `warnings` with the id in front. An entry never stays in the inbox, so it is never imported twice. When the move out of the inbox fails (for example `done` is a file or the entry is locked), the import still counts, the warning `inbox_not_moved` says so, and Plynth writes `<name>.imported` beside the entry so the next run skips it. Delete that note and the entry by hand. `remaining` counts entries still waiting. A Fab zip from the inbox gets the license `unknown` (see "Which license a Fab zip gets").

### assets search

Searches the assets by words and filters. Every word must match the start of a name, id, tag or category, so `cha` finds "Chair" and "Armchair". Accents are ignored.

```
plynth assets search cha
plynth assets search --room gaming
plynth assets search --tag oak --tag wood --license cc0
plynth assets search --uncategorized --limit 20
```

Options:

- `<text>`: words to find. Optional.
- `--room <id>`: only assets in a category of this room type.
- `--category <id>`: only assets in this category.
- `--tag <tag>`: only assets with this tag. Repeat to require several.
- `--license <id>`: only assets with this license.
- `--uncategorized`: only assets with no category.
- `--limit <n>`: at most this many.

```json
{"ok":true,"command":"assets search","result":{"assets":[{"id":"chair","name":"Chair","categories":["chair"],"tags":["oak"],"license":"unknown","source":{"kind":"local_file","reference":"chair.obj","imported_at":"2026-11-21T16:40:56Z"},"size":{"width":0.45,"depth":0.5,"height":0.9},"triangles":72,"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/assets/items/chair/thumb.png","error":null},"folder":"D:/Demo/Library/assets/items/chair"}],"count":1}}
```

An unknown `--room` is `not_found`.

```json
{"ok":false,"command":"assets search","error":{"code":"not_found","message":"There is no room type nope."}}
```

#### The asset entry

Every asset in an answer has these fields:

| Field | Meaning |
|---|---|
| `id`, `name` | The id used by commands, and the name shown to people. |
| `categories` | Category ids. Empty means uncategorized. |
| `tags` | Sorted tags. |
| `license` | A license id. |
| `source` | `kind` (`local_file`), `reference` (the original file name) and `imported_at` (UTC). |
| `size` | `width` (X), `depth` (Y) and `height` (Z) in metres. |
| `measured` | True when the size is a real measurement. False for an asset that has not been measured yet, whose size is 0. Such an asset cannot be placed. `assets thumbnail` measures it again. |
| `triangles` | Triangle count. |
| `state` | `ready`, `needs_refresh` (the `.blend` changed and has not been measured again) or `broken` (see `problem`). |
| `problem` | Why the asset is broken, otherwise `null`. |
| `thumbnail` | `state` (`ok`, `failed` or `missing`), `file` (the picture, when `ok`) and `error`. |
| `folder` | The asset's folder. |

### assets list

The same as `assets search` without the words. It takes the same filters.

```
plynth assets list --category chair
```

### assets info

Shows one asset with more detail: the entry above plus the number of objects, the materials, the textures, the parts (one per mesh object, with the material names of its slots and its triangle count), the warnings from the last cleanup, the Blender version that cleaned it, and `source_notes`: what the model's own files said about its title, author, license and address, word for word, or `null` when they said nothing (see "License and author from the source" under `assets import`). `mount` is what the mount check found (see `assets mount`), or `null` for an asset that was never checked. `parts` is an empty list for an asset cleaned before parts were recorded; `assets rescan` lists it for a refresh.

```
plynth assets info chair_2
```

```json
{"ok":true,"command":"assets info","result":{"id":"chair_2","name":"Tiny chair","categories":[],"tags":["small"],"license":"own_work","source":{"kind":"local_file","reference":"chair.obj","imported_at":"2026-11-21T16:40:58Z"},"size":{"width":0.0045,"depth":0.005,"height":0.009},"triangles":72,"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/assets/items/chair_2/thumb.png","error":null},"folder":"D:/Demo/Library/assets/items/chair_2","objects":6,"materials":["Fabric","Wood"],"textures":["textures/chair_wood.png"],"parts":[{"name":"chair_seat","materials":["Fabric"],"triangles":36},{"name":"chair_legs","materials":["Wood"],"triangles":36}],"collision_hulls":0,"warnings":[{"code":"scale_suspicious","message":"The largest side is 0.0090 m, which is very small. The file may use other units. Import with a scale (for example --scale 100)."}],"blender_version":"5.2.0"}}
```

An unknown id is `not_found`.

### assets set

Changes the name, categories, tags or license of an asset. Give at least one option. The change is written to the asset's `info.json` first and then to the index.

```
plynth assets set chair_2 --name "Tiny chair" --license own_work --add-tag small
plynth assets set chair --categories chair,desk --tags ""
plynth assets set chair --author "A. Maker"
```

Options:

- `--name <text>`: a new name.
- `--categories <a,b>`: replace the categories. An empty string clears them.
- `--add-category <id>`, `--remove-category <id>`: change one category. Repeatable.
- `--tags <a,b>`: replace the tags. An empty string clears them.
- `--add-tag <tag>`, `--remove-tag <tag>`: change one tag. Repeatable.
- `--license <id>`: a license id.

The answer is the asset entry. An unknown category or license is `not_found` and nothing changes.

### assets light

Shows, sets or removes the real lights a lamp asset carries and the glow of its materials. With no option it shows them: `light` is the first light (`null` when there is none), `lights` lists every light, `glows` lists each material that glows with its colour and strength, and `measured` says whether the asset's pieces were measured (see below). Options change the lights that are there, or start from one light with the defaults. The lights are stored in the asset's `info.json` and `assets info` shows them.

| Option | Meaning |
|---|---|
| `--type point\|spot\|rect` | The kind of light. Default point. |
| `--colour <r,g,b>` | Red, green and blue from 0 to 1. Default 1,0.9,0.8. |
| `--power <watts>` | LED watts, 0 to 100000, about 100 lumens each like light strips and ceiling fixtures (10 W is 1000 lm). Default 10. Without `--light` it is what the asset gives in all, shared by its lights as they share it now. |
| `--angle <degrees>` | Spot: the full cone, above 0 up to 180. Default 60. |
| `--size <w,h>` | Rect: width and height in metres. Default 0.2,0.2. |
| `--offset <x,y,z>` | Where the bulb is from the asset's pivot (bottom centre), in metres in the asset's own frame: x right, y back, z up. Default 0,0,0.5. With several lights, give `--light` too. |
| `--facing <x,y,z>` | The way a spot or rect shines, and the way a tube runs, in the same frame. Default 0,0,-1 (down). |
| `--radius <metres>` | Point and spot: the bulb's radius, 0 to 10, for soft shadows and highlights of the right size. Default 0, a light from a point. |
| `--length <metres>` | Point: the length of a tube along `--facing`, 0 to 100. Default 0. |
| `--bulb-slot <material>` | A material of the asset that glows with the light: the bulb, tube or diffuser. Repeatable. It must be one of the asset's materials (`assets info`). |
| `--clear-bulb-slots` | Nothing of the asset glows with the light. |
| `--at-bulbs` | Put a light inside each measured piece of the bulb slots, shaped by it (see below). New bulb slots do this too unless `--offset` is given. |
| `--light <n>` | Change only light n, counted from 1. Without it the options change every light. |
| `--add-light` | Add a light with the defaults and the other options. |
| `--remove-light <n>` | Remove light n. |
| `--glow-slot <material>` | A material whose glow the next options set. Repeatable. |
| `--glow-colour <r,g,b>` | The glow colour of the `--glow-slot` materials. Default: the colour of their light. |
| `--glow-strength <nits>` | The glow of the `--glow-slot` materials in nits (candela per square metre), 0 to 10000000. 0 turns the glow off. Default: their light's lumens over pi times their area. |
| `--glow-auto` | Let the `--glow-slot` materials, or every material when none is named, glow as their lights do again. |
| `--ies <profile>\|none` | The IES profile that shapes the light in Unreal (`ies list`). |
| `--ies-brightness on\|off` | `on` takes the brightness from the IES profile instead of `--power`. |
| `--none` | Remove every light and glow. Not with the other options. |

```
plynth assets light desk_lamp --type spot --power 12 --angle 50 --offset 0,0,0.4 --bulb-slot Bulb
plynth assets light triple_pendant --power 30 --bulb-slot Bulb
plynth assets light car --light 3 --colour 1,0,0 --glow-slot TailLens --glow-colour 1,0,0
```

**Lights at the bulbs.** At import, and when `assets thumbnail` measures an asset again, Blender measures the separate pieces of each material: touching islands count as one piece, so a bulb's glass and its filament are one. Naming bulb slots without `--offset` then puts one light inside each piece of those slots, the power shared evenly: a three bulb pendant gets three lights. Each light takes its shape from its piece: a rounded bulb gives a point light with the bulb's radius, a long thin part a point light with the tube's length along it, and a flat panel a rect light of its size shining out of its flat side. `--type` keeps the type you give and only the size and place follow the piece. An asset imported before 0.6.1 has no measured pieces: the light stays at its offset with the warning `not_measured`; run `assets thumbnail <id>` and then `assets light <id> --at-bulbs`.

**Glow.** Each bulb slot glows with the colour of its light, as bright as the light's lumens over pi times the slot's measured area (a bulb of 3 cm radius when it was not measured), the brightness of a surface that gives out that light. `--glow-slot` with `--glow-colour` or `--glow-strength` sets a glow of its own, independent of the light, for example red tail lights beside white headlights, or a screen that glows without a light.

Every item of that asset then gets its lights at their bulbs, turned and tilted with the item, in the build, the 3D view, renders and the Unreal link (as point, spot or rect lights that move with the building, with the bulb's radius and a tube's length as the light's source radius, soft source radius and source length). The glowing materials glow in the 3D view, renders and exports, and in Unreal on the library mesh itself, through the master material's `UseEmissive` switch, scaled with the light scale of the level as the lights are. A light marker swapped for a lamp asset (`light set --asset`) gives the asset's own lights in place of its own point light. An unknown asset is `not_found`, as is a `--light` or `--remove-light` number the asset does not have; a bad value is `invalid_value`.

### assets remove

Deletes an asset and its whole folder. It cannot be undone, so `--yes` is required.

```
plynth assets remove chair_2 --yes
```

```json
{"ok":true,"command":"assets remove","result":{"removed":"chair_2"}}
```

Without `--yes` the answer is `bad_arguments` and nothing is deleted:

```json
{"ok":false,"command":"assets remove","error":{"code":"bad_arguments","message":"Removing an asset deletes its folder and cannot be undone. Add --yes to confirm."}}
```

### assets lamps

Shows what Plynth found on lamp assets after their import: the face each is fixed by, its bulbs and its lights, and what is wrong with them. With ids it reports those assets, lamps or not. Without any it reports every asset in the `lamp` category or carrying a light.

| Option | Meaning |
|---|---|
| `<id>...` | The assets to report. Optional. |
| `--problems` | List only the lamps with a problem. |

```
plynth assets lamps
plynth assets lamps lamp_pendant lamp_sconce --problems
```

The answer has `count`, `with_problems` and `lamps`, one entry each:

| Field | Meaning |
|---|---|
| `asset` | The asset id. |
| `ok` | True when nothing is wrong. |
| `mount` | What the import's mount check found: `kind` (`ceiling`, `wall`, `stand` or `unknown`), `face` (where the mount is in the asset as stored: `top`, `bottom`, `back`, `front`, `left`, `right` or null), `confidence`, `turns` (the quarter turns about X, Y and Z that would put it right), `applied` (the turns the import made) and `reason`. Null when the check has not run. |
| `bulbs` | The separate pieces of the lights' bulb slots, each with `centre` and `size` in metres in the asset's own frame (x right, y back, z up, from its bottom centre). Touching pieces count as one. |
| `lights` | Each light with `shape` (`point`, `tube` for a point light with a length, `spot` or `rect`), `type`, `offset`, `facing`, `radius`, `length`, for a rect `width` and `height`, `power` and `bulb_slots`. |
| `problems` | What is wrong, each with `code` and `message`. |
| `notes` | What is worth a look but not wrong, in the same form. The one code is `mount_unsure`: the mount check proposes a turn but is less than 60 percent sure of it; the message names the `assets orient` command that makes it. A note does not make `ok` false. |

Problem codes: `not_checked` (the mount check has not run on the asset), `no_mount` (it found no face the lamp is fixed by), `needs_turn` (the lamp is fixed by another face than its kind needs, top for a ceiling lamp, back for a wall lamp, bottom for a standing one, and the check is at least 60 percent sure; the message names the `assets orient` command that turns it), `no_light` (the lamp carries no light), `not_measured` (its lights have bulb slots but its pieces were never measured; refresh the asset), `no_bulb` (a light's bulb slots have no piece), `light_outside_bulb` (a light sits more than 1 cm outside every bulb piece of its slots), `too_few_lights` (the lamp has more bulbs than lights). An unknown id is `not_found`.

The lamp lab sample project (`plynth samples open lamp_lab`) has a lamp of every kind to check this on.

### assets lighter list

Lists the heavy assets, the ones with 500000 triangles or more, and every asset that has a lighter copy, the heaviest first. A lighter copy is `asset-light.glb` beside `asset.glb` in the asset's folder: the same model with fewer triangles, made with `assets lighter make`. The original is never changed.

```
plynth assets lighter list
plynth assets lighter list --all
```

Options: `--all` (list every asset) and `--library <folder>`.

The answer has `count`, `heavy` (how many of them are heavy), `heavy_from_triangles` and `assets`, one entry each as `assets lighter show` gives it.

### assets lighter make

Makes the lighter copy of one asset, or makes it again with other settings. Points are only left out, never moved, so every point that stays keeps its normal, tangent, colours and all its UV sets. Seams, hard edges, open edges and the borders between materials keep their line. Names, materials, textures and collision shapes stay the same. Nothing uses the copy until you accept it.

```
plynth assets lighter make sofa
plynth assets lighter make sofa --distance 0.3 --normal 6 --uv-shift 1
```

| Option | Meaning |
|---|---|
| `<id>` | The asset. It must be converted (`library convert`). |
| `--distance <mm>` | How far the surface may move, 0.05 to 2 millimetres. Default 0.15. |
| `--normal <degrees>` | How far the shading may turn, more than 0 and up to 90. Default 4. |
| `--uv-shift <mm>` | How far a texture may slide over the surface, more than 0 and up to 50 millimetres. Default 0.5. |
| `--library <folder>` | The library. Default: the one in the settings. |
| `--quiet` | Write no progress lines to standard error. |

Larger numbers give fewer triangles. Without `--quiet` it writes progress lines to standard error, `done` out of 100: `{"progress":{"stage":"lighter","done":40,"total":100,"message":"Making the lighter copy, 40 percent"}}`. The answer is the entry `assets lighter show` gives.

Refusals: an unknown asset, or one that is not converted yet, is `not_found`. A setting out of range is `invalid_value`, and so is an asset no part of which can be made lighter with these settings. A stopped run is `cancelled`. After any of them the asset is as it was, with the copy it had. An accepted copy that is made again has to be accepted again.

### assets lighter show, lighter accept, lighter original

`show` gives the numbers of the original and of its copy. `accept` uses the copy from now on, in builds, exports, sends to a game engine and the 3D view. `original` uses `asset.glb` again and keeps the copy, so it can be accepted later; with `--remove` the copy is deleted.

```
plynth assets lighter show sofa
plynth assets lighter accept sofa
plynth assets lighter original sofa
plynth assets lighter original sofa --remove
```

All three take `<id>` and `--library <folder>`, and answer with the same entry:

```json
{"ok":true,"command":"assets lighter show","result":{"asset":"sofa","state":"made","heavy":true,"in_use":"asset.glb","original":{"triangles":1200000,"bytes":61000000},"copy":{"triangles":150000,"bytes":8200000,"distance_mm":0.15,"normal_degrees":4.0,"uv_shift_mm":0.5,"worst_distance_mm":0.149,"seconds":6.2}}}
```

| Field | Meaning |
|---|---|
| `state` | `none` (no copy), `made` (not accepted, nothing uses it), `accepted` (in use) or `stale` (the original changed after the copy was made, so the original is used). |
| `heavy` | True when the original has 500000 triangles or more. |
| `in_use` | The file builds, exports, sends and the 3D view read. |
| `original` | The `triangles` and `bytes` of `asset.glb`. |
| `copy` | The same for the copy, with its settings, `worst_distance_mm` (the farthest the two surfaces were measured apart, both ways) and `seconds` (how long it took). Null when there is none. |

Accepting a copy or going back changes the asset, so build again before the next export or send. `accept` is `not_found` when there is no copy and `invalid_value` when the copy is stale: make it again. An asset stays in its library with both files, and `pack` always packs the original.

### assets rescan

Rebuilds the asset index from the folders in `items\`, then measures again each asset whose `asset.blend` changed and renders its thumbnail. A folder with only an `asset.blend` gets a new `info.json` and is uncategorized. A folder with a damaged `info.json` is listed in `broken` and the others still load. Folders whose name starts with a dot are skipped.

```
plynth assets rescan
plynth assets rescan --no-blender
```

With `--no-blender` nothing is measured: changed assets are only listed in `needs_refresh`.

```json
{"ok":true,"command":"assets rescan","result":{"added":0,"updated":1,"removed":0,"unchanged":3,"needs_refresh":["chair"],"refreshed":[],"refresh_failed":[],"broken":[],"inbox_waiting":0}}
```

`added`, `updated`, `removed` and `unchanged` count asset rows. `needs_refresh` lists the assets whose `asset.blend` changed. `refreshed` lists the ones measured again. `refresh_failed` lists the ones that could not be, each with `id`, `code` and `message`. `broken` lists the folders that could not be read, each with `folder`, `code` and `message`. `inbox_waiting` counts entries in the inbox.

### assets thumbnail

Measures an asset again and renders a new thumbnail. Use it when a render failed or after you changed `asset.blend` in Blender.

```
plynth assets thumbnail chair
```

It takes `--allow-missing-images` like `assets import`: without it, a refresh that finds a missing image stops and lists the images.

The answer is the asset entry after the refresh.

### assets rooms

Lists the room types of the library, with the categories that belong in each.

```
plynth assets rooms
```

```json
{"ok":true,"command":"assets rooms","result":{"room_types":[{"id":"living","name":"Living room","built_in":true,"categories":["sofa","armchair","table","shelf","tv","lamp","carpet","curtain","plant","decor"]},{"id":"other","name":"Other","built_in":true,"categories":[]}]}}
```

The example is shortened. There are nine built-in room types: `living`, `bedroom`, `kitchen`, `bathroom`, `hall`, `dining`, `office`, `storage` and `other`. This list is also the one `room types`, `room add --type` and `room set --type` use once a library is set.

### assets room add

Adds a room type. `--name` is required.

```
plynth assets room add gaming --name "Gaming room"
```

```json
{"ok":true,"command":"assets room add","result":{"id":"gaming","name":"Gaming room","built_in":false,"categories":[]}}
```

### assets room set

Renames a room type, replaces its categories, or moves it in the list. Give at least one option.

```
plynth assets room set gaming --categories desk,chair,tv,lamp
```

Options: `--name <text>`, `--categories <a,b>` (replaces the list), `--position <n>` (from 0).

```json
{"ok":true,"command":"assets room set","result":{"id":"gaming","name":"Gaming room","built_in":false,"categories":["chair","desk","tv","lamp"]}}
```

An unknown category is `not_found`.

### assets room remove

Removes a room type from the list. Plans that already use it keep its id, show the id as the label, and `room set` refuses it from then on.

```
plynth assets room remove gaming
```

```json
{"ok":true,"command":"assets room remove","result":{"removed":"gaming"}}
```

### assets categories

Lists every category with how many assets hold it. There are 24 built-in categories, from `sofa` to `window`. `door` and `window` belong to no room type, because they are for opening frames in a later release.

```
plynth assets categories
```

```json
{"ok":true,"command":"assets categories","result":{"categories":[{"id":"sofa","name":"Sofa","built_in":true,"assets":0},{"id":"chair","name":"Chair","built_in":true,"assets":1}]}}
```

The example is shortened.

### assets category add

Adds a category. `--name` is required.

```
plynth assets category add rug --name "Rug"
```

```json
{"ok":true,"command":"assets category add","result":{"id":"rug","name":"Rug","built_in":false,"assets":0}}
```

### assets category set

Renames a category. The id does not change, so assets keep it.

```
plynth assets category set rug --name "Floor rug"
```

```json
{"ok":true,"command":"assets category set","result":{"id":"rug","name":"Floor rug","built_in":false,"assets":0}}
```

### assets category remove

Removes a category from the list, from every room type, and from every asset that has it. It lists the assets it changed.

```
plynth assets category remove rug
```

```json
{"ok":true,"command":"assets category remove","result":{"removed":"rug","assets_changed":[]}}
```

### assets licenses

Lists the licenses an asset can have. `redistributable` says whether a model with that license may be shared with a project.

```
plynth assets licenses
```

```json
{"ok":true,"command":"assets licenses","result":{"licenses":[{"id":"unknown","name":"Unknown","url":"","redistributable":false},{"id":"cc0","name":"CC0 (public domain)","url":"https://creativecommons.org/publicdomain/zero/1.0/","redistributable":true},{"id":"cc_by_4","name":"CC BY 4.0","url":"https://creativecommons.org/licenses/by/4.0/","redistributable":true},{"id":"royalty_free","name":"Royalty free","url":"","redistributable":false},{"id":"personal_use","name":"Personal use only","url":"","redistributable":false},{"id":"own_work","name":"Own work","url":"","redistributable":true}]}}
```

### assets importers

Lists the ways an asset can be imported, by id: BlenderKit addresses, Fab zips and your own files.

```
plynth assets importers
```

```json
{"ok":true,"command":"assets importers","result":{"importers":[{"id":"blenderkit","name":"BlenderKit","description":"A BlenderKit item address. Blender downloads the model through your own BlenderKit add-on.","suffixes":[]},{"id":"fab_zip","name":"Fab zip","description":"A zip file downloaded from fab.com. Picks the model version and the textures that go with it.","suffixes":[".zip"]},{"id":"local_file","name":"Own files","description":"Model files (.blend, .fbx, .obj, .gltf, .glb, .usd, .usda, .usdc, .usdz), zip files and folders that hold a model.","suffixes":[".blend",".fbx",".glb",".gltf",".obj",".usd",".usda",".usdc",".usdz",".zip"]}]}}
```

## The materials catalog

The library's second catalog. Its commands mirror the `assets` ones, with `--group` where assets have `--category`. Every command takes `--library <folder>` (default: the one in the settings) and is `no_library` when there is none. An id is lower case letters, digits and `_`, starting with a letter.

### materials import

Imports texture folders, zips, image files or `.blend` files as materials. Blender runs in the background, makes every image map, checks them and renders a thumbnail. One material takes a few seconds.

```
plynth materials import D:\Textures\oak --group floor --tile 2x2
plynth materials import D:\Textures\brick.zip --id red_brick --keep
plynth materials import samples\materials\*
plynth materials import samples\materials\* --skip-existing
plynth materials import D:\Textures\tile --map base_color=tile_a.png --value metallic=0
plynth materials import D:\Models\chair\asset.blend --material Wood --id chair_wood --bake-size 2048
```

Options:

- `<path>`: a folder, zip, image file, `.blend` or BlenderKit address. Repeat for several. A path whose last part has `*` or `?` is expanded by Plynth, because PowerShell does not expand wildcards for programs. The match is sorted by name and holds folders and files some importer can read, so a README beside the materials is left out. A pattern that matches nothing is `not_found`.
- `--id <id>`: the material id, for one path only (two paths with it is `bad_arguments`). Default: the `id` of the `material.json`, otherwise made from the name (as for assets, but a name with no Latin letters or digits gets `material_` and eight hex digits). A taken default gets `_2`, `_3` and so on. An id you give that is taken is `already_exists`.
- `--name <text>`: the name. Default: `material.json`, or made from the file name.
- `--group <id>`: a group. Repeat for several. An unknown one is `not_found`.
- `--tag <tag>`: a tag. Repeat for several.
- `--license <id>`: a license from `materials licenses`. It wins over any license an importer gives.
- `--class <name>`: what the material is made of, one of the names in "Material classes" below. Default: the `class` of `material.json`, otherwise guessed from the name, tags and groups. An unknown name is `invalid_value` and nothing is imported.
- `--tile <WxH>`: the real size of one tile in metres, `1.2x0.6`, or one number for a square. From 0.01 to 100. Anything else, such as `0x1`, is `invalid_value`.
- `--material <name>`: which material to take from a `.blend`. Needed when it holds several.
- `--map <channel=file>`: use this image for a channel. Repeat. The channels are `base_color`, `normal`, `roughness`, `metallic`, `opacity`, `occlusion`, and the extra ones `emission`, `height`, `specular`, `specular_tint`, `transmission`, `subsurface`, `subsurface_radius`, `sheen`, `sheen_tint`, `sheen_roughness`, `coat`, `coat_roughness` and `coat_normal`. It beats the file names and `material.json`.
- `--value <channel=number>`: use a number from 0 to 1 for roughness, metallic, opacity or occlusion. Repeat. It beats `material.json`.
- `--normal <auto|opengl|directx>`: the convention of the normal map. `auto` reads `gl`, `ogl`, `opengl`, `dx` or `directx` from the file name. When the name says nothing and the set has a height map, the slopes of the height tell the convention. This holds for texture sets and for Fab and Megascans zips alike, as long as the option is `auto` (a Fab zip's saved normal choice and an explicit `--normal` always win). When nothing tells, the map is read as OpenGL. Both cases that are not plain OpenGL give the warning `normal_convention`, which says what was done. DirectX maps get their green channel flipped. Maps are always stored as OpenGL.
- `--bake-size <pixels>`: the size of images drawn from a `.blend` material that is not plain image textures. Default 0, which follows the largest image the material reads (at least 2048 when it reads none). Otherwise a power of two from 256 to 8192.
- `--allow-missing-images`: go on when an image the material uses cannot be found, giving that channel a neutral value and a warning. Without it the import stops and the error names the images.
- `--keep`: keep a zip after the import. Without it the imported zip goes to the Windows Recycle Bin. Files and folders you point at are never touched.
- `--skip-existing`: when the material's id is taken, skip it instead of making a new id.
- `--importer <id>`, `--option <key=value>` and `--dry-run`: as for `assets import`. With `--dry-run` and one path the answer is the preview. With several paths it is `{"previews":[...]}` and each preview names its `source`.
- `--blender <exe>`: use this Blender.
- `--quiet`: no progress lines.

Paths are imported in order. The first failure stops the run, and its message ends with how many were imported before it, such as "2 materials were imported before it." Progress is JSON lines on standard error, one per Blender step, with the `source` named, and the answer is one object on standard output.

```json
{"ok":true,"command":"materials import","result":{"imported":[{"id":"oak_planks","importer":"texture_set","skipped":false,"warnings":[],"thumbnail_failed":false,"original_removed":false}]}}
```

`importer` is `texture_set`, `blend_material`, `blenderkit` or `fab_zip`. BlenderKit addresses and Fab zips work as described under "Store imports" in `assets import`, with the material sentence for an item of the wrong kind. `skipped` is true when `--skip-existing` found the id taken, and nothing was done. `thumbnail_failed` is true when the render failed. The material is still imported, with its thumbnail state `failed`. Problems with the maps are in `warnings` and again in the top level `warnings` list: `ambiguous_map`, `unused_image`, `map_size_mismatch`, `visible_seams`, `low_resolution`, `picked_material` and `normal_convention` (a normal map whose name does not say OpenGL or DirectX: the message says whether the height map showed it or OpenGL was taken).

Refusals: `no_library`, `not_found` for a path, group or importer that is not there, `invalid_value` for a bad `--tile`, `--map`, `--value` or `--normal` and for an ending no importer reads, `already_exists`, `blender_not_found`, and `blender_failed` with the reason when Blender cannot make the material, such as "no base color" (a set with no base color image or color), "several materials" (a `.blend` with more than one, listing them, when `--material` is not given) or a failed bake. Nothing is left in the library after a failed import.

### materials inbox

Imports everything waiting in `Library\materials\inbox\`. The app does this by itself while it runs.

```
plynth materials inbox
```

```json
{"ok":true,"command":"materials inbox","result":{"imported":["red_brick_2"],"imported_details":[{"id":"red_brick_2","entry":"red_brick.zip","thumbnail_failed":false,"warnings":[]}],"failed":[],"remaining":0}}
```

The answer is ok even when some entries failed, and each failure is `{"entry","code","message"}`. `imported_details` has `id`, `entry`, `thumbnail_failed` and `warnings` for each imported entry, and the warnings are also in the answer's top level `warnings`. When an imported entry cannot be moved out of the inbox, the warning `inbox_not_moved` says so and a `<name>.imported` note beside it keeps the next run from importing it again. Imported entries move to `inbox\done\`, failed ones to `inbox\failed\` with a `<name>.error.txt`. Options: `--blender`, `--quiet`.

### materials search

Searches the materials. Every word must match the start of a name, id, tag or group.

```
plynth materials search brick
plynth materials search --group floor --tag wood
plynth materials search --uncategorized --limit 20
```

Options: `<text>`, `--group <id>`, `--tag <tag>` (repeat to require several), `--license <id>`, `--class <name>`, `--uncategorized`, `--limit <n>`. An unknown group or license is `not_found`, and an unknown class is `invalid_value`.

```json
{"ok":true,"command":"materials search","result":{"materials":[{"id":"red_brick","name":"Red brick","groups":["wall","exterior"],"tags":["brick"],"class":"brick","license":"own_work","source":{"kind":"texture_set","reference":"red_brick","imported_at":"2026-11-22T09:12:31Z"},"tile_size":{"width":1.2,"height":0.6},"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/materials/items/red_brick/thumb.png","error":null},"folder":"D:/Demo/Library/materials/items/red_brick"}],"count":1}}
```

#### The material entry

| Field | Meaning |
|---|---|
| `id`, `name` | The id used by commands and plans, and the name shown to people. |
| `groups` | Group ids. Empty means uncategorized. |
| `tags` | Sorted tags. |
| `class` | What the material is made of, see "Material classes" below. |
| `license` | A license id. |
| `source` | `kind` (`texture_set` or `blend_material`), `reference` (the original folder or file name) and `imported_at` (UTC). |
| `tile_size` | `width` and `height` of one tile in metres. |
| `state` | `ready`, `needs_refresh` (a map or the tile size changed and it has not been cleaned again) or `broken` (see `problem`). |
| `problem` | Why the material is broken, otherwise `null`. |
| `thumbnail` | `state` (`ok`, `failed` or `missing`), `file` and `error`. |
| `folder` | The material's folder. |

#### Material classes

The class says what a material is made of, not where it goes (groups say that). The names are `metal`, `wood`, `stone`, `brick`, `concrete`, `plaster`, `ceramic`, `glass`, `fabric`, `plastic`, `ground`, `light` and `other`. A material whose `info.json` has no class is shown with a class guessed from its tags, then its groups, then the words of its name, and the guess is saved the next time the material is saved. Change it with `materials set --class`.

The materials file of an export has a class for each material. A library material has its own. A surface with no library material has the class of what it is: glass, door handles are metal, ground, paving is stone, light strips and bulbs are light, and everything else is `other`. A material that came with a library asset has the class the words of its own name give, and is `glass` when it has a transmission map, never by its name alone.

### materials list

The same as `materials search` without the words. It takes the same filters.

Like the app, every materials command first indexes a library that was filled by hand: when the index is empty and `materials\items\` holds folders, it is rebuilt from them (as `materials rescan --no-refresh` does), so `materials list` shows them.

### materials info

Shows one material in full: the entry plus the maps, the texture size and the warnings of the last cleaning.

```
plynth materials info oak_planks
```

```json
{"ok":true,"command":"materials info","result":{"id":"oak_planks","name":"Oak planks","groups":["floor"],"tags":["wood","oak"],"class":"wood","license":"own_work","source":{"kind":"texture_set","reference":"oak_planks","imported_at":"2026-11-22T09:12:40Z"},"tile_size":{"width":2.0,"height":2.0},"state":"ready","problem":null,"thumbnail":{"state":"ok","file":"D:/Demo/Library/materials/items/oak_planks/thumb.png","error":null},"folder":"D:/Demo/Library/materials/items/oak_planks","maps":{"base_color":{"file":"D:/Demo/Library/materials/items/oak_planks/textures/base_color.jpg","from":"file","detail":"oak_Color.jpg"},"normal":{"file":"D:/Demo/Library/materials/items/oak_planks/textures/normal.png","from":"file","detail":"NormalDX.png"},"roughness":{"file":"D:/Demo/Library/materials/items/oak_planks/textures/roughness.png","from":"file","detail":"oak_Roughness.png"},"metallic":{"file":"D:/Demo/Library/materials/items/oak_planks/textures/metallic.png","from":"value","detail":"0"},"opacity":{"file":null,"from":"none","detail":null},"occlusion":{"file":null,"from":"none","detail":null}},"texture_size":{"width":1024,"height":1024},"warnings":[]}}
```

Each map has the absolute `file` (or `null`), `from` (`file`, `value`, `baked` or `none`) and `detail` (the source file name, the value, or `null`). An unknown id is `not_found`.

### materials set

Changes the name, groups, tags, license, class or tile size of a material. Give at least one option.

```
plynth materials set red_brick --tile 1.2x0.6 --group wall --group exterior
plynth materials set oak_planks --name "Oak boards" --tag wood --tag oak
plynth materials set oak_planks --author "Studio A"
plynth materials set red_brick --no-groups
plynth materials set oak_planks --class wood
```

Options: `--name <text>`, `--group <id>` (repeat; replaces all groups), `--no-groups`, `--tag <tag>` (repeat; replaces all tags), `--license <id>`, `--class <name>`, `--tile <WxH>`, `--uv-offset <u,v>` and `--uv-rotation <degrees>`. The last two move and turn the texture on every surface of the material, in metres and degrees, and `0,0` and `0` take them off. Write `--uv-offset=-0.25,0.5` when the value starts with a minus. An unknown class is `invalid_value`. `--group` with `--no-groups` is `bad_arguments`. The answer is the material entry. A new `--tile` makes the state `needs_refresh`, because the thumbnail shows the tile size. Run `materials thumbnail` to draw it again. An unknown group or license is `not_found` and nothing changes.

### materials remove

Deletes a material and its whole folder. It cannot be undone, so `--yes` is required. Plans that use the id keep it, and the next build says `missing_material`.

```
plynth materials remove clear_glass --yes
```

```json
{"ok":true,"command":"materials remove","result":{"removed":"clear_glass"}}
```

Without `--yes` the answer is `bad_arguments` and nothing is deleted.

### materials groups

Lists the groups with how many materials hold each. The built-in groups are `floor`, `wall`, `ceiling`, `exterior`, `trim`, `door`, `glass` and `metal`.

```
plynth materials groups
```

```json
{"ok":true,"command":"materials groups","result":{"groups":[{"id":"floor","name":"Floor","built_in":true,"materials":2},{"id":"wall","name":"Wall","built_in":true,"materials":3}]}}
```

The example is shortened.

### materials group add, group set, group remove

```
plynth materials group add stone "Stone"
plynth materials group set stone --name "Natural stone"
plynth materials group remove stone
```

`group add <id> <name>` makes a group. `group set <id> --name <text>` renames it, and the id stays. `group remove <id>` removes it from the list and from every material that has it. The eight built-in groups (`floor`, `wall`, `ceiling`, `exterior`, `trim`, `door`, `glass` and `metal`) cannot be renamed or removed. Both commands answer `invalid_value` and change nothing. The first two answer with the group entry, as in `materials groups`. The last answers:

```json
{"ok":true,"command":"materials group remove","result":{"removed":"stone","materials_changed":["red_brick"]}}
```

### materials licenses

Lists the licenses a material can have, as `assets licenses` does.

### materials rescan

Rebuilds the materials index from the folders in `Library\materials\items\`, then cleans again and renders a new thumbnail for each material that changed, as the Rescan button in the app does. A material changed when its folder has images and no `info.json`, a map changed, or the tile size is new. A deleted map makes the material Broken, and a removed folder removes its row. Blender is only looked for when a material changed.

```
plynth materials rescan
plynth materials rescan --no-refresh
```

With `--no-refresh` no Blender runs: the changed materials are only listed in `needs_refresh`, and `materials thumbnail <id>` renders each one later. It also takes `--library` and `--blender`. The answer has the same fields as `assets rescan`: `refreshed` lists the materials rendered again, and `refresh_failed` the ones that could not be, each with `id`, `code` and `message` (`blender_not_found` for each when there is no usable Blender; the command still answers ok).

```json
{"ok":true,"command":"materials rescan","result":{"added":1,"updated":0,"removed":0,"unchanged":8,"needs_refresh":[],"refreshed":["fresh"],"refresh_failed":[],"broken":[],"inbox_waiting":0}}
```

### materials thumbnail

Cleans a material again and renders a new thumbnail. Use it after `materials set --tile`, when a render failed, or after you changed an image in the material's folder. It keeps the name, groups and tags. The answer is the material entry. Options: `--allow-missing-images` (as for `assets import`), `--blender`, `--quiet`.

```
plynth materials thumbnail red_brick
```

### materials from-asset

Takes one material of an asset into the materials catalog, as the Assets panel's "Add to materials catalog" does. The material is made from the asset's `asset.blend` and keeps the asset's source and license, so the material of a store asset stays a store item, for example in a pack.

```
plynth materials from-asset chair Seat --group fabric
```

| Option | Meaning |
|---|---|
| `<asset>` | Required. The asset id. |
| `<material>` | Required. The material's name inside the asset, as `assets info` lists it under `materials`. |
| `--group <id>` | A group for the new material. Repeat for several. |
| `--library`, `--blender`, `--quiet` | As for `materials import`. |

The answer is one entry as `materials import` lists them, plus `material`, the new material's entry. `not_found` for an unknown asset, or a material the asset does not have (the message lists the ones it has).

### materials importers

Lists the ways a material can be imported.

```
plynth materials importers
```

```json
{"ok":true,"command":"materials importers","result":{"importers":[{"id":"blend_material","name":"Material from a .blend file","description":"One material of a Blender file, made into texture maps.","suffixes":[".blend"]},{"id":"blenderkit","name":"BlenderKit","description":"A BlenderKit material address. Blender downloads it through your own BlenderKit add-on.","suffixes":[]},{"id":"fab_zip","name":"Fab zip","description":"A zip file of texture maps downloaded from fab.com. Takes the largest resolution the options allow.","suffixes":[".zip"]},{"id":"texture_set","name":"Texture set","description":"A folder, zip file or picture file of texture maps such as base color, normal and roughness.","suffixes":[".png",".jpg",".jpeg",".tga",".tif",".tiff",".bmp",".exr",".hdr",".webp",".dds",".zip"]}]}}
```

## Generators

Generators are Python files in the library's `generators` folder that made furniture or parts of a building in Blender, such as a spiral stair or a fence. Since 0.7.0 the build runs without Blender and does not build generator items: they are left out with the warning `generator_unavailable` ("Generator items are not built, so they were left out."). [Writing generators](GENERATORS.md) explains how to write one. Place one with `place --generator <id>` instead of an asset id, and change its values with `item params`. Give values with `--param <id>=<value>`, repeated, for both. A material value you give is looked up in the materials catalog, as the app's material picker does: `not_found` "The material of finish: There is no material green_marble in the library." for one the library does not have, and `invalid_value` for a broken one. Only the values you give are checked, so a default the library lacks still only gives the build's `missing_material` warning.

### generator list

Lists the generators of the library with their names and parameters, and the files that were refused with the reason.

```
plynth generator list
```

It takes `--library`.

### generator info

Describes one generator: its parameters with their kinds, defaults and ranges and its default size.

```
plynth generator info spiral_stair
```

`not_found` for a generator the library does not have.

## Integrations

An integration is a source that assets and materials come from: your own files, BlenderKit and Fab. The Sources window of the app shows the same list. Options are saved in the library, in `integrations.json` in the library folder, so the machine settings do not change. Only options you changed are saved. Every command takes `--library <folder>`.

### library integrations

Lists every integration in order (`local`, `blenderkit`, `fab`) with its state and options.

```
plynth library integrations
plynth library integrations --no-addons
```

Options:

- `--no-addons`: skip the add-on probe, so your saved preferences are not read. BlenderKit is then `not_checked`. Blender is still started briefly with `--version`.
- `--blender <exe>`: check this Blender and no other. It beats `PLYNTH_BLENDER` and the saved setting. Nothing is saved.

Without `--no-addons` the add-on check is the one of [doctor](#doctor). It runs none of your add-ons and only reads your saved preferences as data.

```json
{"ok":true,"command":"library integrations","result":{"integrations":[{"id":"blenderkit","name":"BlenderKit","description":"Models and materials from BlenderKit. Blender downloads them through the BlenderKit add-on, signed in with your own account.","order":20,"takes_addresses":true,"suffixes":[],"asset_importers":["blenderkit"],"material_importers":["blenderkit"],"note":"Downloads run Blender with your own settings and enabled add-ons.","site":"https://www.blendkit.com/","state":"not_checked","detail":"Add-ons were not checked this time.","action":"","link":"https://www.blendkit.com/","options":{"resolution":"2k","wait_seconds":600},"defaults":{"resolution":"2k","wait_seconds":600}}]}}
```

The example is shortened to one of the three entries. `note` is one plain sentence to show next to the entry. It is empty for `local` and `fab`. For BlenderKit it says that downloads run Blender with your own settings and enabled add-ons. `state` is `ready`, `needs_setup` (BlenderKit is not installed, not enabled or not signed in) or `not_checked` (the check was skipped, Blender could not be used or the saved preferences could not be read). `options` are the saved ones on top of the `defaults`. With no library set, the defaults are shown. A broken `integrations.json` is `bad_file` with the place of the problem.

### library integration show

```
plynth library integration show fab
```

One entry as above, as the whole `result`. No add-on check runs, so BlenderKit says `not_checked` here. An unknown id is `not_found`.

### library integration set

Saves options for an integration. They apply to every later import from it.

```
plynth library integration set fab --option quality=high
plynth library integration set blenderkit --option resolution=4k --option wait_seconds=900
```

`--option key=value` is required and can be repeated. Values are read as for `assets import`. The answer is the entry with the new options. A bad value, or an option that cannot be saved such as `model` for Fab, is `invalid_value` and nothing is written. The Fab `license` applies only to zips you import as Fab by hand. An unknown integration is `not_found`. With no library the answer is `no_library`.

### library integration reset

```
plynth library integration reset fab
```

Removes the saved options of one integration, so its defaults apply again. The answer is the entry. Nothing is written when nothing was saved.

## Warnings

An answer can have a top level `warnings` list next to `result`. It appears only when there is something to say, and it never changes `ok`. Each warning has a `code` and a `message`. Check for it in scripts: the command worked, and the warning says what to look at.

Codes in use:

- `image_missing`: a plan image of the project could not be found. Edits are still saved and the image path is kept. Put the file back, or set another image.
- The cleanup codes listed under `assets import`: `high_polycount`, `scale_suspicious`, `missing_texture`, `normal_convention`, `removed_objects`, `unsupported_object`, `fbx_failed`.
- The material import codes listed under `materials import`: `ambiguous_map`, `unused_image`, `map_size_mismatch`, `visible_seams`, `low_resolution`, `picked_material`, `normal_convention`.
- The build codes listed under `build`, including `missing_material`, `material_broken`, `material_failed`, the stair and roof codes. `build` puts one warning in the list for every problem it found, whether its severity is `error` or `warning`.
- The furniture codes listed under "Furniture items": `no_room`, `outside_room`, `overlaps_item`, `overlaps_wall`, `overlaps_opening`, `off_wall`, `off_ceiling`, `too_tall`, `missing_asset`, `size_changed`, `wrong_mount`. `place` and the `item` commands that change an item give the problems of that item. With `--strict` they are refused instead.
- The engine link codes: `link_skipped` and `link_failed` from the sync after `build`, `check_failed` from `link unreal send --self-check`, and `materials_broken` from a send that worked but whose materials Unreal cannot compile, so they show as a grey checkerboard.
- `out_of_date`: `export report` shows a report that comes from an older build than the last one. Export again. From `build report`: the build was made by a Plynth before 0.7.0. Build again.
- `over_budget`, `budget_changed` and `report_unreadable`: the game budget codes listed under `export budget`. `over_budget` also comes with `export`, `export report` and `link unreal send`, one for each finding of the check `budget`.

A project whose plan image was deleted, after `scale set`:

```json
{"ok":true,"command":"scale set","result":{"pixels_per_metre":100.0,"moved_marks":false},"warnings":[{"code":"image_missing","message":"The plan image plans/apartment-01.png is missing. Its path was kept."}]}
```

`project new` with an image that is missing is still refused with `image_error`, because there is nothing yet to keep.

## The setup order

For a script on a new machine:

1. `plynth doctor`. Read `ready` and the items. Importing models needs Blender, building and exporting do not. If it is missing, run `plynth blender get --yes` or install it yourself from blender.org.
2. `plynth library init <folder> --use`, then `plynth settings set --projects <folder>`.
3. `plynth doctor` again. `ready` should now be true.
4. `plynth assets import <file>` for each model. Add `--category` and `--tag` so you do not have to edit afterwards.
5. `plynth assets search <words>` to find the ids you need.
6. `plynth materials import samples\materials\*` to add the fourteen sample materials, which new projects use by default. Add `--skip-existing` to run it again safely. Then `plynth materials search <words>` finds material ids.

## File format version 19

`plan.json` is at format version 19 and `project.json` stays at version 9. The upgrade from plan 18 changes no data. Plan 19 adds the optional `asset_size` of an item: the library size of its asset when the item was given a size of its own (`plynth item set`). The item's `size` is then the size it has, and the asset is scaled from `asset_size` to `size`. It is written only when set, so a plan without resized items has the same bytes as before apart from the version.

- A file saved in plan 19 is refused by 0.6.1 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.

## File format version 18

`plan.json` is at format version 18 and `project.json` stays at version 9. The upgrade from plan 17 changes no data. Plan 18 adds the optional `details`: copings, slab edge bands, the detail assets and the room type rules (see Architectural details). Plan 18 also adds the light plan keys of a light (`fixture`, `role`, `rotation`, `lumens`, `kelvin`, `ies`, `ies_brightness`, `scenes`, `planned`) and the plan's `light_scene` (see the light plan commands). Each is written only when it is not the default, and a plan without them builds as before.

- A file saved in plan 18 is refused by 0.6.0 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.

## File format version 17

`plan.json` is at format version 17 and `project.json` stays at version 9. The upgrade from plan 16 drops each room's `dressing` key, because Plynth no longer adds props to rooms. Nothing else changes. A `dressing` size in the texture budget of `project.json` is dropped too.

- A file saved in plan 17 is refused by 0.5.5 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.

## File format version 15

`plan.json` is at format version 15 and `project.json` stays at version 9. The upgrade from plan 14 changes no data: every new key is optional and written only when it is used, so a plan that uses none differs from a plan 14 file only in its version number.

- Plan 15 adds a room's `level_offset` (metres, 0 when missing), `ceiling_height` (the floor's when missing), `gallery_railing` (true when missing) and `gallery_railing_style` (glass when missing), a floor's `steps_at_doors` (true when missing), `decals` and `shells`, an opening's `jali` and a wall's `lean` (degrees) and `batter` (metres, both 0 when missing). The commands are `room level`, `room ceiling`, `room gallery`, `floor steps`, `decal`, `shell`, `opening jali` and `wall lean`.
- A file saved in plan 15 is refused by 0.5.2 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.

## File format version 14

`plan.json` is at format version 14 and `project.json` stays at version 9. The upgrade from plan 13 changes no data: the new keys are optional and written only when used, so a plan that uses none differs from a 0.5.2 plan only in its version number.

- Plan 14 adds an item's `tilt_x`, `tilt_y` (degrees, 0 when missing) and `on_ceiling` (false when missing), and a light marker's `asset`. An older item reads as upright and, by its `wall`, as hung on a wall or on neither.
- A file saved in plan 14 is refused by 0.5.2 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.
- An asset's `info.json` may now have a `light` key (see `assets light`). Older Plynth versions refuse such an asset as a bad file until it is updated.

## File format version 13

`plan.json` is at format version 13 and `project.json` stays at version 9. The upgrade from plan 12 changes no data: every new key is optional and written only when it is used, so a plan that uses none differs from a 0.4.2 plan only in its version number.

- Plan 13 adds a floor's `voids` and `ceiling_fixtures`, a room's `false_ceiling` and `interior_style`, a wall's `half_timber` and `log` and the wall kind `log`, the roof settings `eave_lift`, `eave_curve`, `covering` and `rafters` (on the roof default, roof entries and canopies), the `cone` roof type and the plan's `interior_style`.
- A file saved in plan 13 is refused by 0.4.2 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.

## File format version 12

Plynth 0.4.2 saved `plan.json` at format version 12 and `project.json` at version 9. Every new key is optional and written only when it is used, so a plan that uses none differs from before only in its version number.

- Plan 12 adds the `asset` keys that swap a part for a library asset (and the assets of curtain walls, lifts, corner posts and ruin rubble), curtain walls with their grid, lifts in stair cores, corner windows, bay windows, the plan's `ruin` and its `surface_uvs` list for texture placement.
- Project 9 adds `quality_target` and `look`. A game budget that still has the old automatic caps of 2048 and 1024 gets full size for both when the project is upgraded, because full size is the default now. Other caps were your choice and are kept.
- Older files upgrade by themselves, as before, and the old files go into `backup/`. A file saved in plan 12 or project 9 is refused by 0.4.1 and older with `unsupported_version`. See `docs/COMPATIBILITY.md`.

Sections below that say version 8 or 7 describe the older formats. They are kept for the changes they list.

## File format version 8

`plan.json` is now at format version 8 and `project.json` at version 7. The new fields hold building parts that later commands fill in. What changed:

- Every wall has `cladding`, a list of cladding zones. Every opening has `fill`, the kind of fill Plynth builds when no catalog door or window is fitted, `null` for the type's own fill. Every item has `on`, the item it stands on, `null` when it stands on the floor or hangs on its wall.
- Every stair has `rise`, `cheeks` and `railing`. `rise` `null` climbs to the next floor as before; a number makes outside steps that climb that many metres. `cheeks` adds solid side walls and `railing` builds the railings. A stair may now be up to 6 m wide.
- The roof settings, of the default roof and of every roof section, have `second_pitch`, `break_ratio`, `ridge_offset` and `rise`.
- Every floor has `decks`, `railings`, `canopies`, `dormers` and `light_strips`, each a list.
- The plan has `ground_floor`, the floor at ground level (`null` for the lowest floor), `site` and `foundation`.
- The `materials` defaults of `project.json` also have `deck`, `foundation`, `ground`, `paving`, `fence` and `boundary_wall`.

**Older files upgrade by themselves.** A version 7 plan gets empty lists, `fill`, `on`, `rise` and `ground_floor` as `null`, `cheeks` false, `railing` true, `second_pitch` 15, `break_ratio` 0.5, `ridge_offset` 0 and `rise` 1 in its roof settings, and a site and a foundation that are both off. A version 6 project gets `oak_planks`, `concrete`, `grass`, `concrete`, `painted_wood` and `red_brick` as the six new defaults. Nothing is written when you only read. The next command that edits and saves writes the new versions, as the app does.

**The older files are kept.** That first save, or the first change to an export switch or group, copies them once into `backup/` as `plan.v7.json`, `project.v6.json` and so on, and its answer lists them in `result.backup`, for example `"backup": ["D:/Plans/MyApartment/backup/plan.v7.json", "D:/Plans/MyApartment/backup/project.v6.json"]`. Later saves leave `backup` out.

**Older programs refuse the new files** with `unsupported_version`, and this one refuses a plan newer than 8 or a project newer than 7 the same way. The shapes are in `schema/plan.schema.json` and `schema/project.schema.json`, and `schema/plan.v7.schema.json` and `schema/project.v6.schema.json` keep the old ones.

## File format version 7

`plan.json` was at format version 7 and `project.json` at version 6 before the building parts. What changed:

- Every floor has `lights`, a list of light markers `{"id", "kind", "room", "x", "y", "z"}` (see "Light markers").
- Every room has `dressing`, true when the build may add props to it. Version 17 drops it again.
- Every opening has `auto_frame`, true when the build may pick a catalog door or window for it.
- `project.json` has `trim`, one entry per kind `{"enabled", "profile", "height", "depth"}` plus `railing_height`, and `variation`, `{"seed", "furniture", "materials"}`. Its `materials` defaults also have `trim` and `railing`.

**Older files upgrade by themselves.** A version 6 plan gets no lights, `dressing` true on every room and `auto_frame` true on every opening. A version 5 project gets the default trim and seed 0. Nothing is written when you only read. The next command that edits and saves writes the new versions, as the app does.

**Older programs refuse the new files** with `unsupported_version`. `schema/plan.v7.schema.json` and `schema/project.v6.schema.json` keep the shapes of this version, and `schema/plan.v6.schema.json` and `schema/project.v5.schema.json` the ones before it.

## File format version 6

`plan.json` was at format version 6 and `project.json` at version 5 before lights and trim. What changed:

- An item either places an asset or runs a generator. A generator item has `asset` `null` and `generator` with the generator's `name` and its `params`, one value for each parameter. An asset item has `generator` `null`.
- The `size` of a generator item is worked out from its values and saved with it, like the measured size of an asset.

**Older plans upgrade by themselves.** Every item of a version 5 plan gets `"generator": null`. Nothing is written when you only read. The next command that edits and saves writes the plan as version 6, as the app does.

**Older programs refuse the new file** with `unsupported_version`. The shape of version 6 is in `schema/plan.schema.json`, and `schema/plan.v5.schema.json` keeps version 5 as it was.

The sections below describe version 5 and earlier, which version 6 only adds to.

## File format version 5

`plan.json` and `project.json` were at format version 5 before generators, and `project.json` still is. What changed:

- Every floor in `plan.json` has `slab_thickness` (metres, 0.05 to 1, default 0.2), `image_offset` (`{"x", "y"}` in metres, default 0, 0) and `stairs` (a list). A stair has `id`, `type`, `x`, `y`, `rotation`, `width`, `turn` (`left` or `right`) and `material` (`null` for the project default).
- `plan.json` has `roof`, the roof default (`type`, `pitch`, `overhang`, `parapet`, `direction`, which is `null` for automatic), and `roof_sections`, a list of entries with an `id` (`rf1`), a `floor`, an anchor point `x`, `y`, their own settings and a `material`. Roof sections themselves are not saved. They are worked out from the floors, and an entry belongs to the section that holds its anchor point.
- `project.json` has three more default materials: `roof`, `flat_roof` and `stair`.
- Floors now stack on slabs, so the level of a floor is the level below plus its ceiling height plus its slab thickness. A version 4 project with several floors has each upper floor 0.2 m higher for every floor below it.

**Older projects upgrade by themselves.** A version 4 plan gets a slab of 0.2 m on every floor, an offset of 0, no stairs, the default roof (flat, pitch 30, overhang 0.3, parapet 0.6) and no entries. A version 4 project gets `roof_tiles`, `concrete` and `oak_planks` as the three new defaults. Nothing is written when you only read. The next command that edits and saves writes the plan as version 6 and the project as version 5, as the app does.

**Older programs refuse the new files** with `unsupported_version`. The shape of each version is in `schema/plan.v5.schema.json` and `schema/project.schema.json` (version 5), and `schema/plan.v4.schema.json` and `schema/project.v4.schema.json` (version 4, kept as it was).

The sections below describe version 4, which version 5 only adds to.

## File format version 4

`plan.json` and `project.json` were at format version 4 before floors, stairs and roofs. What changed:

- Every room in `plan.json` has `wall_material`, the material of the wall faces that look into it (`null` when not set). Walls already had `material_inside` and `material_outside`, and rooms `floor_material` and `ceiling_material`.
- `project.json` has `materials`, the default material of each of the nine surfaces (`wall_inside`, `wall_outside`, `wall_top`, `floor`, `ceiling`, `door`, `frame`, `glass`, `handle`). A value is a material id, or `null` for none.

**Older projects upgrade by themselves**, as described under "File format version 3" below. A version 3 plan gets `"wall_material": null` on every room, and a version 3 project gets the sample materials as its defaults: `white_paint`, `red_brick`, `white_paint`, `oak_planks`, `white_paint`, `painted_wood`, `white_paint`, `clear_glass` and `brushed_steel`, in the order above. Nothing is written when you only read. The next command that edits and saves writes both files as version 4. The app does the same.

**Older programs refuse the new files** with `unsupported_version`, as for version 3. The shape of each version is in `schema/plan.v4.schema.json` and `schema/project.v4.schema.json` (version 4), and `schema/plan.v3.schema.json` and `schema/project.v3.schema.json` (version 3, both kept as they were).

The sections below describe version 3, which version 4 only adds to.

## File format version 3

Version 3 is what `plan.json` and `project.json` were before materials. Today the plan is saved as version 6 and the project as version 5, and the numbers in this section are the ones of that earlier release. What version 3 changed:

- Every floor in `plan.json` has `items`, the furniture placed on it. Each item has `id`, `asset`, `room`, `x`, `y`, `z`, `rotation`, `wall` and `size`. See "Furniture items".
- `project.json` has `wall_item_centre` in `defaults`, the height of the middle of a newly mounted wall item (see `project set`).
- Version 2 added `hinge` and `swing` to every opening, and `defaults` to `project.json`.

**Older projects upgrade by themselves.** A version 1 or 2 file is read and upgraded in memory. A version 2 plan gets `"items": []` on every floor and a version 2 project gets `"wall_item_centre": 1.2`. A version 1 file also gets the hinge, swing and default sizes of version 2: openings get `"hinge": "start"` and `"swing": "right"`. Nothing is written when you only read. The next command that edits and saves writes both files as version 3:

```
plynth project info --project D:\Plans\OldFlat
plynth wall set w1 --thickness 0.25 --project D:\Plans\OldFlat
```

After the second command, `plan.json` and `project.json` both say `"version": 3`. `project info` reports `"version":3` under `plan` straight away, because that is the version it would save. The app does the same when it opens and saves an old project.

**Older programs refuse the new files.** A version of Plynth from before this change reads only versions 1 and 2. Given a version 3 file it answers `unsupported_version`. Keep a copy of a project folder if you still need to open it with the old program.

**Files from a newer Plynth** than the one you run are refused with `unsupported_version`, and nothing is changed. The version is in the file's `version` field. The shape of each version is in `schema/plan.schema.json` and `schema/project.schema.json` (version 3), `schema/plan.v2.schema.json` and `schema/project.v2.schema.json` (version 2) and `schema/plan.v1.schema.json` and `schema/project.v1.schema.json` (version 1, kept for reference).

The machine settings file has its own version, now 7. Version 2 added `recent_projects`, and a version 1 file is read as having none. Version 5 added `side_panel` and `windows` and dropped `tour_done`, which a version 4 file may still carry. Version 6 added `update_check`. Version 7 adds `tab` and `folds` to `side_panel`, and the new `bottom_panel`, `rail` and `export_page`; a version 6 file reads with the defaults (the Selection tab, a closed bottom panel, an unpinned rail, the Export page in the main window). An older file is written back as version 7. A version 7 file is refused by older programs.

## The script order

A script builds a plan in this order, because each step needs the one before it:

1. Project and scale: `project new`, `scale set`.
2. Default sizes, if you want others than the built-in ones: `project set`.
3. Walls: `wall draw` (or `point add` and `wall add`), then `wall set --bulge` for curved walls and `point set --corner-radius` for rounded corners. Heights of walls and floors can be set now or later: `floor set`, `wall set --height`.
4. Rooms: `room find`, `room add`.
5. Openings: `opening add`, then `opening set` for shape, hinge and swing.
6. Room types: `room set <id> --type living`, so `place --room living` can find the room.
7. Furniture: `place`, then `item move`, `item rotate`, `item attach`. Mount wall items after the openings, so the overlap with a window is checked.
8. More floors, stairs and roofs: `floor add` with its plan image, then `detect --floor f2 --apply` or the wall commands with `--floor f2`, then `stair add` on the lower floor, then `roof set`. A stair needs the floor above to exist, so add the floors first.
9. Check: `opening list` and read `problems`, `room list` and read the areas, `item list` and read `problems` and `asset_state`.

Bend and round before you place openings. Curves change a wall's length and corners change its free part, so an opening placed first may stop fitting. Set the ceiling height before placing tall openings, and lower a wall only after you have checked what stands on it.

A full run, with the answers shown above:

```
plynth project new --image samples\plans\apartment-01.png --project D:\scratch\m5b
plynth scale set --pixels-per-metre 100 --project D:\scratch\m5b
plynth wall draw --from-x 1 --from-y 3 --to-x 5 --to-y 3 --project D:\scratch\m5b
plynth wall draw --from p2 --to-x 5 --to-y 7 --project D:\scratch\m5b
plynth wall draw --from p3 --to-x 1 --to-y 7 --project D:\scratch\m5b
plynth wall draw --from p4 --to p1 --project D:\scratch\m5b
plynth room add --x 3 --y 5 --type living --project D:\scratch\m5b
plynth wall set w1 --bulge -2 --project D:\scratch\m5b
plynth point set p3 --corner-radius 1 --project D:\scratch\m5b
plynth room list --project D:\scratch\m5b
plynth opening add --wall w2 --offset 2 --type door --swing right --project D:\scratch\m5b
plynth opening add --wall w3 --offset 2 --type window --shape round_arch --project D:\scratch\m5b
plynth floor set --ceiling-height 2.8 --project D:\scratch\m5b
plynth opening list --project D:\scratch\m5b
```

The room is a 4 m by 4 m square of 0.2 m walls (14.44 square metres) before `wall set w1 --bulge -2` bends its top wall into a half circle bulging out of the room, and `point set p3 --corner-radius 1` rounds one corner. `room list` then reports an area of 20.2956, because the half circle adds area and the rounded corner takes a little off. `w2` runs south, so its right side is west, which is inside the room, and the door swings into the room.

A second floor with a stair and a pitched roof goes like this. Every command takes the same `--project` option as above.

```
plynth floor add --name "Upper floor" --image samples\plans\house-01-upper.png
plynth detect --floor f2 --apply
plynth floor set --floor f2 --image-offset 0.05,0
plynth stair add --floor f1 --x 4.2 --y 2.1 --rot 90 --type u_shape
plynth stair list
plynth roof set --floor f2 --at 3,2 --type gable --pitch 35
plynth roof list
plynth build
```

Read `problems` in `stair list` before building: a stair that crosses a wall or arrives outside a room says so there. `roof list` shows what the build will make, including `type_built` when a hip roof had to fall back to a gable. `build` reports `slabs`, `stairs` and `roofs` in its counts.

## Worked examples

Each example starts in a working folder that holds the plan images in `plans`, with a library set up (`plynth library init` and `plynth library add-sample-materials` once). `project new` makes the project in a new folder beside them, because a project is made only in a new or empty folder. Then change to the project folder: every command takes `--project`, left out here, and runs in the current folder. The ids in the answers are the ones to use next; they are shown here as `w1`, `r1` and so on, and a real run may print other ids, so read them from each answer.

### A flat

```
plynth project new --project Flat --image plans\flat.png --name Flat
cd Flat
plynth scale from-points --x1 120 --y1 840 --x2 940 --y2 840 --distance 8.2
plynth detect --apply
plynth wall list
plynth room find
plynth room set r1 --type living
plynth room set r2 --type bedroom
plynth assets search --room bedroom
plynth place bed_double --room r2 --strict
plynth item list
plynth materials search --group floor
plynth material set r1.floor oak_planks
plynth build --check
plynth build
plynth render --view top --no-roofs --out renders\top.png
plynth render --yaw 45 --pitch 30 --out renders\front.png
plynth export --check
plynth export
```

Read `problems` in `wall list`, `opening list` and `item list` after each step, and fix them before building. `build --check` is quick and finds most of what a build would refuse.

### A house with two floors

```
plynth project new --project House --image plans\house-ground.png --name House
cd House
plynth scale set --pixels-per-metre 100
plynth detect --apply
plynth room find
plynth floor add --name "Upper floor" --image ..\plans\house-upper.png
plynth detect --floor f2 --apply
plynth floor set --floor f2 --image-offset 0.05,0
plynth room find --floor f2
plynth stair add --floor f1 --x 4.2 --y 2.1 --rot 90 --type u_shape
plynth stair list
plynth roof set --floor f2 --at 3,2 --type gable --pitch 35
plynth trim set railing --on
plynth light add --x 3 --y 3 --kind ceiling
plynth build
plynth render --floor f1 --view top --out renders\ground.png
plynth render --yaw 135 --pitch 25 --out renders\back.png
plynth export groups
plynth export
```

Add the upper floor before the stair: a stair needs the floor it climbs to. `stair list` says whether a stair crosses a wall or arrives outside a room. Cut views with `--floor` show one storey from above with the floors above it taken off.

### A street of variations

One marked house, several finished copies that differ in furniture and materials:

```
plynth variation show
plynth variation set --seed 7 --furniture on --materials on
plynth variation preview
plynth build
plynth render --out renders\seed-7.png
plynth variation copies --seeds 1,2,3,4 --out D:\Street
```

Seed 0 always builds the plan exactly as marked. `variation preview` lists what a seed would change without building. `variation copies` writes one project folder per seed; build and export each as above. A copy carries its seed, so it builds the same picks on another machine as long as that library has the same items (`pack` carries the picks, not every candidate).

## What the app does and the command for it

Every action of the app that changes or checks a project or the library has a command. Undo and redo are the one exception: they live in the app only.

| App | Command |
|---|---|
| File > New project, a sample plan on the home screen | `project new`, `project new --image` |
| Instructions file for tools that work on a project | `agent-guide` |
| Settings: the button that installs the skill file | `skill install --out <folder>` |
| File > Save as | `project save-as <folder>` |
| Open dialog: Load or Keep mine | `project recover`, `project recover --discard` |
| File > Pack project, Unpack into library | `pack`, `unpack` |
| Scale tool | `scale set`, `scale from-points` |
| Wall, point, room, opening, stair, light and light strip tools | `wall`, `point`, `room`, `opening`, `stair`, `light`, `light-strip` |
| Site tools: ground, paths and lawns, fences, boundary walls, gates; Foundation band | `site ground set`, `site ground clear`, `site surface ...`, `site fence ...`, `site wall ...`, `site gate ...`, `site list`, `foundation set`, `foundation clear` |
| Detect | `detect`, `detect --apply` |
| Floor tabs | `floor add`, `floor set`, `floor copy`, `floor remove` |
| Roof sections | `roof set`, `roof clear`, `roof list` |
| Dormers | `dormer add`, `dormer set`, `dormer remove`, `dormer list` |
| Tower tool | `tower add` |
| Bay window tool, Bay window group | `bay add`, `bay set`, `bay remove`, `bay list`, `bay shapes` |
| Corner window tool, Corner window row of an opening | `opening corner add`, `opening set --corner` |
| Curtain wall and Lift groups | `wall set --kind curtain`, `stair-core add --kind lift`, `stair-core set` |
| Ruin group | `ruin show`, `ruin set`, `ruin clear` |
| Floor void tool, Floor void group | `void add`, `void set`, `void remove`, `void list` |
| Roof covering, Eaves and Exposed rafters rows of the roof groups | `roof covering`, `roof coverings`, `roof eaves`, `roof rafters` |
| Half-timber and Log wall rows of a wall | `wall set --half-timber ...`, `wall set --kind log ...`, `wall finishes` |
| False ceiling and Ceiling fixtures rows of a room, the fixture set page | `ceiling set`, `ceiling show`, `ceiling styles`, `fixture add`, `fixture set`, `fixture remove`, `fixture list`, `fixture kinds` |
| Interior style group of the building and of a room | `interior styles`, `interior show`, `interior apply` |
| Look group | `look show`, `look set` |
| Texture placement | `surface list`, `surface uv set`, `materials set --uv-offset`, `select set --uv-offset` |
| Asset pickers of parts | `part roles`, `part asset`, `part look` |
| Quality target, Quality check | `quality targets`, `project set --quality-target`, `check` |
| Flats: the Flats group of a floor, the Flat row of a room, Front door of on a door | `flat add`, `flat set`, `flat remove`, `flat list` |
| Properties: furniture, swap, mount, tilt, Update item size | `place`, `item move`, `item rotate`, `item swap`, `item attach`, `item detach`, `item mount-ceiling`, `item unmount-ceiling`, `item tilt`, `item params` |
| Properties: Length, Breadth, Height, the lock and Reset size of an item; the same boxes for several items | `item set` |
| Properties: door and window assets | `opening set --frame` |
| Properties: materials | `material set` |
| Trim | `trim set`, `trim show`, `trim profiles` |
| Properties: Variation group and its preview, Make variations | `variation set`, `variation preview`, `variation copies` |
| Build, Check build, Cancel build, Show build report | `build`, `build --check`, `build cancel`, `build report` |
| Save 3D picture | `render` |
| Export, Check export, Export anyway, Cancel | `export`, `export --check`, `export --force`, `export cancel` |
| Export window: groups, modular kit, gameplay data | `export groups ...`, `export kit on\|off`, `export gameplay on\|off` |
| Unreal Engine section: status, Send to Unreal, Sync, Auto sync, Live sync, Shell, Doors and windows, Furniture and props, Unlink, Pack with materials, last report | `link unreal status`, `link unreal send`, `link unreal sync`, `link unreal set --send --auto-sync --live-sync`, `link unreal live`, `link unreal unlink`, `link unreal set ...`, `link unreal report` |
| Settings > Engines, and the Plynth Link line of the Unreal Engine section: Install Plynth Link, Update Plynth Link | `link unreal plugin`, `link unreal plugin install` |
| Unreal Engine section: Remove from Unreal..., with its box to also delete the building's folder | `link unreal remove`, `link unreal remove --with-folder --yes` |
| Assets and materials catalogs, imports, inboxes, rescans, thumbnails | `assets ...`, `materials ...` |
| Add to materials catalog | `materials from-asset` |
| Add the sample items | `samples add` |
| Add the sample materials, shapes and generators | `library add-sample-materials`, `library add-sample-shapes`, `library add-sample-generators` |
| Integrations | `library integrations`, `library integration ...` |
| Setup check | `doctor` |
| Settings | `settings show`, `settings set` |
| Help, Check for updates, Update | `update --check`, `update` |
| Home screen recent projects | `project recent` |
| Command line editing banner | `session begin`, `session end`, `session status` |
| About | `version` |

Zoom, pan, the tools themselves, the help pages, the terminal and opening folders need no command: every answer names the files and folders it used.

## Working while the app is open

Plynth's app and the command line can both work on the same project folder. To keep one from overwriting the other, the command line uses an edit session. The steps for a script or other program:

1. **Begin.** Run `plynth session begin --tool <name>`. If the app has the project open, it turns read only: a banner appears saying "Being edited from the command line by <name>", the canvas is dimmed, and Undo, Redo, Save, Save as and the floor tab's Set plan image are disabled.
2. **Edit.** Run commands such as `point add`, `wall draw` and `room add`. Each one saves to the project folder. The app notices the change within a second and shows it live. Zoom and pan stay where they were.
3. **End.** Run `plynth session end`. The app reloads once and becomes editable again.

A worked example:

```
plynth session begin --tool my-script
plynth point add --x 0 --y 0
plynth point add --x 5 --y 0
plynth wall add --from p1 --to p2 --thickness 0.3
plynth session end
```

### What gets refused

If the app has the project open and no session is active, an editing command is refused:

```json
{"ok":false,"command":"point add","error":{"code":"locked","message":"The project is open in the Plynth app. Run 'plynth session begin' first so the app does not overwrite your changes."}}
```

If the app has unsaved changes, `session begin` itself is refused, because starting would throw those changes away:

```json
{"ok":false,"command":"session begin","error":{"code":"unsaved_changes","message":"The project has unsaved changes in the Plynth app. Save or discard them in the app first."}}
```

Save or discard in the app, then run `session begin` again.

If the app does not have the project open, editing commands just run. A session is still allowed and harmless, so a script can always begin one.

Read only commands such as `project info`, `point list`, `wall list`, `opening list`, `opening shapes`, `floor list`, `stair list`, `stair types`, `roof list`, `roof types`, `room list`, `room find`, `build` and `detect` without `--apply` are never refused. `floor add`, `floor set`, `floor copy`, `floor remove`, `stair add`, `stair set`, `stair remove`, `roof set` and `roof clear` change the plan, so they follow the rules above. `build` only writes into the project's `build` folder and never changes the plan.

### Expiry

A session lasts 5 minutes after the last command. Every command except `session status` and `session end` moves that time forward. If a script goes quiet for longer, the session ends by itself and the app becomes editable. The next edit command is then refused with `locked` and the message "The edit session ended after 5 minutes without commands. Run 'plynth session begin' again." Begin again to continue.

### Unlock now

The banner in the app has an "Unlock now" button. After a confirmation it ends the session at once. The script's next edit is refused with `locked` until it begins a new session. This is how a person takes the project back.

### Autosave

The app keeps a recovery copy of unsaved work in the project's `autosave` folder. The command line never reads, writes or removes it. `project info` only reports whether it exists.

### The two small files

The session uses two small files in the project folder: `session.lock` (the command line session) and `app-state.json` (the app has this project open). They are not part of the project. Both are safe to delete when the app is closed. A crashed app does not block the command line, because the app file counts only while the app's process is still running.
