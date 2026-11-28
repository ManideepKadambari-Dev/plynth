"""Makes the sample project samples/projects/modern-villa with plynth commands.

It works in a scratch folder like make_sample_projects.py: a library with the sample items, then the villa from the
plans villa-01-ground.png and villa-01-upper.png (detection, glass walls, cladding, a stair, roofs, a canopy, a deck
and a balcony with glass railings, light strips, the site, furniture and materials). Only the project files are
copied into samples/projects, and the villa is added to the projects list of samples.json.
Run it in a shell whose PLYNTH_CONFIG_DIR and Blender variables keep it away from your own settings:

    python samples/tools/make_villa_project.py --plynth <plynth.com> --scratch <empty folder>
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import make_sample_projects as base  # noqa: E402

# Materials of the villa. Swap a value here when a better sample material is in the library.
TIMBER = "timber_cladding"
STONE = "stone_cladding"
PAINT = "white_paint"
RENDER = "light_render"
METAL = "brushed_steel"
SOFFIT = "wood_soffit"
GATE = "timber_cladding"
# The face of the front wall the slat screens stand on, seen from the wall start toward its end.
SCREEN_SIDE = "left"

# Sample ids use only a to z, digits and "_", so the folder keeps the dash and the id does not.
PROJECT = {"id": "modern_villa", "folder": "modern-villa", "name": "Modern Villa",
           "description": "A modern two floor villa with a stone tower, a glass balcony under a thick green roof frame, "
                          "timber slat screens, sliding glass doors, a timber gate, light strips and a landscaped site.",
           "image": "villa-01-ground.png"}


# Returns the opening of a floor of a type whose centre is the nearest to a point.
def opening_at(plynth, floor, kind, x, y):
    openings = [o for o in plynth.run("opening list", "--floor", floor)["openings"] if o["type"] == kind]
    return min(openings, key=lambda o: abs(o["centre"]["x"] - x) + abs(o["centre"]["y"] - y))


# Returns the wall of a floor whose middle is the nearest to a point.
def wall_at(plynth, floor, x, y):
    points = {p["id"]: p for p in plynth.run("point list", "--floor", floor)["points"]}
    walls = plynth.run("wall list", "--floor", floor)["walls"]

    def distance(wall):
        a, b = points[wall["from"]], points[wall["to"]]
        return abs((a["x"] + b["x"]) / 2 - x) + abs((a["y"] + b["y"]) / 2 - y)

    return min(walls, key=distance)


# Sets the glass fill of a wide opening and takes its sill down to the floor.
def glass_wall(plynth, floor, x, y):
    opening = opening_at(plynth, floor, "window", x, y)
    plynth.run("opening set", opening["id"], "--fill", "glass_wall", library=True)
    plynth.run("opening move", opening["id"], "--sill", 0)


# Detects a floor and gives each detected room the type of the plan room whose middle it holds.
def detect_floor(plynth, floor, types):
    plynth.run("detect", "--floor", floor, "--max-opening-width", 7.5, "--apply")
    rooms = plynth.run("room list", "--floor", floor)["rooms"]
    found = {}
    for (x, y), key, type_id in types:
        room = next(r for r in rooms if r["id"] not in found.values() and base.near_room(plynth, floor, r, x, y))
        plynth.run("room set", room["id"], "--type", type_id)
        found[key] = room["id"]
    return {key: next(r for r in plynth.run("room list", "--floor", floor)["rooms"] if r["id"] == value)
            for key, value in found.items()}


# Runs a step that only dresses the rooms and goes on when it finds no clear place.
def optional(step, *args, **kwargs):
    try:
        return step(*args, **kwargs)
    except SystemExit as stop:
        print("  skipped: %s" % stop)
        return None


# Clads the first stretch of a wall, counted from the wall's end that lies at the building corner.
def clad_corner(plynth, floor, wall, length, corner_is_first, material):
    start, end = (0.0, length) if corner_is_first else (wall["length"] - length, wall["length"])
    plynth.run("cladding add", "--wall", wall["id"], "--side", "outside", "--from", start, "--to", end,
               "--material", material, "--depth", 0.04, library=True)


# Adds a U stair along the right wall of the stair hall, at the first place that reports no problem.
def add_stair(plynth):
    for x, y in ((18.3, 5.4), (18.3, 5.8), (18.2, 6.2), (17.15, 5.0)):
        stair = plynth.run("stair add", "--floor", "f1", "--x", x, "--y", y, "--rot", 0, "--type", "u_shape",
                           "--width", 0.9)
        if not stair["problems"]:
            return stair
        plynth.run("stair remove", stair["id"])
    raise SystemExit("No stair fits the hall.")


# Places an asset at the first of some places that the build accepts, and goes on when none does.
def place_any(plynth, asset, floor, room, places):
    for x, y, rot in places:
        done = plynth.run("place", asset, "--floor", floor, "--room", room, "--x", x, "--y", y, "--rot", rot,
                          "--strict", allow_refusal=True, library=True)
        if done:
            return done
    print("  skipped: no place for %s in %s" % (asset, room))


# Makes the villa in the project folder.
def make_villa(plynth, folder, sizes):
    base.new_project(plynth, folder, PROJECT["name"], "villa-01-ground.png")
    plynth.run("floor set", "--floor", "f1", "--name", "Ground floor")
    ground = detect_floor(plynth, "f1", [((10.15, 8.15), "living", "living"), ((17.15, 6.65), "hall", "hall"),
                                         ((17.15, 10.15), "guest", "bedroom")])
    upper_id = plynth.run("floor add", "--name", "Upper floor",
                          "--image", os.path.join(base.PLANS, "villa-01-upper.png"))["id"]
    upper = detect_floor(plynth, upper_id, [((10.15, 6.65), "master", "bedroom"), ((8.15, 10.65), "bath", "bathroom"),
                                            ((13.15, 10.65), "study", "bedroom"), ((17.15, 6.65), "landing", "hall"),
                                            ((17.15, 10.65), "bed3", "bedroom")])
    tower_id = plynth.run("floor add", "--name", "Tower", "--ceiling-height", 1.8,
                          "--image", os.path.join(base.PLANS, "villa-01-tower.png"))["id"]
    plynth.run("detect", "--floor", tower_id, "--apply")
    add_stair(plynth)

    glass_wall(plynth, "f1", 10.15, 12.15)
    for floor in ("f1", upper_id):
        door = opening_at(plynth, floor, "window", 13.0, 4.15)
        plynth.run("opening set", door["id"], "--type", "door", "--fill", "sliding_door", library=True)
    for floor, x, y in (("f1", 5.15, 7.0), (upper_id, 5.15, 6.5)):
        plynth.run("opening set", opening_at(plynth, floor, "window", x, y)["id"], "--fill", "fixed_window",
                   library=True)
    front = opening_at(plynth, "f1", "door", 16.25, 4.15)["id"]
    plynth.run("opening set", front, "--frame", "door", library=True)

    plynth.run("material set", "default.wall_outside", RENDER, library=True)
    plynth.run("material set", "default.wall_inside", PAINT, library=True)
    for floor in ("f1", upper_id):
        points = {p["id"]: p for p in plynth.run("point list", "--floor", floor)["points"]}
        front_wall = wall_at(plynth, floor, 8.15, 4.15)
        clad_corner(plynth, floor, front_wall, 3.0, points[front_wall["from"]]["x"] < 6.0, STONE)
        left = wall_at(plynth, floor, 5.15, 6.15)
        clad_corner(plynth, floor, left, 4.0, points[left["from"]]["y"] < 6.0, STONE)
    upper_front = wall_at(plynth, upper_id, 17.15, 4.15)
    plynth.run("cladding add", "--wall", upper_front["id"], "--side", "outside", "--from", 0.3,
               "--to", upper_front["length"] - 0.3, "--material", TIMBER, "--depth", 0.04, library=True)
    for wall in plynth.run("wall list", "--floor", tower_id)["walls"]:
        plynth.run("cladding add", "--wall", wall["id"], "--side", "outside", "--material", STONE, "--depth", 0.04,
                   library=True)

    plynth.run("roof set", "default", "--type", "flat", "--parapet", 0.4, "--overhang", 0.15, library=True)
    plynth.run("roof set", "--floor", upper_id, "--at", "12.15,9", "--type", "flat", "--parapet", 0.4,
               "--overhang", 0.15, library=True)
    plynth.run("roof set", "--floor", tower_id, "--at", "6.65,6.15", "--type", "flat", "--parapet", 0.3,
               "--overhang", 0.1, library=True)
    balcony = plynth.run("deck add", "--floor", upper_id, "--points", "11.0,2.0", "19.3,2.0", "19.3,4.0", "11.0,4.0",
                         "--top", 0.0, "--thickness", 0.3, "--material", RENDER, "--skirt", "off", library=True)
    plynth.run("railing add", "--around", balcony["id"], "--style", "glass", "--height", 1.05,
               "--glass-material", "clear_glass", "--material", METAL, library=True)
    plynth.run("canopy add", "--floor", upper_id, "--points", "10.8,1.8", "19.5,1.8", "19.5,4.15", "10.8,4.15",
               "--height", 3.0, "--thickness", 0.4, "--type", "green", "--parapet", 0.0, "--overhang", 0.05,
               "--material", "grass", "--underside-material", SOFFIT, "--fascia-material", RENDER, library=True)

    plynth.run("deck add", "--floor", "f1", "--points", "10.8,2.0", "19.5,2.0", "19.5,4.15", "10.8,4.15",
               "--top", 0.02, "--thickness", 0.1, "--material", "grey_tile", "--skirt", "off", library=True)
    deck = plynth.run("deck add", "--floor", "f1", "--points", "5.6,12.3", "14.2,12.3", "14.2,15.6", "5.6,15.6",
                      "--top", 0.05, "--thickness", 0.12, "--material", "oak_planks", "--skirt", "on",
                      "--skirt-material", "concrete", library=True)
    plynth.run("railing add", "--around", deck["id"], "--style", "glass", "--height", 1.0,
               "--glass-material", "clear_glass", "--material", METAL, library=True)

    for floor, x, start, end, top in (("f1", 17.15, 1.9, 3.6, 2.8), (upper_id, 8.15, 3.2, 5.9, 2.9)):
        wall = wall_at(plynth, floor, x, 4.15)
        plynth.run("slat-screen add", "--wall", wall["id"], "--side", SCREEN_SIDE, "--start", start, "--end", end,
                   "--top", top, "--offset", 0.12, "--slat-width", 0.07, "--gap", 0.05, "--material", TIMBER,
                   library=True)

    plynth.run("light-strip add", "--floor", "f1", "--kind", "soffit", "--points", "10.9,2.1,19.4,2.1")
    plynth.run("light-strip add", "--floor", upper_id, "--kind", "soffit", "--z", 2.95, "--power", 16,
               "--points", "10.9,1.95,19.4,1.95,19.4,4.0")
    plynth.run("light-strip add", "--floor", "f1", "--kind", "cove", "--points",
               "5.6,4.6,14.7,4.6,14.7,11.7,5.6,11.7,5.6,4.6")
    stair = plynth.run("stair list", "--floor", "f1")["stairs"][0]
    plynth.run("light-strip add", "--floor", "f1", "--kind", "step", "--stair", stair["id"])

    plynth.run("material set", "%s.floor" % ground["living"]["id"], "oak_planks", library=True)
    plynth.run("material set", "%s.floor" % ground["hall"]["id"], "grey_tile", library=True)
    plynth.run("material set", "%s.floor" % ground["guest"]["id"], "oak_planks", library=True)
    plynth.run("material set", "%s.floor" % upper["bath"]["id"], "grey_tile", library=True)
    plynth.run("material set", "%s.floor" % upper["landing"]["id"], "grey_tile", library=True)
    for key in ("study", "master", "bed3"):
        plynth.run("material set", "%s.floor" % upper[key]["id"], "oak_planks", library=True)

    plynth.run("foundation set", "--height", 0.25, "--step-out", 0.03, "--material", "concrete", library=True)
    plynth.run("site ground set", "--margin", 12, "--material", "grass", library=True)
    plynth.run("site surface add", "--kind", "driveway", "--points", "10.8,-1.5", "17.2,-1.5", "17.2,2.0", "10.8,2.0",
               "--material", "concrete", "--thickness", 0.03, library=True)
    plynth.run("site surface add", "--kind", "path", "--points", "15.6,-1.5", "16.7,-1.5", "16.7,3.95", "15.6,3.95",
               "--material", "grey_tile", "--thickness", 0.04, library=True)
    plynth.run("site surface add", "--kind", "paving", "--points", "19.6,4.2", "20.8,4.2", "20.8,13.0", "19.6,13.0",
               "--material", "grey_tile", "--thickness", 0.04, library=True)
    plynth.run("site surface add", "--kind", "paving", "--points", "14.4,12.3", "20.8,12.3", "20.8,13.0", "14.4,13.0",
               "--material", "grey_tile", "--thickness", 0.04, library=True)
    wall = plynth.run("site wall add", "--points", "1.0,-1.5", "22.0,-1.5", "--height", 1.6, "--thickness", 0.2,
                      "--material", RENDER, library=True)
    plynth.run("site gate add", "--boundary", wall["id"], "--offset", 12.3, "--width", 3.6, "--kind", "slide",
               "--material", GATE, library=True)
    plynth.run("site gate add", "--boundary", wall["id"], "--offset", 15.15, "--width", 1.1, "--kind", "swing",
               "--material", GATE, library=True)
    for x in (10.95, 15.35, 16.95):
        plynth.run("site wall add", "--points", "%s,-1.5" % x, "%s,-1.5" % (x + 0.4), "--height", 2.0,
                   "--thickness", 0.5, "--material", RENDER, library=True)
    plynth.run("site fence add", "--points", "1.0,-1.5", "1.0,19.0", "22.0,19.0", "22.0,-1.5", "--height", 1.6,
               "--style", "flat_bars", "--material", METAL, library=True)

    down = {key: base.Room(plynth, "f1", room, sizes) for key, room in ground.items()}
    for step, args in ((down["living"].lounge, (["right", "left", "top", "bottom"],)),
                       (down["living"].dining, ()),
                       (down["living"].against, ("shelf", ["left", "right", "top"])),
                       (down["living"].on_wall, ("picture", ["left", "right", "top"])),
                       (down["hall"].on_wall, ("picture", ["right", "top"])),
                       (down["guest"].against, ("shelf", ["bottom", "right"]))):
        optional(step, *args)
    up = {key: base.Room(plynth, upper_id, room, sizes) for key, room in upper.items()}
    place_any(plynth, "bed", upper_id, upper["master"]["id"], [(7.0, 5.3, 0), (7.5, 5.3, 0), (8.0, 5.3, 0)])
    place_any(plynth, "bed", upper_id, upper["bed3"]["id"],
              [(17.3, 11.0, 270), (17.0, 11.0, 270), (17.6, 10.9, 270), (16.9, 10.9, 90)])
    place_any(plynth, "bed", "f1", ground["guest"]["id"],
              [(17.3, 11.0, 270), (17.0, 11.0, 270), (17.6, 10.9, 270), (16.9, 10.9, 90)])
    for key in ("master", "bed3"):
        optional(up[key].against, "shelf", ["right", "top", "left", "bottom"])
        optional(up[key].on_wall, "picture", ["top", "right", "left", "bottom"])
    optional(up["study"].against, "table", ["top", "left"])
    optional(up["study"].against, "shelf", ["left", "right"])
    optional(up["landing"].on_wall, "picture", ["right", "top"])
    for place in list(down.values()) + list(up.values()):
        place.light()


# Makes the villa in the scratch folder and copies it into samples/projects.
def main():
    parser = argparse.ArgumentParser(description="Makes the villa sample project with plynth commands.")
    parser.add_argument("--plynth", required=True, help="the plynth command line program")
    parser.add_argument("--scratch", required=True, help="an empty folder to work in")
    parser.add_argument("--library", help="a library that already has the sample items")
    parser.add_argument("--no-copy", action="store_true", help="leave samples/projects and samples.json alone")
    args = parser.parse_args()
    scratch = os.path.abspath(args.scratch)
    os.makedirs(scratch, exist_ok=True)
    plynth = base.Plynth(args.plynth, args.library or os.path.join(scratch, "library"))
    if not args.library:
        plynth.run("library init", plynth.library, project=False)
        plynth.run("samples add", library=True, project=False)
    sizes = base.asset_sizes(plynth)
    folder = os.path.join(scratch, PROJECT["folder"])
    if os.path.exists(folder):
        raise SystemExit("%s already exists. Use an empty scratch folder." % folder)
    make_villa(plynth, folder, sizes)
    plynth.run("export licenses", "on")
    problems = plynth.run("build", "--check", library=True)
    print("build check: %s" % json.dumps(problems.get("problems", problems))[:1500])
    if args.no_copy:
        return
    base.copy_project(folder, os.path.join(base.SAMPLES, "projects", PROJECT["folder"]))
    index = json.load(open(os.path.join(base.SAMPLES, "samples.json"), encoding="utf-8"))
    entries = [p for p in index["projects"] if p["id"] != PROJECT["id"]]
    entries.append({"id": PROJECT["id"], "name": PROJECT["name"], "description": PROJECT["description"],
                    "folder": "projects/%s" % PROJECT["folder"],
                    "image": "projects/%s/plans/%s" % (PROJECT["folder"], PROJECT["image"])})
    base.write_index(entries)
    print("Wrote samples/projects/%s and samples.json." % PROJECT["folder"])


if __name__ == "__main__":
    sys.exit(main())
