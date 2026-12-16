# Plynth 0.6.2 alpha: an easier window to work in

Plynth turns a 2D floor plan image into a game-ready 3D building for Unreal Engine. Load a plan, mark walls, rooms, openings and furniture, and press Build. Blender builds the building in the background and Plynth exports it as FBX or GLB with textures. Everything the app does is also available from the command line, so scripts can make buildings without the window.

This is the 0.6.2 alpha. The version number stays plain 0.6.2, and the app, the installer and the update dialog say "alpha". It works end to end, but expect rough edges and keep a copy of projects you care about. It is free and open source.

This release is about the window. You can select many things on the plan at once and copy, paste and duplicate them, drag on number fields to change them, and find every panel in fewer clicks. Names replace raw ids, labels no longer sit on top of each other, and export choices live in one place.

## Working on the plan

- **Select many.** Drag on empty space to draw a selection rectangle. Shift adds to the selection and Ctrl takes away, also with a single click. Esc or a click on empty space clears it.
- **Move and change many.** Drag one of the selected objects to move them all in one undo step. The inspector shows how many of each kind are selected, edits the values they share, shows "Mixed" where they differ, and deletes them together.
- **Copy, paste, duplicate, select all.** Ctrl+C, Ctrl+V, Ctrl+D and Ctrl+A work on the plan. Paste onto the same floor or Duplicate moves the copy 0.5 m; paste onto another floor or into another project keeps the position. Walls, rooms or stairs that a copied object needs but that were not copied are found on the target floor, or the object is left out with a note.
- **From the command line.** `plynth objects list`, `move`, `delete`, `copy`, `paste` and `duplicate` work on objects by id, by rectangle (`--rect x0,y0,x1,y1`) or all of a floor. `select list` and `select set` take `--rect` too.
- **Names instead of ids.** Rooms, decks, light strips, railings, stairs and items are labelled by name on the plan and in the inspector, such as "Bedroom 2" or "Cove strip". The id is in the tooltip.
- **Labels avoid each other.** Room names come first, then the selected object, then item labels. A label with no free spot is hidden, except the selected one.
- **Light fixtures have their own symbol.** Lamps from the library are drawn from their own lights: a wall, ceiling or standing mount, and a bar for a long light.

## Number fields

- **Drag to change.** Hover a number field and drag left or right to change the value, as in Unreal Engine and Blender. The building updates while you drag and the whole drag is one undo step. Shift is finer, Ctrl is ten times faster and Esc puts the value back. A click without a drag lets you type as before.
- **Cleaner fields.** Drop-downs show an arrow, and the small up and down buttons on number fields are gone; the keys and the mouse wheel still step the value.

## The window

- **Side bar tabs.** The right side bar has labelled tabs for Selection, Project, Floor and Terminal, always visible. A click opens the panel on that tab, a click on the open tab folds it. The terminal moved there from the bottom panel, which keeps Problems and Build log. Ctrl+` still opens the terminal.
- **Build turns into Cancel** while a build runs.
- **The 3D page** shows a Build button when nothing is built yet, keeps the floor tabs with their eye buttons inside each tab, and labels its view buttons "Top" and "3D".
- **Destructive buttons look different.** Remove and Clear buttons that cannot simply be undone are drawn as danger buttons, and clearing every planned light asks first.
- **Interface scale.** Settings has an interface scale of 100, 125 or 150 percent for large screens. It applies after a restart. On wide screens the side bar opens wider until you choose your own width.
- **Smaller fixes.** The tool rail no longer covers the page tabs, Check build is off until a build exists, the home screen hides status items that belong to a project, cut off text in the inspector and floor tabs is fixed, and short dialogs have no folding sections.

## Settings, help and setup

- **Settings holds all machine preferences.** Folders (library, projects, Blender), Interface (scale, autosave) and the coding assistant setup. `plynth settings set --interface-scale` and `--autosave-seconds` do the same.
- **No library.** When no asset library is set, the Assets, Materials and Sources pages, the Furniture tools and Furnish say so once, with a button that opens the folder settings.
- **Setup check** shows failing items first and has one Blender card.
- **Help** is split into Using Plynth and For developers, and an unknown help page opens Getting started.

## Export options in one place

- **One Export options card** on the Export page holds the atlas, trim sheets, wear, rooms as separate meshes and the outside only version, plus the export mode, game budget and lighter exports. `plynth export options show` and `export options set` do the same.
- **Behaviour change:** these choices are now saved once for the project and used by Unreal sends and plain FBX and GLB exports alike. A project whose Unreal link already had one of them on now also gets it in FBX and GLB exports. Turn it off with `plynth export options set --atlas off` (and the other options) or in the Export options card.

## Files

- Settings files are now version 8 and export option files version 7. Older files are read and moved over automatically. Clips copied from the plan use the new format `plynth-clip` version 1. See docs/COMPATIBILITY.md.
