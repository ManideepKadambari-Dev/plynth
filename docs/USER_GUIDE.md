# User guide

This covers what Plynth does today: the home screen, opening a project, showing its plan image, setting the scale, drawing walls (straight and curved, with rounded corners), placing doors, windows and other openings, setting heights, adding floors, stairs and roofs, finding walls and openings in the image automatically, making rooms, placing furniture from the library, undo and redo, saving, building the building and looking at it in 3D, the setup check, the library, the assets catalog and the materials catalog, putting materials on walls, rooms and the whole project, working next to the command line, the built-in terminal, generators, and the help pages.

New here? Start with [Getting started](GETTING_STARTED.md). For keys see [Keyboard shortcuts](SHORTCUTS.md). For scripts see the [Command line guide](CLI_GUIDE.md). For Blender, the library folder and the first run see [Setting up Plynth](SETUP.md).

## The window at a glance

The main window has the same parts on every screen. Plynth uses a dark look called Ink and Slate, with the Inter font for text and JetBrains Mono for numbers and file paths.

- **Title bar** at the top: the menus (File, Edit, View, Build, Catalog, Help) on the left, the project name with its save state in the middle, and the window buttons on the right.
- **Top bar** under it: the **Plan**, **3D** and **Export** switch on the left, and at the right the build state chip and the **Build** button. See "The top bar".
- **Tool rail** on the left edge: the drawing tools in six groups, then Assets, Materials, Sources, Terminal, Help and Settings. See "The tools".
- **The plan, the 3D view or the Export page** in the middle. The floor tabs sit under the plan and the 3D view, each with an eye button inside it that hides the floor in the 3D view. The Export page has no floor tabs. The empty 3D page has a **Build** button, and the 3D view's **Top** and **3D** buttons carry text labels.
- **Inspector** on the right: Selection, Project, Floor and Terminal, as labelled tabs on a strip that is always shown. See "The inspector".
- **Bottom panel** under the middle: Problems and Build log. See "The bottom panel".
- **Status bar** at the very bottom: the plan image's name and size, a hint for the active tool, the cursor position and the zoom (only on the Plan page), and the **Terminal** and **Problems** buttons. On the home screen the zoom and Problems are hidden.

Only you change the size of the window. Panels take room from the plan, never from the screen, and text that does not fit is shortened or scrolls. The smallest window is 960 by 600 pixels.

## The home screen

The home screen is the first thing you see when Plynth starts without a project. It also shows when you close a project, and when you choose **File > Home** (Ctrl+Shift+H). On the very first run the setup check opens on top of it.

The heading says **Start a project**. Under it are **New project** and **Open project**, the same as the File menu.

**Recent projects** fill the middle. Each project is a card with a picture of its plan, the project name, and when you last opened it.

- Click a card to open that project. If you have unsaved changes in the project that is open now, Plynth asks about them first.
- **Show folder** opens the project folder in Explorer.
- **Remove** takes the project off the list. Nothing on disk is deleted.
- Type in **Search projects** to filter the list by name or folder. When nothing matches, **Clear search** shows every project again.
- A project whose folder is gone shows as **Missing**, in amber, with "Folder not found". It cannot be opened. Press **Remove** to clear it, or put the folder back and it opens again.
- With no projects yet, the list says "Projects you open or save show up here." and has a **New project** button.

Projects join the list when you open or save them in the app. The list keeps the last 30. It belongs to this computer and is kept in the settings file, not in the project. `plynth project recent` prints the same list for scripts.

**The side column** has:

- **Sample projects**: whole projects to open and look around in. See "Samples".
- **Sample plans**: the sample plan images that come with Plynth. Click one to start a new project with it as the plan image of floor 1, a quick way to try the tools. The New project window opens first, as for **New project**.
- **Help**: links to the help pages, such as Getting started, User guide and Keyboard shortcuts. Each opens in the Help window. See "Help".
- **Setup status**: "Setup is ready.", or in amber what needs attention, with a **Fix** button that opens the setup check. See [Setting up Plynth](SETUP.md).
- **Projects folder**: the folder where new projects go. Click it to open it.
- The version of Plynth that is running.

When a project is open and you came here with File > Home, a **Back to** button returns to it. The project stays open behind the home screen and nothing is saved or closed.

## Projects

A project is one folder:

```
MyApartment/
  project.json      settings, export mode, grid size
  plan.json         all marks
  export-options.json  your group edits and the Unreal link switches (only once you change one)
  plans/            floor1.png, floor2.png
  build/            building.glb, build.json
  export/           GLB files, reports
  renders/          images for checking results
  autosave/         a recovery copy of unsaved work
```

Only `plan.json`, `project.json` and `plans/` are the real project. `build/`, `export/`, `renders/` and `autosave/` can be deleted at any time; Plynth recreates them. Today `build/` and `autosave/` are used as well. `build/` is made by the Build button.

Projects saved by older Plynth releases always open. See [Opening old projects](COMPATIBILITY.md).

Two small files, `session.lock` and `app-state.json`, may also appear. They are explained below and are safe to delete while Plynth is closed.

### Create and open

- **File > New project...** (Ctrl+N), or **New project** on the home screen, opens the New project window. Type a **Name** and choose the **Location**, the folder the project folder goes in. It starts at your projects folder, and **Browse...** picks another. The window shows the folder it will make. **Create** makes that folder, saves the new project in it and opens it, so **Save** never asks for a folder later. **Cancel** leaves the open project as it was. Create stays off, with a sentence that says why, while the name cannot be a folder name (it is empty, holds one of `\ / : * ? " < > |`, ends with a dot, or is a name Windows keeps, such as CON) or while the location already has a folder of that name with files in it.
- **File > Open project** (Ctrl+O) asks for a project folder. You can also pick one from the recent list on the home screen.
- **File > Close project** (Ctrl+W) closes the project and goes to the home screen. If there are unsaved changes it asks "Save changes to <name>?" first, with Save, Don't save and Cancel.
- **File > Home** (Ctrl+Shift+H) goes to the home screen and keeps the project open behind it.

You can also open a folder from a terminal: `plynth MyApartment`.

A new project always has its folder. Starting a new project with unsaved changes asks "Save changes to <name>?" first, after you press Create.


**While a project opens.** A row above the status bar shows what is being read, with a **Cancel** button; Escape cancels too. The window still draws, moves and closes, but clicks and keys wait until the project is open, so nothing you do can end up in the wrong project. The project you had open stays as it was, with its unsaved changes, until the new one has been read. When you cancel, or the new project cannot be read, you go on where you were.

**Folders that are not reachable.** A projects folder, a library folder or a recent project can be on a drive that is locked (for example by BitLocker), not connected or without rights for you. Plynth no longer closes on start in that case. The Home screen shows the folder as "not reachable" (and a recent project as "Folder not reachable") and starts normally. Unlock or connect the drive, or pick another folder in the setup check, and the project is there again. A folder that was deleted shows as "Folder not found".

## The plan image

Right-click a floor tab under the plan, such as **Floor 1**, and choose **Set plan image...**, or **Replace plan image...** when the floor has one. Then pick a PNG, JPEG or BMP. The image is set on that floor, and that floor is shown. You can undo it. Ctrl+Shift+O and dropping an image file on the window set the image of the floor that is shown. A floor with no image shows a blank sheet instead (see "A plan without an image" below).

Plynth fits the image to the window. Zoom with the mouse wheel, pan with the middle button or with Space and the left button. Ctrl+0 fits again and Ctrl+1 shows 100 percent. The full list is in the shortcuts page.

The plan sits on a sheet of paper in the middle of the dark window, like a drawing on a table. Dots in the canvas around it help you judge distances. A compass and a zoom control float over the corners of the plan.

Once the scale is set (or when there is no image, see below), points and walls are drawn over the image: walls as blue bands of their real thickness, points as small blue dots, openings as gaps in the bands, rooms as a faint blue fill with a name and an area.

If the image file is missing, the sheet shows "The plan image ... could not be opened." You can still edit and save. See "When a plan image is missing" below.

## The tools

A rail of buttons sits at the left edge of the plan. It holds the drawing tools in six groups. Point at a group, or press Tab to it and press Enter, and a side menu opens beside it with the tools of that group, each with its name and key. Click a tool to use it. The active tool is the one lit in the rail.

| Group | Tools in it |
|---|---|
| Select | Select |
| Walls and rooms | Wall, Opening, Corner window, Bay window, Room, Scale, Detect |
| Stairs and levels | Stair, Floor void, Tower, Column |
| Outside | Canopy, Deck, Railing, Awning, Slat screen, Dormer, Site |
| Lights | Light, Light strip |
| Furniture | Furniture |

Below the groups are the rows that open other parts of the app: **Assets**, **Materials** and **Sources** (each opens its window), **Terminal**, **Help** and **Settings**.

- Labels show when you point at the rail. The open rail starts below the top bar, so the Plan, 3D and Export tabs stay visible. With no library folder set, the **Furniture** group is dimmed, its tooltip says why, and a click asks you to choose a library folder.
- The pin button at the bottom (**Keep open**) keeps the rail open with its labels showing. Press it again to let the rail close when the pointer leaves. Plynth remembers the choice.
- A group remembers the tool you used last in it, and its tooltip says which.
- The tool keys still work when the canvas has focus, and the Edit menu has an entry for every tool.

**Settings** holds what belongs to this computer rather than to one project. Every change is saved at once.

- **Folders**: the library folder, the projects folder and the Blender to use. A folder that is not a library can be made into one. **Use newest** goes back to the newest Blender Plynth finds.
- **Interface**: the interface size (100, 125 or 150 percent), which applies after a restart, and how often the open project is autosaved (10 to 600 seconds, 30 by default).
- **Engines**: one row for each game engine Plynth sends to. The Unreal Engine row shows the project open in Unreal, whether Plynth Link is installed there and ready, its version and whether it is prebuilt for your Unreal version, and the **Install Plynth Link** or **Update Plynth Link** button. See "Unreal Engine link".
- **Coding assistant**: connects one you run yourself to the command line, as the AI integration guide explains.

The same values are set from the command line with `plynth settings set`. Anything that needs a library folder shows **Choose a library folder** with an **Open Settings** button.

This table lists every tool and its key:

| Tool | Key | What it is for |
|---|---|---|
| Select | V | Pick points, walls, openings, furniture and rooms, drag points, openings and furniture, bend walls |
| Scale | S | Tell Plynth how long something on the image really is |
| Wall | W | Draw walls |
| Opening | O | Place doors, windows and other openings on walls |
| Room | R | Turn a closed area into a room |
| Stair | T | Place a stair that climbs to the next floor up, outside steps or a ramp |
| Light | L | Place a ceiling light marker |
| Light strip | K | Draw a line of light, or light the steps of a stair |
| Canopy | C | Draw a roof over an open area, such as a porch or a carport |
| Awning | A | Put an awning over a door or window |
| Deck | B | Draw a deck, porch or terrace outside the walls |
| Railing | H | Draw a railing along a line, or round a deck |
| Slat screen | J | Stand a screen of timber slats in front of a wall |
| Column | U | Place columns and posts |
| Dormer | M | Place a dormer on a pitched roof |
| Tower | N | Draw a round tower |
| Bay window | I | Put a bay window on a wall |
| Corner window | X | Put a window round a corner |
| Floor void | Q | Cut a hole through a floor for a double height room or an atrium |
| Site | Y | Draw the ground, paths, fences, boundary walls and gates round the building |
| Furniture | P | Place furniture from the library |
| Detect | D | Find walls, openings and rooms in the plan image for you |

The status bar at the bottom shows the position of the cursor in metres and a short hint for the active tool. If a tool cannot do what you asked, the reason shows there in amber for a few seconds instead of in a dialog.

The Scale and Detect tools need a plan image. A project with no plan image needs neither: it is drawn on a blank sheet and every other tool works on it. When a plan image is set and the scale is not, those tools are greyed and their tooltips say "Set the scale first (S)", because a click on the image cannot be turned into metres without it. The Furniture tool also needs a library folder, and says "Needs a library folder. Choose one in Settings." without one. While the command line is editing the project, the Scale, Wall, Opening, Room, Furniture and Detect tools are disabled and you can only select. You can still click to look at things.

## The inspector and the app's windows

### The inspector

The **inspector** is the panel on the right of the plan. A strip of labelled tabs runs down its right edge and is always shown, folded or open, on the plan, the 3D view and the Export page. It has four tabs:

- **Selection** shows the properties of what is selected, or of the tool in use. With nothing selected it says what to do.
- **Project** holds the settings of the whole project: scale, grid, export mode, sun and sky, look, roofs and materials, and the other project groups described in this guide. The advanced parts are folded.
- **Floor** holds the settings of the floor you are looking at: its name, ceiling height, slab thickness, plan image and image offset.
- **Terminal** is the built-in terminal. See "The terminal".

On the Export page the Selection tab shows the details of that page.

Each group is a folding section with a title. Click a title to open or close it. Advanced parts start closed, and Plynth remembers which sections you opened or closed. Nothing is lost when a section is folded.

- Click a tab to open the inspector on it. Click the tab that is open to fold the inspector, and the plan takes the space. **View > Inspector** (Ctrl+Shift+P) folds and opens it too.
- Drag the edge between the plan and the inspector to make it wider or narrower. On a window wider than 2200 pixels it opens wider until you drag it.
- Plynth remembers whether the inspector was open, how wide it was and which tab was showing, and opens it the same way next time.

**Number fields** can be dragged. Press on a field that has no focus and drag left or right to change its value, as in Unreal Engine or Blender. Each step of the field takes a few pixels of movement. Hold Shift for fine changes and Ctrl for coarse ones. The plan follows the drag, and the whole drag is one undo step. Esc during the drag puts the old value back. A click without moving puts the caret in the field so you can type.

Wherever this guide says "the inspector", it means this panel. The old Properties button in the bar is gone.

### The bottom panel

The **bottom panel** sits under the plan and has two tabs:

- **Problems**: **Check build** (off until a build exists), the problems of the last build or check, and the last build's summary, files and steps. See "Build problems".
- **Build log**: the steps and messages of the last build, with **Copy** and **Open file**.

Open it with Ctrl+Shift+B (Problems), **Build > Build log**, or the **Problems** button in the status bar. Press the same key again to hide it. Drag its top edge to make it taller. Plynth remembers whether it was open, its height and its tab. The **Problems** button in the status bar shows the number of problems.

### The app's own windows

The catalogs each open in a window of their own, so you can keep them beside the plan or move them to a second screen:

| Window | Opens with | What it holds |
|---|---|---|
| Assets | **Catalog > Assets catalog** (Ctrl+Shift+A) or **Assets** in the tool rail | The assets catalog, its import queue and the details of an asset |
| Materials | **Catalog > Materials catalog** (Ctrl+Shift+M) or **Materials** in the tool rail | The materials catalog and the details of a material |
| Sources | **Catalog > Sources and integrations** (Ctrl+Shift+I) or **Sources** in the tool rail | BlenderKit, Fab and your own files |
| Import materials | **Catalog > Import materials...** or **Import** in the Materials window | The screen that imports textures and .blend materials |
| Export | **View > Export in own window**, then Ctrl+Shift+X | The Export page in a window of its own. See "The Export page" |

- There is one window of each kind. Opening it again brings it to the front.
- These windows belong to the main window. They stay in front of it, share its task bar entry, and a maximized one comes back maximized.
- Each window remembers its size, its place and its screen. If that screen is gone, it opens over the main window.
- The windows have the same title bar as the main window: drag it to move, double click to maximize, and drag an edge to resize.
- The shortcuts with Ctrl, Alt or a function key, such as Ctrl+Z, Ctrl+S, Ctrl+B and F1, work in these windows too.
- Closing the main window closes them all.

## A plan without an image

A project does not need a plan image. A new project, or one made from the command line, shows its floors on a blank paper sheet instead: a faint grid with one line for each metre, sized to the building with a margin of 3 metres (and at least 12 by 9 metres), so an empty floor shows a sheet of 20 by 15 metres. The sheet is drawn at a fixed 100 pixels per metre and is the same on every floor. It grows as the building grows. Fit, zoom, selection, the inspector and every drawing tool work as on a traced plan, and the plan always shows what is in the project file.

Nothing is written to the project to make this sheet, so the command line and the app stay equal. The inspector shows the scale as "Not set" with a line saying the plan is drawn at 100 px per m. To trace a drawing later, set a plan image on a floor and then set the scale with the Scale tool. Marks keep their metre values and are shown again once the scale is set.

## Setting the scale

Plynth needs to know how big the drawing is. You tell it by measuring something on the plan whose real size you know, such as a wall length written on the plan or a door.

1. Press S, or click the Scale tool.
2. Click one end of the known length. Move the mouse: an amber line follows it and shows its length in image pixels. Hold Shift to keep the line horizontal or vertical.
3. Click the other end.
4. In the "Set scale" box, type the real distance between the two points in metres, and choose Set scale.

Esc cancels while you measure. Two clicks closer than a pixel are refused. This tool does not snap to anything, because it measures the image itself.

If a scale is already set, the box starts with the distance Plynth measures now. When the plan already has points, a box "Keep marks on the image" appears and is ticked. Ticked means the points and walls stay on the same spot of the picture, so their metre values change to match the new scale. Wall thickness, heights and widths are real sizes and stay as they are. Unticked means every metre value stays and the marks move on the picture. Setting the very first scale moves nothing. You can undo a scale change, and the marks go back exactly.

The scale shows in the inspector as "100.0 px per m".

## Drawing walls

Press W, or click the Wall tool. While it is active, the grid shows as thin lines when the lines are at least 8 pixels apart on screen.

1. Click where the wall starts.
2. Click where it ends. The wall is drawn.
3. Keep clicking. Each click draws the next wall from where the last one ended. This is called a chain.
4. To close a room, click the first point of the chain again. The wall is drawn and the chain ends by itself.
5. To stop without closing, press Esc or click the right mouse button. The next click starts a new chain.

An amber band follows the mouse, with the thickness of the wall that would be drawn. The amber mark at its end shows what the click would snap to, and thin dashed amber lines show which points it lines up with.

**Snapping.** A click does not land exactly where the mouse is. Plynth looks, in this order:

1. An existing point within about 10 screen pixels. The wall then uses that point. A ring marks it.
2. The body of an existing wall within the same distance. The wall you draw ends on it, and the old wall is cut in two there, so they meet at a shared point. This is a T junction. A small cross marks it.
3. Lining up. When the x or the y of the spot is within the same distance of the x or y of another point (or of the start of the wall being drawn), it takes exactly that x or y. A thin dashed line runs from that point to the spot. So a wall from one point to a spot a little higher or lower comes out exactly straight, and corners come out square.
4. The grid, if "Snap to grid" is on. A small plus marks the grid point. When only one of x and y lines up, the other one goes to the grid.
5. Nothing: the exact spot you clicked.

**Keys while drawing.** Hold Shift while you click to keep the new wall exactly horizontal or vertical from the last point. A point close by still wins over Shift, so you can always close a loop. Hold Ctrl while you click to place the point freely, with no snapping and no lining up at all. Press G, or use View > Snap to grid, to turn grid snapping on or off. Snapping to points and walls, and lining up, stay on.

**Thickness.** A wall drawn from or to an existing point or wall takes the thickness of the wall it joins, so walls that meet match. When both ends join walls of different thickness, the start wins. A wall that joins nothing gets the thickness in the "New walls" box, which the inspector shows while the Wall tool is active. It starts at 0.2 m and is kept until you close Plynth. The amber band shows the thickness the wall will get. Changing a wall's thickness later in the inspector changes only that wall.

**Straight walls become one wall.** When a wall you draw starts or ends on the end point of an existing wall and the two run in a straight line, have the same thickness, height and materials, and no third wall ends there, they become one wall with no break. A wall drawn between two such walls joins all three. It is part of the same undo step as the drawing, and the older wall keeps its id. If the end point is merged away, the chain ends there. A wall at an angle, of another thickness or at a corner stays separate.

**Splitting rooms.** A wall drawn across a room, from one point of its outline to another through its inside, splits the room in two in the same step. The part with the larger area keeps the room. The other part becomes a new room with the same type and materials, and furniture and lights standing in it move to it. A wall that only touches a room at one point, or runs outside it, leaves the room as it is. Ctrl+Z makes it one room again.

Every wall is one undo step, even when it also made new points or cut another wall. Ctrl+Z removes the wall and puts the cut wall back together. If you undo, redo or reload while a chain is open, the chain ends.

## Selecting and editing

Press V for the Select tool. It is the tool you start with.

- Click a point, a wall, an opening, a piece of furniture or a room to select it. It turns amber, and the inspector on the right shows it. Click on nothing, or press Esc, to clear the selection.
- To select several objects, drag on an empty part of the plan. A rectangle appears, and every object on the floor that lies fully inside it is selected: points that no selected wall uses, walls, rooms, openings, furniture, lights, stairs and site parts. Hold Shift to add to the selection, or Ctrl to take objects out of it, with a click or a rectangle. Press Esc or click on empty space to clear it. The plan pans with the middle button, or with Space and the left button.
- Every selected object is drawn in amber. Delete removes them all, and dragging any one of them moves them all, as one undo step each. The inspector shows how many are selected. When they are all walls, openings or rooms it shows the values they share, and **Mixed** where they differ. Change a value and it changes in all of them, as one undo step.
- Ctrl+C copies the selected objects, with the walls and points they need: a wall brings its two points and a room brings its walls. Ctrl+V pastes them onto the shown floor. On the floor they were copied from the copies move by 0.5 m so they do not sit on the originals. On another floor, or in another project, they keep their place. Ctrl+D duplicates in one step, moved 0.5 m. Ctrl+A selects everything on the shown floor. These keys work while the plan has the keyboard. Each paste is one undo step. An object that needs a wall, a stair or a deck that is not on the target floor is left out, and the status bar says so.
- Drag a point to move it. The walls at the point follow. It snaps like a click of the Wall tool: onto other points and walls, lined up with nearby points (a dashed line shows it), and to the grid. Shift keeps its move straight, and Ctrl moves it freely. A whole drag is one undo step.
- Drop a dragged point on another point or on a wall to join it there. Its walls then run to that point, or to a new point that cuts the wall in two, and take the thickness of the wall they join. If that makes a wall cut a room in two, the room is split as when drawing. The drag and the join are one undo step. A dragged point does not snap where it cannot be joined, such as the other end of its own wall, or a place where two walls would then join the same two points.
- Right click a wall and choose **Split here** to cut it in two at that place. A new point appears there, which you can drag or draw from. Openings and rooms stay with the right piece. A place covered by an opening cannot be split, and the status bar says so.
- Two straight walls that meet end to end in a line become one wall with no seam. Drop a dragged point on the point where the walls meet and they merge on their own, as part of the same undo step. Or right click one of the walls and choose **Join walls** (when the other wall meets it, or was the one selected before the click, the menu offers it). The walls must be straight and in a line, have the same thickness and height and the same inside and outside materials, and no third wall may end at that point. The first wall keeps its id. Openings, wall items, slat screens and cladding zones move onto the merged wall and stay where they were. When the walls cannot be joined, the status bar says why, for example that the materials differ. Undo splits them back as they were.
- Drag an opening along its wall to move it. See "Openings".
- Drag a piece of furniture to move it, or the round handle beyond its front edge to turn it. See "Editing furniture".
- Drag the blue ring in the middle of a selected wall to bend it. See "Curved walls".

**The inspector.** With nothing selected, it shows the scale, the grid size, the ceiling height of the floor and the wall item centre (change them and press Enter), and the number of points, walls and rooms. With a selection it shows:

| Selected | What you see and can change |
|---|---|
| A point | Its id, X and Y in metres (change a number and press Enter), the walls that end there, and its corner radius |
| A wall | Its id, the two points, its length along the wall, its thickness, its bend with a Straighten button, its lean and batter, its own height, and the number of openings on it |
| An opening | Its id and wall, its type, shape, hinge and swing, its offset and sill, its width and height, and a Delete button |
| A room | Its id, its type, its area, and the number of walls |
| A piece of furniture | Its thumbnail, name and size, its position, turn and heights, the room or wall it is on, and buttons to swap or mount it. See "Editing furniture". |

A number is only changed when you type in its box. Clicking into a box and leaving it never rounds the real value. Letters you type in a box go into the box and do not switch tools.

## Rooms

A room is a closed area made of walls. It has a type and an area, and it is what Plynth later turns into floors.

1. Draw walls so they close an area. The walls have to share points where they meet. Snapping does that for you.
2. Press R, or click the Room tool.
3. Click inside the closed area. A menu offers the room types: Living room, Bedroom, Kitchen, Bathroom, Hall, Dining room, Office, Storage and Other, and "No type yet".
4. Pick one. The room appears with a faint blue fill, its name and its area.

Click inside an existing room with the Room tool to change its type. You can also change the type in the inspector when the room is selected, with the Select tool.

If you click where no closed area exists, the status bar says "No closed area here. Close the walls around it first."

**The area.** The number shown is the floor inside the walls, in square metres. It is not the area between the wall centre lines. The thickness of every wall is taken off. A 4 m by 4 m square of 0.2 m walls shows 14.44 m². A wall that sticks into a room from one side, without closing off anything, is not counted as part of the room. A room inside another room, such as a box inside a hall, is cut out of the hall's area.

**Rooms keep their walls.** A room remembers the walls of the area it was made from. Cutting one of its walls with a T junction is fine, because the room takes the new part too. A new wall drawn across a room splits it in two (see "Splitting rooms" under drawing walls).

The same room finding is available to scripts with `room find` and `room add`. See the [Command line guide](CLI_GUIDE.md).

### Split levels

A villa often has a living room a few steps down, or a study a few steps up. Select the room and set **Level** in the inspector, from -3 m to 3 m: positive puts the room's floor above the floor's level, negative below it. The plan shows it in the room's label, for example "14.44 m², level +0.30 m". A room with no level is at its floor's level, as before.

- **Ceiling.** The room's ceiling stays at the floor's ceiling height unless you tick **Own ceiling height** and set **Ceiling**, the height from the room's own floor. A ceiling above the floor's ceiling height makes the room double height (next section). On a floor with no floor above it stops at the floor's ceiling height. A room keeps at least 2 m between its floor and ceiling.
- **Walls.** The walls of a floor with a sunken room go down to its lowest floor, so the room is walled all round and the drop between two levels is closed. Walls keep their height above the floor's level.
- **Doors and windows.** An opening stands at the higher of the two levels it joins, with its sill on top of that. The level outside a room is the floor's level, so a door out of a raised room gets steps outside, and a door out of a sunken room gets steps inside.
- **Steps at doors.** A door between two levels gets steps on the lower side, built from the stair material. Turn **Steps at doors** off in the floor's inspector to leave the drop. A difference of more than 0.9 m gets no steps and the build says so: use a stair. Select the door and use its asset group (role "Door steps") to build the steps from a library asset instead; Plynth's steps are built when the asset cannot fit.
- **Stairs, items and lights.** A stair starts at the level of the room it stands in and climbs the rest of the way to the floor above. An item or a light stands on its room's floor, and its height is measured from there, so a ceiling item hangs from its own room's ceiling.
- **Upper floors.** A room on a floor that has a floor below cannot be sunk into the slab, so a negative level there is built at the floor's level and the build says so. Raise the other rooms instead.

The build reports problems in plain words: `room_level_sunk_in_slab`, `room_level_too_high`, `room_ceiling_too_tall`, `door_step_too_tall`, `door_level_drop` and `opening_above_wall`. The 3D view shows the levels, steps and walls as built. Scripts set the same values with `room level`, `room ceiling` and `floor steps`. See the [Command line guide](CLI_GUIDE.md).

### Double height rooms

A living room can be two storeys tall. Select the room, tick **Own ceiling height** and set **Ceiling** above the floor's ceiling height, up to the ceiling of the floor above. With a floor above, the room is double height: the slab, floor and ceiling of the floor above are cut away over it, and the room's ceiling rises to the height you set. The plan shows the opening on the upper floor with a dashed outline.

- **Gallery railing.** The opening on the upper floor gets a guard rail along its free edges, never along a wall. Untick **Gallery railing** in the room's inspector to leave it open, and pick the railing style next to it. Plynth builds the rail; select it on the upper floor to swap it for a library asset.
- **Walls.** The walls of the room that the floor above does not stand over are built up to the new ceiling. A wall the upper floor continues keeps its storey height, so the two never overlap, and so does a wall shared with a lower room, where the slab edge and the rail stand.
- **Lights and items.** A ceiling light or a ceiling item in the room hangs from the real ceiling.
- **Split levels.** A sunken room can be double height too: its ceiling counts from its own floor.
- **Problems.** A room, an item or a wall of the floor above that stands over the opening is reported as `room_over_double_height`, `item_over_double_height` or `wall_over_double_height`. A ceiling that stays inside the slab is held to the storey (`room_ceiling_in_slab`) and one past the floor above stops there (`room_ceiling_too_tall`).

Scripts use `room ceiling`, `room gallery` and `room double-height`. See the [Command line guide](CLI_GUIDE.md).

## Openings

An opening is a cut through a wall: a door, a window, or a plain opening with nothing in it. It sits on one wall and cuts the wall's band, so the plan image shows through the gap.

### Placing openings

1. Press O, or click the Opening tool. It needs a scale.
2. The panel on the right shows what the tool will place. Pick the **Type** (Door, Window or Plain opening) and the **Shape** (see below). For a door, pick the **Hinge** and **Swing** as well. Width, height and sill are set here too.
3. Move the mouse over a wall. An amber outline of the opening follows it along the wall. It moves in steps of 5 cm. Hold Ctrl to place it freely.
4. Click. The opening is added and selected, so its page opens in the panel.

If the opening would not fit where the outline is, the outline is dashed and the status bar says why, for example "The opening overlaps o1 on wall w2." A click then does nothing. Move along the wall until the outline is solid.

The status bar hint reads "Click a wall to add an opening." Hold **Ctrl** to place it freely. The wall view sets the height.

You can also add an opening from the wall view. Press O, then click on the wall face. See "The wall view".

**Type.** A door starts on the floor. A window starts higher up, at its sill height. A plain opening is a cut with no leaf and no glass, such as an archway. It starts on the floor.

**Default sizes.** Width, height and sill in the tool page are the defaults for the type you picked. Change one and it is kept for every opening you place later, and it is saved with the project. The built-in sizes are a door of 0.9 by 2.1 m, a window of 1.2 by 1.2 m starting 0.9 m up, and a plain opening the size of a door. The ceiling height for new floors is 3.0 m. A set of sizes that does not work together, such as a window that would end above the ceiling, is refused. Type, shape, hinge and swing belong to the tool and are not saved. Changing a default does not change openings that are already placed.

**Hinge and swing.** These matter for doors. A wall has a direction, from its first point to its second point. Stand on the first point and look at the second: the side on your right is the wall's right side. The Hinge says which jamb the door hangs on, the one near the wall's first point ("Start of wall") or the one near its second point ("End of wall"). The Swing says which side of the wall the door opens toward, Left or Right. On the plan a door is drawn as a leaf, a line from the hinge jamb square to the wall, and a quarter arc from the end of the leaf to the other jamb. If the door opens the wrong way, change Swing or Hinge in the panel. You do not have to delete the door.

### Shapes

The shape is the outline of the cut. The built-in shapes are:

| Shape | What it looks like | Size it needs |
|---|---|---|
| Rectangle | The whole box | Any |
| Round arch | Straight sides, then a half circle on top | Height at least half the width |
| Flat arch | A shallow curve on top that rises a sixth of the width | Height at least a sixth of the width |
| Pointed arch | Two arcs meeting in a point on top | Height at least 0.866 times the width |
| Circle | An ellipse that touches the four sides of the box, a circle when width equals height | Any |

A shape that cannot take the opening's size is refused, and the status bar or the panel tells you the rule. You can add your own shapes. See [Writing generators](GENERATORS.md).

### Moving and editing an opening

- **Select** it with the Select tool (V) by clicking its gap. It turns amber and its page opens.
- **Drag it along its wall** in the plan. It moves in steps of 5 cm (hold Ctrl for free movement) and stays inside the free part of the wall. Dragging does not move it onto another wall. A whole drag is one undo step.
- **The panel** has the id and wall, type, shape, hinge and swing boxes, the offset (distance along the wall from its first point to the middle of the opening), the sill, the width and the height. Change a number and press Enter. A change that does not fit is refused and the old value comes back.
- **The wall view** sets height and size by dragging. See below.
- **Delete** with Delete, Backspace, Edit > Delete or the Delete button. One undo brings it back.

When the Shape, Type, Hinge or Swing box has focus, typing a letter jumps to the matching entry, as in any list. It does not switch tools.

### Fitting doors and windows

A door or window from the catalog is fitted into its opening, and the Fitting rows on the opening's page set how. They show for doors and windows, not for plain openings.

- **Fit** picks how the asset fills the opening. **Stretch** fits its width and height to the opening and keeps its depth, as older plans do. **Keep proportions** scales it evenly to the largest size that fits, centred across the opening and standing on the sill. **Repeat** is for windows only: it places copies side by side across the opening, as many as the opening is wider than one copy, each stretched to its share. **Leaf only** is for an asset that is just a leaf or a sash: it is stretched to the opening less a 5 cm frame, and Plynth builds its own frame round it. In Unreal Engine such a leaf or sash opens on its hinge like Plynth's own. An asset with any other fit is one still piece: it has no collision, so the player walks through a catalog door and nothing closes the opening.
- When the asset cannot be read, the build says so with a warning and puts Plynth's own door or window in the opening.
- **Plynth frame** is Plynth's own frame round the catalog asset. **Automatic** builds it for Leaf only and not for the other fits. **On** and **Off** override that.
- **Casing** (doors) and **Sill trim** (windows) are the trim round this opening. **Automatic** follows the project's trim settings, **On** and **Off** override them for this opening only.
- **Casing profile** is the shape of this door's casing. **Project default** uses the project's profile.
- **Depth** is where the middle of the door or window sits across the wall, in metres from the wall's centre line toward its right side, looking from the wall's first point to its second. **Outside** and **Inside** put it flush with that face of the wall, **Centre** puts it on the centre line, and **Default** clears the depth. Type a number to place it anywhere within half the wall's thickness. Dragging or typing in the box is one undo step.

On the plan, the door leaf, swing arc or window lines move across the wall with the depth. Repeat on a door, or a depth beyond the wall, is refused and the reason shows in amber under the rows. The wall view does not show the depth. The 3D build does.

### When an opening fits

An opening has to fit its wall. These are the rules, and Plynth checks them when you place, move or resize an opening, or change its type or shape:

- It must be inside the **free part** of the wall. The free part leaves out the rounded corner at each end, and half the thickness of the thickest other wall that meets the wall there. A wall end that is free, or that simply continues in a straight line, needs no clearance.
- Its top, the sill plus its height, must be at most the wall's height.
- It must not overlap another opening on the same wall. A window above a door is fine, and so are two openings that only touch.
- Its shape must be able to take its size.

If an edit you make to a wall breaks a rule afterwards, such as moving a point so the wall gets shorter, bending the wall or rounding a corner, the edit is allowed and the opening is kept. It is then drawn with a **dashed amber outline** on the plan and in the wall view, and its panel shows the reason in amber. Drag it back inside, resize it or delete it. You are never blocked from reshaping walls.

## The wall view

The wall view shows one wall face, front on and at true scale, so you can set heights.

- It appears under the plan when a wall or an opening is selected. Press **E**, or use View > Wall view, to hide or show it.
- It shows the face of the wall as seen from the side you clicked. The header says which wall, how long, how high, and "seen from the right" or "seen from the left". Press **F**, click **Flip**, or use View > Flip wall view to see the other side. Seen from the right side, the wall's first point is on the left of the picture.
- One metre looks the same size across and up, so a 0.9 by 2.1 m door has the right proportions.
- A ruler on the left shows heights every 0.5 m, with a label every metre. The floor is the line at the bottom. When the wall's height is not the ceiling height, a dashed line shows the ceiling.
- The parts of the wall near its ends that openings cannot use are shaded.
- Openings are cut out of the face and drawn in their real shape. The selected one is amber. An opening that does not fit is dashed amber.
- For the selected opening the view writes its width by height, its sill, and its distance from the left end of the free part, in numbers.
- Furniture that hangs on the face is drawn as its front box, with its name. See "Wall-mounted items".
- A bent wall is shown unrolled along its curve. The note "Curved wall, shown unrolled" says so.
- Zoom with the wheel, pan with the middle button, and press Home to fit the wall again.

**Editing in the wall view.**

- **Move:** drag an opening. Left and right change its place along the wall, up and down change its sill. Hold Shift to move in one direction only, whichever you drag further. Hold Ctrl to move freely. Without Ctrl, moves snap to 5 cm.
- **Resize:** select an opening and drag one of its eight handles, the four corners and the four edge middles. The opposite edges stay where they are. An opening cannot get smaller than 0.1 m, cannot go past the free part of the wall, and cannot go above the wall's top.
- **Add:** with the Opening tool active, click on the wall face. The opening is added there at the default sill.
- Every drag is one undo step. While a command line session is editing the project, the wall view is read only.

The plan sets where an opening is along the floor, the wall view sets how high and how big. Both show the same plan, so a change in one appears at once in the other.

## Placing furniture

Furniture comes from the library, so import some models first. See "The assets catalog". You need a library folder. With a plan image you also need its scale.

1. Press **P**, or click the Furniture tool. The hint reads "Click to place furniture."
2. Click on the plan where you want the item. A small amber cross marks the spot, and the picker opens next to it.
3. In the picker, pick from the lists, left to right. Each list opens to the right of the one before, or to the left when the window edge is near.
4. Click an asset. It is placed at the cross, selected, and the picker closes.

Esc, or a click outside the picker, closes it and places nothing.

**The picker** has three lists and a preview:

- **Room types.** If you clicked inside a room that has a type, the picker starts at that room's categories, because a bedroom needs beds and not baths. A row at the top, **All room types**, goes back to the list of all types. If you clicked outside every room, or in a room with no type, it starts with the list of room types.
- **Categories.** Each shows how many assets it holds. A category with none is greyed.
- **Assets.** Each shows its name and its size in metres, for example `2.00 x 0.90 x 0.85 m`. An asset that is broken, or that has not been measured, is greyed and its tooltip says why. Use **Retry render** in the Assets window to measure an asset that says "not measured".

**The hover preview.** Point at an asset without clicking. A panel beside the list shows its thumbnail, its name, its real size, its categories and its license. At the same time the item's footprint is drawn on the plan at the cross, at its true size. The footprint is drawn in amber when the item would have a problem there. See "Furniture warnings". The preview is the live 3D model once it is drawn, with the thumbnail shown until then. The thumbnail is always a real picture. While one is still being drawn, the panel says "Rendering", and when it failed, "Render failed".

**Dragging from the Assets window.** You can skip the picker. Drag a tile from the Assets window and drop it on the plan. The item is placed where you drop it, snapped like a drag. Hold Ctrl while you drop to place it freely. Drop it on the wall view to hang it on the wall face. An asset that is broken or not measured cannot be dragged. It works with any tool active.

You can place the same asset as many times as you like. Each item has its own id, `i1`, `i2` and so on. One undo removes the last item.

## Editing furniture

On the plan, an item is drawn as its footprint: a rectangle at true size and true turn, filled softly, with a short tick on its **front** edge. The name is written inside when it fits at the zoom you have. Click an item with the Select tool to select it. It turns amber and shows a round handle beyond its front edge.

**Moving.** Drag the item. The whole drag is one undo step. The item is snapped as you drag:

1. Its centre goes to the grid, when Snap to grid (G) is on.
2. Then each side of its footprint that runs along a wall, and is close to the wall face, slides flush against it. Near a corner it touches both walls, so a sofa slides into the corner.

Hold **Ctrl** to move freely with no snapping. The snap distance is about 10 screen pixels, the same as for walls.

**Turning.** Drag the round handle. The item turns about its centre in steps of 15 degrees. Hold **Shift** to turn freely. The keys **]** and **[** turn the selected item 90 degrees clockwise and counterclockwise, and so do the **Turn right** and **Turn left** buttons in the inspector and the Edit menu. Turning is clockwise on the plan. At 0 degrees the front faces down the plan. Each drag, and each key press, is one undo step. A wall item cannot be turned, because it faces away from its wall. Take it off the wall first.

**The inspector** for an item shows:

| What | Meaning |
|---|---|
| Thumbnail, name | The asset, with its id in mono type below. |
| Size | Width, depth and height from the asset. |
| X and Y | The centre of the item on the plan, in metres. Floor items only. |
| Rotation | In degrees. Floor items only, with the Turn left and Turn right buttons. |
| Bottom height | How far the bottom is above the floor. 0 for something on the floor. |
| Centre height | How far the middle is above the floor. It edits the same value as the bottom height. |
| Room | The room it stands in. Read only. It follows the item when you move it. |
| Wall | For a wall item, its wall, and **Take off wall**. For a floor item, **Mount on wall**. |
| Ceiling | **Mount on ceiling** hangs the item from the ceiling of its room, and **Take off ceiling** undoes it. See "Ceiling items". |
| Tilt forward, Tilt right | Lean the item about its own left to right and front to back axes, in degrees from -180 to 180. Any item. See "Tilting an item". |
| Stands on | The item this one stands on, with **Put on floor**. Floor items only. See "Items on other items". |
| Swap asset... | Pick another asset, see below. |
| Delete | Remove the item. |

Change a number and press Enter. Each box is one undo step per visit.

**Swapping.** Press **Swap asset...** (or Edit > Swap item asset...). The picker opens at the item, starting at its room's categories. Pick another asset. The new one takes the item's place, turn, id and room. Its size is the new asset's size. A wall item stays flat on its wall and keeps the height of its centre. Esc cancels. Swapping works for a missing asset too, and is how you fix one.

**Deleting.** Select the item and press Delete or Backspace, or use Edit > Delete or the Delete button. One undo brings it back. Deleting a room does not delete the furniture in it. The items stay and show no room. Adding a room gives it the items that stand inside it and have none, so rooms found by detection pick up their furniture. Deleting a wall does not delete the wall items on it either. They stay where they were, as floor items. See "Deleting".

### Changing the look of a placed asset

Select an item and find the **Look** group in the inspector. It changes one placed item. The asset in the library and other items of the same asset stay as they are.

- **Materials.** Each material slot of the asset has a row with a swatch. Click it and pick a material from the library. The slot then shows that material on this item. **Reset** beside the row takes it off, and the slot shows the asset's own material again.
- **Parts.** Each part of the asset has a switch. Untick it to hide the part, for example the cushions of a sofa. Tick it to show the part again. Part names come from the model, such as `sofa_01`, so the materials a part uses are written after its name in brackets to help you tell the parts apart.
- **Reset look.** Takes every material and every hidden part off the item in one step.

Each change is one undo step. The 3D view and the export show the change after the next build. Swapping the asset of an item, or turning it into a generator, clears its look. An asset imported before parts were listed shows "This asset was imported before parts were listed". Refresh it in the Assets window to hide its parts. From the command line, `item look`, `item material` and `item hide` do the same.

## Items on other items

An item can stand on another item: a lamp on a table, a sofa on a rug, a cup on a shelf unit. The upper item sits at the top of the lower one, and it moves with it.

- **Dropping onto a rug.** Drag an item, or drop one from the Assets window, so its centre is over a rug. It stands on the rug by itself.
- **Dropping onto another item.** Plynth asks what you mean, with three choices: **On top**, **Under it** and **Both on the floor**. The choice is one undo step. Under it is for a rug that you put below a table or a bed.
- **Right click an item** to choose later. The menu has **Put on top of ...**, **Put under ...** and **Keep both on the floor**, named after the item beneath the pointer.
- **The inspector** shows **Stands on** for an item that stands on another. Press **Put on floor** to bring it down to the floor where it is.

When you move or turn the lower item, the items on it go with it. When you remove it, they are let down to the floor where they stood. Each of these is one undo step with the lower item. An item dragged so that its centre leaves the lower item goes back on the floor.

Items that stand on each other are not reported as overlapping. See "Furniture warnings". The command line does the same with `--on`. See the [Command line guide](CLI_GUIDE.md).

## Wall-mounted items

Some things hang on a wall: a TV, a picture, a shelf. A wall item stands flat against the face of its wall, facing away from it. On the plan it is a thin rectangle on the wall face, with a line on its back edge.

**Putting one on a wall.**

- In the **wall view**, press P and click on the wall face. The picker opens. Pick an asset and it is hung at the place you clicked, with its centre at the **wall item centre**.
- Or drag an asset tile from the Assets window onto the wall view.
- Or place it as any item, drag it close to a wall, select it and press **Mount on wall** in the inspector (or Edit > Mount item on wall). It goes on the nearest wall within about 30 cm. If no wall is near, the status bar says "No wall is near this item. Move it next to a wall first." The face is the side the item is on.
- **Take off wall** reverses it. The item keeps its place, turn and height, and becomes a floor item.

Nothing is mounted by itself. A TV can stand on a cabinet as a floor item, with its bottom height set to the cabinet's height.

**The wall item centre.** A new wall item is hung with the middle of the item at 1.2 m above the floor, so a TV is at a natural height. The number is in the inspector when nothing is selected, as **Wall item centre**. It is saved with the project. Changing it does not move items already placed. A value at or above the ceiling height is refused.

**Plan view sets the place, wall view sets the height.** In the plan, dragging a wall item slides it along its wall and keeps it flat. In the wall view the item is drawn as its front box on the wall face. Drag it up and down and along the wall. It snaps to 5 cm, and Ctrl moves it freely. While you drag, a dashed line shows the wall item centre height. Centre height in the inspector follows as you drag.

A wall item has to fit its wall. It is refused when its top would be above the wall or when it is wider than the wall. A wall item is also checked against openings: hanging a TV across a window is a warning.

**When walls move.** Wall items do not follow when you move a wall point. A wall item that is no longer on its wall face shows the warning "off wall". Drag it once, or press Mount on wall again, and it is put flat against the wall. Cutting a wall in two with a T junction moves the items past the cut to the new part.

**Wall items from the plan.** With the Furniture tool selected and nothing else selected, the inspector shows **Place on**: **Floor**, **Wall** or **Ceiling**. The status hint says what a click does. In **Wall** mode the item you pick hangs flat on the wall face nearest your click, at the wall item centre height; without a wall within reach the status bar says "No wall is near the click. Click closer to a wall." Holding **Alt** while you pick an asset does the same for one click whatever the mode is.

### Ceiling items

Pendants, chandeliers, ceiling fans and ceiling tube lights hang from the ceiling. Select the item and press **Mount on ceiling** in the inspector (or Edit > Mount item on ceiling). Its top goes to the underside of the ceiling of the room it is in, the false ceiling included, and the item no longer stands on anything or hangs on a wall. **Take off ceiling** (or Edit > Take item off ceiling) reverses it: the item keeps its place and height.

A ceiling item follows its ceiling. Change the floor's ceiling height, or give the room a false ceiling or change its drop, and the item moves with it in the same undo step. Moving the item into another room puts it under that room's ceiling. While an item hangs from the ceiling its height boxes are locked; take it off first to type a height.

To place one straight from the plan, choose **Ceiling** in **Place on** with the Furniture tool, or hold **Alt and Shift** for one click. The item hangs from the ceiling of the room under your click. A click outside a room is refused with a message.

If a ceiling item no longer touches its ceiling, for example after you edited the plan by hand, the inspector shows the warning "does not reach its ceiling" (`off_ceiling`). Press **Mount on ceiling** again to put it back.

### Resizing an item

Select an item and set its **Length**, **Breadth** and **Height** in the inspector, in metres. Length runs along the item's own left to right axis (its width) and breadth from its back to its front (its depth). The asset is scaled to that size in the 3D view, the build, the GLB export and the Unreal link, so one imported asset can have another height in each project. Click the **lock** button beside the boxes to lock the proportions: changing one side then scales the other two with it. **Reset size** puts back the size the library gives the asset, and while an item has a size of its own the inspector shows that library size below. Select several items and the same boxes and lock change all of them at once (a box shows Mixed when they differ), one Undo brings every size back. Footprints, overlap and clearance warnings, wall mounting, stacking, furnishing and the lights at a lamp's bulbs all use the size the item has. A wall item keeps its centre height and stays flush on its wall, and what stands on a resized item moves up or down with its top. The warning "Size in library differs" compares the library with the asset's own size, so a size you chose never triggers it, and **Update size** keeps your size and only takes the library's new size as what it is scaled from. From the command line use `plynth item set`.

### Tilting an item

Besides the turn on the plan, any item can lean about its own axes. **Tilt forward** tips the top toward the item's front, **Tilt right** tips it toward its right. The boxes step by 5 degrees. A spot light can aim down at a painting, or a pendant can hang at an angle. Select an item on the plan and two small square handles appear: one behind it (tilts it forward) and one at its right side (tilts it to the right). Drag a handle and the item leans in 5 degree steps (hold Shift for any angle); the handle moves with the top of the item. A tilted item is drawn as the outline of its box seen from above, with its upright footprint dashed behind it. A tilted item turns about its middle (a ceiling item about the middle of its top). The 3D view, renders, the GLB export and the Unreal link all show the tilt, and a lamp's light turns with it. The wall view still sets the height by selecting the wall.

### Lamp assets and glowing bulbs

A lamp asset can carry real lights: point, spot or rect lights with a colour and a power, placed at the lamp's bulbs. Set them with the command line (`plynth assets light`, see the CLI guide), naming the material of the bulb, tube or diffuser. Plynth measures the separate pieces of each material at import, so naming the bulb material puts a light inside each bulb, shaped like it: a round bulb gives a point light of its size, a tube a long light, a flat panel a rect light. A three bulb pendant gets three lights, and a car can have white headlights and red tail lights. Every item of that asset then lights the building at its bulbs, turns and tilts with the item, and the bulb materials glow, as bright as their light over their area, so the lamp looks lit. A material can also glow in a colour and strength of its own. In Unreal the lights move with the building, have the size of their bulbs for soft shadows, and the lamp's own mesh glows, as much brighter than its room as its light is.

In the **Assets window**, the **Light** section of an asset's details edits this: tick **Carries a light**, then choose the type, colour, power, spot angle, rect size, bulb radius and the bulb position, and tick the materials that glow. **Light at bulbs** puts a light inside each piece of the ticked materials. When the asset carries several lights, **Light** picks the one the boxes show. Each change is saved at once. An asset imported before 0.6.1 has no measured pieces yet: **Retry render** measures it.

A **light marker** from the Light tool can be swapped for a lamp asset: select the marker and press **Swap for lamp asset...** in the inspector (**Use the plain light** goes back), or run `plynth light set <id> --asset <asset>`: the asset appears with its first bulb at the marker, and its own lights stand in for the marker's light. A lamp asset without lights keeps the marker's light. Ceiling fixture sets (downlights and bare bulbs) are swapped with the part asset swap, and their lights move to the asset's bulb. Without an asset, or when it cannot fit, the Plynth fixture is built, and its small glowing face glows too.

## Furniture warnings

Plynth tells you about problems with furniture, but does not stop you. Real rooms have a rug under a table and a sofa against a radiator, and a drag that kept refusing would feel stuck. A problem draws the item's outline dashed in amber, and the inspector lists it in a sentence.

| Warning | What it means |
|---|---|
| Not in any room | The middle of the item is inside the house but outside every room. Items in the garden or on the street get no warning. |
| Outside its room | Part of the footprint sticks out of its room. |
| Overlaps another item | Two items occupy the same space. Items stacked at different heights, like a TV above a cabinet, are fine. |
| Overlaps a wall | A floor item is inside a wall. Move it out. |
| Overlaps an opening | A wall item hangs across a door or window. |
| Off its wall | A wall item is no longer flat against its wall. |
| Too tall | The item reaches above the ceiling, or a wall item above its wall. |
| Missing asset | The asset is not in the library. See below. |
| Size in library differs | The asset's size in the library is not the size stored in the item. See below. |

What is **refused**, with a message in the status bar, is a change that cannot be right: an asset that is broken or not measured, a wall item that would reach past its wall, a turn of a wall item. Nothing changes then. A script can choose to be stopped by warnings too, with `--strict`. See the [Command line guide](CLI_GUIDE.md).

## Missing assets

An item remembers its asset's id and its size. If you remove the asset from the library, or open the project on a computer with another library, the item is not lost. It keeps everything and is saved unchanged. It is drawn with a dashed amber outline, at its stored size, with the words "Missing asset" and its id. You can still move it, turn it, swap it and delete it.

To fix it, put the asset back in the library, or select the item and use **Swap asset...** to pick another one. Without a library open, Plynth cannot tell which assets are missing, so it does not show the state.

**Size in library differs.** Items store the size their asset had when you placed them. If you measure the asset again and it comes out different, for example after changing the model in Blender, the item keeps its old size and says "Size in library differs". Press **Update size** in the inspector (or Edit > Update item size) to take the new size. Nothing changes silently.

## Heights

- **Ceiling height** belongs to a floor. With nothing selected, the inspector has a "Ceiling height" box. Walls use it unless they have their own height.
- **Wall height.** Select a wall and tick "Own height" in the panel, then type a height. A half wall that is 1.1 m high is made this way. Untick it to follow the ceiling again.
- A height that would leave an opening above the top of a wall is refused, and the message names the opening. Lower or remove the opening first.

## Floors

A project can have any number of floors. Each floor is a pill-shaped tab in a thin bar along the bottom of the plan, lowest floor on the left. The tab of the floor you are working on is lit. Everything you do, drawing, detecting, placing furniture and the inspector, works on that floor.

- **Switch floors:** click a tab, or press Ctrl+Page Up for the floor above and Ctrl+Page Down for the floor below (View > Floor above and Floor below).
- **Add a floor:** the **+** button at the right end of the bar adds an empty floor above the top one. Right click a tab and choose **Add floor below** to put one under it.
- **Rename:** double click a tab, or right click it and choose **Rename**.
- **Copy a floor:** right click a tab and choose **Copy floor above...**, then say how many copies. Each copy goes right above the floor with the same walls, rooms, openings, furniture, stairs and roof settings, in the same places, and one Ctrl+Z takes them all away. A stair that climbs to the next floor is not copied onto the top floor, where it would lead nowhere, and the status bar says so. To copy onto floors that already exist, use `plynth floor copy --to`.
- **Remove:** right click a tab and choose **Remove floor**. Plynth asks first, because the floor goes with its walls, rooms, openings, furniture, stairs and roof settings. Ctrl+Z brings it all back. The only floor cannot be removed.

- **Hide a floor in 3D:** each tab has a small eye button beside it. Click it to leave that floor, with its roof and slab, out of the 3D view, for example to see a lower floor while an upper one stays hidden, or the other way round. Click it again to show the floor. The eye is crossed out while the floor is hidden. The last shown floor cannot be hidden. This only changes the 3D view and is not saved in the project.

Adding, renaming and removing a floor can all be undone.

### Heights and slabs

The **Floor** tab of the inspector shows the name, the **Ceiling height**, the **Slab thickness**, the plan image and the image offset.

Floors are stacked on slabs. A slab is the thick floor between one ceiling and the floor above it. It is 0.2 m thick to start with, and you can set 0.05 m to 1 m. The level of a floor is the level of the floor below, plus that floor's ceiling height, plus its slab. With ceilings of 3.0 m and slabs of 0.2 m, the first floor is at 0 m and the second at 3.2 m. The height a stair has to climb is that same 3.2 m.

Walls keep their own heights. A wall set taller than its floor's ceiling stays that tall only where no floor above stands over it (the top floor, past the edge of the floor above, or a double height room); elsewhere it is built up to the slab, and the build warns with `wall_above_storey`. From outside, the slab shows as a band of the outside wall material between the storeys.

### The floor below

On every floor except the lowest, the walls of the floor below are drawn as a faint outline under your marks. Use it to see where the walls underneath are. It cannot be selected, so a click goes through it.

### Lining up the plan image

Every floor has its own plan image, but the whole plan has one scale. If the upper floor's drawing sits a little off from the lower one, move its image until the corners line up with the faint outline.

1. Show the upper floor, then turn on **View > Align plan image**.
2. Drag the image, or nudge it with the arrow keys: 1 cm for each press, 10 cm with Shift. The image moves, and the marks you traced on it move with it.
3. Turn the option off again when it fits.

You can also type the **Image offset X** and **Image offset Y**, in metres, in the Floor section. **Move marks with the image** is on to start with and only applies to the numbers you type. Turn it off when the marks are already right and only the picture should move. Dragging and nudging always move the marks too. Dragging, nudging and typing can all be undone.

Detection takes the offset into account, so walls found in an offset image land where the picture shows them.

## Floor voids

A floor void is a hole through a floor, for a double height room, a gallery or an atrium. You draw it on the upper floor. It opens that floor and the ceiling and slab below it, so the room below rises through both storeys.

1. Show the upper floor and pick the **Floor void** tool (key **Q**). On the lowest floor the tool says to show an upper floor first, since there is nothing below to open into.
2. Click each corner of the hole. Corners snap like wall ends unless you hold **Ctrl**, and **Shift** keeps an edge straight.
3. Click the first corner again, or press **Enter**, to add the void. **Backspace** takes back the last corner and **Esc** stops.

The hole must lie inside the rooms and walls of the floor. While the tool is on, the voids of the shown floor are drawn on the plan, and a click inside one selects it. The **Floor void** group in the inspector then shows:

- **Id** and **Area** of the hole.
- **Runs up to**: **This floor only** for a double height room, or a floor above for an atrium that opens every floor up to that one.
- **Guard rail**: **Rail** on or off, the **Style** of the rail, its **Height**, and the rail and glass materials. The rail stands along the free edges of the hole on every floor it opens, never along a wall. Without materials of its own it uses the project's railing and glass materials.

Press Delete to remove a selected void. The floors it opened are whole again.

The hole is part of the floor itself. The rail's posts and panels each have an **Asset** row that swaps them for assets of your library, with Plynth's rail as the fallback. See "Swapping a part for your own asset". On the command line it is `plynth void add`, `void set`, `void remove` and `void list`.

## Stairs

A stair is marked once, on the lower floor. It climbs to the next floor up in the plan, and Plynth works out the steps from the floor heights.

**To place one**, show the lower floor and press **T**, the Stair tool. Click where the bottom step starts and drag toward the top of the stair. A live preview follows the mouse and turns in steps of 15 degrees. Hold Alt to turn it freely. Let go, and a small menu lists the stair types. Pick one and the stair is added. Esc stops. On the top floor the tool says "Add a floor above first.", because there is nowhere to climb to.

### The types

| Type | What it is |
|---|---|
| Straight | One flight. |
| L shape | A flight, a square landing, then a second flight turned 90 degrees. |
| U shape | A flight, a landing, then a second flight that comes back beside the first, 10 cm apart. |
| Spiral | Wedge shaped steps round a centre column. |

L shape, U shape and spiral have a **Turn** setting, left or right as you climb. Straight has none. The **Width** is from 0.6 m to 3 m and starts at 1 m.

### What the numbers mean

Select a stair and the inspector shows its type, width, turn and material, then the worked out values in the mono font.

- **Rise** is the height to climb, from one floor level to the next. It includes the slab, so ceilings of 3.0 m and slabs of 0.2 m give 3.2 m.
- **Risers** is how many steps up. A riser is at most 0.19 m, and all risers are equal. A rise of 3.2 m gives 17 risers of 0.188 m. The last riser steps onto the upper floor, so there is one tread fewer than there are risers: 16.
- **Riser height** is the height of one step.
- **Going** is the depth of one tread, 0.27 m.
- **Length** is the walk line from the bottom step to the upper floor. Sixteen treads of 0.27 m make 4.32 m.

A landing takes the place of one tread. Steps are solid. A spiral's steps are thin slabs on a column.

### The hole and the arrival

The stair's whole outline is cut out of the slab, the ceilings below and the room floors above, so there is clear height all the way up. On the upper floor the same outline is drawn as a dashed blue line with a dot where you arrive. It cannot be selected. Its tooltip says "Stair s2 from Floor 1. Edit it on Floor 1." Switch to the lower floor to change the stair.

### Editing a stair

A selected stair is amber. Drag its move handle to move it and its rotate handle to turn it. Each drag is one undo step. Delete removes the stair. The **Steps** material picks the material of the steps. Without one, the project default for stairs is used, oak planks to start with.

### One stair over several floors

A stair normally reaches only the next floor. To run one stair up through a block of floors, select it and pick the top floor in **Reaches** in the inspector. The list shows the floors above the next one. Plynth puts a lined up flight of the same stair on every floor in between, with a hole through each slab, each climbing its own floor. The extra flights are drawn on those floors as locked outlines. Edit the stair on the floor where you marked it, and every flight follows. Choose **Next floor** to go back.

The flights only line up when the floors are the same height. If they are not, the stair shows a warning that names the floor, and the flight there has a different number of steps. The same warnings as for any stair apply to each flight on its own floor, such as a wall in the way or an arrival outside every room.

### Landings

**Start landing** and **End landing** in the inspector build a flat landing as wide as the stair. The end landing continues past the last step, at the level of the floor above, inside the hole, so the floor above does not have to run up to the stair. The start landing lies before the first step at the floor's level, for a stair that stands in an open well. The depth is from 0.6 m to 3 m, and **none** builds no landing. Spiral stairs, ramps, outside steps and stairs built from the catalog take none.

### Stairs from the catalog

A stair can be built from one asset of the library instead of Plynth's own steps, for a stair with a shape of its own, such as a timber stair with open treads and a rail. Select the stair and choose **Asset** in **Built by** in the inspector. A list opens with the assets of the category stair first. Turn on **Show all assets** to list every asset. Pick one and the stair is built from it. Choose **Plynth steps** to go back. A ramp cannot use an asset.

The stair's **Type** still says what kind of stair the asset is: Straight, L shape, U shape or Spiral. Set the type to match the asset. **Turn** says which way an L, U or spiral asset turns. The asset is never mirrored.

**How the asset must be made.** Like every asset, its pivot is the bottom centre of its box. The bottom step is at the front and the stair climbs toward the back. A straight or spiral stair leaves at its back. An L leaves on its turn side near the back. A U comes back out at its front, on its turn side. An asset made another way round is turned once with `assets orient` on the command line.

**Where it goes.** The middle of the asset's front edge goes where the bottom step of a Plynth stair would start, with its back toward the climb. The asset keeps its size on the plan. The box of the asset is the hole cut in the slab, the ceilings below and the floors above, so there is clear height all along the climb. On the plan the stair is drawn as that box, with the asset's name and an arrow along the walk line. The guard round the hole stays open on the side where the stair arrives, and on the upper floor the outline follows the box. Plynth builds no side railings, cheeks or step lights for an asset stair, because the asset brings its own.

**The top step.** **Top step height** is the height of the asset's top step above its bottom. Plynth guesses it from the asset's highest flat place and, when the asset has none, from its height. If the guess is wrong, set it, so the top step meets the floor above. The asset is stretched in height only, never on the plan, so the floor above is met. Plynth stretches it by 10 percent at most. Under that limit the panel says how many percent it stretches. Beyond it the asset stops at 10 percent, and the stair gets a warning that says how far the top step misses the floor above. Pick another asset, or change the ceiling height or the top step height.

**The look.** The **Look** rows of a stair work as they do for furniture. Each material slot of the asset can take a library material, and **Reset** shows the asset's own material again. Each part has a switch to show or hide it, and **Reset look** takes every change off. Changes show in the 3D view after the next build.

**What follows a swap.** Choosing another asset, or going back to Plynth steps, moves the hole, the guard round it and the outline on the floor above to the new box, and takes the look off. Picking the same asset again keeps the look and takes the size the library has now. If the asset is changed in the library later, the stair warns that the asset was resized, and keeps the size it has until you pick the asset again. If the asset is missing or broken, the build makes Plynth's steps for that stair instead, and says so in the Build report.

**Walls.** The box of the asset is checked like any stair outline. A stair that crosses a wall, stands partly outside the floor, or arrives outside every room gets the warnings below.

### Stair problems

The inspector lists the problems of a stair, and the Problems tab shows them too. A stair with a warning is still built.

| Problem | Kind | What it means |
|---|---|---|
| Stair overlaps a wall | warning | The stair crosses a wall on its floor or on the floor above. The message names the wall. Move the stair or the wall. |
| Stair reaches outside the floor | warning | Part of the stair is outside the walls and rooms of its floor. |
| Stair arrives outside every room | warning | The top of the stair is not inside any room of the floor above. |
| Stair has no floor above | error | The floor above was removed. The stair is left out. Add a floor again, or remove the stair. |
| Unknown stair type | error | The plan names a type this copy of Plynth does not have. The stair is left out. |
| Stair asset stretched too far | warning | The asset would have to stretch more than 10 percent to meet the floor above. The message says how far the top step misses. |
| Stair asset resized | warning | The asset has another size in the library than the stair kept. Pick the asset again to take the new size. |
| Stair asset missing or broken | error | The asset is not in the library or cannot be read. Plynth's own steps are built instead. |

## Roofs

You do not draw a roof. Plynth works it out. Every part of a floor that has nothing above it is a **roof section**. A house with one floor has one section. An upper floor over half of the ground floor leaves the other half as a section of the ground floor, and the top of the upper floor is a second one. When you move a wall, the sections follow. A part narrower than 0.2 m, such as a thin strip left beside the floor above, gets no roof. Plynth gives it a plain flat top in the outside wall material instead.

Each section takes its settings from the **roof default**, unless it has settings of its own. A new project's default is a flat roof with a 0.6 m parapet. A pitch of 30 degrees and an overhang of 0.3 m are kept ready for when you switch to a pitched type.

### Seeing and choosing sections

Turn on **View > Roof sections** (Alt+R) to see the roof sections of the shown floor as a blue hatch. Each has a label in the mono font with its type and its main setting, and an arrow for the direction of a ridge or a fall. Click a section to select it. A selected section is amber.

### Settings

With nothing selected, the **Roof default** group in the inspector sets the default. With a section selected, the same fields set that section. Only the fields the type uses are shown.

There are twenty-one types. The table says which settings each one uses and what it builds.

| Type | Settings it uses | Shape |
|---|---|---|
| Flat | overhang, parapet | A thin layer, with a low wall round the edge. A flat roof with a parapet has no overhang. |
| Green | overhang, parapet | A flat roof with a planting layer on top, edged by the parapet or a low strip along the eaves. |
| Gable | pitch, direction, overhang | Two slopes meeting at a ridge, with a vertical triangle at each end. |
| Hip | pitch, overhang | A slope on every side, meeting in hips, valleys and ridges. Works for any outline. |
| Pyramid | pitch, overhang | Every edge rises to one point above the middle. |
| Dutch gable | pitch, overhang, break ratio | A hip roof with a small gable at the top of each hip end. |
| Jerkinhead | pitch, direction, overhang, break ratio | A gable whose ends are clipped by a small hip. |
| Shed | pitch, direction, overhang | One slope. |
| Sawtooth | pitch, direction, overhang | A row of 3 m wide slopes, each with a vertical glass face on its high side. |
| Gambrel | pitch, direction, overhang, second pitch, break ratio | A barn roof: a gable with two slopes on each side, the lower steeper. |
| Mansard | pitch, overhang, second pitch, break ratio | A hip roof with two slopes on every side. |
| Saltbox | pitch, direction, overhang, ridge offset | A gable whose ridge is moved off the middle, so one side is longer. |
| Butterfly | pitch, direction, overhang, ridge offset | Two slopes falling inward to a valley. |
| Bonnet | pitch, overhang, second pitch, break ratio | A hip roof with a flatter kick at the eaves. |
| Clerestory | pitch, direction, overhang, ridge offset, rise | Two sheds at different heights, with a band of glass between them. |
| A-frame | pitch, direction, overhang | A steep gable whose slopes come down nearly to the ground. Needs a pitch of at least 45. |
| M-shaped | pitch, direction, overhang | Two gables side by side, with a valley between them. |
| Barrel | direction, overhang, rise | A vault along the direction. |
| Dome | overhang, rise | A dome over the section. |
| Bow | direction, overhang, rise | A curved shed. |
| Cone | pitch, overhang | One face for each edge rising to a point above the middle. On a round room or tower it follows every curve segment, so the cone is smooth. |

- **Pitch** is the slope in degrees above level. A pitched roof needs at least 5 and at most 75.
- **Direction** is in degrees, measured clockwise on the plan from the right. Tick **Automatic direction** to let Plynth run the ridge along the longer side of the section. A shed with automatic direction falls toward the bottom of the plan when the long side runs left to right.
- **Overhang** is how far the roof reaches past the outer walls, up to 2 m. It stops at the walls of the floor above, so the roof of a low wing never pokes into the taller block.
- **Parapet** is the height of the low wall round a flat or green roof, up to 3 m. Zero means none. The wall is 0.2 m thick.
- **Second pitch** is the slope of the upper part of a gambrel, mansard or bonnet roof. **Break ratio** is where the slope changes, or how high a clipped end reaches, as a part of the height.
- **Ridge offset** moves the ridge or the valley off the middle. **Rise** is how high a barrel, dome or bow curves, or how tall the glass band of a clerestory is.

Roofs are 15 cm thick. A pitched roof that rises against a taller storey can cover its windows, because the slope does not turn away from the wall. For a low wing, choose a flat roof, or a shed that falls away from the wall.

**Some types need a plain section.** A pyramid, clerestory, A-frame and dome need a section with no inward corners and no holes. A cone needs a section with no holes whose middle can see the whole outline. When a section does not fit its type, Plynth builds a fallback type instead: a pyramid or a cone becomes a hip, a mansard a gambrel, a bonnet a gable, a clerestory a shed, an A-frame a gable, and a barrel, dome or bow a flat roof. The Build report window says which one was built and why.

### Settings of one section

Change a section that follows the default and it gets settings of its own, tied to a point inside it. The roof section also has a **Covering** material. **Use the default** takes the settings away again, and the section follows the default.

If you later change the walls so that the point is no longer in that section, the settings are kept but have no effect, and the Problems tab says "The roof entry rf1 is not in any roof section, so it has no effect." (with the id of the entry). Remove them in the app: with nothing selected, open the **Roof default** group in the inspector and press **Remove** next to the unused entry. Or use `plynth roof clear`, or redraw the walls.

### Materials

Pitched roofs use the project default **Roofs** (clay tiles to start with), flat roofs use **Flat roofs** (concrete) and stairs use **Stairs** (oak planks). They are three more rows in the default materials, and `roof_tiles` and `concrete` come with the sample materials. Undersides use the ceiling default, roof edges the wall top default, and gables, parapets and slab bands the outside wall default.

### Cone roofs

Pick **Cone** as the type of a section to roof a round tower, a turret or a round hut. Every edge of the outline rises to one point above the middle. The **Pitch** sets how steep it is: the point is as high as the pitch reaches from the nearest edge, so on a round room every face has that pitch. A cone also fits an outline with inward corners, as long as the whole outline can be seen from its middle. Other sections get a hip roof instead, and the Build report window says why. On the command line it is `plynth roof set --type cone`.

### Thatch

The roof groups have a **Covering** row. **Plain** is the usual covering. **Thatch** replaces the covering and the fascia with a thick layer that has rounded eaves, verges and ridges, on any roof type, a cone included.

- **Thickness** is how thick the thatch is, measured square to the roof, 0.05 to 1 m.
- **Rounding** is the radius of the rounded edges, at most the thickness.
- **Covering material** is the thatch material. Without one, the section's covering material shows.

The thatch is part of the roof itself, so it has no asset swap. On the command line it is `plynth roof covering` and `plynth roof coverings`.

### Lifted eaves

For a gable, hip or dutch gable roof the roof groups show an **Eaves** title with two rows. **Eave lift** raises the eaves at the corners, up to 1.5 m, so they sweep up as on many Chinese and Japanese roofs. Zero keeps them straight. **Eave curve** says how much of each eave edge the lift curves over, from 0.1 to 0.5 of its length. The lift fades out up the slope, and the covering, underside and edges follow it in narrow flat strips, so the curve is smooth. The lift is part of the roof, so it has no asset swap. On the command line it is `plynth roof eaves`.

### Exposed rafters

Tick **Rafters under the overhang** under the **Exposed rafters** title to show timber rafter ends under the roof's overhang, as on many tropical and modern houses. The rafters run square to each eave edge from the outside wall out to the eaves, tilted with the roof, and they follow lifted eaves.

- **Spacing** is rafter centre to centre, 0.2 to 3 m.
- **Width** is how wide each rafter is, less than the spacing.
- **Depth** is how deep each rafter hangs below the roof.
- **Tail** is how far the rafters reach past the eaves, up to 1 m.

The rows are in the Roof default group, in the group of a selected roof section and in the Canopy group, so a canopy can have rafters too. The **Asset** row below them swaps every rafter for an asset of your library, with Plynth's rafters as the fallback. See "Swapping a part for your own asset". On the command line it is `plynth roof rafters`.


## Canopies and overhangs

A canopy is a roof over an open area with no walls under it: a porch roof, a veranda, a carport or a deep slab over a terrace. You draw its outline on the plan. The build makes a slab with a soffit underneath and a fascia round the edges, and puts the roof type you chose on top. Where the outline meets the building it stops at the outer wall face. Where it meets the main roof it is cut back to the eaves, so the two join without a gap.

### Drawing a canopy

1. Pick the **Canopy** tool (key **C**). It needs a scale.
2. Click the corners of the canopy. **Shift** keeps a line straight and **Ctrl** places a corner freely.
3. Close the outline by clicking the first corner, or press **Enter**. A small menu opens with the roof types.
4. Pick a roof type. The canopy is added to the floor you are on, and one undo takes it away.

**Backspace** takes back the last corner. **Esc** drops the outline. With the Select tool, drag a corner of a canopy to move it.

### The Canopy group

Select a canopy to see the **Canopy** group in the inspector:

- **Height** is how high the underside is above the floor, from 1 to 20 m.
- **Thickness** is how deep the slab is, from 0.05 to 1 m.
- **Roof** has the settings of a roof section: type, pitch, direction, overhang and parapet, plus the extra settings of the two pitch and curved types.
- **Materials** are the covering, the underside and the fascia. Without one, the project defaults show.

### Posts

Columns that stand within 0.3 m of the outline hold the canopy up. So do walls and decks there. Place them with the **Column** tool (key **U**), see "Columns and open sides". A generator item holds nothing up, because generators are not built.

### Canopy problems

The Canopy group and the Build problems window list these:

| Problem | What it means |
|---|---|
| Outline not valid | The outline crosses itself, or nothing of it lies outside the building and under the roof. The canopy is left out. Redraw it. |
| Roof type fell back | The roof type is unknown or does not fit the outline. The build used another type and says which. |
| No support | No column, wall or deck lies within 0.3 m of the outline. The canopy is built anyway, hanging free. Add columns if it should not. |

### Overhanging upper floors

An upper floor overhangs where its walls reach past the walls of the floor below, for example a jettied storey or a first floor over a carport. There is nothing to set. Draw the outer walls of the upper floor where they belong. On the floor below, the outline of the upper floor shows as a dashed line where it reaches past. In the build, the slab gets a soffit underneath and a fascia along its free edges, and the roof below is cut back under it.

An overhang of more than 3 m past the walls below is still built, but it is reported as a problem, since it needs posts or brackets to stand.

## Decks and outside steps

A deck is a floor outside the walls: a porch, a terrace or a timber deck. You draw its outline on the plan, and the build makes a slab whose top is a set height above the floor's level. Where the outline runs into an outer wall, the deck stops at the wall face.

### Drawing a deck

1. Pick the **Deck** tool (key **B**). It needs a scale.
2. Click each corner of the deck. **Shift** keeps an edge straight. **Ctrl** places a corner freely. **Backspace** takes back the last corner.
3. Click the first corner again, or press **Enter**, to add the deck. **Esc** stops.

### The Deck group

Select a deck to change it in the inspector:

- **Top** is the height of the deck's top above the floor's level, from 0 to 10 m. It starts at 0.6 m.
- **Thickness** is the depth of the boards or slab, from 0.05 to 1 m. It starts at 0.15 m.
- **Skirt** closes the space under the deck down to the floor's level. It is on to start with, and it has its own material.
- **Material** is the deck's own material. Without one, the project default for decks shows.

Drag a corner to move it. Delete removes the deck. Railings that stood on it stay where they are and stand on their own base height instead.

### Deck problems

| Problem | What it means |
|---|---|
| Deck outline not valid | The outline crosses itself, has no area, or lies wholly on walls. The deck is left out. Redraw it. |
| Deck inside the building | More than half of the deck lies inside the walls of its floor. It is built, so check that this is what you meant. |

### Outside steps and ramps

A stair does not have to climb to a floor above. With the Stair tool, click the bottom step and drag toward the top, onto a deck or to a door. The menu that opens at the end of the drag has **Outside steps** next to the stair types. Outside steps climb from their floor's level up to a deck, a porch or a door sill. They cut no hole in any slab and need no floor above. Plynth works out the rise from the deck or the sill. You can change it in the **Outside steps** group of the inspector: set the rise to the deck's **Top** and the steps meet it. Plynth warns when the top of the steps is more than 2 cm from the deck or the sill. **Side cheeks** add solid walls along both sides of a straight flight, and the stair's railings can be switched on or off.

The stair types also include **Ramp**: one sloped walkway instead of steps, as steep as 15 percent. A ramp that is steeper is an error and is left out of the build. A stair can be up to 6 m wide.

## Railings

A railing runs along a line you draw: a balcony, terrace, porch or deck edge. Posts stand at every corner, at the ends and at most 1.5 m apart, and corners are mitred. The build makes the railing and gives it collision.

### Drawing a railing

1. Pick the **Railing** tool (key **H**). It needs a scale.
2. Click along the edge. **Ctrl** places a point freely.
3. Press **Enter**, right click, or click the last point again to end the railing. Click the first point to close it. **Esc** stops.

To fence a deck, click the deck instead. Plynth puts railings along its open edges. **Ctrl** and a click on a deck starts a line there. Drag a railing or its points to move them. Delete removes it.

### The Railing group

- **Style**: posts and rails, wooden spindles, metal bars, glass panels, horizontal cables, or a solid half wall.
- **Height**: from 0.3 to 3 m. Glass panels and half walls reach at most 1.5 m.
- **Base** is the height of its foot above the floor's level. A railing on a deck stands on the deck's top and follows it when the deck changes.
- **Material** is for the posts, rails and infill. **Glass material** is for the glass panels.

If the style is not installed, the railing is built with posts and rails and an amber line says so. A railing whose deck was removed stands on its base height.

### Railings from your own assets

Two pickers in the Railing group put catalog assets into the railing. Each lists **None** and every ready asset of your library.

- **Post asset** stands at every post place instead of the style's posts. The rails and the shoe stay.
- **Panel asset** repeats between the posts instead of the style's bars, spindles, glass or cables. Each gap gets as many copies as fit its width, stretched a little to fill it.

Pick None to go back to the style's own parts. Each pick is one undo step. If an asset is later removed from the library, the picker still shows its name and says it is not in the catalog.

Columns are not railings. Place them with the **Column** tool (key **U**), see "Columns and open sides".

## Pergolas

A pergola is an open frame over a terrace, deck or patio: posts, beams along its outline and rafters across it, with nothing on top. Add one with the command line (`plynth pergola add --points 0,0 4,0 4,3 0,3`, see the command line guide). The plan view draws it as a dashed outline with a dot at each post and a thin line for each rafter.

With the Select tool, click an edge or a post of a pergola to select it. The inspector shows the Pergola group. Delete removes it.

### The Pergola group

- **Height** is the underside of the beams above the floor.
- **Automatic direction** runs the rafters across the longest edge, so they span the short way. Turn it off to set the **Direction** in degrees.
- **Posts**: the **Shape** is one of the column shapes. **Width** is the width of a post. **Spacing** is the most distance between posts along an edge. An edge that lies within 0.3 m of a wall has no posts: its beam is fixed to the wall.
- **Beams** and **Rafters** have a depth and a width. Rafter **Spacing** is the most distance between rafter centres. **Batten gap** above 0 lays battens across the rafters, that far apart.
- **Covering** is none, slats or a pane of glass on top of the rafters.
- The frame uses the project's deck material, a timber look, unless the plan names another. Posts match the frame unless they have their own material.

### Pergola problems

| Problem | What it means |
|---|---|
| Outline invalid | The outline has fewer than three points, no area, or crosses itself. The pergola is left out. |
| Too many parts | More than 200 posts or 400 rafters or battens would be needed. The pergola is left out. Use wider spacing. |
| Unknown post shape | The post shape is not a registered column shape. The pergola has no posts. |

## Slat screens

A slat screen is a row of slats standing in front of a wall or a window, as on modern villas: a tall screen of vertical wooden battens beside a glass balcony, or fins along a facade. The screen stands clear of the wall, so it never cuts a window or door. The build makes each slat as a plain box, joins them into one object, and sets the texture so the grain runs along each slat.

### Placing a screen

1. Pick the **Slat screen** tool (key **J**). It needs a scale.
2. Click beside a wall, on the face where the screen should stand. A preview shows it first.
3. The screen covers the whole wall. Change its range and size in the inspector.

With the Select tool, click a screen to select it. Delete removes it. Deleting a wall removes its screens.

### The Slat screen group

- **Side** is the wall face the screen stands on, seen from the wall's first point toward its second.
- **Whole wall**, **Start** and **End** set the stretch of wall the screen covers.
- **Offset** is the gap between the wall face and the back of the slats.
- **Bottom** and **Top** are heights above the floor. **Up to wall height** runs the slats to the top of the wall.
- **Direction** is vertical or horizontal. **Slat width**, **Slat depth** and **Gap** set the slats. As many slats as fit are spread evenly and centred, so the first and last stay inside the range.
- The material is the project's deck material, a timber look, unless the plan names another.

### Slat screen problems

| Problem | What it means |
|---|---|
| Wall gone | The wall of the screen was removed. The screen is left out. |
| Reaches past the wall | The range or top goes past the wall. The screen is cut to fit, or left out when nothing is left. |
| Too many slats | More than 2000 slats would fit. The screen is left out. Use wider slats or a shorter range. |

## Columns and open sides

A column stands on a floor and holds up the slab or roof above it. Round, square, tapered and octagonal columns are included, each with an optional plinth at the foot and capital at the top. A wall can also be open: it bounds the room and carries the slab and roof, but nothing is built there, so a veranda, a porch or a car park can have columns and open sides. A beam can run along the top of an open side.

### Placing a column

1. Pick the **Column** tool (key **U**). It needs a scale.
2. Click on the plan. A round column is added where you click, snapped to the grid. Hold Ctrl to place it freely.
3. Drag a column to move it. Change its shape and size in the inspector.

With the Select tool, click a column to select it. Delete removes it.

### The Column group

- **X** and **Y** are the place of the column on the plan.
- **Shape** is round, square, tapered or octagon. **Width** is the diameter or side at the foot. **Own top width** gives the top a different width.
- **Up to ceiling height** runs the column to the ceiling of the floor. Switch it off to set a **Height**.
- **Base** and **Capital** are the heights of a square plinth block and a square capital block. 0 leaves them out.
- **Turn** rotates the column.
- The material is the project's outside wall material unless the plan names another.

### Open sides

Select a wall and set **Kind** to **Open**. The wall stays on the plan and keeps the room closed, but the build makes no wall, trim, collision or openings there. A door or window on it is left out and the build says so. **Beam** adds a beam of that depth under the top of the open wall. Set **Kind** back to **Solid** to build the wall again.

### Roofs on columns

A canopy drawn over columns is a free standing roof. The columns within 0.3 m of the canopy's outline count as its posts.

### Column problems

| Problem | What it means |
|---|---|
| Inside a wall | The centre of the column is inside a solid wall. It is built anyway. |
| Unknown shape | The shape is not registered. The column is left out. |
| Beam too deep | The beam is deeper than the wall is high, so it is cut to the wall's height. |
| Opening on an open wall | A door or window sits on an open wall, so it is left out. |

## Bands, cornices and frames

### Bands and cornices

A band is a moulding along the outside of a building at one height: a string course between floors, a plinth, or a cornice under the roof, as on classic houses and towers. It follows the outside faces of the walls of one floor, is mitred at corners, follows curved walls, and stops at windows and doors that reach into its height.

1. Select a wall and open the **Facade trim** group in the inspector.
2. Press **Add band along this wall**, **Add cornice along this wall** or **Add band round the whole floor**.
3. Pick the band in the list to change it: **Kind**, **Profile** (a plain rectangle, a chamfer or one of the classic mouldings), **Height** above the floor (a cornice sits at the top of the walls when **Wall top** is on), **Profile height** and **Profile depth**.

The plan view draws a thin line along each band. **Remove** takes the band away. Deleting a wall keeps a band that listed it; the build then warns that the wall is gone and skips it.

### Frames round windows and doors

Many villas and apartment blocks set a window or balcony door in a deep box that stands out from the facade. Select an opening and turn on **Frame round the opening** in the Facade trim group:

- **Depth** is how far the frame stands out from the wall, **Width** the width of each side seen from the front.
- **Side** is the wall face. **Auto** is the face that looks into no room.
- **Profile** is a plain box or a moulding. **Bottom side** off leaves the bottom out, for a door.

Put a frame on the openings of some floors and not others to get the alternating look. A band stops a little short of a frame.

### Frames over several floors

A frame is a deep open box on a span of a wall that runs up through one or more floors, as round the balconies of a modern apartment block. In the Facade trim group of a selected wall, press **Add frame on this wall**, then set **Start** and **End** along the wall, **From floor** and **To floor**, **Depth**, **Thickness**, **Top side**, **Bottom side** and **Side**. The frame joins the slabs it passes. Add frames on some floors only to stagger them. A frame deeper than 5 cm also blocks movement in a game engine, and so does a window frame that deep.

### Facade trim problems

| Problem | What it means |
|---|---|
| Wall gone | A wall of the band was removed. The band skips it, or is left out when none is left. |
| No outside face | No solid wall is tall enough for the band, or openings cut every face away. The band is left out. |
| Profile not registered | The profile is missing, so the plain rectangle is used. |

## Curtain walls

A curtain wall is a wall of glass held by a grid of mullions. Select a wall and pick **Curtain** as its kind. The **Curtain wall** group then sets the **Mullion spacing**, the **Transom spacing** (none for glass from sill to head), the **Mullion width** and **Mullion depth**, and the **Frame** and **Glass** materials. The build adds a sill, a head and spandrels. Two glass walls that meet at a corner are built as corner glass with no post.

The mullions and the glass can each be swapped for a library asset. See "Swapping a part for your own asset". On the command line it is `plynth wall set --kind curtain`.

## Half-timber and log walls

**Half-timber.** Select a solid wall. Under the **Half-timber** title, pick a **Framing** pattern to put timber posts, rails and braces on one face of the wall, as on a Tudor house:

- **Square panels**: posts and rails only.
- **Braced**: one diagonal brace in each bay, leaning one way and then the other along the wall.
- **Close studding**: upright studs close together between the posts.
- **Cross**: both diagonals in each bay.

Posts stand at the ends of the wall, at the sides of every door and window, and at most the **Post spacing** apart. Rails run along the bottom, the top and the sill and head lines, and the members stop round every opening. **Face** is the side the framing is on: **Outside** is the face that looks into no room. **Member width** is how wide the timbers look from the front, and **Depth** is how far they stand out from the wall, 0 for flush. **Timber** shows the material of the members; without one, a neutral dark timber look is used. Pick **None** to remove the framing.

**Log walls.** Select a wall and pick **Log** as its kind. The wall is built from stacked logs that cross at the corners, as on a log cabin. Under the **Log wall** title:

- **Logs** is the section of the logs: **Round**, **Square** or **D-shaped** (flat inside, round outside).
- **Corners** is how the logs meet: **Saddle** (they cross and stick out), **Dovetail** (they lock and end flush) or **Butt** (one wall runs through, the other stops against it).
- **Log size** is the log diameter or side. It is also the wall's thickness.
- **Overhang** is how far the logs stick out past a corner where they cross.
- **Wood** shows the material of the logs; without one, a neutral wood look is used.

Doors and windows are cut through the logs course by course and go in as on any wall.

The timber of each bay and the log crossing at each corner can be swapped for an asset of your library in the **Asset** row of the wall, with Plynth's own as the fallback. The log wall itself is part of the shell. The timber and log materials are picked in the **Timber** and **Wood** rows of the wall, or with `plynth wall set --timber-material` and `--log-material`. On the command line it is `plynth wall set --half-timber`, `plynth wall set --kind log` and `plynth wall finishes`.

## Stair cores

A stair core is the walls round a stair, running up through several floors. You give it a rectangle and the lowest and highest floor. On every floor of that range the build adds walls along the rectangle with a door in one side, and cuts one shaft through every slab between those floors, so a stair can rise through the whole core. The stairs inside are ordinary stairs: draw them with the Stair tool as usual.

The walls are made when the building is built, so they are not on the plan like other walls. The plan view shows the core as a blue outline on every floor it runs through, with the door side dashed. The 3D preview and the build show the walls.

### The Stair cores group

The group is on the **Project** tab of the inspector.

- **Add core** puts a 3 by 3 metre core in the middle of the shown floor, from that floor up to the top floor. Move and resize it with **Left**, **Top**, **Width** and **Depth**.
- **Lowest floor** and **Highest floor** set the range. Every slab below the highest floor gets the shaft.
- **Door side** is the side that has the door on every floor. **Door width** and **Wall thickness** set the sizes.
- **Shaft** is the clear area cut through the slabs: the outline less half the wall thickness all round.
- **Remove core** takes the core out. The stairs inside stay.

The lowest floor of the range gets a floor inside the core and the highest gets a ceiling, so the core is closed at the foot and under the roof. The shaft is open between them: a landing is whatever stair or landing you draw there.

A core with another outline, a wall material or a door on another edge comes from `plynth stair-core`. The group shows it and changes everything but the rectangle.

### Lifts

Set **Kind** of a core to **Lift** and it becomes a lift shaft: a pit under the lowest floor (**Pit depth**), a shaft that rises through the roof (**Overrun**), a lift car at the lowest floor (**Car**) and a lift door on every floor. The lift door and the car can be swapped for library assets. On the command line it is `plynth stair-core add --kind lift`.

### Stair core problems

| Problem | What it means |
|---|---|
| Floors missing | A floor of the core was removed, or the lowest floor is above the highest. The core is left out. |
| Outline crosses itself | The core is left out. |
| Door does not fit | The side is too short for the door once the walls are counted. Make the core wider or the door narrower. |
## Flats

A flat is a named group of rooms on one floor behind one front door, for an apartment building. Flats are optional. A plan without them is saved, built and exported as before.

1. Select a room. In its inspector, open the **Flat** list and pick **New flat...**, or a flat you made before. A room is in one flat at most.
2. Select the flat's front door. In the door's inspector, pick the flat in **Front door of**.
3. With nothing selected, the **Flats** group of the floor shows each flat: rename it, add an empty one with **New flat**, or **Remove flat**. Removing a flat keeps its rooms and door.

The front door should open onto a corridor, a room of type **Hall** that is not part of the flat, and the corridor should reach a stair (it, or a hall joined to it by an opening, comes within half a metre of a stair). When it does not, the flat shows an amber note under its name, and the floor's **Check** line says the same. The notes are warnings and never stop a build.

Deleting a room or a door takes it out of its flat, and the flat stays. With a grouped export, each flat is its own GLB named **Flat** and its name: the floors and ceilings of its rooms, the furniture in them and the front door. Walls stay in the walls group.

## Dormers

A dormer is a small box with its own roof and a window in its front, standing out of a pitched roof. The build cuts it into the main roof, so the covering and its underside are open where it stands.

1. Show the floor whose roof takes the dormer, and pick the **Dormer** tool (key **M**).
2. Click the pitched roof where the middle of the dormer's front should be. The front stands on the roof face under the click and faces down its slope.

Drag a dormer to move it along the eaves. **Ctrl** moves it freely. Drag the square handles at the ends of its front to change its width. Delete removes it.

The **Dormer** group in the inspector sets:

- **Kind**: gable, with a ridge running back into the roof, or shed, with one slope falling toward the front.
- **Width** and **Depth**, the **Pitch** of the dormer's own roof, and the window's **Width**, **Height** and **Sill**.
- The **Material** of the front and sides, and the **Roof material** of its own roof.

A dormer must stay on the roof face it stands on: not past the ridge, a hip, a valley, the eaves or the edge of the roof section. When it does not fit, an amber line says why. The roof under it must be pitched. A flat roof takes no dormer.

## Bay windows and corner windows

**Bay windows.** The Bay window tool (key I) puts a bay window on a straight wall. Click the wall at the place you want it. The **Bay window** group sets the wall, the side, the offset along the wall, the shape (canted, box or bow), the angle of the side panes, the width and projection, the base, sill and glass height, the highest floor it runs through, the roof type and pitch, and the materials. A base above 0 makes an oriel that hangs from the wall. A bay can run through several floors. The build adds its walls, glass, roof and floor edge.

**Corner windows.** The Corner window tool (key X) puts two windows round a corner point where exactly two straight walls meet. They are joined across the corner. The window's group has a **Corner window** box that turns one window of a pair into a corner window or back, and a post width. With no post the glass meets glass.

On the command line they are `plynth bay` and `plynth opening corner add`.

## Architectural details

Small details make a building look finished: skirting where the walls meet the floor, a cornice or a shadow gap where they meet the ceiling, casings round doors, sills under windows, copings on parapets and a band over the slab edge at each floor line. Plynth builds all of them with real sizes and rounds their edges by material, so they catch the light like real ones.

The **Details** group of the project page holds the parts the Trim group does not:

- **Copings** sit on every flat roof parapet, 50 mm thick and reaching 50 mm past each face so rain drips clear. New projects have them on. Their corners are mitred and each coping is one closed solid.
- **Slab edges** add a band round the outside walls at every floor line above the ground, over the edge of the slab. Pick its profile and size. It is mitred at the corners and stops at openings.
- **Room type** with **Skirting, cornice** chooses whether the rooms of a type get skirting and cornices. Bathrooms, washrooms, toilets, laundries, utility rooms, storage and garages get none by default, because tiles run to the floor there or the room is a service space. **Built-in** follows that rule.
- The **Asset** rows below swap any detail for an asset of your library: skirting, cornice, door casing, window sill, parapet coping and slab edge band. Skirting, cornices, sills, copings and slab edges repeat the asset along every straight run; a run shorter than half the asset keeps Plynth's own profile, so no copy is squashed. A casing stretches the asset round each side of each door. Plynth's own detail is built whenever the asset is missing or cannot fit.

The trim profiles include a **Shadow gap** (a flush lining with a dark channel under the ceiling), a **Shadow gap base** (a flush skirting standing on a dark channel), a **Weathered sill** that falls 10 degrees with a drip groove, and a **Slab edge** band. The Modern style uses the shadow gaps, a weathered sill and slab edge bands; the Cottage style a tall classic skirting, a plaster cove and a 69 mm architrave; Industrial a plain square skirting and no copings.

Edges are rounded by what they are made of: metal and glass stay sharp (0.5 mm and 0.3 mm), timber gets 2 mm, plaster and brick 3 mm, tile 1 mm, and stone and concrete 5 mm. Trim takes the rounding of the trim material, up to 3 mm; a coping takes the full rounding of its material.

The sizes follow common building practice: skirting 120 to 145 mm tall and 18 mm thick, a plaster cove about 90 mm down the wall and 80 mm out, a 15 mm shadow gap, architraves 69 mm wide and about 20 mm thick, outside sills reaching 40 to 50 mm past the wall and falling about 10 degrees, and copings 50 mm thick reaching at least 40 mm past each face.

On the command line it is `plynth details show`, `plynth details set` and `plynth details room-type`, and `plynth part asset details --role <role>` for the assets.

## Swapping a part for your own asset

Every part Plynth adds, other than the shell of walls, floors, slabs, ceilings and roofs, can be built from an asset of your library instead. It works the same for columns, pergolas and their posts, awnings, bands, frames, opening surrounds, light well gratings, bay windows, curtain wall mullions and glass, lifts, corner posts, the rubble of a ruin, the guard rail posts and panels of a floor void, exposed rafters, the bays of half-timber framing, the corner crossings of log walls, false ceilings and ceiling fixtures. The architectural details (skirting, cornices, casings, sills, copings and slab edges) are swapped in the Details group of the project page.

1. Select the part. Its group in the inspector has an **Asset** row.
2. Press the row and pick an asset. The list shows the assets of the matching category first. **Show all assets** lists the rest.
3. The asset is fitted to the size of the part. Its **Materials** can be set slot by slot, and parts of it hidden.
4. **Built by Plynth** takes the asset off.

Plynth's own part is the fallback. It is built when no asset is set, when the asset is not in the library, when it is broken, and when it has no size yet (refresh it in the Assets window). The group says why. Curtain walls, bay windows, lifts and ruin rubble have their own pickers in their groups, and they work the same way. On the command line it is `plynth part roles`, `plynth part asset` and `plynth part look`.

## The site and the foundation band

The site is what lies round the building at ground level: the ground, paths and other flat surfaces, fences, boundary walls and gates. The foundation band is a low plinth round the bottom of the outer walls of the ground floor. All of it is drawn on the plan of the ground floor.

Pick the **Site** tool (key **Y**). It has five modes, and a right click on the plan opens a menu to switch between them:

| Mode | What you do |
|---|---|
| Path | Click the corners of a path, driveway, paving or lawn. Click the first corner, press Enter or right click to close it. |
| Fence | Click along the line of a fence. Enter, a right click or a click on the last point ends it. A click on the first point closes it. |
| Wall | The same, for a boundary wall. |
| Gate | Click on a fence or boundary wall to put a gate there. Drag it along the line to move it. |
| Ground | Click on the plan to turn on the ground plane and show its settings. |

**Ctrl** places points freely. Drag a site element to move it. Delete removes it.

Select an element to see the **Site** group in the inspector:

- A **path** can be a path, driveway, paving or lawn. Its **Thickness** is how far it stands above the ground, from 0 to 0.5 m. Where a later surface overlaps an earlier one, the later one is built.
- A **fence** has a **Style** from the railing styles, a **Height** and a **Thickness**. **Closed loop** runs it round a whole plot. A fence can become a boundary wall, and the other way round.
- A **gate** has a **Width**, a **Place** along its line, and **Opens**: swinging, or sliding on a track beside the line. The fence or wall is left open for it.
- The **Ground plane** is built round the building, cut where the building, decks and paths stand. **Margin** is how far it reaches past everything built.

The **Foundation band** group sets the band's height and how far it steps out from the wall faces. It is cut where a door with no sill meets the ground. It is left out behind cladding that reaches from the ground to its top and stands out as far. Ground, paving, fence, boundary wall and foundation each have a default material in the project materials. Lawns and the ground plane use `grass` to start with.

## Ruins

The **Ruin** group, in the inspector when nothing is selected, builds a ruined version of the building. Tick **Build as a ruin**. Wall tops and openings get breaks, the roofs and slabs get holes, most doors and glass are left out, and heaps of rubble lie at the foot of the breaks. **Seed** picks how it breaks, and the same seed always breaks it the same way. **Amount** goes from 0.05 (a few breaks) to 1 (a shell). **Break roofs and slabs**, **Leave out glass and doors** and **Rubble** turn each part on or off. **Rubble asset** puts a library asset at every heap instead of Plynth's heaps.

The plan is not changed, so unticking the box gives the whole building back. On the command line it is `plynth ruin`.

## Shell buildings

A shell building is one curved surface that is wall and roof together: an igloo, a dome house, a tipi or a geodesic dome. It has its own **Shell** tool in the tool rail (key Z, group Stairs and levels; + and - change the type while drawing). Click the middle, drag out the radius and let go. The shell is added with a door, and it appears on the plan as its outline with a mark at each opening.

Select a shell to see the **Shell** group in the inspector:

- **Type** is **Dome** (a half ellipse, steep at the foot and flat on top), **Cone** (a straight slope to a point, like a tipi) or **Geodesic dome** (a half sphere of flat triangles).
- **Rise** is the height of the top above the floor, and **Thickness** is how thick the surface is. The surface is a closed solid, thick all the way through, and the foot is cut flat on the floor.
- **Material** is the material of the outside. The inside, the rim, the frames and the glass use the project's defaults for walls, frames and glass.
- Each **opening** is a door, a window or a plain hole cut straight through the shell. **Angle** is where it is round the middle (0 is to the right on the plan, and it grows toward the bottom of the plan), with its **width**, **height** and **sill**. A cut has a frame all the way round, and a window has glass. **Add door** and **Add window** add one, and the cross takes one out.
- Under the shell Plynth builds a floor slab of its foot's shape.

The foot can be any shape you can see all of from its middle: a circle, an oval or a square. The group lists what is wrong in plain words. A door that reaches above the surface where it is cut, two openings that overlap, or a shell thicker than half its height are the usual ones; the opening in question is left out of the build until it fits.

A shell is a unique piece: it is not cut into the modular kit, it goes to the 3D view, the GLB export and Unreal as its own mesh, with collision that leaves the doorways open. On the command line it is `plynth shell add`, `set`, `remove`, `list` and `types`.

## Floors below ground and ramps

A basement is a floor below ground. To make one:

1. Right click the lowest floor's tab, choose **Add floor below**, and draw its walls.
2. Select the floor that is at street level, and tick **Ground floor** on the **Floor** tab of the inspector. The floors under it are now below ground.

Every floor keeps its heights. Only the levels move, so the **Level** of a floor below ground is below zero. The build cuts the ground round the walls of every floor below ground. A courtyard inside its walls is left open as a light well. A floor below ground with no walls gets a warning, because nothing holds back the ground. Untick **Ground floor** to put the lowest floor at ground level again.

A stair or ramp from a floor below ground up to the ground floor may stand outside its floor's walls, in the cut. A ramp down to a sunken garage starts on the floor below ground and climbs to the ground floor. Its length is its rise divided by 0.15, so a basement 2.8 m deep gets a ramp 18.7 m long.

## The facade

Two features shape the look of a wall: cladding zones and opening fills.

### Cladding

A cladding zone covers part of one face of a wall with its own material: wood battens, metal panels or stone over a stretch of the facade, instead of the whole wall. It stands out from the face by its depth and is cut round every opening that passes through it. The wall face under it keeps its own material.

Select a wall and press **Right side** or **Left side** in its **Cladding** group. Plynth adds a zone over the widest free stretch of that face. Select the zone to change its **Start** and **End** along the wall, its **Bottom** and **Top** heights, its **Depth** (from 5 mm to 0.2 m) and its **Material**. A zone that lies wholly off the wall face is left out of the build, and a zone that reaches past the ends or the top of the wall is cut to fit. Removing a wall removes its zones, and splitting a wall splits them.

Louvers and fins are not cladding. Stand a slat screen in front of the wall with the **Slat screen** tool (key **J**), then set the slats in the inspector. See "Slat screens".

### Opening fills

An opening with no catalog door or window fitted gets a built-in **Fill** from the Opening group in the inspector:

| Fill | Fits | What it is |
|---|---|---|
| Fixed window | window | One pane in a slim frame |
| Glass wall | window | Glass from the sill up, in a frame with mullions |
| Sliding door | door | Leaves on a track |

Tick **Corner glass** on a glass wall that meets another glass wall at a corner with the same sill and height. The two join into one corner of glass. With no fill chosen, the type's own fill is built.

### Jali screens

Choose the fill **Jali screen** on a window or a plain opening to fill it with a patterned screen: a frame round a panel that has a pattern cut right through it, made as real holes in the 3D model, so light and the view pass through. The rows under Fill set the **Pattern** (Lattice, Hexagonal, Star, Floral, Perforated or Image), the **Screen thickness** and the **Cut depth**. A cut shallower than the thickness leaves a solid back, so the pattern is a recess.

Pattern **Image** uses a picture of your own as the mask. Press **Choose picture** and pick a PNG or JPG inside the project folder. White parts of the picture are cut out, dark and clear parts stay solid. Keep the white shapes joined to the frame by solid parts, because an island inside a cut would hang loose and is left out. Holes that would not fit inside the opening's outline, such as in the corner of an arch, are left out too.

The screen follows the opening's outline and size. For a free standing screen, make a short plain opening on a short wall. In the Asset rows you can swap the panel for a 3D asset from the library; Plynth's screen is built when no asset is set or it cannot fit. The command line does the same with `plynth opening jali` and `plynth opening patterns`.

### Decals

A decal is a stain, crack, leak or patch of dirt laid flat on a wall, a floor or a ceiling, as cheap detail. Plynth ships twelve, drawn for it: damp patch, water stain, rust streak, oil stain, wall crack, hairline cracks, floor crack, leak streaks, ceiling leak, ground dirt, soot and moss patch. Their pictures are library materials with an opacity map: use **Add the sample items** under Catalog once so the library has them.

Select a wall and open **Decals**. Choose a decal and press **Add on the right face** or **Add on the left face** to lay it at the middle of the wall. Select a room to lay one on its floor or ceiling instead. Choose a laid decal under **Edit** to move it along the wall, change its height, width, length and turn, or remove it. Decals show on the plan as small strips on the wall face and in the wall view as dashed boxes.

**Place by rule on this floor** lays decals where they belong with the decal chosen above: under each outside window (`under_sills`), along the foot of the outside walls (`near_ground`) or here and there on the outside walls (`random_stains`). It is one undo step, and the same plan gives the same result. A decal is built as a flat picture 3 mm off its surface and travels through the GLB and the Unreal materials with its opacity. A decal whose wall is gone is left out with a warning, and so is one whose picture is not in the library. Decal pictures stay sharp up close: the sample decals are drawn at 2048 pixels on the longer side, the texture size settings of the game budget never shrink a decal picture, and in Unreal decal textures are imported with no LOD bias and no size limit. A decal you import yourself should be 2048 pixels or more on its longer side to stay sharp at one metre. A decal can be swapped for a 3D asset like any part. In `plynth`, the commands are `decal catalog`, `decal rules`, `decal place` and `decal add`.

## Leaning and battered walls

A wall can lean or narrow toward the top, for a tower that tips, a slanted facade or a retaining wall.

1. Select the wall and type a number in **Lean** in the panel. It is the angle in degrees from upright, from -45 to 45. Positive tips the top toward the right side of the wall's direction, negative toward the left. 0 is upright.
2. Type a number in **Batter** to pull the top of both faces in by that many metres, from -2 to 2. A negative batter flares the wall out toward the top. The top always keeps at least 0.05 m, so a wall that is too thin for its batter is built with the largest batter that fits and the build reports `wall_top_too_thin`.

Both faces stay flat. Where the wall meets an upright wall or another sloped wall the corners close without gaps. Doors and windows are cut through the wall along its slope, and their frames and fills lean with it. The ceiling of a room follows the top of its walls, and the slab and roof above reach the top of a wall that leans outward. On the plan the top of the wall is drawn as a dashed outline, and the wall view names the lean and batter. In the modular kit a sloped wall is one unique piece of its own. The same values are set from the CLI with `wall lean`.

A slab or a wall of the floor above stands on the outline of the walls at their foot, so a tower that leans on every floor needs each floor moved over by its own lean.

## Curved walls

Any wall can be bent into a true circular arc.

1. Select the wall with the Select tool. A blue ring appears in the middle of its curve.
2. Drag the ring. The wall bends and the room fills follow it. Drag it to the other side of the wall and the bend goes the other way. Near the straight line it snaps back to straight. Otherwise it rounds to 1 cm.
3. Release. The whole drag is one undo step.

You can also type a number in the **Bend** box in the panel. It is the distance in metres from the middle of the straight line to the middle of the arc. Positive bends the wall to its right side, negative to its left. **Straighten** makes the wall straight again with one click.

Limits: the largest bend is a half circle, a bend of half the straight distance between the wall's points. A wall also cannot be bent so tightly that the radius of its curve is smaller than half its thickness. Such a bend is refused with a message. The same limits are checked when you move a point or change the thickness of a bent wall.

On a bent wall, lengths and the places of openings are measured along the curve. The length shown in the panel is the length along the arc. You can place doors and windows on a bent wall like on any other. You can cut a bent wall in two with a T junction, and both halves stay on the same arc. Rooms can be closed by curved walls, and their area follows the curve.

## Round towers

The Tower tool (key N) draws a round tower in one drag. Press at the centre and drag out the radius. On every floor of the range it makes points round a circle, curved walls between them and a room inside, as one undo step. + and - change how many curved walls make the circle, from 2 to 16, and Ctrl places the centre freely instead of on the grid.

A tower is made of ordinary walls, so you can add doors and windows, cladding and a roof to it as to any other wall. By default the tower runs from the first floor to the last. On the command line it is `plynth tower add`.

## Rounded corners

A corner can be rounded with an arc. Select a point and type a **Corner radius** in the panel. 0 means a sharp corner.

A corner is rounded only where exactly two straight walls meet at an angle between 1 and 179 degrees. At a point with one wall, with three or more walls, or with a curved wall, the radius is kept but nothing is rounded. The panel says "Not rounded: needs exactly two straight walls". When the walls are too short for the radius, the arc is made smaller and the panel says for example "Rounded at 0.50 m". The arc takes away at most half of each wall.

The wall bands meet in the middle of the arc, so the corner has no notch. Room fills and areas follow the rounded corner. Openings keep clear of the rounded part of a wall.

## Detecting walls

Instead of clicking every wall and opening, you can let Plynth look at the plan image and propose the walls, the openings and the rooms. You check the result, tune it with sliders, and accept it. You can always draw walls by hand instead, or to finish what detection missed.

**What you need.** A plan image and its scale. Set the scale first (S).

**Which plans work best.** Clean plans where the walls are dark and solid, on light paper. Right now Plynth finds horizontal and vertical walls only. A scan that is a few degrees crooked is fine. Diagonal walls and curved walls are not found, so draw those by hand. Plans where walls are drawn as two thin outlines with nothing between them, or very noisy or textured scans, give poor results. Thin marks such as text, dimension lines, door arcs, window lines and furniture outlines are ignored on purpose.

**Using it.**

1. Press D, or click the Detect tool. The panel on the right shows the detection settings, and Plynth starts looking at once.
2. After a moment the proposals appear over the plan as dashed blue outlines: walls with a faint blue fill, hollow blue rings at corners and junctions, and a dashed blue outline for each room it found. Doors, windows and gaps show as two small blue ticks across the wall, with a leaf and a quarter arc for a door and two thin lines for a window. The door arc starts at the hinge side Plynth found and bends toward the side the door opens, so it matches the arc in the plan image. Openings that are already in the plan are not drawn again.
3. Under the settings, a line says what was found, for example "16 walls, 5 rooms, 9 openings in 85 ms". It also tells you when some walls are already drawn, or when some overlap walls you drew and are left out.
4. Move the sliders until the blue walls match the real ones. The preview follows about a fifth of a second after you stop. The app stays responsive while it works.
5. Press Enter, or click Accept. The walls, the openings and the rooms are added to the plan in the normal style. The status bar says, for example, "Added 16 walls, 9 openings and 5 rooms". One Ctrl+Z takes all of them away again, and the proposals come back so you can try other settings.

Leaving the tool throws the proposals away. Nothing is added to the plan until you accept. Your settings are kept until you close Plynth.

**The settings.**

| Setting | What it does |
|---|---|
| Thinnest wall | Dark lines thinner than this are not walls. Raise it to drop thin inner walls, or lower it if real thin walls are missing. |
| Thickest wall | Dark areas thicker than this are not walls. This keeps filled blocks, such as a legend box, out. It stays above the thinnest wall. |
| Sensitivity | How dark a pixel has to be to count as ink. Raise it for faint plans so lighter grey counts. Lower it when grey paper or shading is being taken for walls. |
| Shortest wall | Wall pieces shorter than this are dropped. Raise it to get rid of small specks. |
| Widest opening | A gap up to this wide in a wall, such as a door or a window, is closed with wall so rooms stay separate, and shown as an opening. Set it to 0 to close no gaps. |
| Propose rooms | Also propose a room for every closed area. |
| Find openings | Find doors, windows and gaps, and add them to the plan when you accept. Untick it to find walls only. |

**Reset settings** puts every setting back to its default.

**Running it again never doubles walls.** Detection compares what it finds with the walls you already have. Walls that are already in the plan, whether you drew them or accepted them earlier, are not shown and are never added a second time. The status line counts them. If a proposed wall runs partly along a wall you drew, it is left out and counted, not trimmed. Draw the missing piece by hand. New walls snap onto the points and walls you already have, so detected walls join hand drawn ones.

**Openings are added.** Accept adds every new door, window and gap as an opening on the wall that holds it. A door gets the hinge and swing Plynth found in the image. Its height and sill come from the default sizes (see "Placing openings"), so a door is the default door height and a window the default window size. An opening that hangs a few centimetres over the free part of its wall is moved, and narrowed if needed, so it fits. One that still does not fit is left out. Each added opening is a normal opening, so you can move, resize, change or delete it. While detecting, the walls are closed across the gaps so every room stays a room, and the openings then cut them again. One Ctrl+Z takes the walls, the openings and the rooms away together. Running detection again does not add an opening twice.

If detection cannot run, the panel says why in amber, for example when the plan has no scale or the image could not be read. While a command line session is editing the project, the Detect tool is off.

### Furniture, railings and stairs

The Detect tool also looks for drawn furniture, railings and stairs. They are listed under the wall settings, in the group "Furniture, railings and stairs". Nothing is added until you click **Add furniture, railings and stairs**.

- **Furniture.** Beds, sofas, tables with chairs, toilets, basins, baths, showers, kitchen counters, stoves and fridges are recognised by their drawn shapes. Closed shapes inside rooms that match nothing are listed as plain footprints.
- **Railings.** Thin lines along the open edges of balconies and decks.
- **Stairs.** Evenly spaced tread lines. When an arrow is drawn, it sets the direction. Without one the direction is a guess, and the list says "check the direction".

Each kind has its own list with a tick for every proposal. Untick a proposal to leave it out. On the plan, proposals are dashed blue outlines. Furniture with no asset yet is amber, an unticked proposal is faint, and the selected one is drawn thicker. Something the plan already has is listed as "already on the plan" and is never added twice.

Click a proposal to edit it under "Selected proposal". For furniture you can change the kind, the width and depth, the rotation and the asset. For a railing you can change the height, and for a stair the width and the rotation.

**Furniture needs an asset.** A piece of furniture becomes an item of an asset from your library. Plynth picks the asset of the right kind whose shape is closest to the drawing, and takes its real size. When the library has nothing of that kind, or the proposal is a plain footprint, the list says "needs an asset". Pick one from the Asset box. Furniture with no asset is not added. Without a library no asset can be picked, so only railings and stairs are added.

**Minimum match** is how well a drawing must match a symbol to be listed. Raise it to list fewer proposals. Untick "Find furniture, railings and stairs" to look for walls only.

Clicking the add button adds every ticked, new proposal in one step, and one Ctrl+Z removes all of them. Railings are added with no deck and the posts and rails style. Stairs are added as straight stairs. Set their type, turn and rise afterwards in the stair properties. A stair on the top floor is refused, as when you place one by hand.

The Detector box also offers **Wall area** when it is installed. It fills walls drawn as two thin outlines first, so such a wall is found as one wall. Sliding doors found in the image are counted in the status line.

## Deleting

Select something and press Delete or Backspace, use Edit > Delete, or use the Delete button under the selection in the inspector. One undo brings everything back.

Delete takes with it whatever cannot stay without the thing you deleted:

- Deleting a point deletes the walls that end at it, the openings on those walls, and the rooms that use those walls. Wall items on those walls stay where they are.
- Deleting a wall deletes the openings on it and the rooms that use it. Wall items on it are taken off the wall and stay where they are.
- Deleting an opening deletes only the opening.
- Deleting a room deletes only the room. Its walls stay, and so does the furniture in it.
- Deleting a piece of furniture deletes only that item.
- A point left with no wall because of a delete goes too, so no stray dots stay behind. A point you placed on its own is only removed when you select it.


## Undo and redo

Every change to the plan can be undone. Use **Edit > Undo** (Ctrl+Z) and **Edit > Redo** (Ctrl+Y or Ctrl+Shift+Z). The menu names the change, for example "Undo Set plan image". If you undo back to the point where you last saved, the unsaved mark goes away.

## Saving

The title bar shows the project name, with `*` after it when there are unsaved changes.

- **Save** (Ctrl+S) writes `project.json` and `plan.json`. Images from outside the project are copied into `plans/`.
- **Save as** (Ctrl+Shift+S) writes to another folder, copying the images. The old folder is not changed. Plynth refuses a folder that already holds a different project. The project keeps its name.
- The title bar shows the name of the project after every save, save as, open and create.
- Closing, opening or starting a new project with unsaved changes asks "Save changes to <name>?" with Save, Don't save and Cancel.

A save writes each file to a temporary name first and then renames it, so a crash during a save does not leave a half written file.

### Older projects

Projects made with earlier versions of Plynth open as they are and upgrade by themselves. Nothing is asked and nothing is lost: doors and windows you already had get a hinge on the start of the wall and a swing to the right, the project gets the default sizes, every floor starts with no furniture, and the wall item centre is 1.2 m. Rooms get no wall material of their own, and the project gets the default materials listed under "Materials on walls, rooms and the project". Every floor gets a 0.2 m slab, no stairs and the default roof, so in a project with several floors each upper floor moves up by 0.2 m for every floor below it. The files are written in the new format the next time you save, and the first save copies the old files once into the project's `backup` folder. A project saved by this version cannot be opened by an older version of Plynth. Every older project always opens in a newer one, and a project from a newer Plynth is refused with a message. See [Opening old projects](COMPATIBILITY.md).

### Autosave and recovery

Every 30 seconds, if there are unsaved changes, Plynth writes a copy into the project's `autosave/` folder. Saving or choosing Don't save removes it.

If Plynth was closed unexpectedly, the next time you open that project it asks: "This project has unsaved changes from <date and time>. Recover them?" If the saved plan is newer than the copy, the question tells you. Recover loads the copy as unsaved changes, so you still decide whether to save. Discard removes it.

## Building

Building turns the plan into a real 3D building. Plynth raises the walls, cuts every opening, fits the doors and windows, lays floors and ceilings and places your furniture. It all happens inside the program, with no Blender.

**To build**, press the **Build** button at the right of the top bar, press Ctrl+B, or use **Build > Build**. The project has to be saved first. If it never was, Plynth asks "The project has to be saved before it can be built. Save it now?" The build uses what is in the window, saved or not, so you do not need to save after every edit.

While it runs, the state chip beside the Build button shows the percent, and a progress line shows the step it is on, for example "Building: openings", with the step number, the percent, the time so far and a **Cancel** button. The Build button in the top bar turns into Cancel too. Cancel stops the build. The last building stays as it was, so a cancelled or failed build never leaves you with half a file. A small flat takes a few seconds, and a large furnished building takes a few seconds more. You can look at the plan while you wait, but you cannot start a second build.

When a build finishes, the 3D view opens by itself and the state chip says "Built 10:42", with the number of problems when there are any. If you change the plan afterwards, the chip says "Plan changed since the build". Build again to catch up. If the build fails, the chip says "Build failed" and the Problems tab says why. Click the chip to open the Problems tab.

**The Build button and its menu.** The arrow beside **Build** opens a menu with **Build** (Ctrl+B), **Build and export** and **Open build log**. While a build runs the **Build** button itself turns into **Cancel**, and a click stops the build. The state chip next to it says one of: Not built yet, Building, Built with the time, Built with the time and its problems, Build failed, or Plan changed since the build.

**Build is blocked** when a required item of the setup check is missing, such as the graphics driver. Blender is not needed to build. The button then opens the setup check and the status bar says what to fix. See [Setting up Plynth](SETUP.md).

### What gets made

- **Walls** with their real thickness and height. Walls of different heights meet without doubled faces, and a half wall stops at the face of a full one. Curved walls and rounded corners follow the plan.
- **Corners.** Where exactly two walls of the same height meet at a corner, both ends are cut on the diagonal so the outer faces join cleanly. T junctions, rounded corners, very sharp angles (under 25 degrees), walls of different heights and very short walls keep square ends.
- **Openings**, cut in their exact shape: an arch is round, a keyhole is a keyhole.
- **Doors and windows.** A door gets a frame, a closed leaf and a handle on both faces, on the side away from the hinge. A window gets a frame and a thin pane of glass. A plain opening stays empty. A doorway that reaches the floor also gets a strip of floor through the wall.
- **Floors and ceilings**, one flat face for each closed room. A room whose walls do not close gets none. The ceilings are not drawn when you look from above, so the top view shows the floors.
- **Furniture** at its marker, turned the way the plan shows, as a copy of the asset's own model. An item whose asset is missing is left out, with a problem at its marker. Plynth never puts a placeholder box there.
- **Edges** rounded by 1 cm, so they catch the light.
- **Materials.** Every wall face, floor, ceiling, door leaf, frame, glass pane and handle gets a material from your materials catalog, by the rules in "Materials on walls, rooms and the project". A surface with no material, or whose material is missing, gets a plain neutral color. Inside wall faces are a little lighter than outside faces, so you can tell them apart.
- **Slabs** between the floors, as thick as the floor's slab thickness. The slab shows from outside as a band. Where an upper floor reaches past the one below, the underside of the slab is built so the overhang is closed.
- **Stairs**, one solid step at a time, with the hole cut through the slab, the ceilings and the floors.
- **Roofs** on every part of a floor with nothing above it, each section by its type.
- **Upper floors** stacked on their slabs. A floor starts at the level below plus that floor's ceiling height plus its slab.

The 3D view shows the materials, metal and see-through glass included, on furniture too. See "Materials in the 3D view" and "Furniture materials".

- **Collision.** Closed convex shapes for walls, floors, ceilings, slabs, stairs, roofs and furniture, named `<object>_Collision_<NN>`. See "Collision". The plain export leaves them out.
- **Slot names.** Materials are named for the surface, such as `Living_Floor`. See "Material slot names".

### Where the files go

Everything is written into the project's `build` folder:

- `building.glb`, the whole building. The 3D view and the export read it.
- `meshes`, the shapes of the bigger library items, one file for each. `building.glb` needs them, so keep the two together. A build writes only the new ones, which makes a small change to a furnished house quick to build.
- `textures`, the plain neutral images for surfaces that have no material.
- `built-plan.json`, the plan of the last successful build. "Build is up to date" is judged against it.
- `export_work`, the files of the last export job.
- `build.json`, the report of the last build, which fills the Problems tab when you open the project again.
- `used-items.json`, the library items the last build used, for the license report.

**Build > Open build folder** opens it in Explorer. The `build` folder can be deleted at any time. Plynth writes `building.glb` under a temporary name and renames it at the end, so a failed build keeps the last good file.

### Build engine

Plynth builds inside the program, on all the cores of your PC, with no Blender. There is nothing to choose. A furnished house builds in a few seconds. The old way of building with Blender was removed in 0.7.0, and with it **Open in Blender**, **Build everything** and the engine choice in Settings. `plynth build --engine blender` is refused; `--engine native` is accepted and does nothing.

Blender is still used for a few jobs: importing from BlenderKit, importing `.blend` and `.usd` files, and converting a library asset saved as a `.blend` file to GLB once. A build that meets an asset not converted yet converts it first and needs Blender for that. See "Converting the library to GLB".

Generators, the Python files that build parts in Blender, are not built any more. An item made by a generator is left out of the building with the warning `generator_unavailable`.

You can also build from a terminal with `plynth build`. See the [Command line guide](CLI_GUIDE.md). A build from there and a build from the app give the same result.

## The 3D view

Press **2**, click **3D** in the top bar, or use **View > 3D view** to look at the built building. Press **1**, or click **Plan**, to go back. Key **3** opens the Export page, so the number keys follow the three steps of the top bar. The 3D view only shows. Nothing you do in it changes the plan.

- **Orbit:** drag with the left button. The view turns around a point in the building.
- **Pan:** drag with the middle button.
- **Zoom:** the mouse wheel. It zooms toward the point the view turns around.
- **Fly:** hold the right button and move the mouse to look around from where the camera stands. While the button is held, W, A, S and D move forward, left, back and right along the view, Q and E move down and up, and Shift moves faster. The mouse wheel changes the fly speed instead of zooming, and the speed shows for a moment in the bottom left corner. The speed suits the size of the building. When you let go, the camera stays where it is, and a left drag then orbits around a point in front of it.
- **Frame:** press F while the 3D view has the keyboard to frame the whole building again.
- **Fit:** press Ctrl+0, or use View > Fit to window, to frame the whole building again, furniture included.
- **Top** and **Three quarter:** two small buttons in the top right corner. Top looks straight down. Three quarter looks from the front right and a little above, the same angle as the thumbnails.

The background is the theme's ground color, the same as behind the plan, and the scene has a soft light from above so walls and furniture have shading and shadows.

**Roofs and floors.** Two items in the View menu change what the 3D view shows. They work on the last build.

- **View > Show roofs in 3D** (on by default). Turn it off to see the rooms under the roofs.
- **View > Cut 3D at the shown floor** (off by default). Turn it on to see the floors up to the shown one, without the shown floor's roof and without the floors above. Show the ground floor and turn it on to look at that floor from above, stair included. It works together with the eye buttons on the floor tabs: a floor hidden with its eye stays hidden.

The overlay on the plan draws only the shown floor.

Before the first build the 3D view says "Build the plan to see it in 3D. (Ctrl+B)". That is not an error. When a project is opened again, the 3D view shows the last build from `building.glb`.

### Large buildings in the 3D view

The 3D view draws the last build from `build\building.glb`. A big building such as a tower or a street of copies stays light, and nothing in the exported files is made smaller by it:

- **Shared meshes are drawn once.** Ten identical chairs, or every window of one kind, are one mesh drawn ten times.
- **Interiors load when you need them.** You see the outside of the building first. The inside of a floor loads when the camera goes into that floor, or when you cut the view to it with **View > Cut 3D at the shown floor**.
- **Far things are simpler.** Meshes far from the camera are drawn with fewer triangles, and pictures are shown as smaller copies, and at full size on the surfaces close to you. These are for the view only. The GLB and the Unreal send keep full detail and full size pictures.
- **A memory budget.** The view uses at most half of what your graphics card can give, and at most a quarter of your PC's free memory (never more than 4 GB). When the building needs more, a line says "This building needs about ... to show in full", and the interiors stay unloaded until you go inside or cut to a floor. A third of the graphics memory is kept for full size pictures. The nearest surfaces get theirs first, and when the room runs out the farthest ones keep the smaller copy. Close other programs to give the view more room.

## Sun and sky

The 3D view, the build and the renders share one sun and one sky light, saved with the project. Set them in the **Sun and sky** group of the side panel (select nothing to see it). **View > Sun in 3D** and **View > Sky light in 3D** turn each on or off. Game exports and engine links carry neither, because a game level has its own sun.

- **Sun** and **Sky light:** turn each on or off. With the sun off, only the sky lights the building.
- **Sun place:** **Time of day** works the sun's place out from the time, the latitude and north. **Direction** lets you type the azimuth and the elevation instead.
- **Time:** drag the slider to move the sun through the day and watch the shadows turn in the 3D view. The time is solar time, so 12:00 is the sun at its highest. One drag is one undo step.
- **Latitude:** degrees north of the equator, negative in the south, up to 66. The sun climbs higher near the equator.
- **North:** the direction of north on the plan, in degrees clockwise from the top of the plan image. The small compass in the top right corner of the plan points the same way. Hide it with **View > Compass on plan**.
- **Azimuth** and **Elevation:** in Direction mode, where the sun stands in degrees clockwise from north, and how high above the horizon. 90 is east for the azimuth, and straight overhead for the elevation.
- **Sun strength** and **Sky strength:** 1 is normal daylight. 0 puts the light out, and the top is 10.

The model uses the day of the equinox, so the same settings always give the same light. In Time of day mode, a time when the sun is below the horizon is refused, and the group says so. In Direction mode the elevation is at least 2 degrees.

The 3D view follows the settings at once. The build puts the same sun and sky into `building.glb`, and renders use them. The same settings are available from the command line with `plynth lighting`.

## Check build

**Build > Check build** (Ctrl+Alt+B) lists the problems a build would have, without building. It is quick, so use it while you work. It gives the same list as `plynth build --check`. The result shows in the Problems tab of the bottom panel, and the status bar says "Check build found no problems." or how many errors and warnings it found.

The Problems tab has a **Check build** button at the top too. Under the heading **Check build**, it lists:

- the counts, "Errors: 2. Warnings: 1.", or "No problems found."
- one row for each problem, such as a missing asset, a material that is not in the library, or a roof that cannot be built as chosen. Click a row that names something on the plan to select it.
- a note when no library is open: every item is then listed as having no library.
- a note when you changed the plan after the check: "The plan changed since this check. Press Check build again."

Under **Last build** the tab still shows the report of the last real build. A check changes nothing in the project and writes no files.

### Previewing a variation

With nothing selected, the **Variation** group in the inspector has a **This seed** row with a **Preview** button. It lists what the project's seed would pick, without building: the furniture and materials it swaps and the catalog doors and windows. A line such as "Seed 7: 3 changes, 2 catalog doors and windows." comes first, then one line for each change. With no library open it says so, since nothing can be picked then. If you change the project afterwards, the list says "The project changed since this preview. Press Preview again." This is the same list as `plynth variation preview`.

## Build problems

A build always finishes with a list of problems, even when it worked. Each problem points at something in the plan.

- When there are problems, the state chip and the **Problems** button in the status bar show the count, such as "3 problems". Click either to open the **Problems** tab.
- The **Problems** tab has the check at the top and a **Last build** card below it. In the card, **Summary** says when the build ran, how long it took, and how many objects, triangles, cuts, doors and windows, rooms and items. The problem rows list each problem. **Files** shows where the files are, with **Open folder**. **Steps** lists the steps with their times in milliseconds. **Build > Problems** (Ctrl+Shift+B), the state chip, or the **Problems** button in the status bar opens the tab.
- Each problem has an amber icon, a sentence and the id of its object. A filled icon is an **error**: the object was left out or is incomplete. An outline icon is a **warning**: it was built, but check it. Click a problem to go to the plan, select that object and centre the plan on it.
- **Markers.** The plan shows an amber triangle at each problem, filled for an error and outlined for a warning. Point at one to read the sentence. Turn them off with **View > Build problems on plan**. The plan shows the markers of the floor you are working on.

What the problems mean:

| Problem | Kind | What it means and what to do |
|---|---|---|
| Opening does not fit | error | The opening reaches past its wall or its height. It was not cut. The sentence says by how much. Move or resize it. |
| Room is not closed | error | The room's walls do not close, so it has no floor or ceiling. Close the gap or redraw the room. |
| Missing asset | error | The item's asset is not in the library. The item was left out. Put the asset back, or swap it. |
| Asset is broken | error | The library has the asset, but it is marked broken or its model file is gone. The item was left out. Import the asset again or swap it. |
| No library | error | No library folder is set, so every item was left out. Set one in the setup check. When the plan has no items and only uses materials, it is a warning and every surface gets the neutral look. |
| Could not cut | error | The opening could not be cut cleanly, so the wall was left uncut there. Try moving the opening a little. |
| Could not fit the door or window | warning | The opening is cut but empty, for example because it is too small for a frame. Make it larger. |
| Could not load the asset | error | The asset's model could not be loaded, so the item was left out. Press Retry render on the asset. |
| Could not round the edges | warning | The wall edges stay sharp. The building is otherwise fine. |
| Stair problems | warning or error | See "Stair problems" under Stairs. |
| A hip roof needs a section without holes or inward corners | warning | A hip roof was asked for on a section that is not convex or has a hole, so it was built as a gable. Pick another type or reshape the walls. |
| The roof entry is not in any roof section | warning | A roof entry's point lies in no roof section, or in a section another entry already governs. It has no effect. |
| Unknown roof type | warning | The plan names a roof type this copy of Plynth does not have, so the section is built flat. |
| Could not build a slab, stair or roof | error | The build could not make that part from its outline, so it is left out and the building is incomplete. The export is blocked until it is fixed. The rest of the building is built. Check the walls round it. |
| Could not write the preview parts | warning | The 3D view loads the whole building file instead, so Show roofs and Cut at the shown floor do nothing until the next good build. |
| Furniture warnings | warning | Not in any room, overlaps a wall and the others in "Furniture warnings" are shown here too. |
| Missing material | warning | A wall, room or project default names a material that is not in the library. The surface got the neutral look. Import the material again or pick another. For a project default the problem has no object, so there is no marker. |
| Material is broken | warning | The library has the material but it is marked broken. The surface got the neutral look. Select the material in the Materials window to see why, and press Retry render. |
| Could not load a material map | warning | An image of a material would not open while building. The surface got the neutral look. |
A missing asset can show up as "Asset is broken" or "Missing asset" depending on how it went missing. If you removed or renamed the asset's folder by hand while the library still lists it, it is broken. If the library does not know the asset at all, it is missing.

Problems do not stop a build. Fix what you care about and press Build again.

## The 3D overlay on the plan

**View > 3D overlay on plan** (Alt+3) draws the top view of the built building over the plan image, so you can check that the walls sit on the walls of the drawing. It needs a build, and a scale when the plan has an image. It is drawn a little see-through, over the plan image and under the marks and handles, and it pans and zooms with the plan. It is redrawn after each build.

The plan view draws the same mitred corners as the build, so the overlay lines up with the plan's walls at corners and at T junctions.

## The live asset preview

The preview of an asset is now the real model, lit from the front right, as soon as its model file is ready. It appears in two places:

- **The furniture picker.** The hover preview panel shows the model for the asset you point at. It is shown from the front right and takes no mouse.
- **The Assets window.** The details of the selected asset show the model. Drag to orbit it and use the wheel to zoom.

The thumbnail shows first and stays when the asset has no 3D preview file, or when the model could not be drawn. Each asset gets that file, `asset.fbx`, when it is imported. After the update to this version, Plynth makes it once for every asset that lacks it, in the background. On a big library that means many short Blender runs, so give it a little time on the first start.

## If the 3D view stays empty

"Build the plan to see it in 3D" is normal before the first build. If you built and still see nothing:

- **Check the Problems tab.** A problem there may explain it. If the build failed, there is no model to show.
- **Press Ctrl+0** to fit the view. You may be looking at empty space.
- **The message "The 3D view cannot start."** means your graphics card or its driver cannot run the 3D view. Plynth needs a card that supports Direct3D 11. Update the graphics driver from the maker of your card (NVIDIA, AMD or Intel), restart Plynth, and open **Help > Setup check** to see the Graphics driver row. On a laptop with two graphics cards, open Windows Settings, System, Display, Graphics, add Plynth and choose High performance. A remote desktop session or a virtual machine without a graphics card often cannot run it.
- **The message "The 3D model could not be loaded."** means `building.glb` or a file in the `meshes` folder beside it is missing or damaged. Delete the project's `build` folder and press Build again.
- **If the Graphics driver row says Found and the message still appears,** the program files may be damaged. Install Plynth again.

While the Graphics driver row says Missing, the Build button opens the setup check instead of building. `plynth build` in a terminal does not need the 3D view and still works.

## Setup check and the library

Before you import models, Plynth needs Blender (building and exporting do not), the BlenderKit add-on signed in, a library folder and a projects folder. **Help > Setup check** shows what is ready and what is not, and it opens by itself on the first run. If Blender is missing, press **Get Blender for me** to download the official portable Blender from blender.org (checked against its checksum and kept in the Plynth folder), or install Blender yourself. Every item is explained in [Setting up Plynth](SETUP.md). The Graphics driver item is checked by the app when it starts, and it decides whether Build is allowed.

The **library** is one folder on your computer that holds your assets catalog. It is shared by all projects. Choose or create it in the setup check. **Catalog > Open library folder** opens it in Explorer.

When you pick a folder that is not a library yet, the setup check says why and asks "Make a new library in this folder?". **Yes** sets the folder up as a new library. **Cancel** leaves things as they were, so a wrong pick does no harm.

## Converting the library to GLB

The native engine, the 3D view and the Unreal send read library assets from a GLB file, so they never open Blender. Plynth makes that file once for each asset: `asset.glb`, with `asset-glb.json` and a `textures` folder, in the asset's own folder. Your `asset.blend` stays as it is.

- **Automatic.** An asset is converted the first time a build or send needs it. A `.fbx`, `.glb`, `.gltf` or `.obj` asset converts without Blender. A `.blend` or USD asset needs Blender once. Several are converted at the same time when the free memory allows it. An asset with 8K textures can need 10 GB or more, so it may run alone.
- **All at once.** Run `plynth library convert --all` to convert the whole library in one go, or `plynth library convert <asset>` for one. Assets that are already current are skipped. See "library convert" in the [Command line guide](CLI_GUIDE.md).
- **If it fails.** A native build with an unconverted `.blend` asset and no Blender says the asset was not converted. Install Blender (see the setup check), or convert the asset where Blender is found.
- **Lighter copies.** An asset with 500,000 triangles or more is heavy. `plynth assets lighter make <asset>` makes a copy with fewer triangles beside it, `asset-light.glb`, and `plynth assets lighter accept <asset>` uses that copy in builds, exports, sends and the 3D view. The original is never changed, and `plynth assets lighter original <asset>` goes back to it. Build again after either. See "assets lighter make" in the [Command line guide](CLI_GUIDE.md).

## Updates

Plynth installed with `PlynthSetup.exe` can update itself from the Releases page on GitHub. Nothing updates without you asking.

**Where the download comes from.** Every release is also copied to a fast mirror on Cloudflare. Plynth downloads the installer from the mirror first and from GitHub when the mirror fails. When a download is cut, it goes on from where it stopped instead of starting again. When a server sends nothing for 15 seconds, or starts very slowly, Plynth moves to the other one. Whatever server the installer comes from, its signature is checked before it runs, and a file that fails the check is deleted. When GitHub cannot be reached, the check asks the mirror for the newest release instead.

**The check at start.** Once each time Plynth starts, after the window shows, it asks GitHub whether a newer release exists. On the first run, and after an update, it waits until you close the setup check, so you can switch the check off there first. When a newer release is found, a notice appears under the title bar with the new version. **Update** starts the update, **Later** hides the notice until the next start. A check at start that fails says nothing.

**Switching it off.** Clear **Check for a newer Plynth when it starts** in the installer, or use **Help > Check for updates at start**, the Updates row of the setup check, or `plynth settings set --update-check false`. When it is off, Plynth sends nothing at start. You can still check by hand.

**Checking by hand.** **Help > Check for updates** says whether a newer release exists, or why the check failed. A release whose signature does not match is skipped, and the check names it.

**Updating.** **Help > Update Plynth**, or Update in the notice, opens a window with this version, the new version and, once known, the size of the download. While it downloads, the window shows how much has arrived, the speed and whether it comes from the Cloudflare mirror or GitHub. You can keep working while it downloads. Cancel stops it and nothing is installed. When the installer is downloaded and its signature verified, press **Install now**. Plynth asks about unsaved changes as it does when you close it, and Cancel there means nothing is installed. Then the installer starts, Plynth closes, and the installer shows its progress and opens Plynth again at Home. Your settings, libraries and projects are kept.

The update waits, and says why, while a build, export, send to Unreal, sync, import, material refresh or wall detection runs in the window, while a command line edit session is open on one of your projects, or while another Plynth window or command runs. Nothing is stopped for it. Finish or close what it names, then try again.

**What is checked.** Only a release signed with the key built into Plynth is offered, only a version higher than yours, and never a version lower than the highest one Plynth has seen before. A download that fails the signature check is never run. Versions below 1.0 are marked as an alpha.

**What is sent.** The check asks GitHub for the list of releases, then for the signature files of the versions newer than yours. Plynth sends no version, user, computer, install or project id, no path and no cookie or login. GitHub still sees your IP address, the time, and which signature files were asked for, which hints at how old your copy is. Your own proxy settings are used.

**A copy that was not installed.** A Plynth you built yourself, or one unpacked from the portable zip, never checks and never updates. **Help > Check for updates** and **Help > Update Plynth** say so, with a button that opens the Releases page only when you press it. To update it, build it again from the source or install Plynth with `PlynthSetup.exe`. `plynth update` answers `update_not_installed` in the same case.

`plynth update`, `plynth update --check` and `plynth update --status` do the same from the command line. See the [Command line guide](CLI_GUIDE.md).

## Background work, the task strip and closing

Long work does not freeze the window. Building, exporting, sending to Unreal, importing, the 3D preview, packing and unpacking a project, rescanning the library, measuring the inbox, the Blender check, saving the 3D picture and making variations all run in the background. You can keep working while they run, and the window keeps answering. Opening a project is the one exception: see "While a project opens" above.

**The task strip.** A thin strip above the status bar shows one row for each background task that has no place of its own. A row has the task's name, what it does now, a progress bar (a moving bar means the length is not known) and a **Cancel** button when the task can be stopped. Cancel leaves what was there before as it was. The strip hides itself when nothing runs. A large project's 3D preview loads in the same way, so a project of hundreds of objects opens with a loading note, and the plan and the panels stay usable.

**One progress line for every job.** Any job that takes more than about half a second shows a progress line in the place where its result will appear. The line says the current step in plain words, such as "Making collision", then "step 3 of 8" when the job knows it, a bar with the percent, the time so far and a **Cancel** button when the job can be stopped. When a job does not report steps, the line shows its stage name and a moving bar. Builds, exports, sends to Unreal, imports from Sources, library and material rescans, packing and unpacking, the update and Blender downloads, the setup check, Check build, variations and the 3D preview load all use it. Cancel leaves what was there before as it was.

**Progress stays small.** While a build or an export runs, only its progress line moves. The build and export panels refresh once when a step ends, so they stay quick.

**Closing while work runs.** If you close Plynth while a build, export, send or import runs, it asks first and names the work: "This work is still running: Build, Export." **Stop and close** stops the work cleanly, ends the Blender and Unreal jobs it started and closes the window. A stopped build or export keeps the files of the last good one. **Keep working** leaves the window open. The same names appear when **Update Plynth** refuses to start because work runs. Nothing is stopped for an update.

**The window keeps its size.** Plynth remembers the size and place of the main window, including whether it was maximized, and opens the same way next time. If the saved place is on a screen that is gone, the window opens at 80 percent of the screen you are on. The windows of the catalogs, the build report and the export page also remember their own size and place.

## If Plynth closes unexpectedly

If the app or the command line crashes, Plynth writes two files into the `crashes` folder of its settings folder, `%APPDATA%\Plynth\crashes`: a `.dmp` file (a minidump, a small record of what the program was doing) and a `.txt` file with the last 200 lines of the log. They are named `app-<date>-<time>` or `cli-<date>-<time>`. Plynth keeps the newest 10 crashes and deletes older ones.

**Nothing is sent anywhere.** The files stay on your PC. The next time you start the app, it says "Plynth closed unexpectedly", gives the date and the path of the crash file, and offers **Open crash folder** and **Report the problem**. Report opens the Plynth issue page in your browser. To report a crash, open a new issue there and attach the `.txt` file. Look at it first, as it can hold file paths. The message appears once for each crash. The command line prints the path of its crash file on standard error when it crashes.

If the settings folder is changed with the `PLYNTH_CONFIG_DIR` environment variable, the crashes folder is inside that folder.

## The assets catalog

The catalog is the list of 3D models you can use in your plans, such as chairs, tables and lamps. You bring your own model files. Plynth cleans each one up so they all behave the same way, draws a thumbnail, and keeps them in the library.

Open it with **Catalog > Assets catalog** (Ctrl+Shift+A), or click **Assets** in the tool rail. It opens in a window of its own. See "The app's windows". With no library set, the Assets window says "Choose a library folder" and has an **Open Settings** button.

### Finding assets

At the top of the Assets window:

- **Search assets.** Type part of a name, tag or category. The grid filters as you type, after a short pause. Typing `cha` finds "Chair" and "Armchair". Several words must all match. Accents are ignored.
- **Room.** "All rooms", or one kind of room. Only assets in categories that belong in that room are shown. A living room shows sofas and lamps, a bathroom shows baths and mirrors.
- **Category.** "All categories", "Uncategorized" (assets you have not sorted yet), or one category. After you pick a room, the list holds only that room's categories.

Under the controls, a count says how many assets match. Each tile shows the thumbnail, the name, and the size in metres as width x depth x height, for example `0.45 x 0.50 x 0.90 m`. An asset that has not been measured yet reads "not measured" instead of a size. It cannot be placed until you press **Retry render**, which measures it.

**Drag a tile onto the plan, or onto the wall view, to place the asset.** See "Placing furniture".

A tile can say something other than a picture:

- **Rendering** (grey): the thumbnail is being drawn.
- **Render failed** (amber): Blender could not draw the thumbnail. The model is fine and can still be used. Select it and press **Retry render**.
- **Broken** (amber): the asset's folder cannot be read. Select it to see why.

Plynth never shows a stand-in picture. A thumbnail is always a real picture of the model.

A small mark in the corner of a tile tells how heavy the model is. **Heavy, 14.1 M** (amber) means 500 000 triangles or more, here 14.1 million. **Lighter, 970 k** (green) means the asset uses its lighter copy, with 970 thousand triangles. Lighter models have no mark. See "Lighter copies of heavy assets".

### Importing

You can bring in models three ways.

1. **The Import button** (or **Catalog > Import asset...**, Ctrl+I). A file dialog opens. You can pick several files at once.
2. **Drag and drop.** Drop files, zips or folders on the Assets window. This is also the way to import a folder.
3. **The inbox folder.** Copy files into `Library\assets\inbox\`. Plynth notices within a few seconds and imports them, while it is running. If Plynth is closed, `plynth assets inbox` imports what is waiting. If an imported file cannot be moved out of the inbox, the status bar says so and Plynth leaves a `<name>.imported` note beside it so it is not imported a second time; delete both by hand.

Plynth reads `.blend`, `.fbx`, `.obj`, `.gltf`, `.glb` and USD (`.usd`, `.usda`, `.usdc`, `.usdz`) files, zips that hold one model, and folders that hold one model. A USD file is read with its own units and up axis. A zip with more than one model is refused, and the message lists them. Zips downloaded from Fab and items from BlenderKit have their own way in: see [Importing from stores](#importing-from-stores).

Each import joins a list under the grid. A row shows the name, what Blender is doing, a progress bar and a **Cancel** button. Imports run one after another. When one finishes, the new asset is selected, and the status bar says "Imported Chair. Pick its categories." Tick its categories so it shows up in the right rooms.

If an import fails, its row stays in the list with the reason. **Show log** opens the folder with Blender's log when there is one, and **Dismiss** removes the row. Nothing is left in the library after a failed import.

**What happens to the original.** Files and folders you pick are never touched. A zip that was imported goes to the Windows Recycle Bin, so you can get it back, unless you turned on "keep imported zips" (`plynth settings set --keep-zips true`). Files in the inbox leave it once they are handled: imported ones move to `inbox\done`, failed ones move to `inbox\failed` with a text file that says why.

### What the cleanup does to a model

Models from different places differ in size, orientation and where their middle is. So Blender cleans each model the same way before it is saved in the library:

- **Metres.** Sizes are in metres. If a file used other units, Plynth warns you (see below) and you can import again with a scale.
- **The pivot is at the bottom centre.** The point a model is placed by is the middle of its footprint, on the floor. A chair then stands on the floor where you put it.
- **The front faces -Y.** That is Blender's front view. Plynth cannot see which side of a model is its front, so it assumes the file's front. If a model faces the wrong way in its thumbnail, import it again with `plynth assets import <file> --rotate 90` (or 180 or 270).
- **Lamps hang by the right face.** Store models keep the orientation of their file, so a pendant can arrive with its ceiling rose at the bottom, or a wall light with its back plate facing the room. Plynth looks for the face each lamp is fixed by: the plate or canopy at the end of the cable or stem of a ceiling lamp (also when it hangs by several cables), the plate on a short arm or the largest flat face of a wall lamp that does not glow, the wide base of a floor or table lamp. When the name or the store's category says how the lamp is fixed and Plynth is sure, it turns the model so that face is up (ceiling), at the back (wall) or down (standing). When it is not sure, nothing is turned: the import row shows the thumbnail next to a picture of the proposed turn with a **Turn it** button, and on the command line `plynth assets mount <id> --apply` does the same. A lamp's light turns with it. A ceiling or wall item whose asset hangs by another face, as far as Plynth is sure, shows the warning "fixed by its ..." in its properties.
- **Transforms are applied.** Every object has its scale and rotation baked in, so nothing is hidden.
- **One collection, tidy names.** All objects sit in one collection named after the asset id, named in order, such as `chair_01`, `chair_02`.
- **Cameras, lights and empties are removed.** Objects that hang from them stay where they were.
- **Engine helpers are left out.** A file made for a game engine often holds lower levels of detail on top of the model (`Chair_LOD1`, `Chair_LOD2`) and collision shapes around it (`UCX_Chair`). Only the finest level is kept, and Plynth makes its own lower levels for every export. Collision shapes never show as part of the model. Convex ones (`UCX_`, and the box, sphere and capsule shapes `UBX_`, `USP_` and `UCP_`) are kept as the model's own collision, so the shapes its author made stop the player in the engine in place of the one hull Plynth would make. When a shape cannot be used (a `UCX_` mesh that is open or not convex, or a hollow triangle shape), all of them are left out and Plynth makes the collision. A warning says what was left out and what was kept.
- **One UV map for the pictures.** When a material's pictures use a second UV map, or were drawn over the model's surface, that layout is moved into the first UV map on the faces of that material, because game engines read the first UV map. What the first UV map held there is kept in a UV map named `PlynthSource`.
- **Textures are copied.** Every picture a model uses is copied into the asset's own `textures` folder and linked by a relative path, so the asset folder is complete on its own. Pictures packed inside a `.blend` are unpacked there. A texture that cannot be found stops the import (see "Missing images" below).
- **Every channel is kept.** Besides base color, normal, roughness, metallic, opacity and occlusion, the model's glow, height, specular, glass (transmission), subsurface, sheen and clear coat are kept as maps, at the size of the source, whether the model came from BlenderKit, Fab or Megascans, glTF, FBX, OBJ or a `.blend`. A TV keeps its glowing screen. A channel is only kept when the source sets it to something other than the plain default.
- **Normal maps are OpenGL.** A DirectX normal map has its green channel flipped while it is copied, so every asset in the library uses the same kind. See "Normal maps" under "Import options and Front and top".
- **Every piece has a material.** A piece that had none gets a material called `Default`, the plain grey surface Blender itself would show. It looks as it did in the source.

**License and author from the model's own files.** Many models carry their own credit. Plynth reads the `asset` block of a glTF or GLB (the title, author, license and address a site such as Sketchfab writes there), a `license.txt`, `LICENSE` or `README` in a zip or in a folder you import as a folder, and the custom data of a USD file. What it finds is kept word for word and shown under the warnings in the asset's details. The author is filled in when it was empty. The license is filled in only when the text names exactly a license of the catalog: CC0, CC BY 4.0 (Sketchfab's "CC Attribution") or a royalty free store license. Any other license, such as CC BY-NC or CC BY-SA, stays "Unknown" with its text kept, so you can read it and pick the license yourself. A license or author you set always wins. A single file is never matched with a license file that happens to lie beside it.

Your original file is not changed. The cleaned model is saved as `asset.blend` in `Library\assets\items\<id>\`, with `asset.fbx` for the live preview, `thumb.png` and an `info.json` that holds the name, categories, tags and license.

### Missing images

When a model uses a picture that cannot be found, Plynth does not guess. The import stops, nothing is added to the library, and the row in the import list names every missing picture. Find the files, put them beside the model and import again.

If you want the model anyway, press **Import anyway** on the row (or in the box that says which images are missing). The missing picture's channel gets a plain neutral value, a mid grey base color for example, and the asset's details show a warning that names the picture and the material. A model is never left with pink surfaces. The same goes for refreshing a thumbnail. On the command line the flag is `--allow-missing-images`. A stopped import from the inbox folder has the button too: it imports the file again from `inbox\failed`, with neutral values for the missing pictures. Turning an asset upright and refreshing a thumbnail take the same choice.

### The look check and Compare

After the cleanup, Blender renders the model twice, with its original materials and with the ones Plynth rebuilt, from the same side and in the same light. If they look clearly different, the asset gets the warning "The look of the asset changed" with the names of the materials that differ. A **Compare** button then appears in the asset's details. It opens a picture with the original on the left and the imported model on the right, so you can judge it yourself. A model whose look matches has no picture. Anything Plynth cannot carry exactly, for example a thin film or a volume, gets its own warning that names the material. The model is still imported.

### Import options and Front and top

A model that lies on its back or its side, such as one made with Y up, can be turned while it is imported, or later.

**Options on every import.** The Import button and drag and drop open a small **Import options** window before anything is queued. It starts from the options you used last in this session. The Fab zip window has the same options for each zip, and `plynth assets import` has them as `--rotate-x`, `--rotate-y`, `--bake-size`, `--no-surface-bake` and `--normal`. Files that arrive in the inbox folder are imported with the default options. The options are:

- **Turn X** and **Turn Y.** 0, 90, 180 or 270 degrees. The model is turned about X first, then about Y, before it is cleaned. A model lying on its back usually needs Turn X at 90. When a model comes in as a flat panel with its thin side up, as a picture lying on its back does, the import adds the warning "maybe lying" with the turn to use; it changes nothing by itself, since a rug lies flat on purpose. The usual turn about Z (`--rotate`) still comes last.
- **Bake size.** The pixels across a texture that Plynth makes by baking a material, from 256 to 4096. The default is 1024. Larger is sharper and slower.
- **Bake over the model's surface.** On by default. A material whose nodes use object or generated coordinates, such as a procedural brick, is baked over the model itself, so the maps look as the material did on the model. Off, it is baked over a flat square and the asset keeps the warning "material approximated". A material that depends on the view, such as a Fresnel mix, is still approximated. Vertex colours are drawn into the maps this way too: a model that multiplies its base color by its vertex colours (a glTF with `COLOR_0`, a low poly model that keeps all its color there) gets them in its base color map. With the option off the material is approximated and the warning says that the colour layers were not drawn. Plain white vertex colours change nothing and need no surface bake. Besides being drawn into the maps, the colour layers stay on the asset's mesh, in `asset.blend`, in `building.blend` and in the plain FBX of an export. The glTF (`.glb`) export leaves them out because the colours are already in the base color map and a viewer would multiply them in twice. In the Unreal Engine file the layers come after the ones Plynth writes (`Plynth_Weathering`, `Plynth_Shape`), and are left out when any mesh carries one of those, because Unreal reads only the first colour layer of a file.
- **Normal maps.** Automatic, OpenGL or DirectX. A normal map comes in one of two kinds, and a model made for Unreal often has the DirectX kind, which makes bumps look pushed in. **DirectX** flips the green channel of every normal map of the model. **OpenGL** leaves them alone. **Automatic** goes by the file names: a picture named with `dx` or `directx` is flipped, one with `gl` or `opengl` is not. When a name says nothing, the material's height map decides if it has one. Otherwise the map is taken as OpenGL, and an FBX, OBJ, `.blend` or zip gets one warning that says so. A glTF or USD model gets no warning, because those are always OpenGL. If the bumps of an imported model look pushed in, import it again with DirectX.

**Front and top, for an asset already in the library.** Select the asset in the Assets window and press **Front and top**, at any time after the import. The window shows the model and a box with its six sides named as the model is stored now. Pick **Front is**, the side that must face forward, and **Top is**, the side that must point up. The top must be at a right angle to the front, so the sides that do not fit are greyed out. The box marks your front in blue with an arrow and your top in amber, and the window says what turn that makes and the new size. Press **Apply**. The turn joins the import queue: Blender cleans the model again from its own `asset.blend` and the size, the live 3D model, the `asset.glb` file and the thumbnail are made again once. The name, categories, tags, license and source stay. Every project that uses the asset shows it the new way on its next build. Nothing here belongs to one asset or one project. What stays per project is each item's own turn, tilt and size in the inspector, so the same lamp can hang on a ceiling in one project and sit on a wall in another. On the command line the same is `plynth assets orient <id> --front <side> --top <side>`.

**Update sizes.** Items already placed keep their old size when the asset is turned. When the job ends and the open project uses the asset, Plynth asks "Update the size of the 3 placed items?". **Update sizes** gives every placed item of that asset the new size. It is one step in Undo. **Not now** leaves the items as they are, and you can update one from its properties later.

### Warnings

Problems with a model never stop an import. They show in amber under the asset's details and in the `warnings` list of the command line:

- **Very high triangle count.** More than 500 000 triangles. Large models slow everything down. You can change the limit with `plynth settings set --triangle-warning`. A lighter copy helps, see "Lighter copies of heavy assets".
- **Suspicious size.** The largest side is above 30 m or below 0.02 m, which usually means the file used other units. Import again with `--scale` (for example `--scale 0.01` for a model drawn in centimetres).
- **Missing texture.** A picture the model asked for was not found, so that part has a plain color.
- **Removed objects.** Cameras, lights or empties were left out.
- **3D preview file failed.** `asset.fbx`, the file the live 3D preview of the asset uses, could not be written. The asset still works in plans and in builds, and its thumbnail is shown instead of the live model.

### Lighter copies of heavy assets

Some store models have millions of triangles, far more than their shape needs. Plynth can make a lighter copy of such an asset, and you decide by eye if it is good enough. **The original always stays in the library, and nothing changes until you accept the copy.**

Select the asset in the Assets window and press **Optimize**. The window shows the original on the left and the lighter copy on the right, with the number of triangles and the file size of each. Orbit, pan or zoom one model and the other moves with it. **Wireframe** shows the edges of the triangles on both.

1. **Set the detail.** The number beside the **Detail** slider is how far the surface may move: 0.15 mm to start with, 0.05 mm at the right end, 2 mm at the left end. The limits for the shading and for the textures move with it. More detail means more triangles.
2. **Press Make.** A very heavy model can take some minutes. You can go on working, and **Cancel** stops it and leaves the asset as it was. When it ends, the window shows the copy and the largest difference measured between the two surfaces. Move the slider and press **Make again** as often as you like.
3. **Choose.** **Use lighter copy** makes builds, exports, sends to a game engine and the 3D view use the copy. **Keep original** closes the window and changes nothing. The copy is kept, so you can come back to it.

Materials and textures are the same in both. The choice belongs to the asset, so it counts in every project that uses it, from the next build on. When the open project has the asset, Plynth asks if it should build again now, because the 3D view shows the last build.

**Going back.** Press **Optimize** again and then **Go back to original**. If you make the copy again while it is in use, the original is used until you accept the new copy. When the original itself changes, for example after **Front and top**, the old copy no longer fits it: the original is used again and the window asks you to make a new copy.

**When the view is reduced.** A model with more than 20 million triangles is too heavy to turn smoothly, so the window shows a reduced display version of it and says so under the picture, with the number of triangles you see. Fine detail can then look rougher than it is. The triangle counts and file sizes above the pictures are always those of the real files.

### Thumbnails

A thumbnail is a 512 pixel render made by Blender with its Eevee engine: the model seen from the front right and a little above, on a dark background, with soft lights. It is drawn once, when the model is imported. Next to it, the import makes `asset.fbx`, the file the live 3D preview uses.

If it fails, the tile says "Render failed". Select the asset and press **Retry render** in its details. This also measures the model again. **Retry render** is also what to use after you change `asset.blend` in Blender yourself.

### Details, and editing an asset

Click a tile to see the asset's details under the grid: the live 3D model (drag to orbit it, wheel to zoom; see "The live asset preview"), or its thumbnail when there is no model to show, the name, the id and size in metres, the triangle count, where it came from, the warnings, and under them what the model's own files said about its title, author and license, when they said anything. Every edit is saved at once.

- **Name.** Type a new name and press Enter.
- **License.** Pick one from the list: Unknown, CC0, CC BY 4.0, Royalty free, Personal use only or Own work. Plynth does not check it, so set it from the terms you got the model under.
- **Categories.** Tick each category the asset belongs to. This decides which rooms show it.
- **Tags.** Words that help search, separated by commas. Lower case letters, digits, `_` and `-`.

Buttons at the bottom of the details:

- **Retry render**: measure the asset again and draw a new thumbnail.
- **Open folder**: open the asset's folder in Explorer.
- **Remove**: delete the asset and its folder from the library. Plynth asks first. This cannot be undone.

Catalog edits are not plan changes, so Undo does not undo them.

### Rescan

**Catalog > Rescan library**, or the **Rescan** button, reads the library folder again and updates the index. Use it after you add, remove or change asset folders by hand. Plynth also watches the library while it runs and rescans by itself a couple of seconds after the folders change.

A rescan:

- adds folders that are new and drops rows whose folder is gone;
- makes an `info.json` for a folder that has only an `asset.blend`, as an uncategorized asset;
- measures and redraws again any asset whose `asset.blend` changed;
- lists folders it cannot read as Broken, and still loads the rest.

The files in `items` are the real catalog. If the index is lost, a rescan builds it again.

### Room types and categories

**Catalog > Room types and categories...** opens a window where you shape the lists.

- **Room types** (left): Add, Rename, Remove, and Up and Down to change the order the room picker shows. Select one and tick the categories that belong in it, on the right of the window.
- **Categories**: Add, Rename and Remove.

Changes are saved as you make them. A new room type shows up in the room picker of the inspector at once, so you can give it to a room in your plan.

Removing a category takes it off every asset that has it. Removing a room type leaves plans that use it alone: they keep its id and show the id as the label. There are nine room types and 24 categories to start with, and you can change all of them. Room types and categories live in the library's index, so they are shared by all projects.

## The materials catalog

The second catalog of the library holds materials: the paint, brick, wood, tile, metal and glass that walls, floors and doors are made of. You bring your own texture images or Blender materials. Plynth turns each one into the same set of image maps, draws a thumbnail, and keeps it in the library.

Open it with **Catalog > Materials catalog** (Ctrl+Shift+M), or click **Materials** in the tool rail. It opens in a window of its own. With no library set, the window says "Choose a library folder" and has an **Open Settings** button. With a library and no materials, it says "No materials yet." and has an **Add the sample materials** button. That button imports the fourteen samples that come with Plynth: `white_paint`, `light_render`, `red_brick`, `stone_cladding`, `timber_cladding`, `wood_soffit`, `oak_planks`, `grey_tile`, `painted_wood`, `brushed_steel`, `clear_glass`, `roof_tiles`, `concrete` and `grass`. New projects use them as their default materials, so add them before your first build. The same action is in **Catalog > Add the sample materials**. Running it twice does nothing the second time.

### Finding materials

- **Search materials.** Type part of a name, tag or group. The grid filters as you type. Several words must all match.
- **Group.** "All groups", "Uncategorized", or one group. The built-in groups are floor, wall, ceiling, exterior, trim, door, glass and metal. **Add group**, **Rename** and **Remove** change the list. The eight built-in groups cannot be renamed or removed (the tooltip says "Built-in groups cannot be renamed or removed."). Your own groups can, and a material can still be moved between groups. Removing a group takes it off every material that has it. The materials stay.

A count under the controls says how many materials match. Each tile shows the thumbnail and the name.

### Material classes

Every material has a class that says what it is made of: metal, wood, stone, brick, concrete, plaster, ceramic, glass, fabric, plastic, ground, light or other. A group says where a material goes, a class says what it is. Engine links use the class to tell what a material is made of. In the Materials window, pick the class in the **Class** list of the details, and use the class list under the group filter to show one class. In the import screen, **Class** starts on Guess, which takes the class from material.json, else from the name, tags and groups. Materials made before classes existed get a guessed class until you change it.

### The thumbnail

A thumbnail is a 512 pixel render from Blender: a sphere 1 m across on the left and a flat tile 1 m square on the right, lit like an asset thumbnail. The texture is drawn at its real world size. A brick material shows small bricks on the sphere, and a plank floor shows boards that are wide on the tile. A material that is see-through, such as glass, is drawn over a checkered background so you can see it. A tile can say **Rendering**, **Render failed** (select it and press **Retry render**) or **Broken**.

### Details, and editing a material

Click a tile to see its details under the grid. Every edit is saved at once.

- **Name.** Type a new name and press Enter. The id under it, such as `red_brick`, does not change. The plan and the command line use the id.
- **Tile size.** How far one repeat of the picture reaches in the real world, width along the wall or floor and height up the wall, in metres, for example `1.20 x 0.60 m`. See "Tile size" below. A new size makes Plynth render the thumbnail again.
- **Texture size**, for example `2048 x 2048 px`, the pixel size of the base color image. It is only shown.
- **Maps.** The images the material is made of, and how each was made: `from oak_col.jpg` (an image of the source), `value 0.85` (a single number from the source, saved as a tiny image), `baked` (made from a Blender material, see "Materials from a .blend file") or `none`.
- **License**, **Groups** and **Tags**, as for assets. The source line says where the material came from.

Buttons: **Retry render** cleans the maps again and draws a new thumbnail. Use it when a render failed, or after you changed an image in the material's folder. **Open folder** shows the folder in Explorer. **Remove** deletes the material and its folder after asking. Plans that use it keep its id and show it as missing. Catalog edits are not plan changes, so Undo does not undo them.

### The maps

Every material in the library has the same images, whatever it came from:

| Map | When | What it holds |
|---|---|---|
| Base color | always | The color. Saved as color data (sRGB). |
| Normal | always | The little bumps. Saved as plain data, in the OpenGL convention. |
| Roughness | always | How rough or shiny. Plain data, grey. |
| Metallic | always | How metal. Plain data, grey. |
| Opacity | only when see-through | How solid. Plain data, grey. |
| Occlusion | only when the source had one | Soft shadow in creases. Plain data, grey. |

Color data is shown as your eyes expect it. Plain data is numbers that only mean something to the lighting, so Plynth never changes the brightness of those images. A material that had only a number for roughness or metal, such as roughness 0.6, gets a tiny 4 pixel image with that value. Metal and see-through are always images. That is on purpose: the preview file cannot carry them as numbers, and game engines are more dependable with images.

### Tile size

One image covers one tile. The tile size says how big that tile is in the real world. If one brick image covers 1.2 m of real wall across and 0.6 m up, its tile size is `1.20 x 0.60 m`. The build lays the picture on a wall so that every 1.2 m along the wall is one repeat. A bigger tile size makes the texture look bigger. If the size is not given, Plynth takes it from `material.json`, and otherwise uses 1 m by 1 m. Tile sizes go from 0.01 m to 100 m.

### Rescan

**Catalog > Rescan materials**, or the **Rescan** button, reads the library's `materials` folder again and updates the index. Use it after you add, remove or change material folders by hand. It runs no Blender. Rescan also draws the thumbnails again for the materials that need it, so a folder you filled by hand shows its pictures when the rescan ends. A folder that has images and no `info.json` is listed as needing a refresh ("Not cleaned yet."), and so is one whose image changed. A material whose map file was deleted is Broken. Use **Retry render** on a material that needs a refresh. Plynth also watches the library while it runs and rescans by itself a couple of seconds after the folders change.

## Importing materials

There are three ways in.

1. **The Import materials window.** Press **Import** in the Materials window, or use **Catalog > Import materials...**. Add folders (**Add folder...**) and files (**Add files...**), or drop them on the window. Fill in what you want, then press **Import**.
2. **Drag and drop** on the Materials window.
3. **The inbox folder.** Copy folders, zips, images or `.blend` files into `Library\materials\inbox\`. Plynth notices within a few seconds and imports them while it runs. Imported entries move to `inbox\done`, failed ones to `inbox\failed` with a text file that says why. If Plynth is closed, `plynth materials inbox` imports what is waiting. If an imported entry cannot be moved out of the inbox, the status bar says so and Plynth leaves a `<name>.imported` note beside it so it is not imported a second time.

Imports run one after another in a list under the grid, with progress and **Cancel**, as asset imports do. When an import finishes, Plynth shows the new material's thumbnail. If you ticked no group, it asks for one.

The Import materials window has these fields. Only the sources are needed.

- **Name** (one source only), **Groups**, **Tags** and **License**.
- **Set the tile size**, with a width and a height in metres. Off takes it from `material.json`, or 1 m.
- **Normal map type.** "Automatic (from the file name)", "OpenGL" or "DirectX (flips green)".
- **Material name inside a .blend file.** Needed when the file holds several materials.
- **Bake size for .blend materials.** 256 to 4096 pixels, 1024 by default.
- **Image files per channel** (one source only): Base color, Normal, Roughness, Metallic, Opacity and Occlusion, each with **Browse...**. "Leave empty to match by file name."

### Texture sets

A texture set is the pictures that make one material. Plynth reads a **folder**, a **zip file**, or one **image file** (`.png`, `.jpg`, `.jpeg`, `.tga`, `.tif`, `.tiff`, `.bmp`, `.exr`, `.hdr`, `.webp` or `.dds`). The folder dialog of the material import offers the same endings. A KTX2 picture (`.ktx2`) cannot be read by Blender: if a map has no other picture the import stops and names the file and its format, and says to convert it to PNG or EXR; a KTX2 file beside a readable picture of the same map is left out with a warning. A folder may hold the pictures one folder down. A single image becomes the base color of a material.

Plynth matches pictures to maps by their names. It splits a name at `_`, `-`, spaces, dots and where a lower case letter meets a capital, so `NormalDX` becomes `normal` and `dx`. The last word it knows decides:

| Map | Words it knows |
|---|---|
| Base color | basecolor, albedo, diffuse, diff, color, colour, col, base |
| Normal | normal, nor, nrm, norm |
| Roughness | roughness, rough, rgh |
| Glossiness (turned into roughness) | gloss, glossiness |
| Metallic | metallic, metalness, metal, mtl |
| Opacity | opacity, alpha, mask |
| Occlusion | ao, ambientocclusion, occlusion, ambient |
| Packed (split into occlusion, roughness and metallic) | arm, orm |
| Glow (emission) | emission, emissive, emit, glow |
| Height | height, displacement, disp, bump |
| Specular | specular, spec (with `tint`: specular tint) |
| Glass (transmission) | transmission |
| Subsurface | subsurface, sss (with `radius`: subsurface radius) |
| Sheen | sheen (with `tint` or `roughness`: those maps) |
| Clear coat | coat, clearcoat (with `roughness` or `normal`: those maps) |
| Ignored | preview, thumb, thumbnail |

`brick_nor_gl.png`, `oak_Roughness.png` and `wood_painted_rgh.png` all match. Glow, height, specular, glass, subsurface, sheen and clear coat images are kept as maps too, and the build and the engine links use them. A normal map named with `dx` or `directx` is DirectX and gets its green channel flipped. One with `gl` or `opengl` is OpenGL. With neither word Plynth compares the map with the height map of the set, which shows the convention, and says so when it flips a DirectX map. With no height map either it is taken as OpenGL and the import says so (`normal_convention`); bumps that look inverted mean it was DirectX: import again with "DirectX" or `--normal directx`. Packed maps are read by their name: `ORM`, `ARM`, `MRA`, `RMA`, `MRAO`, `RMO`, `AORM`, `ORD`, `ORDp` and `ORMH`, a paint tool's `OcclusionRoughnessMetallic`, glTF's `metallicRoughness` (roughness in green, metallic in blue) and Unity's `MetallicSmoothness` and `MaskMap`, whose smoothness in the alpha becomes the roughness. Channel words standing apart can name a packed map too, such as `rock_ao_rough_metal.png`, `Rock_AO_Roughness_Metallic.png` or `rock_metallic_roughness_ao.png`: three or four channel words in a row in a known order (occlusion, roughness, metallic; metallic, roughness, occlusion; roughness, metallic, occlusion; occlusion, roughness, height; each with an optional height after it). Because a name like `Rough_Metal_AO.png` can also be three names of one grey map, Plynth looks at the picture: red, green and blue that differ clearly make a packed map, a grey picture is the one map its last word names. Either way an `ambiguous_map` warning says how the name was read. Two words such as `Rusty_Metal_Roughness.png` or `Rock_Metallic_Roughness.png` are never read as packed. A material needs a base color, as an image or as a color in `material.json`, or the import fails with "no base color".

Plynth warns, and still imports, when:

- **Several images fit one map.** It uses the largest and says which (`ambiguous_map`).
- **An image matched no map** and was not used (`unused_image`).
- **Maps are different sizes** (`map_size_mismatch`).
- **The base color may show seams** where it repeats, because its left and right edges, or top and bottom edges, differ a lot (`visible_seams`).
- **The base color is low resolution**: under 256 pixels for each metre of the tile (`low_resolution`).

The warnings show under the material's details.

### Fixing a wrong match

If a name is odd and Plynth picks the wrong picture, name the picture yourself. Use the **Image files per channel** fields of the Import materials window, or `--map base_color=wood.jpg` on the command line. A picture you name beats the file names. You can also give a single number for roughness, metallic, opacity or occlusion (`--value metallic=1`).

### material.json

An optional file named `material.json` in the folder (or at the top of the zip) tells Plynth what the set is, so you do not have to type it each time. Every field is optional:

```json
{
  "format": "plynth-material-source",
  "version": 1,
  "id": "red_brick",
  "name": "Red brick",
  "groups": ["wall", "exterior"],
  "tags": ["brick", "red"],
  "license": "own_work",
  "tile_size": { "width": 1.2, "height": 0.6 },
  "maps": { "normal": "brick_nor_gl.png" },
  "values": { "roughness": 0.8 },
  "base_color_value": [0.55, 0.2, 0.15],
  "normal": "auto"
}
```

What you type in the Import materials window wins over the file, and the file wins over the file names. A folder that holds only a `material.json` with `values` or a `base_color_value`, and no images, imports too. That is how the sample `clear_glass` is made. The sample materials all use this file, so they keep their ids and the project defaults can name them. An `id` that is already taken gets `_2` added.

### Materials from a .blend file

A `.blend` file with one material imports as a material. If it holds several, the import fails and lists them, and you pick one in "Material name inside a .blend file". The file itself is never changed.

Plynth turns the material into the same image maps as any other. Blender's own baking needs the Cycles renderer, and Plynth never uses Cycles, so it works in three ways, one map at a time:

- **An image wired straight in** is copied. The map says `from`, with the image's name.
- **A plain number** (an unconnected value) becomes a small constant image.
- **Anything else**, such as a noise texture or a color mixed from several nodes, is drawn with Eevee. Plynth lays a flat tile of the material's tile size under a camera that looks straight down, shows just that map, and saves the picture at the bake size. The map says `baked`.

Two limits come with that. A procedural pattern that does not repeat over one tile shows a seam where tiles meet, and Plynth warns `visible_seams`. A material that depends on the object's own coordinates, or on the world, can look different on the flat tile than on the original object. If that matters, import the material as images instead.

### Add to materials catalog, from an asset

An asset keeps its own materials. To also use one as a surface, open the asset in the Assets window. Its **Materials** list has a button **Add to materials catalog** for each material. It makes a new catalog material from the asset's `asset.blend`. The asset is not changed.

## Importing from stores

Plynth can bring in models and materials from BlenderKit and from zips you download from Fab. Both are for your own use. Plynth never downloads from Fab and never bundles store items, so each person downloads their own copy.

### The Sources window

Open it with **Catalog > Sources and integrations** (Ctrl+Shift+I) or **Sources** in the tool rail. **Catalog > Import from BlenderKit...** opens it with the cursor in the address box, and **Catalog > Import Fab zips...** goes straight to picking zips. It has one card for each place assets and materials come from: **Own files**, **BlenderKit** and **Fab**. A card shows:

- the name, a state (**Ready**, **Needs setup**, **Not checked** or **Checking...**) and a sentence on what it needs;
- a reminder, when there is one. BlenderKit shows "Downloads run Blender with your own settings and enabled add-ons.";
- buttons to import, and the options you can change, saved with the library;
- a link to the official website.

**Where imports from the Sources window show.** An import you start on a card shows on that card, under its import buttons: a row with the name, what Blender is doing, a progress bar and **Cancel**. If it fails, the row stays with the reason, **Show log** and **Dismiss**, and a Fab pack row offers **Pick the model...**. A sentence in amber under the buttons says why an import did not start, for example "Paste an address first.". When an import ends, the card says "Added Chair to Assets." (or "Added Oak planks to Materials.") with **Show in Assets** (or **Show in Materials**), which opens that window with the new item selected. When the item has no category or group yet, the line asks you to pick one there. The Assets and Materials windows do not open by themselves and do not list these imports; the new item simply appears in them. **Own files** works the same way for models. **Import material...** on the Own files card opens the Import materials window, where that import shows.

The first time you open the tab, and when you press **Check again** on the BlenderKit card, Plynth runs the setup check. It starts Blender once with a clean start, runs none of your add-ons and reads your saved Blender preferences only as data (see [Setting up Plynth](SETUP.md)). A card with nothing to check is always Ready. Options are saved as soon as you change them, in the library, and apply to every later import from that card. They need an open library. Every option the command line has is on the card, and the same options are saved by `plynth library integration set` (see the [command line guide](CLI_GUIDE.md)). An option saved with a value the card does not list is shown as it is, and it stays until you pick another.

### Importing from BlenderKit

You need your own BlenderKit account and the BlenderKit add-on, installed, enabled and signed in inside Blender. Plynth never installs it, never signs in for you and never shows, logs or copies your key. [Setting up Plynth](SETUP.md) shows how.

1. Copy the item in one of these forms:
   - the address of the item's gallery page in the browser, `https://www.blendkit.com/asset-gallery-detail/<id>/`. This is the most reliable form. Addresses on www.blendkit.com (BlenderKit's site) and on its old site www.blenderkit.com both work.
   - the text BlenderKit copies inside Blender when you copy the item's asset ID, such as `asset_base_id:<id> asset_type:model`.
   - the id alone, five groups of 8, 4, 4, 4 and 12 digits and letters a to f, such as `0c1d4a2e-1111-2222-3333-444455556666`.

   A Get link, such as `https://www.blendkit.com/get-blendkit/<id>/`, does not work: it holds the id of one version of the item, which Plynth cannot look up. The card says so as soon as you paste it.
   If BlenderKit finds no item with the id, the import says so. Copy the gallery page address and try again.
2. On the BlenderKit card, paste it into the address box. If the text is none of these, the card says why, and the buttons stay off.
3. Press **Import as asset** for a model or **Import as material** for a material.

The import shows on the BlenderKit card, under the import buttons, as described in "Where imports from the Sources window show". The row shows the steps: checking the add-on, downloading and copying. A big item can take a few minutes. Plynth waits up to 10 minutes by default. The card's wait option raises that, from 60 to 3600 seconds, as `wait_seconds` does from the command line (see the [command line guide](CLI_GUIDE.md)). The **Texture resolution** option says which size of textures to ask for, 2k by default.

**What runs.** Plynth starts Blender in the background, with no window, and the BlenderKit add-on downloads the item. There is no option to show a Blender window. This download runs Blender with **your own settings and the add-ons you have enabled**, because BlenderKit needs your add-on and your sign in. Other Blender jobs in Plynth use a clean start, but this one cannot. After the download, Blender cleans the model the same way as for your own files, with a clean start.

**BlenderKit's helper.** While the download runs, the BlenderKit add-on starts its helper program. During a download from Plynth the helper may show no tray icon. To stop the download, press **Cancel** on the row in Plynth. The helper ends with the download.

**What ends up where.** The files go into the library like any other asset or material. The name and license come from BlenderKit, and the item remembers its address. The author is not saved yet. Every download goes into Plynth's own fetch folder, never into the add-on's own download folder, and Plynth never changes or removes anything there.

If it fails, the row says why, and **Show log** opens the log. These are the usual reasons:

- **The add-on is not installed or not enabled.** Install or enable it in Blender (Preferences, Add-ons).
- **You are not signed in.** Open Blender, go to Preferences, Add-ons, BlenderKit and log in. If BlenderKit's saved settings file is damaged, Plynth leaves it exactly as it is, adds "The saved BlenderKit settings file could not be read and was left as it is." to the message, and you sign in again inside Blender.
- **Wrong tab.** A model pasted as a material, or a material pasted as a model, is refused with a sentence that names the right tab. Nothing is added. Other kinds of items, such as HDRs, cannot be imported.
- **Nothing arrived in time.** Try again, raise the wait on the card, or check the item in BlenderKit inside Blender.

### Importing Fab zips

Fab items download as a zip from fab.com in your browser. Plynth never goes to Fab for you. A zip often holds one model in several formats and qualities, with textures at several sizes. Plynth reads the list of files in the zip without unpacking it, picks one version, and unpacks only that.

1. Download the zip from Fab.
2. On the Fab card, press **Import model zips...** or **Import material zips...**, and pick one or more zips. (A Fab zip dropped in the library's inbox is picked up too, but its license is Unknown. See "Which license is saved" below.)
3. A window opens that shows, for each zip, what Plynth would take. Use **Previous** and **Next** with several zips. Tick **Leave this zip out** to skip one.
4. Press **Import**. The zips are imported one after another, and each shows on the Fab card (see "Where imports from the Sources window show").

**How a version is picked.** Plynth reads the model format first: FBX, then glTF, then OBJ, then Blend, as set in the card's **Preferred format**. Among the models of that format it takes the **Quality** you set (Medium by default), or the nearest one if there is none. It takes the lowest level of detail (LOD). Textures come from the folder next to the model. When they come in several sizes, it takes the largest up to **Largest texture** (no limit by default, so the largest there is), or the smallest if all are larger. Pictures that only show a preview are never used as textures.

**In the window.**

- **Model.** The model taken. Open the list to pick another version of it, with its format and quality.
- **Textures.** The textures taken, and the size they were taken at. Each has a list that says which channel it is for. **Automatic** reads it from the file name. Change it when a texture is on the wrong channel. Next to it, say which material it is for: **Every material**, or the name of one material. A texture set for one material changes only that material, and the others keep their own textures. A material can have one texture for each channel. When you give a second texture the same material and channel, the first one goes back to **Automatic**.
- **Left out.** Files in the zip Plynth does not use, each with the reason.

A zip that holds several different models (a pack) cannot be imported until you pick one. The window says "This zip holds several models" and offers **Pick a model...**. If a queue row fails for this reason, its **Pick the model...** button opens the same window. Pick another model, and the new import replaces the row. To import several models of a pack, first tick **Keep the zip files after importing**, then import the zip once for each model. Without it, the zip goes to the Recycle Bin after the first import.

**Fixing textures.** Fab textures are matched to materials by their file names. If a material comes out with the wrong picture or none, import the zip again from the Fab card and set the channel and material of each texture by hand. You need the zip for that, so tick **Keep the zip files after importing** the first time, or get the zip back from the Recycle Bin. Plynth cannot see a model's material names before Blender reads it. After the first import, the asset's **Materials** list in the Assets window shows them. The **Normal maps** option says which way the normal maps point. **Automatic** reads the file name and takes OpenGL when it says nothing. Pick **DirectX** if your normal maps look inside out (Fab content made for Unreal often is).

If a zip holds no model Plynth can read, for example only `.uasset` files, the window says so. Download the FBX or glTF version from Fab instead. A zip that holds other zips has to be unzipped first.

**What happens to the zip.** Unless **Keep the zip files after importing** is ticked, a zip that imported well goes to the Windows Recycle Bin, so you can get it back. A Fab zip takes effort to download again, so tick it if you want to keep it.

A Fab zip with one plain model, with no versions, goes through the normal import and is treated as your own file. Import it from the Fab card if you want Plynth to match its textures by name.

**Which license is saved.** A zip you import from the Fab card, or with **Catalog > Import Fab zips...**, gets the card's **License**, Royalty free unless you changed it. You told Plynth the zip is from Fab, so the store's license applies. A zip that reaches Plynth another way, with the import button of the Assets or Materials window, by drag and drop, or through the inbox, gets **Unknown**, even when Plynth sees that it looks like a Fab zip and picks a version for you. Plynth only guessed where it came from. **Pick the model...** on such a row keeps Unknown. You can set the license in the catalog afterwards, or import the zip from the Fab card instead.

### Store items

An item from BlenderKit or Fab is a normal asset or material. It shows in the catalog and works in plans like any other. It remembers where it came from: the address for BlenderKit, the zip's file name for Fab. The license is set from the store: BlenderKit gives the item's license, and a zip imported from the Fab card gets the card's **License** (Royalty free by default). A Fab zip that came in another way gets Unknown. You can change any license in the catalog. Remember that the store's own terms apply to your use of the item.

## Styles

A style changes the look of the whole house with one choice. It can set the project's default materials, the trim (skirting, cornices and the like), the roof type and shape, the style of every drawn railing and the frames, casings and sills of every window. Whatever a style leaves out stays as it is. Plynth comes with three: Cottage, Modern and Industrial. Your own styles are kept in the `styles` folder of your library.

Open **Edit > Style...**. The list shows the built in styles and yours. Choose one to read what it sets. A style whose roof type, railing style or trim profile is not available on this machine is greyed, and its tooltip says what is missing.

- **Apply** puts the style on the whole project as one undo step. By default it also clears the materials set on single walls, rooms, roof sections, stairs, decks and railings for the surfaces the style sets, so the whole house follows it. Tick **Keep materials set on single objects** to change only the project defaults and leave what you set by hand.
- **Save current as style...** keeps the look of this project as a style of your own. It asks for a name and a short note. A name that belongs to a built in style is refused. A name you used before asks if it should be replaced.
- **Remove** deletes a style of your own. Built in styles cannot be removed. Projects that used the style keep their look.

A style can also set the project's weathering (or turn it off), lay decals on every floor by rule, such as dirt along the foot of the walls and leak streaks under sills, and set the wear, dirt and random values that vary each copy in Unreal. The style list says which of these a style does. Cottage has moderate weathering with light dirt and leak decals, Industrial has heavy weathering with soot, rust and dirt, and Modern has almost none.

Applying a style replaces the decals an earlier style laid and keeps the ones you placed or edited yourself. The whole change, decals included, is one undo step. **Save current as style...** also keeps the weathering and the engine variation, but not decals, because placed decals cannot be turned back into rules. If a command line session has the project open, the engine variation is not changed and the dialog says so.

From the command line the same things are `plynth style list`, `show`, `apply`, `save` and `remove`.

## False ceilings and ceiling fixtures

**False ceilings.** Select a room. Under the **False ceiling** title, tick **False ceiling** to hang one below the room's ceiling, then pick a **Style**:

- **Flat drop**: one flat board from wall to wall.
- **Stepped edge**: a lower band along the walls and a middle that steps up.
- **Cove**: a stepped edge with a hidden light strip behind it that lights the raised middle. **Cove light** turns the strip on or off.
- **Coffered**: a stepped edge with the raised middle split into square recesses. **Coffer size** sets their size.

**Drop** is how far it hangs below the ceiling, up to 2 m, and it must leave at least 1.8 m above the floor. **Border** is the width of the lower band and **Step** how much higher the middle is. **Underside** shows the height of the false ceiling above the floor. The false ceiling uses the room's ceiling material unless it has its own (`plynth ceiling set --material`). A room whose walls do not close gets no false ceiling, and the Build report window says so.

**Ceiling fixtures.** Under the **Ceiling fixtures** title of the room, pick a kind in **New set** and press **Add fixtures**. The kinds are **Downlight**, **Bare bulb**, **Supply vent**, **Return vent**, **Linear diffuser**, **Sprinkler head**, **Smoke detector** and **Access panel**. **Sets** lists the sets of the room. Pick one and press **Open set** to change it:

- **Kind** is what each fixture is.
- **Layout** is **Grid** (spacing apart, kept in from the walls), **Along the walls**, **By count** (the count spread evenly) or **One in the middle**.
- **Spacing**, **Count** and **Edge offset** set the layout. **Rotation** turns each fixture.
- **Own power** gives each downlight its own **Power** in watts instead of the kind's. A downlight gives light for up to 16 W, and less when the room's share of light is smaller. The **Fixtures** row says how many there are and how many lumens each gives.
- **Fixtures** shows how many the layout places.

The fixtures hang from the false ceiling when the room has one, and downlights, vents, diffusers and access panels cut their hole in it. Downlights and bare bulbs light the room. Press Delete with a set open to remove it. Deleting a room removes its fixture sets too.

The false ceiling and each fixture set have an **Asset** row that swaps them for assets of your library, with Plynth's own as the fallback. A false ceiling asset fits only a rectangular room. See "Swapping a part for your own asset". On the command line it is `plynth ceiling set`, `ceiling show`, `ceiling styles` and `plynth fixture add`, `set`, `remove`, `list` and `kinds`.

## Interior styles

An interior style sets the inside look of one room, the rooms of one floor, or every room and the building, with one choice. A style knows room types: a bathroom gets tiles and no mouldings while the living room gets oak and a skirting, and a study gets cooler light than a bedroom. Eight come with Plynth:

- **Modern minimal**: white walls and ceilings over concrete, shadow gaps instead of mouldings, recessed downlights in neutral white.
- **Warm Scandinavian**: light oak floors, white walls, a simple square skirting, warm white light from simple ceiling lights.
- **Industrial**: brick walls, concrete floors and ceilings, no mouldings, surface ceiling lights with warm filament light.
- **Classic**: oak floors, painted walls, a tall moulded skirting, a cove cornice, moulded door casings, warm ceiling and wall lights.
- **Luxury**: stone tiles, wood panelled walls, a cove ceiling with a hidden light, downlights, tall skirting and a deep crown moulding.
- **Plain**: painted plaster walls and ceiling, oak floors, simple square skirting and no cornice.
- **Poor**: bare plaster, worn and stained concrete floors, no skirting or cornice, and one bare bulb in each room.
- **Post-apocalyptic shack**: walls of mixed boards, a bare concrete floor, rough wood boards on the ceiling, boarded up windows, rubble, heavy weathering and one bare bulb in each room.

**One room.** Select the room. In its **Interior style** group, pick a style and press **Apply to this room**. The room gets the style's floor, wall and ceiling materials for its room type, its false ceiling, its ceiling fixtures and the light of its planned lights.

**A floor or the whole building.** With nothing selected, use the **Interior style** group of the building. **Apply to** picks **Whole building** or **Shown floor**; press **Apply the style**. Every room in reach gets the style. The whole building also gets the trim, skirting and cornices on or off per room type, weathering, ruin amount and window fill. The shack style boards up every window.

**Your changes stay.** With **Keep my changes** on (the default), a material, false ceiling, fixture set or light colour you changed by hand is left as it is, and the message after applying says how many values were kept. Turn it off to put the style on everything.

**Light.** A style gives the lights the light plan placed its colour temperature, for example a warm 2700 K, and can swap one kind of fitting for another that hangs the same way, such as downlights for surface ceiling lights. Plan the lighting first, then apply the style; lights you placed yourself are never changed.

**Furniture.** Tick **Furnish empty rooms** to furnish every room without furniture in the same step. Furnishing a styled room, now or later, tries the furniture the style names for that room type first, then library assets tagged with the style's name, such as `scandinavian`, then Plynth's own items, then the rest of your library.

Either way it is one undo step. The note under the picker says what the chosen style does and which style is in use. Everything the style sets is an ordinary value afterwards: change a material, the false ceiling or a fixture set as you like.

Your own styles live in the `styles/interiors` folder of your library and show in the picker with **(yours)** after the name. Save one with **Save as a style** under the style picker, or with `plynth interior save`. The other commands are `plynth interior styles`, `show` and `apply`.

## Furnishing a room

**Furnish this room** fills a room with furniture from your library in one step: a bedroom gets a bed, a wardrobe and, in a big room, a desk and chair; a living room gets a TV, a sofa facing it, a coffee table and more. The items stand on the floor with their backs to the walls, clear of doors, windows and each other, with free floor in front where the piece needs it. Only assets that are measured and in the right categories are used. Each item is an ordinary item afterwards: move, turn, swap or delete it as you like.

There are two ways in:

- Right click a room with the Select tool. **Furnish this room** uses the preset that suits the room's type. **Furnish as** lets you pick another preset: Bedroom, Living room, Kitchen or Office. **Try another furnishing** takes back the furnishing you just made and places other assets of the same kind.
- Select the room and use the **Furnish** group in the inspector: choose a preset (the first choice follows the room's type), set a **Seed**, and press **Furnish this room**. The same seed always gives the same result. **Try another** takes back the last furnishing and furnishes again with the next seed. It works only while the furnishing is still the last change you made.

The status bar says how many items were placed and, when a slot found nothing that fits (a room too small, or no asset of that kind in the library), why. The whole furnishing is one undo step. From the command line it is `plynth room furnish` and `plynth room presets`.

## Changing many parts at once

**Edit > Change many...** picks parts by rule and changes them together, for example every window on the south side, every sofa, or every bedroom.

1. Choose what to change: walls, doors, windows and openings, furniture items, or rooms.
2. Set the rules. **Floor** and **Room** work for every kind. **Side of the house** (walls and openings) uses the compass of the plan, with the project's north from the lighting settings: a wall is on a side when its outside face points that way. Walls between two rooms and loose walls have no side. **Type** is door, window or plain for openings, and the room type for rooms. **Asset** is the asset id for items, or the frame asset for openings.
3. The line under the rules says how many parts match. Nothing changes yet.
4. Tick what to change, set its new value and press **Apply**. Walls take thickness, height (or back to the ceiling height) and the inside and outside material. Openings take type, shape, width, height, sill and frame asset. Items take a new asset and keep their place. Rooms take a type and the floor, wall and ceiling materials. An empty material or asset clears the value.

All matching parts change as one undo step. If one part is refused, for example a shape that cannot take an opening's size, none of them change and the window says why. From the command line this is `plynth select list` and `plynth select set`.

## Materials on walls, rooms and the project

Every built surface gets a material by one set of rules. The most specific setting wins.

- **A wall face that looks into a room:** the wall's own **Inside** material, otherwise the room's **Wall faces** material, otherwise the project default **Wall inside**.
- **A wall face that looks outdoors:** the wall's **Outside** material, otherwise the project default **Wall outside**.
- **A floor or ceiling:** the room's own, otherwise the project default.
- **The top and bottom of walls:** the project default **Wall top**.
- **The sides of a door or window cut** (the reveal): what the wall shows on the opening's right side, or on the left when no room is on the right. The right side is the one in "Left and right" of the command line guide.
- **A doorway's floor strip:** the floor of the room the door swings into, otherwise the other side's, otherwise the project default **Floor**.
- **Door leaves, frames, glass and handles:** the project defaults **Door**, **Frame**, **Glass** and **Handle**.

A wall between two rooms has two inside faces, one for each room. A room's **Wall faces** material applies only to the faces that look into that room. So a bathroom can have tiled walls while the bedroom on the other side of the same wall stays painted. A wall's own **Inside** material wins on both sides, so use it when you want one material on both.

### The pickers

Select something and look in the inspector.

- **A wall** shows **Inside** and **Outside**.
- **A room** shows **Floor**, **Wall faces** and **Ceiling**.
- **A stair** shows **Steps**. **A roof section** shows **Covering**.
- **Nothing selected** shows **Default materials**, with twelve surfaces: wall inside, wall outside, wall top, floor, ceiling, door, frame, glass, handle, roofs, flat roofs and stairs.

Each row shows a small swatch, the name of the material that applies now, and in grey where it comes from, such as "from the room", "set on this room" or "project default". A material the library does not have shows its id and "not in the library" in amber.

Click a row to open the picker. Pick a group, then a material. Hover a material to see its thumbnail, name and tile size. Click to use it. The first entry, **Use the default**, takes the setting away so the next rule applies. For defaults, **No material** gives that surface the neutral look. The picker only lists materials, never models. With several walls or rooms selected, one pick changes them all, and Ctrl+Z undoes it in one step.

### New and old projects

A new project uses these defaults: wall inside `white_paint`, wall outside `red_brick`, wall top `white_paint`, floor `oak_planks`, ceiling `white_paint`, door `painted_wood`, frame `white_paint`, glass `clear_glass`, handle `brushed_steel`, pitched roofs `roof_tiles`, flat roofs `concrete` and stairs `oak_planks`. Projects from earlier versions get the same defaults when they open. You can change any of them. If the sample materials are not in the library, each build says "Missing material" for them and the surfaces get the neutral look. Press **Add the sample materials** to fix that.

## Moving and turning a texture

A texture can be moved, turned and rescaled at three levels. All of them add to each other.

- **A material.** In the materials catalog, the details of a material have a **Texture placement** part with an offset and a rotation. It moves every surface of that material.
- **Many walls or rooms.** On the command line, `plynth select set` with `--uv-offset`, `--uv-rotation` and `--tile-size` changes every wall or room a rule selects in one step.
- **One surface.** Select a wall or a room. The **Texture placement** group picks a surface (the left or right side of a wall, the floor or ceiling of a room) and has **Offset U**, **Offset V**, **Rotation** and **Tile size** rows, and **Reset placement**. The **Part slot** row shows the surface's name in the build, such as `Wall_w3_Left`.

Offsets are in metres, rotation is in degrees counter clockwise. On the command line it is `plynth surface` and `plynth materials set --uv-offset`.

## Look: weathering, bevels and normals

The **Look** group, in the inspector when nothing is selected, adds finishing touches. Everything is off at first.

- **Weathering** paints dirt at the foot of outside walls, streaks under sills and wear on outside corners into a colour layer of the build. It has an **Amount**, a **Dirt height**, **Streaks under sills**, **Edge wear** and a **Seed**. It shows in the 3D view, in renders and in Unreal. An exported GLB carries it as the vertex attribute `_PLYNTH_WEATHERING` (red dirt, green streaks, blue wear), which other programs do not show by themselves: the materials stay clean until a material of yours reads it. A modular kit is not weathered.
- **Bevel width** rounds wall corners, slab edges, sills and frames by your own width, 0.002 to 0.05 metres. Without it the build rounds wall corners by 0.01. Where your width does not fit, such as the end of a thin wall, the edge gets a narrower one.
- **Weighted normals** keep flat faces flat and let bevels catch the light. Without them every face is shaded flat, except curved walls, domes and the rounded fronts of thatch, which are smooth.
- **Tiling breakup** varies the colour of large tiled surfaces and adds a fine detail normal in the engine materials, so repeats do not show.

Weathering, bevels and weighted normals take effect at the next build, and tiling breakup at the next export. On the command line it is `plynth look`.

## Materials in the 3D view

After a build, the 3D view shows each material with its color, bumps, shine, metal and see-through parts. The brick outside, the paint inside, a handle that reflects its surroundings and glass you can see through all show. The view tones the light the way a camera would and lights the scene from a neutral sky, so colors are not washed out. Textures are smoothed when you zoom out.

`building.glb` carries each material with its own maps, so the 3D view shows metal, roughness and see-through parts without a second file. Every built material has its own base color image, so the view can tell the materials apart.

The texture paths in the file point into your library. If you move the library, build again so the paths are written again. Furniture materials are in the file too, so a metal or glass part of a chair shows as it will in the exported file. To keep the view fast, it loads copies of textures no larger than 1024 pixels. The export keeps the full size.

## The Export page

Export is a page, the third step of the top bar after Plan and 3D. Click **Export**, press **3**, or press Ctrl+Shift+X. The page says **Check the building, then send it where it goes next.** and holds one card for each place the building can go:

- **Unreal Engine**: link to your open Unreal project and send the building, as a modular kit too unless you turn that off. See "The Unreal Engine link".
- **Plain GLB**: write the plain files for any tool. See "Exporting". It has **Check**, **Export** and, when a check failed, **Export anyway...**.
- **Project pack**: **Pack project...** makes one file you can move to another machine.
- **Quality checks**: the result of the last check or export. Click a finding to see it on the plan.
- **Material slots**: the slot names of the last export, each with **Copy**.

A line of chips at the top of the page shows the state of the checks, such as "No problems" or "1 check failed". Under the line, the **Export options** block holds the choices both targets use: Export mode, the texture and shape switches and the game budget. They are saved with the project. The numbers of the last export show in the inspector. While an export or a send runs, a progress line shows its step, count, percent and time with **Cancel**.

Some people like to keep the export on a second screen. Choose **View > Export in own window** and the Export page opens in a window of its own. The page then says "Export is open in its own window." with a **Show here** button that brings it back. Ctrl+Shift+X shows whichever one you chose.

## Exporting

Exporting turns the last build into plain GLB files that any 3D tool can open, with their materials and textures. Nothing in them is tied to one program. A single project writes one file. A grouped project writes one file for each group (see "Grouped export"). It does not build. It takes `build\building.glb` as it is, so build first.

**To export**, open the Export page with **Export** in the top bar or **View > Export page** (Ctrl+Shift+X) and press **Export**, or press Ctrl+E, or use **Build > Export**. First the quality checks run (see "The quality gate"). If none failed, the files are written. If the project has not been built, the page says "Build the project first." and has a **Build** button.

**Check export** (Ctrl+Shift+E, or the **Check** button) runs the same checks and writes no files and no textures. Use it to see what is wrong before you export.

The export runs in the background with a progress line and a **Cancel** button. It cannot start while a build is running, and a build cannot start while it runs.

### What is in the export folder

Everything goes into the project's `export` folder:

- A single project: `<Name>.glb`, named after the project. A project called "My Flat 2" gives `My_Flat_2.glb`. Walls, floors, ceilings, slabs, stairs, roofs, doors, windows and furniture are all in it. It has no collision shapes. Light markers are not in the plain export; they go to game engines through the engine link.
- A grouped project: one GLB for each group, named `<Name>_<Group>.glb`, for example `My_Flat_2_Walls.glb`. See "Grouped export".
- `Textures`, the separate picture files the materials file names. The GLB does not need them, since it holds its own pictures. The names are `<Material>_<Channel>`, for example `OakPlanks_BaseColor.jpg` and `OakPlanks_Normal.png`. A surface with no material gets a plain image named after its slot.
- `export_report.json`, the report of the last export. It lists the checks, the files and the time.

The pictures inside a GLB are the ones the glTF format has a place for, so any viewer shows the materials right: the base colour with the opacity map in its alpha, the normal map, one picture with roughness in green and metallic in blue, the occlusion and the glow. Plynth joins the separate maps for the file without loss, with 16 bits when one of them has 16, and grey roughness maps go in as they are. An opacity map that mostly hides or shows, such as a leaf or a grating, is a cut-out; glass and a sheer curtain are blended. The separate maps stay in `Textures`, which the materials file names.

A GLB with its textures inside is one file, so you can copy or move it anywhere. Only when the pictures of one file pass 4 GB, the most a GLB can hold, do they stay in `Textures`; the export then says so, and the folder has to stay beside the file. No texture is larger than the game budget allows (see "Game budget"); the 3D view uses even smaller copies.

**Open folder** on the Export page, or **Build > Open export folder**, shows the folder in Explorer. The folder can be deleted at any time. A new export replaces the old files. An export that is blocked by a failed check leaves the old files exactly as they were, so check the time in the tab to know which export is on disk.

The Export page shows the last export: when it ran, how long it took, the result, the number of objects and triangles, and the file paths. A grouped export lists each file with its group's name. If the plan changed after the last build, the "Build is up to date" check fails. Build again, then export. The page shows the last export again when you open the project later. If you built again since that export, an amber line says the export was made from an older build; export again to bring the files up to date. The page decides this the same way `plynth export` does, so the line also shows when the last build is newer than the export report.

### File format and textures inside the file

The **File format** menu on the Export page picks the file the plain export writes. It is saved with the project, and the command line reads the same choice (see `plynth export format` in the [command line guide](CLI_GUIDE.md)).

- **GLB** (binary glTF 2.0) is one file with its meshes, its full materials (base colour, occlusion, roughness, metallic, normal, glow and opacity) and its pictures inside. It opens with the same look in Blender, Godot, web viewers and other glTF tools. A GLB holds its textures inside by default. Plynth does not compress a GLB in a way that loses anything.

FBX export was removed in 0.7.0. GLB is the one file format for the plain export, and it keeps roughness and metallic as they are. An old project that had FBX saved shows GLB. A script that asks for `--format fbx` is told that FBX export was removed. Unreal gets its building through the Plynth Link plugin, not through a file you import by hand. See "The Plynth Link plugin".

The file is named after the project, for example `My_Flat_2.glb`.

**Distance versions (LODs).** The **Distance versions** box on the same page is ticked by default. With it, each mesh that is worth it also carries a version with about half and one with about a quarter of its triangles, in the same file as an LOD group. Engines that do not draw with Nanite read the group and switch between the versions by distance. The full mesh is never changed, so the export without the box holds exactly the same full meshes. Small meshes (under 200 triangles), decals and glass panes get none, and the rim of every door and window opening is held in place. The file lists the simpler versions with the glTF extension `MSFT_lod`, named `<name>_lod1` and `<name>_lod2`. A viewer that does not know the extension shows the full mesh. The file has no switching distances, so the engine uses its own. The export report shows how many meshes got versions and their triangles at each level. The command line reads the same choice (`plynth export --lods off`). A game engine link, such as the Unreal Engine link, does not use it.

### The weight of an export

After an export, the **Weight** section shows what the export costs a game engine. Each number is shown as "before to after", where before is what the export would have been without the cuts below and after is what was written:

| Row | What it counts |
|---|---|
| Meshes | Mesh data in the file. A mesh used in several places is counted once. |
| Objects | Placed objects. |
| Triangles stored | Triangles written into the files. |
| Material slots | Slots over all objects. Each slot is about one draw call in an engine. |
| Textures | Different pictures. |
| Texture files | Their size on disk. |
| Texture memory | Their size in an engine before compression. |
| Export size | The size of every file of the export, pictures included. |

The cuts change nothing you can see. Repeated placements, such as nine of the same bedside table, share one mesh, and each object keeps its own place. Slots with equal materials are joined. A picture that is one colour becomes a value in the materials file and in the GLB. A grey picture is written with one channel, and a picture with a fully opaque alpha loses that alpha. Pictures with the same content are written once. Faces that lie exactly on top of each other, and UV or colour layers that no material reads, are removed. Nothing here is a setting. Anything that would lose detail stays your choice, in the game budget and the quality target.

The same numbers are in `export_report.json` under `weight`, and the last cuts are counted under `weight.cuts`.

### Plan sheets

A plan sheet is one floor drawn on paper for printing or handing on: the walls with their doors and windows cut out, the stairs, each room's name with its floor area (and its size when it is a plain rectangle), dimension lines along the top and the left, and a title block with the project name, the floor, the scale and the list of rooms. It is a clean black and white drawing with no plan image under it.

Use **Build > Export plan sheets (PDF)** or **Export plan sheets (SVG)**. One file is written for each floor into `export\sheets`, named `<Name>_<Floor>.pdf`, for example `My_Flat_2_f1.pdf`. It needs no build and no Blender, and it works on the plan as you see it now, saved or not, once the project has a folder. PDF opens in any viewer and prints as it is. SVG is for editing in a drawing program or for putting on a web page.

Plynth picks the paper (A3, turned to fit the plan) and the usual scale, such as 1:50 or 1:100, so the whole floor fits. The scale is written in the title block. A floor with no walls has nothing to draw and is refused. From the command line the same thing is `plynth export sheets`, which also takes A4 paper, one floor, and another folder.

### Export anyway

When a check fails, the tab says "Export blocked: 2 checks failed." and shows **Export anyway...**. Pressing it asks first. If you confirm, the files are written even though the checks failed. The report records that the export was forced and names the failed checks it went past, so you can see later what was ignored. Warnings never block an export.

### Export mode

A project exports in one of two modes:

- **Single**: one GLB for the whole building. Import it once and everything is in place.
- **Grouped**: one GLB for each group of things, such as the walls, the floors, and the furniture of each room. See "Grouped export".

You choose the mode when you make the project, and you can change it at any time. On the Export page, set **Export mode** in the **Export options** block. It is one undo step, like the grid size. Changing it does not make the build out of date, so you do not have to build again. Your group edits stay in the project when you switch back to single, and are used again when you switch to grouped.

From the command line the same change is `plynth project set --export grouped` (or `single`).

A single project shows one line on the Export page: "Single: one file for the whole building. Switch to grouped in the inspector's Project tab."

### Grouped export

A grouped export writes several GLB files instead of one. Every file uses the building's own origin, so when you bring them all into the same spot in your tool they line up with no manual placing.

**The automatic groups.** Plynth makes these for you:

| Group | File ends with | What is in it |
|---|---|---|
| Walls | `_Walls.glb` | The walls of every floor, and the door and window parts. It also takes anything Plynth cannot place, such as an object Plynth made that no other group takes. |
| Floors | `_Floors.glb` | Every room's floor and ceiling, the door thresholds, and every slab, stair and roof. |
| Furniture, one for each room | `_Furniture_Living.glb` | The furniture of one room, named by the room type. Two rooms of one type get the room id added to the name, so their files stay apart. |
| Furniture | `_Furniture.glb` | Furniture that is not in any room. Only made when there is some. |

A group with nothing in it is not written.

**The groups come from the last build.** The list is made from the plan as it was when you last built, because that is what is in `building.glb`. After you change the plan and build again, the groups are made again from the new plan.

**Reviewing the groups.** Open the **Export** tab. For a grouped project it has a **Groups** section below the Export and Check buttons:

- One row for each group, with its name, its file name and how many members it holds. Open a row to see its members, such as "Floor of Living r1" or "Window o3".
- The group that takes anything left over (Walls, at first) says "Also takes anything added by hand".
- A group with no members says "Not written: nothing in it".
- Before the first build the section says "Build the project to see its groups."
- While a command line session has the project open, the list is read only (see "When the command line is editing").

**Editing the groups.** The edits are kept in the project, so every later export uses them:

- **Rename.** Double click a group or press F2. The file is renamed too, and the old file is removed at the next export. A name uses English letters (A to Z, a to z), digits, spaces, hyphens and underscores only, with at least one letter or digit, up to 64 characters. Two groups cannot have the same name.
- **Merge.** Right click a group and choose **Merge into**, then the group that should take its members. The first group goes away.
- **Move a member.** Right click a member and choose **Move to**, then a group or **New group...**. Or drag the member onto a group.
- **New group.** The **New group...** button makes an empty group. Move members into it.
- **Reset groups.** The button asks first, then throws away every edit and goes back to the automatic groups. If `export-options.json` is damaged, **Reset groups** also repairs it: the old file is kept beside it as `export-options.json.bad`.

A refused edit shows its reason in amber under the list. Group edits are export settings, not plan changes, so they have no undo. Use **Reset groups** to go back.

**What happens to edits when the plan changes.** Plynth keeps an edit as what you did (move this item to that group, merge these two groups), not as a finished list. After a new build it makes the automatic groups again and applies your edits in this order: new groups, merges, moves, renames. An edit that no longer fits, for example a move of a sofa you have since deleted, is skipped. A line in amber above the list says which one and why, for example "Group furniture_r9 is gone, so its new name was not used." Nothing else breaks.

**File names.** A file is called `<Project>_<Group name>.glb`, with anything other than letters, digits, `_` and `-` turned into `_`. A project "My Flat" with a group "Lounge props" gives `My_Flat_Lounge_props.glb`. If two names would give the same file, the second gets `_2`.

**The checks run over all the files together.** The new **Groups** check fails when an object of the building belongs to no group, so nothing is left out in silence, and warns about a group that gets no object. The FBX scale check reads every file back and compares the walls' size over all of them.

### Modular kit

The modular kit is not part of the plain export. It belongs to the Unreal Engine link (see "Unreal Engine link"), which sends the kit with the building. The switch is **Send as modular kit** in the Unreal Engine section of the Export page. It is on for every project unless you turn it off. From the command line the switch is `plynth export kit on` or `off`, and it is saved under `links.unreal` in `export-options.json`. Plain export never writes the kit files and always writes the full building. The rest of this section describes what the kit is.

Instead of one large mesh of walls, the kit gives you the few unique wall pieces the building is made of, each once, and a layout file that says where each copy goes. The kit needs the library, because the placements use the same material slot names as the building. A plan with no walls gives no kit.

**What a piece is.** A piece is a short stretch of wall, cut so it can be used again, or a tile of floor or ceiling. There are seven kinds:

- **Wall**: a straight stretch with nothing in it.
- **Opening**: a stretch that holds a door or a window, with the hole cut and the door or window in it.
- **Corner**: where walls meet, such as an L corner, a T junction or a cross. It has a cut face on each arm.
- **Curved**: one piece for each curved wall.
- **Floor** and **Ceiling**: the floor and the ceiling of every room, cut on the project's grid. A cell inside a room is one whole square tile, the same piece everywhere and in every building with that grid. A cell at a wall or at a stair hole is the part of the cell the room covers. A tile is a flat slab 2 cm thick with one slot, `S0`, so each room's floor material goes on its placements.
- **Stair**: one flight of steps, from the steps of a stair with flat treads. A flight matches in any quarter turn, so the same stair turned is one piece. A stair made from a library asset, or one with ramp-like sloped steps, is not in the kit.

Thresholds, slabs, roofs, railings and furniture are not in the kit yet.

**How the walls are cut.** Each wall is cut on the project's grid (the grid size in the inspector, 0.5 m at first). Plynth finds the places where walls meet and keeps them for the corner pieces. Between them it cuts the wall at every whole multiple of the grid, counted from the wall's lower end (the end with the smaller X, then the smaller Y, on the plan's world axes), not from where you started drawing. A door or window is never cut through. If a grid line would fall inside an opening, that cut is dropped, so the opening sits inside one piece. Grid cuts that would leave a sliver under 5 cm are dropped, but a stretch between two junctions can still be shorter than that. A plain square room with 4 m walls, 0.2 m thick, on a 0.5 m grid gives one corner piece used four times and two wall pieces, 0.5 m and 0.4 m long, used between the corners.

**The same piece is made once.** Two pieces are the same when their shape, openings and heights match within a millimetre. Materials are not part of that: the same wall in brick in one place and in plaster in another is one piece with two material sets. A wall drawn from right to left gives the same piece as one drawn from left to right, and a corner matches when turned. A piece used many times is one mesh in the kit and many placements in the layout.

**Slots and materials.** A piece has generic material slots named `S0`, `S1` and so on. `S0` is for the tops, the ends and the cut faces. Every other face of the wall, every opening's reveal and every part of a door or window gets a slot of its own, so any face can have its own material. The piece itself holds no material. Each placement in the layout lists what goes on each slot of its piece: `slots` has the name of the building's material slot and `materials` the catalog material (empty text for the neutral look). The engine puts these on the placed piece, so the mesh is shared and only the placement says brick or plaster. Placements of one piece with the same slots and materials are one material set.

**Names.** A piece is called `<Kind>_<length>x<height>x<thickness>_<hash>`, with the sizes in whole centimetres and the hash 12 hex digits long, for example `Wall_50x300x20_a1b2c3d4e5f6` (an example, not a real hash). In the Unreal Engine link the mesh is `SM_Kit_` followed by that name, and its collision meshes are `UCX_SM_Kit_<name>_<number>`. The hash comes from the piece's shape alone, so a piece keeps its name from one send to the next while it does not change, and the same wall in two projects has the same name. The layout also lists each piece's full 16 digit `hash`.

**Cut faces are not rounded.** The building's wall edges are slightly rounded (bevelled). The faces where one piece is cut from the next are left sharp, so two pieces placed side by side meet with no groove.

**Each piece has its own origin.** Every piece is a mesh of its own around its own origin, and the layout says where each copy goes. In Unreal each piece is its own static mesh. A wall, opening or curved piece has its origin at floor level at one end of the piece, with X along it. Which end depends on the piece's shape and not on the way the wall was drawn, so always place pieces by the layout's `location` and `rotation_z_degrees`. A corner has its origin at the plan point where its walls meet. Its X runs along one of those walls.

**The layout file.** `<Name>_Kit_layout.json` lists the floors with their grid, every piece (`id`, `mesh`, `kind`, `length`, `height`, `thickness`, `count`, `hash`, `slots`) and every placement. A placement has the piece, its mesh, the floor, the wall or plan point it comes from, a `location`, a `rotation_z_degrees`, and its `slots` and `materials`. The coordinates are in metres: X as the plan's x, Y as minus the plan's y, Z up from the first floor. A rotation is in degrees about Z, turning anticlockwise seen from above, from 0 up to but not including 360. The shape of the file is in `schema/kit-layout.schema.json`.

**Placing the pieces in an engine.** The send places every piece for you. To place more by hand in Unreal, two things differ from the layout:

- Unreal counts in centimetres, so multiply every `location` by 100.
- Unreal's Y axis points the other way, so a placement at (x, y, z) goes to (x*100, -y*100, z*100) and the turn goes the other way, -rotation_z_degrees. To check it, compare with a piece the send placed.

### One kit for every building

In Unreal Engine the kit pieces do not go into the building's folder. They go into one folder for the whole project, `Content/Plynth/Kit/<Kind>/`, and every building uses them. When you send a second building, Plynth imports only the pieces that are not there yet. A piece that is already there with the same shape is left alone, and a send never deletes a piece, so a piece another building uses is safe whatever you change in this one. If a piece with the same name has another shape, the send stops with a sentence and changes nothing, because overwriting it would change the other buildings. Delete that piece in Unreal if you want it made again.

The more pieces two buildings share, the less there is to import, store and draw. What raises reuse:

- **One grid.** Use the same grid size in every project of a game. The walls are cut on the grid, so walls of equal lengths give equal pieces.
- **Standard heights and thicknesses.** Pick a few ceiling heights and wall thicknesses and keep to them. A wall 0.20 m thick and 3.0 m high in every building is one set of pieces. A wall 0.21 m thick is another.
- **A few window and door sizes.** Openings are part of the piece, so a window of a size that appears in many walls makes one piece for all of them. Set the sizes once with `plynth project set --door-width` and the other size options, and keep to them.
- **Straight walls on the grid.** Corners and straight stretches repeat. Curved walls are always their own pieces.
- **Rooms on the grid.** A room whose walls sit on the grid is mostly whole floor tiles. A room that is off the grid, or has odd corners, makes many different edge tiles.

Materials do not matter for reuse, so you can paint the same plan in as many ways as you like.

**The building files hold what the kit does not.** When the kit is sent to Unreal, the building's own files leave out the walls, floors, ceilings and stairs the kit pieces replace, and the Blueprint places the pieces instead. Everything else stays in the building's files: roofs, slabs, thresholds, openings, trim, railings, furniture and any stair that is not in the kit.

## Game budget

A game engine runs well only when a building stays inside some limits. The game budget is five numbers saved with the project, and every export is measured against them. They only warn, so an export is never blocked by a number. The two texture sizes are the exception, because they are also applied to the files.

**The numbers.** On the Export page, under **Game budget**:

| Number | Default | What it limits |
|---|---|---|
| Materials | 16 | Different materials on the building's parts. Furniture and other items are listed but not counted. |
| Texture size | Full size | The largest side of any texture the export writes. Full size makes no texture smaller. |
| Small item texture | Full size | The same for textures only a small item uses, an item no longer than half a metre on its largest side, such as a cup or a lamp. |
| Building triangles | 3 million | Triangles drawn in the whole export. A repeated item counts once for each place it stands. |
| Item triangles | 150 000 | Triangles in one placed item. |

Change a number and it is saved with the project, and you can undo it. **Use defaults** puts all five back. Texture sizes are Full size or powers of two from 128 to 8192, and the small item size cannot be above the other. A project made before 0.4.2 that still had the old automatic sizes of 2048 and 1024 now has full size, because full size is the default. Any size you chose yourself is kept. On the command line, `plynth export budget` shows and sets the same numbers.

**What it costs an engine.** After an export or a check, the same list shows what the building costs, for the whole building and for each floor: triangles, draw calls (meshes times material slots, a repeated item counted for each place), texture memory (what the pictures take in the engine before compression, smaller copies included), lights and lights that cast shadows. The Unreal Engine link section shows draw calls, texture memory and lights for its last send, and a send to Unreal also checks the lights and shadow lights limits against the Blueprint and warns when it holds more. You can set a limit for draw calls, texture memory, lights and shadow lights with `plynth export budget set --draw-calls`, `--texture-memory-mb`, `--lights` and `--shadow-lights` (none of them is set by default); a value over its limit is amber and the "Game budget" check warns, which also shows in the quality list. The plain export has no lights, because its files carry none. A picture two floors share counts on both floors, so the floors can add up to more than the building, and what is not on one floor (a mesh joined from several floors) is listed as "Not on one floor". The four limits are boxes in the Game budget group (draw calls, texture memory in MB, lights, shadow lights); the lowest value of a box reads "No limit" and clears the limit, and the ranges are the same as on the command line. Library assets placed by the Unreal Engine link count too: each placement is a draw call with its slots, triangles and pictures, measured on the asset. When a number could not be measured the placement still counts, and the figure is a lower bound. The kit is counted as its pieces are placed, at the detail of the kit file (the distance versions are not counted), and it is a second way to build the same building, so with it on the totals hold the shell and the placed pieces. `plynth export performance` prints the same figures as JSON.

**Lighter exports.** Under the game budget, the **Lighter exports** section holds four choices that keep an engine export cheap. All of them are off until you turn them on, except the far version, which Unreal Engine sends make unless you turn it off, and nothing in them lowers a texture, a light or a mesh on its own. Each change is saved with the project and can be undone, and the same choices are on the command line (`plynth budget show`, `budget parts`, `budget lights`, `budget light`, `budget cull`, `budget far`).

- **Texture size for small parts.** One size menu for each kind of part (furniture and items, doors, windows, railings, stairs and other parts): the largest side of the textures only that kind uses. Full size, the default, keeps every texture as it is. A texture that a wall or any other kind without a size also shows keeps its size. **Hero material** lists the materials whose textures always keep their full 4K or 8K: type a material id and press **Add hero material**. **Import with mipmaps and streaming** tells the engine to import the capped textures with both on.
- **Light budget.** **Use the light budget** turns it on. Lights then send without shadows unless **Lights cast shadows by default** is ticked or the light has its own choice, **Fit each light's range to its room** gives every light a reach to the far corner of its room, and **Shadow lights per room** limits how many lights in one room cast shadows: light markers keep theirs first, then the strongest lights. The ones that lose their shadows are listed under the section after an export, with their rooms. To change one light, type its id (a light marker, a light strip, a ceiling fixture set or a lamp item), pick **Shadows on** or **Shadows off**, set **Its range** and press **Set for this light**; **Remove** goes back to the project's choice. Off, every light keeps today's shadows and range.
- **Light roles.** Every light has a role: **Main** lights the room, **Task** lights a place in it, **Accent** only shows. A light strip (cove, soffit, edge or step) is an accent, a ceiling light and the downlights of a fixture set are main, and wall lights, standing lights and lamps are task, unless you pick **Its role** for one light. In Unreal Engine an accent light is glow only: no light is made for it, and its strip glows as brightly as its lumens give over its area, so the cove or step still reads as lit through Lumen's bounce light at almost no cost. **In Unreal** set to **Real light** gives an accent a real light again, and **Glow only** takes the real light off any light. Roles count whether the light budget is on or not, and only for Unreal Engine; other exports keep every light. The command line is `plynth budget light <id> --role accent` and `--real-light on`.
- **Cull distance for small props.** **Stop drawing small props at a distance** turns it on. Tiny props (up to 0.15 m, 10 m by default), small props (up to 0.5 m, 25 m) and medium props (up to 1.5 m, 60 m) each get a distance; **Never** keeps a class drawn. Bigger props are never culled. In Unreal the distance is set on the instanced pieces; in GLB files each prop carries it as the property `plynth_cull_distance`.
- **Far version of the building.** Only the outside of the building is in it. **Make a far version** writes one small merged mesh with one baked texture: in a send to Unreal as the mesh `SM_<Name>_Far` in the link bundle (its picture in `Textures`), in a plain export as a file of its own beside the building, `<Name>_Far.glb`, with its picture inside. **Far texture**, **Far triangles** and **Swap distance** set its size and the distance the engine swaps to it. The full building is not changed. **Make a far version** is **Unreal sends only** until you choose: a send to Unreal Engine makes the far version, a plain GLB export does not and keeps giving the full building. **Every export** makes it for plain exports too, **Never** turns it off for Unreal as well. A send takes longer with it, because the build bakes it. In a test of 500 visible buildings in the Unreal 5.8 editor it took the fixed camera from 36 to 53 frames a second, draw calls from 23,000 to 12,800 and GPU time from 8.7 to 6.75 ms; nothing changes up close. In Unreal the far mesh is imported under `Meshes/Far` and the building's Blueprint shows it only from the swap distance on, where the building and its door and window leaves stop, so the two never show at once. It casts no shadow and stays out of Lumen, distance field lighting and ray tracing, so it never darkens the rooms. With an HLOD layer set the merged far mesh is the far version.

**Turn all off** puts the four choices back to their defaults. Picking a quality target keeps them.

**What the export tells you.** After an export or a check, the window lists what the export held against the budget: the materials against the limit, the material slots (and the mesh with the most), the triangles drawn and stored, the items over their limit, the repeated meshes with their placements, the hidden faces removed, and every texture with its size. A texture that was made smaller says "resized from" and its first size. A value over its limit is amber, and the quality list gains a "Game budget" check that warns in the same cases. The report file, `export_report.json`, holds the same numbers.

**What the export does to textures.** Both the plain export and the Unreal Engine link:

- Make a picture smaller when a side is above its limit (with Full size nothing is made smaller, and every picture is copied byte for byte). The longer side becomes the limit and the other side the nearest power of two that keeps its shape: with a limit of 2048 a 4096 pixel picture becomes 2048, and one that is 4096 by 2500 becomes 2048 by 1024. A picture within the limit is copied as it is. Colours are mixed as light and normal maps stay true directions, each picture is made smaller once from your file, and the result is a PNG, so nothing is lost beyond the size.
- Write a picture once when two materials or assets use the same one.

The picture files you gave Plynth are never changed. Only the copies in `Textures` are.

**What the export does to hidden faces.** Both profiles remove faces nobody can see: the end of a wall that sits inside another wall, the top of a wall under a roof, and the foot of a stair on a floor. The top of a wall under the next floor's slab stays, and so does the slab's face on it, so walls and slabs stay closed along the floor lines and no light shows through the seam in a game engine. Faces a camera can see are kept, including the sides of door and window openings and all glass. The building looks the same in the file and has fewer triangles. The undersides of furniture standing on a floor and the backs of items flush on a wall go too, but only when the whole face is covered and the item is a closed shape. Furniture that is placed more than once loses only the faces that are hidden in every place, and a send to Unreal Engine leaves library furniture whole. The faces and triangles removed are in the list. Tick **Keep faces nobody can see** under File options, or run `plynth export --keep-hidden-faces`, to keep them all for one export, for example when you edit the file in another program and need closed shapes.

**Rooms apart, and an outside only version.** Two switches in the Export options block of the Export page are off until you tick them, and neither changes what the export writes for the building. They are saved with the project and used by every export and every send to Unreal. **Rooms as separate meshes** cuts every mesh into the faces that look into rooms and the rest, and writes them as separate objects, the rooms ending in `_Inside`, so a game can hide the rooms while the player stands outside. A wall face is inside when it looks into a room, and a wall with a room on both sides is inside whole. The street side of a wall, the faces around a window or door opening, wall tops, roofs and the outside of slabs are outside. Furniture is inside, and the faces of floors, ceilings and roofs are told by whether they can see out of the building. No triangle is lost: the two halves add up to the building. **Also make an outside only version** writes one more file, `<name>_Exterior`, for buildings that are never entered: one mesh of the outside faces with no rooms, inside walls or furniture, and every window and door opening closed by a flat back plane in its own material slot, `Window_Back`. The mesh has no collision. From the command line these are `plynth export options set --split-interior on` and `--exterior-version on`, or `plynth export --split-interior` and `plynth export --exterior-only` for one export.

**Shell only, for buildings nobody enters.** The last box of the Export options block makes the outside the only thing there is, for the many buildings of a big map that have no inside. Every export and every send then leaves out the furniture, the inside walls, doors and lamps and every picture only they used, and keeps what somebody outside can see at its full detail. The windows show pictures of the building's own rooms, which Plynth renders while the furniture is still there, so they do not look black; you do not have to switch on Fake interiors. The same goes for curtain walls and glazed roofs, while glass railings and canopies stay clear. A building with no room large enough to picture gets dark windows. Last export shows how many triangles, meshes and textures the shell has and how many triangles were left out.

In Unreal Engine the building keeps its name: `BP_<Building>` becomes the shell, and the copies you placed stay where they are. To get the whole building back, clear the box and send again. Values you changed on lamps and other components of the Blueprint that went with the inside come back then. A change you made on one placed copy only, or in `BP_<Building>_Interior`, does not. While the box is ticked, changes to walls, windows, doors, furniture and lights do not show live: they wait for the next build and sync, and the message says so. The modular kit, the gameplay data and the two choices above are not used for a shell. **Pack materials** has to be on for the rooms to show in Unreal.

**What the Unreal Engine link adds.** The plain GLB stays as it is. When you send to Unreal, the link also:

- Writes each repeated item, such as ten identical chairs or the windows of one kind, once. The native build already keeps every equal mesh once and places it by transform, so a GLB and the Plynth Link bundle hold one mesh for all its copies, and the export report's `weight.cuts.shared_meshes` says how many copies were saved. In Unreal each becomes one instanced static mesh with all its placements, so it is drawn once with many copies. A mirrored door or window is its own mesh.
- Turns Nanite on for every mesh it sends, the small parts, kit pieces and door leaves included, except those with see-through faces. Glass cannot use Nanite, so it goes into its own mesh. Nanite keeps every triangle, and the fallback mesh is built at full detail.
- Splits a building into one mesh for each floor, and glass apart, with no more than 64 material slots on any one mesh, so every mesh can use Nanite.
- Sets collision to simple shapes used as complex, so the engine keeps the collision made from the building and does not read the render mesh.
- Packs occlusion, roughness and metallic of a material into one picture (an `_ORM` texture), so a material needs fewer pictures.
- Writes each Plynth-made part (a column, a pergola, an awning and the like) once for every distinct shape, and places it with a transform for each copy, in `<Name>_parts.json`. Parts that are the same shape, turned or moved, or that differ only by whole texture tiles, share one mesh named `SM_<Name>_<Kind>_<six digits>`. Before, all the parts of a group were joined into one mesh.
- Gives every part simple collision that follows its shape, so no doorway, stair well or room is closed (see "Collision"). Tiny props (largest side up to half a metre) and doors and windows, which are walked through, get none. The export's performance report lists the meshes left without collision.
- Writes `<Name>_assembly.json`, an engine neutral list of the whole building: every mesh with its role, hash, slots and collision, every material and texture with a hash, and the building as components (shell meshes, parts, library items, doors and windows, lights, a footprint line and the front door marker) with stable names. A send reads it to tell which meshes changed.

**Mesh names since version 0.2.0.** A building used to be one mesh called `SM_<Name>`. It is now one mesh for each floor, `SM_<Name>_<floor>`, for example `SM_<Name>_f1` and `SM_<Name>_f2`, and the see-through faces of a floor go into a mesh ending `_Glass`. A floor with more than 64 slots has its rest in meshes ending `_2`, `_3` and so on. The building's actor in the level is found again by its label, an actor from 0.2.0 included, and an actor you moved stays where you put it.

### Quality targets

The **Quality target** menu at the top of the game budget says what the exports are made for. **Full quality** is the default and keeps every texture and mesh as it is. **PC high** keeps 4K and 8K textures and gives detailed collision. **Console** makes textures larger than 4K smaller. **Mobile** makes textures larger than 1K smaller, turns Nanite off and gives every mesh distance versions. All of them except Full quality pack occlusion, roughness and metallic into one image. Picking a target writes its texture sizes and counts into the numbers below, and you can still change any number. The box **Pack occlusion, roughness and metallic into one image** does the packing for one export with any target, without loss. It shows ticked, and cannot be cleared, when the target packs them. On the command line it is `plynth quality targets`, `plynth project set --quality-target` and `plynth export --pack-orm`.

### Atlas, trim sheets and wear from the shape

Three optional switches make an export lighter or richer without making any texture smaller. **Texture atlas** puts the pictures of small fittings and props on shared pages, so they need fewer materials and draw calls. **Trim sheets** puts the pictures of skirtings, sills, casings, cornices, railings and guards on shared sheets, each cut to the rows it uses. A page or sheet grows, or the pictures go on more pages; every picture keeps its own pixels. **Wear from the shape** writes a vertex colour layer, `Plynth_Shape`, with occlusion in red, edges in green and thickness in blue, baked from the real shape of the building, so an engine material can put dirt in real corners and wear on real edges. All three are off in Full quality and the originals stay for editing. An atlas page is only made when it uses no more memory than the separate pictures, so pictures that already fill a power of two size stay as they are, and the report says why. In the app they are three boxes in the **Export options** block of the Export page, saved with the project and used by the plain export and by every send to Unreal alike. On the command line they are `plynth export options set --atlas on`, `--trim-sheets on` and `--bake-wear on`; `plynth export --atlas`, `--trim-sheets` and `--bake-wear` switch one on for a single export, and `plynth link unreal set` takes the same flags. The answer lists what was merged and what was left alone. In a send to Unreal the library parts travel as their own shared files, so the atlas leaves them.

### Quality check

After an export the **Quality check** group scores it from 0 to 100 against the project's target, or against another one picked in **Score against**. Changing that menu changes only the score. Under the score it lists what to fix: texture memory, materials, draw calls, triangles, missing maps, material values and lightmap UVs, with fixes that lose nothing first. A warning costs points and an error costs more. Full size textures are never a problem for a target without a texture cap. On the command line it is `plynth check`.

The material value check warns about plain values no real material has: a base colour darker than level 30 or brighter than 240 (of 255) for a non-metal, a metal darker than 180, a metallic value between 0.1 and 0.9, and a roughness of 0. Each message names the materials and says what to change. It reads only plain values. A channel that has a texture is skipped, because the export does not measure the average of a picture. Glass and glowing materials are left out. These are warnings, never errors.

## Unreal Engine link

The Unreal Engine link puts your building into the Unreal project you have open, and updates it after every build. It is on the Export page, in the **Unreal Engine** card. It works with Unreal Engine 5.8 or newer on Windows.

The plain export does not change. The link is a separate step that sends the building straight into Unreal, so you do not import a file by hand.

### One-time setup in Unreal: Install Plynth Link

Plynth sends through a small editor plugin, **Plynth Link**, in your Unreal project. Install it once for each project:

1. Open your project in Unreal.
2. In Plynth, open **Settings > Engines** and click **Install Plynth Link** in the Unreal Engine row. The Unreal Engine card on the Export page has the same button when the plugin is missing.
3. Restart Unreal once, so it loads the plugin.

That is all. There is nothing to switch on in Unreal. Plynth finds the project you have open by itself; when several Unreal editors are open, it uses the project you sent to last, and the Export page lets you pick another. With no editor open, **Choose project...** in Settings takes the `.uproject` file instead. On the command line it is `plynth link unreal plugin` to see the state and `plynth link unreal plugin install` to install it.

### The Plynth Link plugin

Plynth Link listens on your own PC only (127.0.0.1) while Unreal runs, and only takes requests that carry the secret of that Unreal session, which it writes to the project's `Saved\PlynthLink\link.json`. It runs the import of each send and builds the meshes in Unreal from the files Plynth sends, so Unreal makes each mesh once, in batches that keep memory low, and keeps a cache: a mesh that did not change since the last send is not built again, and library assets are built the same way. It uses Unreal's own Python plugin inside the editor, which Install switches on with it. Plynth Link is free software under the MIT license, with its own `LICENSE` file in the plugin folder. The rest of Plynth keeps its own license.

- **Install.** **Install Plynth Link** copies the plugin into the project's `Plugins\PlynthLink` folder and switches it and Unreal's Python plugin on in the project's `.uproject` file. Unreal loads a plugin when it starts, so restart Unreal once after installing. A send never installs it by itself: without it the send stops before anything is imported and says so, and when it is installed but Unreal has not loaded it yet, the send says to restart Unreal.
- **Updates.** When a new Plynth ships a newer Plynth Link, Settings and the Export page show **Update Plynth Link**, and a send says the plugin is older. Click it and restart Unreal once.
- **Each Unreal version.** A plugin only loads in the Unreal minor version it was built for. Plynth ships it prebuilt for Unreal 5.9, so it loads without compiling. For any other version Unreal builds it from its sources when it opens the project, which needs Visual Studio with the C++ tools and takes a few minutes the first time; those versions are not tested. Settings > Engines says which of the two your project gets.
- **Remove.** Delete the `Plugins\PlynthLink` folder of the project. The buildings already in the project stay.

A send to Unreal Engine needs no Blender. The building goes to the Plynth Link plugin as a link bundle.

### Sending the building

Open the Export page and find the **Unreal Engine** card. It shows the status: which Unreal project Plynth found, or that none is open, and one line on Plynth Link in that project. Open your Unreal project first, then press **Send to Unreal**. **Send to Unreal** stays off until Plynth Link is installed and loaded, and the line above says what is missing, with an **Install Plynth Link** button when it is. If more than one editor is open, the first send asks which one.

Build first. The link sends the last build, like Export does. Plynth runs the quality checks for the building (the same ones as a plain export), and nothing is sent if one fails.

The building lands in your Unreal project under `Content/Plynth/<building name>/`. Plynth makes the `Plynth` folder when it is not there. A project called "My Flat" gives `Content/Plynth/My_Flat/`. Inside are folders for the meshes, textures, materials and data files. Everything of the building stays in its own folder, so you can find it and delete it as one.

The meshes are named `SM_<building name>`, with collision shapes Unreal reads. What several buildings share goes into `Content/Plynth/Library/` instead (see "The shared library in Unreal"). Plynth does not save your level. Unreal marks it as changed, so save it when you are happy.

The first time you send a building with much furniture that the Unreal project does not have yet, the building shows first, with a plain box for each of those pieces. Plynth then builds the real furniture in the same send and puts it in place of the boxes, so there is nothing for you to do. The status line says "The building is in <project>. The furniture is still coming." until it is done. If you stop the send or close Unreal in between, send the building again and the furniture comes in.

### One Blueprint per building

The whole building is one Blueprint, `BP_<building name>`, in the building's folder. Its components hold everything: a mesh component for each floor mesh, one instanced mesh component for each mesh placed more than once (ten chairs cost one), the door leaves and window sashes as still mesh components with the component that makes them real near the player (or a child actor for each with **Doors and windows open only near the player** off), and a light component for each light strip piece and downlight. All of them hang from a scene component called `Root`.

The first send places one copy of it in the open level, at the origin, labelled with the building's name in the outliner folder `Plynth`. Place as many more copies as you like, in any level. Every later send updates the Blueprint, never your copies: each copy in every level shows the new building, and stays where you put it.

Each door leaf and window sash has its own small Blueprint in `Blueprints/`, `BP_<building>_<Door or Window>_<opening>_<part>`, with the leaf and a hinge. A door swings when it is pushed in play. A window stays closed until you turn its physics on.

A send changes only the components whose content changed, and Unreal compiles the Blueprint once. A component you add to the Blueprint yourself is never changed or removed. If you change one of Plynth's components, your change stays until that part of the building changes in Plynth.

### Coming from 0.5.2

Plynth 0.5.2 and earlier put the building into the level as many loose actors: one for each floor mesh, one for each repeated mesh, door and window, light and library item. The first send with this version replaces them in the open level with one copy of the Blueprint, at the place where the old building stood, so a building you moved stays where it is. This happens in one undo step after the Blueprint is made, so a send that fails leaves the old actors as they were. The meshes, kit pieces and the shared door Blueprint that the old actors used are deleted when nothing needs them any more.

Another level that still holds old actors of the building keeps them, and their meshes are kept for them. The last send lists those levels as **old actors elsewhere** (`old_actors_elsewhere` in the report). Open each of them in Unreal and press **Sync** to replace the actors there too. Save the level afterwards.

### Choosing what to send

In the **Export options** block of the Export page are **Rooms as separate meshes** and **Also make an outside only version**, both off by default and used by the plain export too. Under **Send options** in the Unreal Engine card are the three send boxes. The first cuts each floor into the faces that look into rooms and the rest and sends them as separate meshes (`SM_<Building>_<floor>` and `SM_<Building>_<floor>_Inside`), which the Blueprint holds as separate components so a game can hide the rooms while the player is outside. The inside of the building then sits in its own Blueprint, `BP_<Building>_Interior`: the inside walls, floors, ceilings, the doors and windows in inside walls, and the furniture that was not made for the outside. Each copy of the building in the open level has an interior copy named like it plus `_Interior`, at the same place; they are not attached to each other. In a World Partition level the interior copies are on the data layer `/Game/Plynth/DataLayers/DL_Plynth_Interiors`, so insides can load and unload on their own. Without World Partition the split still happens and no data layer is used. Lights stay in the building Blueprint. When you move a copy of the building, the next send moves its interior copy to match; that is the only time a send moves a placed copy. The second makes `BP_<Building>_Exterior` next to `BP_<Building>`: one mesh of the outside faces with every window closed by a flat back plane, the doors and windows that face outside, the parts made for the outside, the footprint line and the front door marker. It uses the same kit pieces, materials and door and window Blueprints as the full building, is never placed in the level, and is meant for PCG to scatter on buildings the player never enters. The window back plane has its own slot, `Window_Back`, which is left free for a fake interior material. The full building is not changed, and switching the second box off removes the exterior Blueprint and its mesh at the next send. The command line is `plynth export options set --split-interior on --exterior-version on`, and `plynth link unreal set` takes the same flags. The three send boxes are **Shell** (walls, floors, slabs, ceilings and roofs), **Doors and windows**, and **Furniture and props** (items and the other parts). They are saved with the project and used by **Send to Unreal**, **Sync** and **Auto sync**. Uncheck some to send a big building in steps. A box that is off leaves its components of the building's Blueprint as they are. At least one box stays on. A part you swapped for a 3D asset from the library arrives as that asset. A part Plynth made arrives as Plynth's version, which is also what every part falls back to when no asset is set or it cannot fit. The command line is `plynth link unreal send --what shell,openings,props` for one run, and `plynth link unreal set --send shell,openings,props` to store the choice. The older `--part shell|parts|all` still works for one more release.

**Rooms floor by floor.** For a tall building, **Rooms floor by floor** under **Send options** (in its advanced part, off by default) sends the inside as one Blueprint for each floor, `BP_<Building>_Interior_<floor>`, so a game can load and draw the rooms near the player only. It works for buildings with 4 floors or more; a smaller building is sent as before. A building with more than 20 floors gets a few floors in each Blueprint, such as `BP_Tower_Interior_f1_f3`. The command line is `plynth link unreal set --interior-floors on|off`.

- Each placed copy of the building gets one copy of every floor at the same place, and a send keeps them in step with it. A floor you remove from the plan loses its Blueprint at the next send, and so does every floor when you switch this off.
- What runs through several floors stays in `BP_<Building>_Interior`: stairs, the walls of their shafts and the parts at the edge of a hole. The outside, all outside windows, the lights and the far version stay in the building's Blueprint, so they never go away with a floor.
- The rooms of a floor stop drawing when the camera is so far that every window of the floor shows its dark far glass, or its room picture with **Fake interiors** on. So closed windows show no hole. The send says the distance. With far glass off and no fake interiors, windows stay clear at any distance, so the floors are never hidden by distance. An open door or an opening without glass shows an empty room from beyond the distance.
- In a level without World Partition this saves drawing, not loading: all floors stay in memory.
- In a World Partition level the floors stream by distance. They are not on the data layer `DL_Plynth_Interiors`, which a game has to switch on first. The grid of a new level has cells that hold all floors of a tower at once and loads them together within 256 m. For loading floor by floor, add a partition in **World Settings > World Partition > Runtime Hash Settings** with **Is 2D** off, a cell size near 16 m (1600) and a loading range a little above the distance the send names, and choose it as **Runtime Grid** on the floor copies. A send keeps that choice and gives it to copies of new floors. Use the building with **Stream with World Partition** off, or with a longer loading range than the floors, so the outside is there first.
- Walls, windows, doors and furniture you change then show after the next build and sync, not live.

A part whose place is gone from the plan loses its component. When a mesh is placed more than once, for example ten of the same chair, the places are instances of one component, so ten chairs cost one.

### The shared library in Unreal

Everything a building shares with other buildings goes once into `Content/Plynth/Library/`:

| Folder | What is in it |
|---|---|
| `Master` | `M_Plynth_Master`, the one master material, and its default textures |
| `Materials` | One material instance for each library material a building uses, shared by every building |
| `Assets` | Each library asset a building places, with its collision and its own materials, made once |
| `Textures` | Every picture, once. Two materials that use the same picture point at the same texture |

A second building that places the same sofa finds it there and sends nothing for it. Plynth recognises an asset or a picture by its content, so changing a library asset sends the new version and leaves the others alone. Your building's own materials stay in its own folder, as instances of the same master. The first send after the update removes the old per building parent materials, class instances and `Textures` folder of a building.

The meshes use **Nanite** at full detail, with nothing reduced, so a heavy library asset costs little to draw. Plynth textures do not use virtual texture streaming, also when your project has virtual textures on. Pictures are never made smaller. Each texture gets the settings its job needs: colors are sRGB, normal maps are normal maps, and roughness, metallic, occlusion and the other grey maps are plain data.

The library takes space. **File > Clean library cache...** (or `plynth library cache clean`, with `--dry-run` to only look) removes the exports kept on this computer for library items that are gone or changed. It asks first, and they are made again when a building needs them.

### Reusing what did not change

A build, an export and a send reuse the work that did not change, and give the same result as doing it all again. An export of an unchanged building takes seconds. After you change the plan, an export writes again only the files and pictures that hold the change and copies the rest from the last export, so moving one wall rewrites one file. The export report says how many were copied. The first export after updating Plynth writes everything once. To export or send everything again, add `--no-reuse` to `export`, `link unreal send` or `link unreal sync` on the command line. A build always makes the whole building, which takes seconds.

### Sync: only what changed

The first time, the button is **Send to Unreal**. It puts the building into the open Unreal project and links it. After that the button is **Sync**. Plynth keeps a fingerprint of every mesh, material and texture it sent. A sync works out what is different now and tells Unreal, which imports only those, over the same assets, so their paths and everything in your level that uses them stay as they are. Move a wall and only the shell mesh of that floor is imported again. Change a colour and only that material is. If Plynth is unsure of anything (a different Unreal project, no earlier send) it sends everything, which gives the same result, only slower.

The last send in the card says what changed and where the time went: the export, the steps inside it, and the import in Unreal. The command line is `plynth link unreal sync`, and the same two things are in its answer as `sync` and `timing`.

**Auto sync** is the switch above the buttons. On: every good build syncs by itself (see "Updates after a build"). Off: you press **Sync**.

### Live sync: changes show while you edit

With **Live sync** on, Unreal shows some changes at once while you edit in Plynth, with no build: furniture you move, turn or remove, another copy of furniture that is already in the building in Unreal, lights you move or remove, new paint on walls, floors and ceilings, and walls, doors and windows you move, add, resize or remove. Undo works too. Everything else (floor heights, stairs, the roof, new furniture, new lights) needs a build and a sync, and the card says so.

The switch is in the Unreal Engine card and is on by default. It is greyed out until the whole building has been sent once and while its Unreal project is not open. Turn it off and nothing changes in Unreal while you edit; the choice is saved with the project. It does not change **Auto sync**, which still syncs after a good build when it is on.

Walls, doors and windows take longer than the rest, because Plynth makes the floors round the change again. The first such change after a sync takes the longest. They need the library folder, and they wait for a build when the project's settings changed since the last sync, when the export options split the building (also **Rooms floor by floor**) or bake pictures for it, or when the change touches many floors at once. The card says why something waits. When you press Play, a door or window opens where it was at the last sync until you build and sync again.

New paint shows when the material was already in an earlier send of this project. Rooms of one type, such as two bedrooms, share their wall, floor and ceiling materials in Unreal: paint for all of them shows at once, and paint for only one of them, or for a single wall, takes as long as a changed wall. See-through materials wait for a build. From far away the building keeps its old paint until the next sync, and the card says so. A material you put on a part yourself in Unreal stays.

A live change is not saved in Unreal by Plynth, and the next sync sets everything exactly, such as the range of a moved light and the far version of the building.

### The choices

- **Pack with materials.** On by default. The materials and textures go to Unreal as ready material assets, already set on the meshes. Off: only the meshes go, with their named material slots and Unreal's default material, so you can assign your own. Switching it off removes the texture and material assets of an earlier send.
- **Auto sync.** On by default. See "Sync: only what changed".
- **Live sync.** On by default. See "Live sync: changes show while you edit".

The **Grouped** switch is gone for Unreal: the building arrives as one Blueprint that holds its groups as parts, so there is nothing to choose. The plain GLB export keeps its Grouped mode.

A third choice, **Send as modular kit**, is on by default (see "Modular kit"). The kit needs a library. With none, the send carries on without the kit and says why. Turn it off to send the building only. The kit pieces go to the shared `Content/Plynth/Kit/` folder, one for every building (see "One kit for every building"). The **Gameplay data** files are a switch in the folded **Send options**, off until you turn it on. The gameplay data and license report files are copied as plain files into `Plynth/<Building>/Data/` in the Unreal project folder, beside `Content` and not in it, so Unreal never asks to import them. Copies an older Plynth put in `Content` are removed on the next send.

### Doors, windows and lights for your game

Every door and window arrives as a copy of Plynth's own class, kept once for the whole project in `Content/Plynth/Classes/`:

- **BP_PlynthDoor** and **BP_PlynthWindow** turn their leaf about the hinge. Call **Open**, **Close**, **Lock**, **Unlock** and **IsOpen** on them from your own Blueprints. A locked door does not open or close. Each copy carries **LeafMesh**, **OpenAngle**, **Opening**, **RoomFront** and **RoomBack**, so your code knows which rooms a door joins ("Outside" for the outside).
- **BPC_PlynthLightSwitch** is a component every building with lights holds, named **LightSwitch**. **TurnOn**, **TurnOff** and **SetLevel** take a group: a room tag such as `Room.Kitchen`, or `None` for every light of the building. **SetLevel** with 0.5 dims the group to half its own brightness; level 0 hides the lights.

Plynth makes these classes the first time a building needs them and never changes them after that, so your changes to them stay.

**Tags for game code.** Doors and lights carry name tags: `Plynth.Door`, `Plynth.Window` or `Plynth.Light`, `Room:<id>` for each room they are in or join (`Room:Outside` for the outside), and `Room.<Type>` when the room has a type, such as `Room.Kitchen`. Find them with Get Components by Tag. They are name tags, not Gameplay Tags: Unreal can only register Gameplay Tags through the project's settings files, and Plynth never changes those.

**Your own classes.** In the folded **Game settings** of the card, **Door class**, **Window class** and **Light class** take the path of your own Blueprint, for example `/Game/Gameplay/BP_MyDoor`. Plynth then places your class instead of its own, at the same place, and sets the values above on each copy when your class has variables of those names (a light gets `Intensity` in lumens, `LightColor`, `AttenuationRadius`, `CastShadows` and `Room`). Leave the field empty for Plynth's own. The command line is `plynth link unreal set --door-class`, `--window-class` and `--light-class`.

Unreal 5.8 can make a Blueprint Interface from a script but cannot add one to a Blueprint, so Plynth's classes have the calls without an interface. To call them through your own interface, add it to the class in Unreal by hand; Plynth never changes the class again, except that a door or window class made before 0.5.4 gets the tag `PlynthLeaf` on its leaf once.

**Real doors only near the player.** By default each door leaf and window sash is a still mesh of the building, closed, and becomes a real `BP_PlynthDoor` or `BP_PlynthWindow` (or your own class) only when the player comes near, 30 m from any of the building's doors and windows. It looks the same at every distance, and a level of many buildings holds a few dozen door actors instead of tens of thousands. The real ones live in `BP_<Building>_Openings`, which the building makes as a child actor while the player is near and takes away 5 m farther out once every door is shut; while a door stands open the real ones stay. Away from the player a leaf's glass is part of the building's one glass mesh, and near the player the real leaf carries it, so the glass always moves with the leaf. In **Game settings**, **Doors and windows open only near the player** turns this off, so every door and window is a real actor everywhere, and **Doors open within** sets the distance. The command line is `plynth link unreal set --openings near|always` and `--openings-radius <metres>`.

For your game code, each building holds a component **Openings** (class `BPC_PlynthNearOpenings`; buildings sent before 0.6.0 used `BPC_PlynthOpenings` until their next send):

- **OpeningActor** with a name gives the real door or window of that name while the player is near, and nothing when it is a still mesh. The names are those the child actors had in the building's Blueprint before, such as `Door_o3` or `Window_o5_Left`; the list **Holders** has them all, and **Openings** the opening of each in the same order.
- Set **KeepNear** to true and call **Check** to make a building's doors and windows real at once, wherever the player is, for example before a scripted scene; set it back to false to let them go when the player is away.
- Set **Watcher** to any actor, such as a camera or another pawn, to measure from it instead of the player's pawn. With no pawn and no watcher nothing changes.
- **NearDistance** and **FarDistance** are the distances in centimetres from the building's origin, already including how far its farthest door stands from it.
- The real doors carry the same tags as before (`Plynth.Door`, `Room:<id>` and the others) on their child actor components in `BP_<Building>_Openings`. The still leaves carry `Plynth.StaticLeaf`.

Your own door or window class needs one static mesh component tagged `PlynthLeaf` that shows the leaf mesh it is given; Plynth moves it to the still leaf's place and back. A class without it stays a real actor everywhere, and the link report names it. A door whose building went still and came back keeps its leaf where it was, but its **IsOpen** reads false until it is opened or closed again. Each player's machine makes the doors near its own pawn, so in a game with a dedicated server use **always**.

### PCG and World Partition

Each building Blueprint holds what PCG needs to place it:

- **Footprint**, a closed spline of the ground floor outline with the component tag `PCG.Footprint`.
- **FrontDoor**, an arrow at the main entrance pointing outward, tag `PCG.FrontDoor`, so a graph can turn buildings to face a street.
- Actor tags: `Plynth.Building`, `Size.Small`, `Size.Medium` or `Size.Large` (ground floor under 100, under 300, or 300 square metres and more), `Floors.<count>`, `Style.<style>` when an interior style was applied, and `Type.<type>` when you set **Building type** in **Game settings** (`plynth link unreal set --building-type House`).

A small PCG graph that scatters Plynth buildings without overlap:

1. Make a PCG Graph and a PCG Volume over the area. Turn on the PCG plugin first if your project has it off.
2. **Surface Sampler** on the landscape, with **Points Per Squared Meter** low and **Point Extents** about half the width of your largest building, so each point stands for a whole plot.
3. **Self Pruning** with **Large to Small**, which removes points whose extents overlap, so no two buildings touch.
4. **Spawn Actor** with **Template Actor Class** set to `BP_<Building>`. For a mix, give each kind of building its own Spawn Actor after a **Random Choice** node.
5. To face a street, turn the points with **Transform Points** before spawning. A copy at rotation 0 has its FrontDoor arrow pointing where the front door faces, so add the street's direction minus that arrow's angle.

Your graph or game code can read the actor tags of the spawned copies (Actor Has Tag) to treat small houses, shops or styles differently.

**World Partition.** In **Game settings**, **Stream with World Partition** (on by default) lets placed copies load and unload with the grid, and **HLOD layer** names the layer that merges far copies into one cheap mesh, for example `/Game/Plynth/HLOD_Plynth_Buildings`. Plynth makes that layer when it is missing, as a mesh approximation layer. Both settings are on the Blueprint, so every copy follows them. They only do something in a World Partition level (File > New Level > Open World, or a level with World Partition turned on); the HLODs are made by Build > Build HLODs. Interiors are put on their own data layer by **Rooms as separate meshes** in the Export options block (see "Choosing what to send"). A building with a far version (see the game budget) whose copies stream and that has no **HLOD layer** goes into Plynth's own layer, `/Game/Plynth/Classes/HLOD_Plynth_Far`, which shows each far version as it is beyond the loading range.

**Many copies in one level.** A test city of 500 copies of three buildings cost about 145 draw calls for each copy, most of them the visibility test Unreal runs for every ordinary mesh. A send now keeps that low and the building looks the same up close. Three settings in **Game settings** control it:

- **Nanite** (on by default): every opaque mesh of the building uses Nanite with all its triangles and a full detail fallback. Glass never does. Off: no mesh uses Nanite. The command line is `plynth link unreal set --nanite on|off`.
- **Distance versions without Nanite** (on by default): meshes that do not use Nanite, such as glass, get two distance versions Unreal Engine makes at half and a quarter of their triangles. The mesh itself is never changed, and meshes under 1000 triangles, meshes with distance versions of their own and meshes the export sent versions for are left alone. `plynth link unreal set --lods on|off`.
- **Lights fade at** (40 m by default): each light fades out at this distance, lights outside the rooms at twice it, so a street of buildings does not light every room. A light inside the rooms stays on until the windows glow on their own (the far glass from 60 m or the far version), so at night the windows never go dark on the way out. **Never** keeps every light on at any distance. `plynth link unreal set --light-distance 40` or `off`.
- **Light brightness** (Auto by default): how bright the building's lights are. Auto follows the level's sun, or its moon at night. A number multiplies the real lumens of every light instead. See "How bright lights are". The command line is `plynth link unreal set --light-scale`.
- **Shadows per room** (1 by default): how many lights in one room cast shadows. The room's main light keeps its shadow first, then its strongest light; the others light the room without shadows. Outside the rooms only main lights cast shadows, and lights below 100 lumens never do. Unreal draws at most 16 shadowed lights on one spot and draws blocky shadow patches past that, and the send warns when the building comes near. **Every light casts shadows** gives every real light a shadow with no limit, as before 0.6.1. A light's own shadow choice and a light budget that is on win over both. The command line is `plynth link unreal set --shadows-per-room 1` and `--light-shadows all`.

**How far lights reach.** A light in a room reaches no further than the far corner of its room. A light outside every room reaches at most 4 m and stops just past the wall in front of it, so a garden lamp or a gate light lights a patch of the wall instead of the whole wall. A wall light outside the house shines away from its wall and a little down, instead of half into the wall.

**Lights only near the camera.** Since 0.6.0 a building whose lights fade out also holds a component **NearLights** (class `BPC_PlynthNearLights`). While the game runs it looks twice a second how far the camera is from the building. When the camera is farther than any of the building's lights could still show (a light's fade distance, plus how far it stands from the building's origin and how far it reaches, plus 20 m), it hides the lights in the game, which takes them out of the scene, and brings them back before the camera comes that close. A light that far has already faded out, so the picture does not change. In a test city of 500 buildings with 7,151 lights, taking every light out of the scene saved about 1.4 ms a frame; NearLights keeps only those of the buildings near the camera. At night the glow of the far glass and the rooms behind the windows show from far away as before. In the editor, when the game is not running, it does nothing, so the level looks the same while you design it. With **Lights fade at** set to **Never** a building gets no NearLights component. The light switch keeps working, since NearLights only sets **Hidden in Game** and the switch turns lights on and off with their visibility. For game code:

- Set **KeepNear** to true to keep the building's lights in the scene wherever the camera is.
- Set **Watcher** to an actor to measure from it instead of the first player's camera. With no camera and no watcher nothing changes, as in Simulate. In split screen it measures from the first player's camera, so set **KeepNear** or **Watcher** for buildings the others see close up.
- **NearDistance** and **FarDistance** are the distances in centimetres from the building's origin within which the lights come back and beyond which they hide. When `r.LightMaxDrawDistanceScale` is above 1, both grow with it.
- Lights of your own **Light class** are left alone.

The send's check `near_lights` makes sure no light of the building could show beyond the distance where NearLights hides them.

Without any setting, a send also joins components that show the same mesh with the same materials into one instanced component, makes the parts that never move static when the project has no baked lighting (as in Unreal 5.8's own templates) so their shadows stay cached, leaves the shadow off small props in the rooms (up to 0.5 m), and gives props without a cull distance the one of their size class (the project's cull budget when it is on, else 10 m up to 0.15 m, 25 m up to 0.5 m and 60 m up to 1.5 m). Doors, windows and lights stay movable. Every mesh keeps its shadow cached until it moves, small glowing pieces such as bulbs light their room in Lumen, and with an HLOD layer but no far version the inside of the building and the props stay out of the HLOD mesh, as does glass that has a far opaque twin. The send's Nanite check says how many meshes use Nanite. Nanite needs shader model 6: a project whose Windows shaders are SM5 only (Project Settings, Platforms, Windows, D3D12 Targeted Shader Formats) draws the full detail fallback of every Nanite mesh instead, and the send says so in its notes. Unreal 5.8's own templates have SM6. Meshes without Nanite, such as glass, each cost Unreal one occlusion query every frame they are in view, which adds up with many copies (about 9,900 a frame in the 500 copy test). Setting `r.HZBOcclusion=1` under `[SystemSettings]` in your project's `Config/DefaultEngine.ini` makes Unreal test them all in one pass instead, with the same picture. Plynth never changes your project's settings files, so a send to a project without it says so in its notes. Doors and windows are still meshes away from the player (see "Doors, windows and lights for your game").

**Small parts joined for each floor.** Unreal pays for every mesh component in every frame, however small its mesh, and a city of buildings with a component for each trim and post adds up (about 49,000 in the 500 copy test). Since 0.6.0 a send joins the small parts that never move into one mesh for each floor: trims, bands, frames, surrounds, rails, posts, rafters, slat screens, the still frames of doors and windows and every other Plynth-made part up to 4 m long. Each joined mesh holds at most four materials, so every material keeps its own colour lane and the building looks exactly as before; a floor with more materials gets a second mesh. Every part keeps its own simple collision inside the joined mesh. Furniture and other props (which keep their own shadow and distance rules), stairs, gates, lights and glowing parts, bigger parts such as canopies and decks, library assets you swapped in and the doors and windows that open keep components of their own, and a swapped part still arrives as its asset. With a kit that replaces the walls, the wall, floor and ceiling pieces it places join the building's walls, floors and ceilings meshes of their floor instead of being placed one by one (a kit stair stays a placed piece). Walls, floors and ceilings stay separate meshes for Lumen, and the glass stays in its one glass mesh. A change to one part sends only its floor's joined mesh again. Plain GLB exports are not joined. **Merge small parts per floor** under **Send options** in the Unreal Engine card (on by default) turns this off for games that look up trims or kit pieces one by one; the command line is `plynth link unreal set --merge-parts off`.

### Updates after a build

After the first send, Plynth remembers which Unreal project you sent to. With **Auto sync** on, every good build syncs the building by itself, sending only what changed, and the assets are updated in place. Anything in your level that uses them keeps working. A mesh or material the building no longer has is removed from its folder.

**Lighter small props, packed level and shared materials.** These game settings and changes are new in 0.5.5:

- **Lighter small props** (on by default): props up to 0.5 m do not darken their surroundings through Lumen's distance fields, and very small props (up to 0.15 m, such as cups and pens) cannot be bumped into or traced. Larger props, and every part of the building itself, keep their collision. The command line is `plynth link unreal set --cheap-small-props on|off`.
- **Also send a packed level** (off by default): the send also makes `LV_<Building>_Packed`, a level of the building's still meshes, and `BPP_<Building>`, a Packed Level Actor made from it, and places one copy beside the building's. It is for static buildings nobody enters and has no lights, real doors or windows or interior. If your Unreal version has no way to make one, the send still works and says so. `plynth link unreal set --packed-level on|off`.
- **One glass mesh, and the shell in three parts.** A send makes one glass mesh for the whole building and cuts each floor's shell into walls, floors and ceilings, so the engine's lighting sees each surface on its own. Mesh names are `SM_<Building>_<floor>_<Walls|Floors|Ceilings>[_Inside][_Glass][_n]`, and the building's glass is `SM_<Building>_Glass`. The glass of windows, doors, railings and every other part goes into it too, also for library assets, placed kit pieces and the closed door leaves and window sashes, so every other mesh is drawn with Nanite. When the real doors appear near the player, the building's glass hides the leaves' panes and each real leaf shows its own glass, so it moves with the leaf. Since 0.6.1 the glass mesh is written to a file of its own, so moving, turning or adding an item imports only the glass again, not the walls, floors and ceilings. The send report says how many meshes were imported and how many were skipped as unchanged.
- **Thin walls and slabs.** The send says which walls are thinner than 0.10 m, floor by floor, and which floors have a slab above them thinner than 0.10 m, because light may leak through them in Unreal Engine. Nothing is changed; make them at least 0.10 m thick.
- **Shared materials.** Equal materials of different buildings use one material instance in `Content/Plynth/Shared/Materials` (`MI_<material>_<8 characters>`) and one texture set in `Content/Plynth/Shared/Textures`. Changing a shared instance in the editor changes it on every building that uses it; Plynth then leaves it as it is and lists it as changed. A building whose own `MI_<material>` you changed before this version keeps it. Removing a building never deletes the shared materials and textures, like library ones. "Clean shared materials" below deletes the ones nothing uses. Materials that use the building's own room pictures stay in the building's folder.
- **Shared colours.** Materials that differ only in colour and roughness, such as the same plaster painted another colour, also share one instance, `MI_<material>_Copy_<8 characters>`. Each component that shows it carries the material's own colour and roughness in its Custom Primitive Data, after the six numbers of the variation: four numbers for each of up to four lanes (colour red, green, blue and roughness), and the instance's `CopyLane` says which lane it reads. Up close everything looks as before. Equal materials of other names, such as equal trim sheets whose first trim has another name, use one instance and one texture set too. The far version, far glass, interior windows, kit versions, library materials, an instance you changed and a slot with your own material keep their own instance, and so does every slot when the building is also sent as a packed level. To change one building's colour by hand, change the numbers of the lane on its components; changing the shared instance changes every building that uses it.
- **Two step far chain.** With the far version on and no HLOD layer named, Plynth makes `HLOD_Plynth_Far` (instanced far versions) and its parent `HLOD_Plynth_Far1` (one simplified mesh with baked textures for each 1 km cell, loaded up to 4 km) in `/Game/Plynth/Classes`. Build HLODs in the editor (Build, Build HLODs) to see them. Later sends keep any change you make to these two layers. For Lumen's far field, turn it on in the project (hardware ray tracing and `r.LumenScene.FarField 1`); Plynth changes no project setting. Name your own layer in **HLOD layer** and Plynth leaves it and its parents alone.

**Your copies are kept.** A send never moves, adds or removes a placed copy of the building's Blueprint after the first one. Move the building, place it ten times, build again in Plynth, and every copy shows the new building where you put it. Only things of this building are touched. Your own assets and actors in Unreal, and components you add to the building's Blueprint yourself, are never changed or deleted.

**Every material keeps its own slot.** An asset's materials named like `flowerBox`, `flowerBox.001` and `flowerBox.002` are three materials, each with its own material instance and pictures in Unreal. If a slot still ends on Unreal's default grey material, or on an instance without the pictures its material has, the send report names it in a line that starts with "Error:". After updating to 0.6.1, build the project once more so the build notes each material's own name; the first send then exports the library assets again once.

**Your changes to Plynth's components are kept.** Since 0.6.1 a send notes the values it writes to each component it makes in the building's Blueprint. If you change one of them in Unreal, such as a light's intensity, reach, colour or shadows, a mesh's material override, shadow or draw distance, or a component's place, the next send keeps your value even when the plan changed it, and the send report names the component and the value. Values you did not touch follow the plan. To let Plynth write a value again, set it back to what Plynth wrote, or delete the component and the next send makes it again. A component that becomes an instanced component, because the building now has several equal copies of it, keeps the values you changed too, but not its place. A component that is gone from the plan is removed, with your changes. The first send after the update to 0.6.1 writes every changed component once from the plan, as before, because nothing was noted yet. Changes you make on a placed copy in a level, not in the Blueprint, are Unreal's own overrides and stay as Unreal keeps them.

**When Unreal is closed.** The update is skipped, with the line "Unreal Engine is not open, so the building was not updated." The same happens when another Unreal project is open. Nothing is wrong. Open the project and press **Sync**, or build again.

**One building folder, one project.** A building folder in Unreal belongs to the Plynth project that made it. If a different Plynth project would write into it, for example two projects with the same name, the send stops and tells you to rename the project. Nothing in that folder is changed.

### What changed in 0.5.0

- **The first send after the update is slower.** The saved exports of library assets are made again once, because the cuts above change them. After that, sends are as quick as before or quicker. Plynth exports every missing library asset in one Blender session, and imports meshes and textures in batches.
- **Engine limits are said once.** The link report has a `notes` list. Limits of the Unreal version, such as no displacement output on 5.8, are written there once for each send, not as a warning.
- **A broken door and window Blueprint is made again.** On UE 5.8 a Blueprint that was left half made by 0.4.4 is found broken and made again on the first send, and the check fails if it is still broken.

### Unlink

**Unlink** makes Plynth forget the Unreal project. Later builds no longer update it, and the Export page goes back to asking which editor to use. Everything already in Unreal stays as it is. Press **Send to Unreal** to link again. The first send after an unlink sends everything.

### Remove from Unreal

**Remove from Unreal...** takes the building out of the level open in Unreal. It asks first. Every copy of the building's Blueprint in that level goes, and any loose actors an older Plynth left there. The level is not saved, so you can still undo it in Unreal: save the level when you are sure. The building is then unlinked, so builds no longer put it back.

In the question you can also tick the box **Also delete** `Content/Plynth/<building>/`. Then the building's Blueprint, meshes, materials, textures and door and window Blueprints are deleted too, and so are its kit pieces in `Content/Plynth/Kit` that no other building uses. This cannot be undone. Some things are always kept:

- the shared library in `Content/Plynth/Library`, which other buildings use;
- a kit piece another building uses;
- anything another level or another asset still uses, such as the Blueprint when you placed copies in other levels. It is kept with what it needs, and the last report lists who uses it (`used_elsewhere`);
- the level that is open, also when it is the building's starter level, and anything in the folder that Plynth did not make.

The command line is `plynth link unreal remove`, and `plynth link unreal remove --with-folder --yes` to delete the folder too.

### Clean shared materials

Buildings share material instances and textures in `Content/Plynth/Shared`. Plynth never deletes them when a building changes or is removed, so ones nothing uses any more pile up. **Clean shared materials...** looks through that folder in the open Unreal project, asking the editor what uses each asset. A window lists every instance and texture that no building and no other asset uses, and asks before it deletes them. This cannot be undone. Nothing is deleted when you cancel.

Always kept: an instance or texture that a building's Blueprint, a level or any other asset uses, and everything a kept instance needs, and anything in the folder that Plynth did not make. Buildings are not touched. The button works while an editor is open and no send is running.

The window deletes exactly the assets you saw in its list, and only if they are still unused and the same Unreal project is still the one chosen. When the editor now has another project open, or a listed asset has been used since, nothing of that is deleted and the window says so. The command line is `plynth link unreal clean`, and `plynth link unreal clean --yes` to delete everything unused at that moment. `--yes --only <paths>` deletes just the listed assets, the way the window does.

### The last report

The section shows the report of the last send: when it ran, how long it took, the Unreal project and version, the assets it made, updated or removed, the copy of the building's Blueprint it placed or kept, and a note of how many components it added, changed, removed and kept. It is also saved in the project as `build\links\unreal\link_report.json`, with the editor's own messages in `editor.log` beside it. Look there when a send fails. A skipped update does not replace the last report.

## The quality gate

The checks look at the real objects that go into the files. A plain export runs the checks below, and so does a send to Unreal. The checks for collision and the modular kit belong to the Unreal Engine link. The Export page lists them in a column. Each row has the check's name, a sentence and a mark: blue for pass, an amber outline for a warning, filled amber for a fail, grey for skipped, and a separate mark for error. Click a row to see what it found. Click a finding that names something on the plan, and Plynth switches to the plan and selects it.

"Build is up to date" is judged against the plan of the last successful build, saved in `build\built-plan.json`. A build that failed does not change what counts as built.

| Check | What it looks at | How to fix a fail |
|---|---|---|
| Build is up to date | The plan and the project settings have not changed since the last successful build. | Press Build, then export. |
| Build is complete | The last build left nothing out: no missing assets, no openings that were not cut, no rooms that do not close, no slab, stair or roof that could not be built. Each finding names the item. With no library set, furniture that is left out for that reason alone is a warning in a send to Unreal. | Fix the problems on the Build report window, then build again. |
| Scale and units | The scene is in metres with scale 1, and the walls are the size the plan says, within 1 mm. | Do not change the scale of the model. Build again. |
| Pivots and applied transforms | Every object has a place, turn and scale that can be used: numbers, and not scaled flat. Repeated items share one mesh in the file, placed by their transform. | Set the size of the item the finding names again, then build. |
| Naming | Names are not repeated, use only letters, digits and `_`, and do not start with `SM_` or `UCX_`, which game engines read as their own naming. | Change the name in the plan and build again. |
| UVs | Every textured mesh has UVs. A face whose UVs have no area, or furniture whose UVs overlap, is a warning. | Add UVs in Blender. Walls, floors and ceilings always have them. |
| Texture sharpness | How many pixels of texture each metre of surface gets. A warning below half the median of the building or below 256 pixels per metre, and a warning, not a fail, below a quarter of the median. The finding names the asset and the fix. | Use a bigger texture, or a smaller tile size, for the material the finding names. |
| Triangle counts | A mesh with no triangles fails. A warning above 1,000,000 triangles in one mesh or 10,000,000 in all. | Remove the empty mesh, or use lighter furniture. |
| Clean topology | A mesh with long, thin triangles is a warning, since they can shade unevenly. | Use another asset, or clean the mesh in Blender. |
| Materials and textures | Every mesh has materials, every image file exists, and every base color is an image. A slot that still shows the neutral look is a warning that says "Pick a material for" and the slot's name. | Pick a material for the surface. |
| Groups | Every object of the building belongs to a group, so no file leaves anything out. A group with no object is a warning, since its file is not written. | Move the object into a group. |
| Written files match | Plynth reads the written files back before they replace the last export and checks that each holds its objects once, at the size and place they have in the building. Skipped when nothing was written. | Report it. It means the file is wrong. |

A ceiling set to "No material" shows the neutral look and gives a warning in the Materials check. The export still goes ahead. Choose a material for it to clear the warning.

### Findings that are warnings now

Plynth 0.5.0 stopped blocking exports for things that do not make the files wrong. These are warnings now, so they show in the list but never stop an export or a send:

- A slot that still shows the neutral look (Materials and textures). The finding says "Pick a material for" and the slot.
- Texture sharpness far below the median. A single very sharp item used to make every other item fail. The finding now names the asset and the fix.
- Duplicate textures are found by content, so two pictures that look the same but have different sizes in bytes are still counted once, and a real copy is never missed. You see fewer findings than before.
- Plynth's own shell no longer gives sliver triangle warnings on parts such as cornices, because the ends of those parts are now cut better.
- Sample furniture no longer warns about missing maps.
- The one limit of Unreal Engine 5.8, that the master material has no displacement output, is one line in the link report's notes, not a warning on every send.

### Check error

If a check itself breaks, for example because of a fault in Plynth or in a file it reads, it does not count as a fail of your building. The row gets the status **error**. It names the check, says that the fault is in the check and not in the building, and says why. An error is shown but it never blocks an export or a send. It never counts as a pass either, and its answer is never kept for the next export, so the next export runs the check again.

## Light plan

Plynth can plan the lights of a whole building for you, the way a lighting designer would, in three layers:

- **Main** light gives each room its general level: downlights spaced at half the ceiling height, or one ceiling light in a small room or a bedroom.
- **Task** light falls where something is done: pendants over a dining table or kitchen island, a light bar over kitchen units, lights either side of a bathroom mirror, reading lights beside a bed, a floor lamp by a sofa.
- **Accent** light picks out shelves, wardrobes and walls, low step lights line a hall, and outside the ground floor there are lights beside each outer door, uplights along the walls and bollards along paths.

Each room type has its own rule: a kitchen gets 300 lux at 3000 K, a living room 150 lux at 2700 K, a bedroom 100 lux at 2700 K, an office 300 lux at 4000 K, and so on. The plan reads the room's shape, its doors and windows (nothing goes in front of them) and its furniture (a table gets pendants, a bed gets reading lights), so furnish the rooms first.

In **Properties**, with nothing selected, the **Light plan** group has **Plan lights for the building** and **Clear every planned light**. Select a room to plan or clear only that room. Planning is one undo step, and planning again replaces only the lights the plan placed: lights you placed yourself stay.

Every planned light is an ordinary light: drag it, change its height, swap it for a lamp asset or delete it. Its page in Properties has a **Fixture and beam** group with its fixture, role, facing, output in lumens, colour temperature, IES profile and its level in each scene. Plynth builds its own fitting for each fixture (a downlight, a pendant on its cable, a sconce, a bollard and so on). A lamp in your library in the **Lamp** category, tagged with a fixture's name such as `pendant` or `floor_lamp`, is used instead; one also tagged with the room's interior style is preferred.

### Light scenes

Each planned light has a level in three scenes. By **day** only the main lights of rooms without a window are on. In the **evening** every layer is on with the main lights dimmed to 60 percent. At **night** only the accent lights stay on, low, and the outside lights glow softly. The evening warms every light to at most 2700 K and the night to 2200 K. Choose the scene with **Scene** in the Light plan group; the build, the 3D view, renders and exports all use it. **Every light at full** ignores the scenes.

### IES light profiles

An IES profile is the shape of a real lamp's beam. In Unreal Engine a light with a profile throws the shaped pool of light a real downlight or wall washer does, instead of a plain cone. Plynth makes five profiles of its own (a narrow and a wide downlight, a wall washer, an up and down sconce and a pendant), and the light plan gives each fixture the one that fits. To use a lamp maker's profile, press **Import IES file...** in a light's Fixture and beam group, or run `plynth ies import <file>`: the file is checked and copied into your library's `ies` folder. A lamp asset can carry a profile too (`plynth assets light <asset> --ies <profile>`). The light's brightness stays its lumens unless you tick **Brightness from the profile**. The 3D view and renders show the light without the profile; Unreal Engine shows it.

## Light strips

A light strip is a line of light: an LED strip in a ceiling cove, under a cabinet or a shelf, along a wall or a slab edge, or under the nose of every step of a stair.

### Drawing a light strip

1. Pick the **Light strip** tool (key **K**). It needs a scale.
2. Click along the line you want lit, one point for each bend. **Ctrl** places a point freely.
3. Press **Enter**, right click, or click the last point again to end the strip. **Esc** stops.

For step lights, click a stair instead. The strip follows the stair and lights under the nose of every step. Remove the stair and its step lights go too.

| Kind | Where it goes |
|---|---|
| Cove | Along a ceiling edge, hanging just below its height and shining up onto the ceiling. |
| Soffit | Under a cabinet, a shelf or an overhang, hanging just below its height and shining down. |
| Edge | Along a wall or a slab edge, centred on its height and shining to the right of the line as you drew it. |
| Step | Under the nose of every step of a stair, shining down and forward. |

With the tool active, drag a strip or its points to move them. Delete removes the strip.

### The Light strip group

Select a strip to see its group in the inspector:

- **Kind** can change between the line kinds. Step lights cannot become a line, and a line cannot become step lights.
- **Height** is the height of the line above the floor. Step lights have no height.
- **Power** is in LED watts for each metre. A cove, soffit or edge strip gives light up to 3 W a metre and step lights up to 1 W, so the box stops there for a new value, and a strip saved with more keeps its number. **Total** is the power of the whole strip. **Light** is the light it really gives, in lumens for each metre and for the whole strip, the same numbers `light-strip list` gives. See "How bright lights are" for the rules.
- **Line** shows how many points the strip has and how long it is. **Stair** names the stair of step lights.

If something is wrong, an amber line says what. Step lights whose stair is gone, for example, are left out of the build until you fix them.

### In the build and the game

The build makes a slim housing along the line and lights it with area lights, with the power spread along its length. The housings are in the exported GLB. With gameplay data on, every straight piece of a strip is listed in it for the Unreal Engine link, so a game can switch the lights.

### How bright lights are

Plynth gives every light a real brightness in lumens, by the same rules in the 3D view, renders and Unreal Engine. **Power** counts as LED watts, about 100 lumens a watt, and each kind of light has a ceiling:

- A ceiling light marker gives 50 lumens for each square metre of its room, from 800 (a household bulb) up to 1600. A wall light gives 400 and a standing lamp 800.
- A light strip gives at most 300 lumens a metre as a cove, soffit or edge, and 100 as step lights. A power above 3 W a metre (1 W for step lights) makes it no brighter.
- Downlights and bare bulbs share their room at about 150 lumens a square metre, each between 200 and 1600 lumens and never more than its own watts give.

In Unreal Engine each light reaches only as far as the far corner of its room (by its brightness outside the rooms), and light markers, downlights and cove, soffit and edge strips cast shadows, so indoor light stays in its room and does not show through walls. Step lights cast none; they are small and reach about a metre.

Real lumens only look right beside a real sun of about 100,000 lux. Unreal Engine's template levels, Plynth's starter level and most game levels light the day with a sun of about 10 lux, where a real 800 lumen lamp would outshine the sun and burn walls and ground to white. So every Unreal Engine send scales the lights to the sun of the level that is open:

- A sun of 2000 lux or more counts as physically scaled, and the lights keep their real lumens. Use automatic exposure in such a level, as in real life.
- A dimmer sun gives every light sun/2000 of its lumens: half a percent with a 10 lux sun, so an 800 lumen bulb gets 4. A lit room then gets about a twentieth of the sun's light. By day the lights barely show; at night, with a dim moon and the exposure raised for it, rooms, soffits and windows read lit and warm without glare.
- A level whose directional light is below 3 lux is a night level, and that light is the moon. At night the lamps light the street, so each light gets moon/2.5 of its lumens: 16 percent with a 0.4 lux moon, so a lit room gets about 40 times the moon's light. Rooms, soffits and wall washes read lit and warm, while unlit rooms, lit only by moonlight through the glass, stay dim and blue. Real rooms get 1000 times the moon or more, which no exposure shows without burning them out or losing the street. Use a night exposure about 1 stop above the day's (a fixed exposure, or an automatic one whose range allows it); a much higher one makes moonlit rooms read as bright as lit ones. A moon of 0 counts as 0.4 lux. A level with no directional light is scaled like a 10 lux day.
- Plynth's warm white light colour comes out of Unreal's tone curve almost white, so it is sent as a warm lamp of about 2800 K, the colour of the lit windows far away. Other colours are kept.

The sun is the brightest directional light that lights the sky (Atmosphere Sun Light), else the brightest directional light. The send notes say the factor, and your own light class gets the scaled value in `Intensity`. Lights are set at the send: send again after you change the level's sun or turn it from day to night. The gameplay file keeps the real lumens.

To choose the brightness yourself, set **Light brightness** in the folded **Game settings** of the Unreal Engine card. **Auto, from the level's sun** is the default and follows the rules above. A number multiplies the real lumens of every light instead, by day and by night, and the level's sun is not read: 0.005 gives an 800 lumen bulb 4 lumens, as auto does beside a 10 lux sun, and 1 keeps real lumens. Use it for a level whose sun changes during play or when the lights look too bright or too dim. Set it back to 0 for Auto. The command line is `plynth link unreal set --light-scale 0.005` and `--light-scale auto`.

## Collision

The build makes simple shapes that stop the player walking through things. Each is a closed convex mesh named `<object name>_Collision_<NN>`, for example `f1_Walls_Collision_00`. The plain export leaves them out, because most tools have no use for them. The Unreal Engine link sends them with the `UCX_` names Unreal reads.

- **Walls** are cut into pieces. A piece is convex, so a wall with a doorway becomes a piece left of the door, a piece right of it and a piece over it. You can walk through the doorway. A plain opening gets a piece under it. A **window** does not cut the wall: the glass area stays blocked.
- **Floors and ceilings** get a collision slab 10 cm thick, under the floor and above the ceiling, or as thin as the slab between the floors when that is thinner, so nothing pokes into the next floor. Rooms that are not rectangles are split into several slabs. Columns and holes stay open.
- **Door thresholds** get a slab too.
- **Slabs** between the floors get closed convex pieces from the bottom of the slab to its top. The hole for a stair stays open.
- **Stairs** get one piece for each step, landing and column. A straight stair built from a library asset gets a slope from its first step to its last, and an L shaped, U shaped or spiral one gets shapes that follow its steps, so each can be climbed.
- **Roofs** get sloped convex shapes under the covering, so you can walk on a roof. A flat roof's parapet gets a piece for each face that looks up. Gables and glazing get a thin upright shape 0.1 m deep.
- **Door leaves and window fills** get none.
- **Building parts** (cladding, false ceilings, frames, bands, copings, skirting, cornices, casings and the like) get convex pieces cut from their own shape. A hole or an inside corner stays open: you can walk through a doorway in a clad wall and up a stair through a false ceiling. You can also step into a bay window or a dormer. Decals and the housings of light strips get none.
- **Library assets in place of a part** get a convex hull when they are slim, such as a post, a railing panel or a band, and shapes that follow the model when people pass under, through or over them, such as a pergola, a door surround or door steps.
- **Furniture** gets one tight box around each mesh of the item, which is what a game needs and builds in milliseconds.
- **A model with collision shapes of its own** (see "Engine helpers are left out" under importing models) gets those in place of the box or hull, placed and turned with each copy. A stair asset takes them when there are at least two, since one shape round a whole stair cannot be climbed. An asset shown without some of its parts gets Plynth's collision, since its author's shapes stand for the whole model.

The 3D view does not show the collision meshes. They are sent to Unreal Engine with the `UCX_` names.

## Material slot names

Every surface in the GLB has a material named for what the surface is, so you can give each one your own material in your tool. These are the slot names:

| Surface | Slot |
|---|---|
| A wall face inside a room | `<RoomType>_Wall`, for example `Living_Wall` |
| A wall face outside | `Exterior_Wall` |
| Top and bottom of walls | `Wall_Top` |
| A room's floor | `<RoomType>_Floor`, for example `Living_Floor` |
| A room's ceiling | `<RoomType>_Ceiling` |
| Door and window reveals | The slot of the wall face they follow |
| A doorway's floor strip | The floor slot it follows |
| Door leaf, frame, glass, handle | `Door`, `Frame`, `Glass`, `Handle` |
| Slab edges and ledge tops | `Exterior_Wall` |
| Slab and roof undersides | `Soffit` |
| The sides of a stair well | `Stair_Well` |
| Every part of a stair | `Stair` |
| A pitched roof's covering | `Roof` |
| A flat roof's covering | `Flat_Roof` |
| Roof edges | `Fascia` |
| Gables and parapets | `Exterior_Wall` |
| Sawtooth glazing | `Glass` |

The room type is written with a capital at each word: `guest_room` gives `GuestRoom`. A room with no type uses `Room`. Rooms of one type share slots across the whole building.

If one slot would show two different materials, each gets the material added. With oak floors in one bedroom and tiles in another, you get `Bedroom_Floor_OakPlanks` and `Bedroom_Floor_GreyTile`. A surface with no material gets `_Neutral`. Furniture materials are named `<Asset>_<Material>`, for example `Sofa_Fabric`.

The same names are used in `building.glb` and in the 3D view. Builds from earlier versions used the catalog ids as material names, such as `oak_planks`. Build again to get the slot names, and assign your own materials again once.

## Changing a material in your engine

The slots above are the ones in `building.glb` and in the 3D view. An export goes further: every wall face and every other part of the building gets a slot of its own, so you can put a different material on one wall side, one door or one roof plane in your engine without touching the rest. In a GLB each slot is a material of its own with the slot's name. A send to Unreal Engine keeps parts that are exact copies of each other, such as equal windows, as one shared mesh, so those keep the shared slots.

After an export, the **Material slots** list on the Export page shows each slot with a plain description and a **Copy** button for its name. In your engine, open the mesh's Details panel, find the Materials list and look for that name. In Unreal Engine, paste it into the search box of the Materials list. The same list is on the command line with `plynth export slots`.

Every slot starts with the material it would have shown before, so nothing looks different until you change one.

### Slot names

A name is made from plan ids only. It never holds a room type, a label or a material, so renaming a room or changing a material in Plynth does not rename a slot.

| Part | Slot |
|---|---|
| A wall face | `Wall_<wall>_Left` or `Wall_<wall>_Right`, for example `Wall_w3_Left` |
| Tops and bottoms of the walls of a floor | `WallTop_<floor>` |
| A door or window threshold | `Threshold_<opening>` |
| A door or window part | `Door_<opening>`, `Frame_<opening>`, `Glass_<opening>`, `Handle_<opening>` |
| A room's floor and ceiling | `Floor_<room>`, `Ceiling_<room>` |
| A slab | `SlabEdge_<floor>`, `StairWell_<floor>`, `SlabSoffit_<floor>` |
| A stair, railing or guard | `Stair_<stair>`, `Railing_<id>`, `Guard_<stair>` |
| A roof | `Roof_<floor>_<NN>_<PP>` for each covering plane, and `Fascia_`, `RoofSoffit_`, `Gable_` and `Glazing_` followed by `<floor>_<NN>` |
| Skirting, cornice, casing and sills | `Skirting_<floor>`, `Cornice_<floor>`, `Casing_<floor>`, `Sill_<floor>` |

Left and right are seen when you walk along the wall from its start point to its end. The start is the end where you began drawing the wall. A side that faces two rooms is still one slot. The end faces of a wall go with the side that looks into the same room, or with the left side, and the reveals of an opening go with the left side of its wall.

Furniture and other placed items keep the slots of their own asset, named `<Asset>_<Material>`, so an asset's material called `Glass` is never taken for the building's own glass. Ten placed sofas of one asset share their slots, so a change on the sofa's fabric changes all ten.

### What stays after an update

Plynth never keeps your engine materials. The engine does. When you build and export again and the link updates your project, a slot that has the same name keeps the material you put on it, as long as it is not Plynth's own material or the engine's default.

- **Stays:** a slot whose wall, opening, room, stair or roof still has the same id. Moving a wall, changing its height or thickness, changing a material in Plynth and renaming a room all keep the names.
- **Does not stay:** a wall that you delete, split or redraw gets a new id, so its faces get new slots and start with the plain material. The material you put on the old slot is reported as gone. The same holds for a deleted opening, room, stair or railing.

Some slot names depend on counts that can change. If you add a roof section, the roof numbers of the sections after it can move, and so can the plane number of a covering face when the roof's shape changes. Check the list after such an edit.

## Materials in Unreal Engine

The Unreal Engine link makes real, adjustable materials, not flat copies. Everything below is made inside your Unreal project, under `Content/Plynth/<building name>/Materials/` and `Content/Plynth/Library/`. Switch **Pack with materials** off and none of it is made.

### The materials file

Every export, plain or for a link, writes `export\<Name>_materials.json` beside the GLB files. It lists each Plynth material of the building once, and in a plain export the materials of the furniture and other library parts too (a link lists those in a file for each library asset), with its class (see "Material classes"), its texture files, whether it is opaque, cut out (masked) or see-through (translucent), whether it shows both sides, and the settings below. It also lists every material slot of the meshes and the material each one shows. It does not belong to Unreal: any engine or script can read it, and a link for another engine makes its materials from the same file. `plynth export slots` prints it. Plynth never reads it back.

A cut-out material of a library model also has `opacity_clip`, the opacity level it is cut at: the model file's own level when it names one (a glTF file can), else 0.5. A model file can also say that a material shows both sides or that its see-through parts fade instead of being cut out; Plynth keeps that from import to the engine, so a double sided cloth or leaf shows both sides and a faded material is see-through.

A normal map with 16 bits a channel stays 16 bit from the import to the export, which copies the file as it is. Unreal Engine keeps every normal map in its own two channel normal map format and makes it from the 16 bit values.

### The master material

Unreal gets one master material, `M_Plynth_Master`, in `Content/Plynth/Library/Master/`. Every Plynth material is a **material instance** of it, for example `MI_OakPlanks`, in the building's `Materials` folder, or in `Library/Materials` for a material from the library. There are no separate parents for opaque, cut out and see-through materials any more. Whether a material is opaque, cut out or see-through, whether it shows both sides, and its shading (plain, subsurface, clear coat or cloth) are set on the instance itself.

- Plynth sets on a material instance its textures, its plain values, its size in the world and the glow of light strips.
- A material instance you changed is yours. Plynth leaves it as it is, warns that it did, and does not delete it, even when the material is no longer in the building. Change a Plynth value in Plynth and the instance you did not touch is updated.
- The first send after the update moves a building to the master and removes its old parents and class instances.
- Glass and the other see-through materials keep their own shaders: Unreal compiles a material instance whose blend is see-through apart from the opaque ones, so they look as before while sharing the one master.
- Plynth keeps the master to one material and a short, fixed list of switches, each with a written reason, because every switch can double the shaders Unreal compiles. The link report says how many shader permutations a send uses (for example "This send uses 4 shader permutations of M_Plynth_Master over 12 material instances."), and the self check `shader_budget` fails if the master ever has a switch or a second master that is not on the list.

### Settings

Each material has these settings, all at their neutral value from Plynth. Change them in Unreal on the material instance.

| Setting | What it does |
|---|---|
| `UseWorldMapping`, `WorldTileSize` | Lay the picture on the surface by its place in the world instead of the mesh's UVs. The size is the material's tile size in metres. |
| `Tiling`, `Offset`, `Rotation` | Scale, move and turn the picture. Rotation is in degrees. |
| `Tint` | Multiplies the base color. |
| `RoughnessScale`, `MetallicScale` | Scale the roughness and metallic values or pictures. |
| `CopyLane` | -1 for most materials. 0 to 3 on a shared instance whose colour and roughness each component carries in that lane of its Custom Primitive Data (`PlynthCopyValues0` to `PlynthCopyValues3`). See **Shared colours**. |
| `NormalStrength`, `OcclusionStrength` | How strong the normal map and the occlusion map are. |

### Feature switches

Each switch is off until a material needs it. Plynth turns on, by itself, the ones a material's maps ask for, and fills the pictures. You can also turn one on in a material instance and give it the pictures.

| Switch | Parameters it adds |
|---|---|
| `UseHeight`, `UseDisplacement` | `HeightMap`, `HeightScale`, `HeightMidlevel`, `ParallaxSteps` (depth by parallax), and `DisplacementMagnitude`, `DisplacementCenter` (Nanite displacement). Plynth sets the pictures and numbers but leaves both switches off, because depth costs speed. Turn it on for the materials you want. Plynth keeps your choice on later sends. |
| `UseEmissive` | `UseEmissiveMap`, `EmissiveMap`, `EmissiveColor`, `EmissiveStrength`: a glow, for a TV screen or a light strip. |
| `UseTransmission` | `UseTransmissionMap`, `TransmissionMap`, `Transmission`: how much light passes through. Plynth glass is flat and draws without refraction, so there is no `RefractionIOR` any more. The index of refraction a source material has is still read and kept in the materials file; Unreal Engine does not use it. |
| `UseNightWindows` | `NightLitGlow` (0.3: how bright a lit room glows at night, times its picture; each lit window gets 0.7 to 1.3 times this), `NightDarkGlow` (0.03: the same for a dark room), `NightWindowColor` (a warm lamp of about 2800 K, which tints lit rooms and far glass alike) and `NightWindowStrength` (0.3, for far glass). The values suit a night exposure about 2 times the day's (1 stop); raise `NightLitGlow` and `NightWindowStrength` together in a level with less exposure at night. Only far glass and interior window materials turn it on. See "Day and night in Unreal Engine". |
| `UseSubsurface` | `SubsurfaceColor`, `SubsurfaceOpacity`, `SubsurfaceMap`, `SubsurfaceRadiusMap`, `SubsurfaceScale`: light passing into a surface such as leaves, skin or wax. |
| `UseSheen` | `SheenMap`, `SheenTintMap`, `SheenRoughnessMap`, `Sheen`, `SheenTint`, `SheenRoughness`: the soft edge glow of cloth. |
| `UseClearCoat` | `ClearCoat`, `ClearCoatRoughness`, `ClearCoatMap`, `ClearCoatRoughnessMap`, `ClearCoatNormalMap`: a glossy layer, for varnish or car paint. |
| `UseSpecular` | `SpecularMap`, `Specular`: how strong the highlights are. |
| `UseDetailNormal` | `DetailNormalMap`, `DetailTiling`, `DetailNormalStrength`: a fine normal map laid over the first. |
| `UseMacroVariation` | `MacroVariationMap`, `MacroScale`, `MacroStrength`: a large soft pattern that breaks up repeats. It has a noise picture ready. |
| `UsePackedORM` | `ORMMap`: one picture with occlusion in red, roughness in green and metallic in blue, in place of the three. |
| `UseShapeWear` | Reads the baked `Plynth_Shape` vertex colours, so the variation's dirt goes into real corners and its wear onto real edges. Plynth turns it on for the building's surfaces when **Wear from the building's shape** is on and the building has no painted weathering (a mesh has one set of vertex colours in Unreal, which then holds the weathering). |
| `UseInteriorMapping` | `InteriorAtlas`, `InteriorGrid`, `InteriorRoomSize`, `InteriorLight`, `InteriorReflection`: a window that shows a room picture with depth that follows the view. Plynth makes these instances, `MI_<name>_Interior`, for the glass of a building with **Fake interiors** on. |

Open a material instance, tick the switch and fill the parameters that appear. Something a material has that the master cannot show exactly is listed as a warning when you import it, so nothing is lost without a word.

### Day and night in Unreal Engine

Plynth makes a material parameter collection, `MPC_Plynth`, in `Content/Plynth/Classes` on the first send with materials. It holds `NightAmount` (0 is day, 1 is night) and `LitShare` (0.6: the share of lit windows). Set `NightAmount` with the Blueprint node **Set Scalar Parameter Value** (collection `MPC_Plynth`) or in a Level Sequence, and windows of buildings with fake interiors and the far glass light up. Each placed copy gets its own lit windows, and a room seen from the front and from the side of a corner is lit apart. Lit rooms glow warm, a little brighter or dimmer from window to window, and stay just under white at a night exposure. At night a room picture shows only by this glow: the moonlight that falls on the window does not light it, as it would not light much of a real room, so unlit rooms read dim. Plynth never changes values you set in the collection. At `NightAmount` 0 everything looks as before. Real interiors (the interior data layer) keep their own lights.

When you turn a level to night, make sure its sky light captures the night sky: keep **Real Time Capture** on, or press **Recapture** on the sky light after the change. A sky light that still holds the day sky makes every window mirror a pale day sky and lights walls with daylight, so lit rooms and the warm glow of the lamps hardly show behind the glass. Send the building again after the change too, so its lights match the night (see "How bright lights are").

Far buildings glow at night too. When a send has a far version and the building has glass, Plynth writes a glow picture beside the far picture (`House_Far_Glow.png`) and the far material lights its windows with `NightAmount`, using `LitShare` to pick the lit ones. A window far away and up close follows the same rule, so they are lit or dark together for a copy placed at the origin; other copies shift their lit windows a little, so a street of copies is not identical near and far. By day nothing changes. Beyond the far layer's range, the simplified mesh of `HLOD_Plynth_Far1` is baked with `NightAmount` at 1 and shown with the real night amount, so far cells light up as well. An Unreal Engine without the modifier for this keeps those far cells dark at night, and the send says so. There is no new option and no new report key; a building with no glass has no glow picture.

**Windows follow their room's lights.** Since 0.6.0 each window knows the room behind it, and at night it glows only while a light of that room is on: turn a room's lamps off in your game, with their visibility or a brightness of 0, and its windows go dark up close and on the far glass while the other rooms stay lit; the far version, beyond 200 m, dims all its room windows by the share of the rooms with lamps that are off. Rooms without Plynth lamps stay dark at night. The building's **NearLights** component does this by itself: it looks at the lights every half second while the camera is near and every eight seconds while it is far, and only writes when a room changed, so a city costs next to nothing. Games that drive rooms themselves call **SetRoomLights** (a room id such as `r3`, and on or off) or **SetBuildingLights** (on or off) on the NearLights component; SetRoomLights can also light a room that has no lamps. `LitShare` now only picks the lit windows of glass that has no room: buildings sent before 0.6.0, glass that faces no room, and HLOD cells far away. A building whose lights never fade out (Lights fade at **Never**) has no NearLights component, so its windows keep the rooms lit at the send: rooms with lamps lit, the others dark.

### Variation, far glass and fake interiors

Under **Variation and windows** in the Unreal Engine card are three choices that change how the building looks in Unreal without a new mesh or material. All are off, or at values that change nothing, until you set them, except the cheap glass, which is on from 60 m.

- **Variation**: **Tint** multiplies every colour (red, green and blue, 1 changes nothing), **Wear** wears the edges, **Dirt** dirties the corners and **Random** lets each placed copy vary by where it stands, so copies placed by hand or by PCG differ. **Changes** picks **Every copy** (the Blueprint) or one placed copy, added by the label it has in the Unreal level with **Add copy**; that copy's own values are set at the next send or sync while its level is open, and stay with it in the level. In Unreal the values are each component's Custom Primitive Data, six numbers (tint red, green, blue, wear, dirt, random), which you can also change on any copy by hand, and an instanced part can carry its own per instance. With **Wear from the building's shape** on, the wear and dirt follow the real edges and corners.
- **Cheap glass far away**: see-through glass is one of the costliest things to draw. It is on by default at 60 m; untick it to keep see-through glass at every distance. From the distance you give, each part of the building with glass is drawn as a twin, `<part>_Far`, with an opaque, reflective glass in the mean colour of the rooms behind it, and the see-through part stops at that distance. Only the glass changes on the twin: a library asset such as a car keeps the material of each of its other slots. Up close nothing changes, and the send's check `far_ranges` fails if a part and its twin, or the building and its far version, would ever show at the same time. The Unreal Engine card also says whether the far version of the building is on (Export budget changes it).
- **Fake interiors**: for a building nobody enters, the windows show rooms instead of glass. The send renders a picture of each of the building's largest rooms, at most eight, seen from outside their long wall, into one atlas, `Textures/T_<Building>_Interiors.png`. **Pictures** can instead take PNG or JPEG pictures from a folder of your library. Each window cell picks one room and its walls, floor and ceiling move with the angle you look from. The atlas stays loaded whole in Unreal, one picture per building, so the rooms are never blurred. Plynth takes the pictures itself, which makes the first send of a furnished building longer; an unchanged building is not pictured again. The building's real rooms are still sent, so the choice can be undone at any time. With fake interiors on, the far glass has nothing left to do for that building.

On the command line these are `plynth link unreal set --tint`, `--wear`, `--dirt`, `--random` (with `--copy <label>` for one placed copy and `--copy-clear <label>` to forget it), `--far-glass <metres>|on|off`, `--fake-interiors on|off` and `--interiors-folder <folder>|rooms`.

A shared kit piece has its UVs in metres, since it is matched by shape and carries no material of its own, so Plynth gives a kit component the version of each material with the tile size in its tiling, `MI_<name>_Kit`. A kit wall shows its texture at the same scale as the rest of the building.

### Swapping a slot

To put your own material on one part, open the mesh in Unreal, find the slot in the Materials list (see "Changing a material in your engine") and choose your material. At the next send Plynth leaves a slot that holds a material of yours, a material that is neither Plynth's for this building nor the engine's default, and puts it back after the mesh is imported again. The last report lists each such slot as **kept**, or as **gone** when its wall or part no longer exists. The command line prints the same list as `user_slots`.

Plynth's own instances (`MI_<name>`) are not swaps. An older build's `MI_<Slot>` assets are removed at the next send, like any asset the building no longer has.

## Importing the GLB into another tool

This is advice, since Plynth does not run your tool. Import `<Name>.glb`, or every group file, with these steps:

- A GLB has its pictures inside. If you wrote them out, keep the `Textures` folder beside the file when you import.
- Each object stays its own mesh, named as in the file, for example `f1_Walls` or `sofa_i1`. Keep them separate if your tool offers a combine option.
- The group files all share the building's origin, so import them at the same location and they line up.

Repeated furniture shares one mesh in the GLB, placed once for each copy, so ten identical chairs are one mesh used ten times. The Unreal Engine link (see "Unreal Engine link") does the Unreal import for you and uses the Unreal naming rules (`SM_` meshes, `UCX_` collision, `T_` textures).

## Furniture materials

When you import a model, Plynth gives each of its materials the same image maps a catalog material has: base color, normal, roughness, metallic and opacity. Metal and glass on furniture then show in the 3D view and in the exported file. Images the model already used are copied as they are. A material made of nodes, such as noise, is drawn into an image over one square. A material that depends on the object's own coordinates looks a little different once drawn, and the import warns "material approximated".

Assets imported in earlier versions have no maps. Rescan lists them, and Plynth makes the maps once, in the background, from the asset's own model file. Hand edits you made to the asset stay.

## Add the sample shapes

Plynth comes with sample opening shapes, such as a keyhole, in `samples\shapes`. A new library gets copies in its `shapes` folder. For a library you made earlier, use **Catalog > Add the sample shapes**. The status bar says how many were added. Files already there are never replaced. The shapes then show in the opening shape picker. See "Shapes".

## When a plan image is missing

If the file of a plan image has been moved or deleted, Plynth still opens the project and still lets you edit and save it. The image path stays in the plan. After a save, the status bar shows in amber: "The plan image plans/floor1.png is missing. Its path was kept." Put the file back in the project's `plans` folder, or set another image, and the warning goes away. The plan view shows "The plan image ... could not be opened." until then.

## When the command line is editing

A script or another program can edit the project while Plynth has it open. To keep your work and its work apart, it first begins an edit session. While one is active:

- A banner under the title bar says "Being edited from the command line by <name>. Changes appear here as they are saved."
- The plan is dimmed. Undo, Redo, Save, Save as and the floor tab's Set plan image are disabled. New project and Open project still work.
- The Scale, Wall, Opening, Room and Furniture tools, Delete, dragging in the plan and the wall view, and every box in the inspector are disabled. You can still click to select and look.
- Changes appear on screen within a second, with the zoom and position unchanged.
- When the session ends, or after 5 minutes without a command, the plan reloads once and becomes editable again.

A project you open while a session is active starts read only. The recovery question waits until it unlocks.

**Unlock now.** The button on the banner ends the session at once. Plynth asks first: "Unlocking ends the command line session. Its next edit will be refused until it begins a new one." Use it when a script has stalled or you want the project back.

If the app has unsaved changes, a script cannot begin a session. It has to wait until you save or discard.

**Builds and exports from the command line.** When a script runs `plynth build` or `plynth export` on the project you have open, with or without a session, the top bar shows it as it runs: "Building from the command line" or "Exporting from the command line", the step it is on and a progress bar, as for a build of your own. Build and the export buttons are off until it ends, because only one build or export runs at a time. **Cancel** asks it to stop, the same as `plynth build cancel`. When a build ends, the Problems tab shows its report, the 3D view loads the new building and opens by itself, and the status bar says "Built from the command line." If it failed, the state chip says "Build failed". When an export ends, the Export page shows its report and the view stays as it is. A build or export that was cancelled leaves the last one as it was, and the status bar says so.

**Changed outside Plynth.** In the rare case that the files change while you have unsaved edits and no session is active, Plynth asks "The plan was changed outside Plynth. Load the new version? Your unsaved changes will be lost." Choose Load to take the new version, or Keep mine to keep working. Keep mine means your next save overwrites the outside change.

The commands and the exact rules are in the [Command line guide](CLI_GUIDE.md).

## The terminal

Plynth has a terminal built in, so you can run commands without leaving the window.

- It is the **Terminal** tab of the inspector on the right. Open it with Ctrl+`, **View > Terminal**, the Terminal row in the tool rail or the **Terminal** button in the status bar. The same key hides it. Hiding keeps the shell running with its history.
- It starts your shell in the project folder. With no project open it starts in your projects folder from the setup check, or in your Documents folder when none is set. It uses PowerShell 7 if installed, else Windows PowerShell, else the Command Prompt.
- `plynth` works there without a path, so you can run `plynth project info` or `plynth session begin` straight away.
- Drag the left edge of the inspector to make the terminal wider.
- Closing or switching the project ends the shell. If a program is still running, Plynth asks first: "A program is still running in the terminal. Closing the project will stop it."
- If the shell exits by itself, the terminal says "The shell ended. Press Enter to start a new one."

While the terminal has focus, nearly every key goes to the shell, including Ctrl+S, Ctrl+Z and Ctrl+O. They do not save, undo or open anything in Plynth until you click outside the terminal. Ctrl+C copies when text is selected and otherwise stops the running program. Ctrl+V pastes, and Shift+PageUp and Shift+PageDown scroll back. The full list is in the [shortcuts](SHORTCUTS.md).

The terminal shows program output in its own set of colors, so colored text from tools looks right.

## Generators

A generator is a small script that made a piece of the building in Blender from a few values, such as a railing of a given length. **Since 0.7.0 generators are not built.** The build runs without Blender, so it leaves a generator item out with the warning `generator_unavailable`. You can still place generator items and change their values, and a plan keeps them. For a part that is built, use the **Column**, **Railing** and **Slat screen** tools or an asset from the library.

**Placing one.** Open the furniture picker with the Furniture tool (P) and click on the plan. The first list has a **Generators** row. Pick it to list the generators, and point at one to see its size and its parameters. Click it to place it at the cross. A generator item is drawn and moved like any other item, and its footprint follows its size.

**Its values.** Select the item. The inspector shows **Generator parameters**, one box for each value the generator declares: numbers in metres or degrees, whole numbers, on and off switches, choices and materials. A change is one undo step. **Reset to defaults** gives every value its default. When the generator file changed since you placed the item, **Update** keeps the values that still fit and gives the rest their default, and the panel says what changed.

**The generators folder.** Generators are the `.py` files in the `generators` folder of your library. A new library gets the sample generators. For a library made earlier, use **Catalog > Add the sample generators**. Files already there are kept. **Catalog > Open the generators folder** opens it in Explorer, and **Catalog > Reload generators** reads it again after you add or change a file. A file that cannot be read is left out and the others still work. `plynth generator list` names each file it left out and why.

The file format is described in [Writing generators](GENERATORS.md).

## Help

**Help > Help** (F1) opens the Help window. Its pages are the files in the `docs` folder that comes with Plynth, so the help in the app and the files are the same.

- The **Contents** column on the left holds the pages: Getting started, User guide, Keyboard shortcuts, CLI developer guide, AI integration guide, Writing generators, Opening old projects, About and licenses, and Setup check. A page whose file is missing is left out.
- Type in **Search help** to find words in every page. A hit in a heading comes first, then the other hits in page order. Each hit shows the page, the heading above it and the line. Click one to open the page at that heading.
- Links to other pages open in the window. Links to web pages open in your browser.
- **Back** (Alt+Left) and **Forward** (Alt+Right) step through the pages you saw.
- **Ctrl+F**, or **/**, moves the cursor to **Search help** from anywhere in the window. **Esc** clears the search.
- The pages are shown at a comfortable reading width, with styled code blocks, tables and notes.
- **Setup check** in the list opens the setup check. See [Setting up Plynth](SETUP.md).

The help links on the home screen open the same window.

Every button and field also has a tooltip with its name and, when it has one, its shortcut. Hold the mouse over it to see it.

### About and licenses

**Help > About Plynth** opens About in the Help window. It shows the version, the licenses and the third party notices.

- Plynth's source code is free software under GPL-3.0-or-later. The program includes Qt Quick 3D and Qt Quick Timeline, so the program you run is distributed under GPL version 3.
- The sample plans, models, textures, materials, shapes and sample projects are dedicated to the public domain under CC0 1.0. The scripts and generators among the samples are GPL-3.0-or-later code. The logo and the program icon are not part of the CC0 samples.
- The notices list every library, font and data file Plynth ships that was not written for it, with its license and copyright. Click a license text in the list to read it in full.

The texts are also in the `licenses` folder beside the program, and the notices file there is `THIRD_PARTY_NOTICES.md`.

## Samples

Plynth comes with samples drawn for it: plan images, furniture models, materials, an opening shape, generators and, when present, whole sample projects. They are dedicated to the public domain under CC0 1.0, so you may use them for anything.

- **Sample projects** on the home screen open a copy of the sample in your projects folder, named after it: "Apartment", then "Apartment (2)". The sample itself never changes. If the project uses items your library does not have yet, add the sample items and build.
- **Catalog > Add the sample items** imports every sample model and material with the license CC0 and copies the sample shapes and generators into your library. An item the library has already is skipped and keeps its own license.
- **Sample plans** on the home screen open the New project window and start the new project with that sample as the plan image of floor 1.

### The lamp lab

The **Lamp Lab** sample project is two rooms with eleven lamps of every kind Plynth has to fix and light: two pendants, a three bulb pendant, a ceiling tube, a light strip, a downlight, two wall sconces, a wall spot, a floor lamp and a table lamp on a table. Two of them are stored the wrong way round in their files, a pendant upside down and a sconce with its wall plate at the bottom, so the import has to find their mounting face and turn them. The lamps are sample models made for Plynth, each with a glowing material named `Bulb`.

To try it, add the sample items, give each lamp its bulb with `plynth assets light <id> --bulb-slot Bulb` (for example `lamp_pendant`), open the sample and build. `plynth assets lamps` then shows for each lamp the face it is fixed by, its bulbs and its lights, and names anything wrong: a lamp that still needs a turn, a light outside its bulb, or fewer lights than bulbs. See the CLI guide.

## Author and the license report

The assets and materials catalogs have an **Author** field under License. Type who made the item and press Enter. It is empty when unknown. Items imported from BlenderKit get their author from the store.

**Also write the license report** on the Export page makes every export write two more files beside the GLB: `<Name>_licenses.json` and `<Name>_licenses.txt`. They list every asset and material the last build used, with its name, where it came from (the file name or the web address, never your folders), its author and its license. An asset whose own files named a title, author or license has those words in the report as well, so the credit a license such as CC BY asks for can be copied from it. The switch is saved with the project and is off for a new one.

- The report describes the last build, so build again after you change the plan. Without a build the export goes on and the tab says why no report was written.
- Notes in amber point at items with an unknown license, a CC BY item with no author, an item that is no longer in the library, or a personal use license. They never block an export.
- Materials inside an asset are covered by that asset. Generators are not built, so they are not listed.
- The report lists what Plynth knows about each item. It is not legal advice.
