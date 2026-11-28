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

# Two vertical timber slat screens belong beside the balcony (about 3.4,9.5) and beside the entrance (about 14.6,1.0).
# They are left out until the slat screen feature is in the build.

PROJECT = {"id": "modern-villa", "name": "Modern Villa",
           "description": "A two floor villa with a glass wall, an upper floor that hangs over a timber deck, "
                          "a balcony, a green roof, an entrance canopy, light strips and a landscaped site.",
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


# Makes the villa in the project folder.
def make_villa(plynth, folder, sizes):
    base.new_project(plynth, folder, PROJECT["name"], "villa-01-ground.png")
    plynth.run("floor set", "--floor", "f1", "--name", "Ground floor")
    ground = detect_floor(plynth, "f1", [((9.65, 7.65), "living", "living"), ((16.65, 5.15), "hall", "hall"),
                                         ((16.65, 9.65), "guest", "bedroom")])
    upper_id = plynth.run("floor add", "--name", "Upper floor",
                          "--image", os.path.join(base.PLANS, "villa-01-upper.png"))["id"]
    upper = detect_floor(plynth, upper_id, [((7.4, 6.15), "bath", "bathroom"), ((11.9, 6.15), "study", "bedroom"),
                                            ((9.65, 11.4), "master", "bedroom"), ((16.65, 7.15), "landing", "hall"),
                                            ((16.65, 11.9), "bed3", "bedroom")])
    base.add_stair(plynth, base.Room(plynth, "f1", ground["hall"], sizes))

    glass_wall(plynth, "f1", 9.65, 12.15)
    glass_wall(plynth, upper_id, 9.5, 13.65)
    for floor, kind, x, y in (("f1", "window", 8.0, 3.15), ("f1", "window", 11.0, 3.15), ("f1", "window", 5.15, 7.5),
                              (upper_id, "window", 12.0, 4.15), (upper_id, "window", 6.9, 4.15)):
        plynth.run("opening set", opening_at(plynth, floor, kind, x, y)["id"], "--fill", "fixed_window", library=True)
    balcony_door = opening_at(plynth, upper_id, "window", 5.15, 11.0)
    plynth.run("opening set", balcony_door["id"], "--type", "door", "--fill", "sliding_door", library=True)
    front = base.catalog_door(plynth, "f1")
    plynth.run("opening resize", front, "--width", 0.9)

    plynth.run("material set", "default.wall_outside", RENDER, library=True)
    plynth.run("material set", "default.wall_inside", PAINT, library=True)
    entrance = wall_at(plynth, "f1", 16.65, 3.15)
    plynth.run("cladding add", "--wall", entrance["id"], "--side", "outside", "--material", STONE,
               "--depth", 0.04, library=True)
    for x in (16.65, 9.65):
        wall = wall_at(plynth, upper_id, x, 13.65)
        plynth.run("cladding add", "--wall", wall["id"], "--side", "outside", "--bottom", 0.0, "--top", 3.0,
                   "--material", TIMBER, "--depth", 0.04, library=True)
    for floor in ("f1", upper_id):
        plynth.run("cladding add", "--wall", wall_at(plynth, floor, 19.15, 8.0)["id"], "--side", "outside",
                   "--material", STONE, "--depth", 0.05, library=True)

    plynth.run("roof set", "default", "--type", "flat", "--parapet", 0.45, "--overhang", 0.15, library=True)
    plynth.run("roof set", "--floor", "f1", "--at", "12.15,3.5", "--type", "green", "--parapet", 0.3, library=True)
    plynth.run("roof set", "--floor", upper_id, "--at", "12.15,9", "--type", "flat", "--parapet", 0.5,
               "--overhang", 0.9, library=True)
    plynth.run("canopy add", "--floor", "f1", "--points", "15.0,0.8", "18.4,0.8", "18.4,3.0", "15.0,3.0",
               "--height", 2.7, "--thickness", 0.2, "--type", "shed", "--pitch", 6, "--overhang", 0.1,
               "--material", "concrete", "--underside-material", SOFFIT, "--fascia-material", METAL,
               library=True)

    deck = plynth.run("deck add", "--floor", "f1", "--points", "5.6,12.3", "14.2,12.3", "14.2,15.6", "5.6,15.6",
                      "--top", 0.05, "--thickness", 0.12, "--material", "oak_planks", "--skirt", "on",
                      "--skirt-material", "concrete", library=True)
    plynth.run("railing add", "--around", deck["id"], "--style", "glass", "--height", 1.0,
               "--glass-material", "clear_glass", "--material", METAL, library=True)
    balcony = plynth.run("deck add", "--floor", upper_id, "--points", "3.4,9.5", "5.0,9.5", "5.0,12.9", "3.4,12.9",
                         "--top", 0.0, "--thickness", 0.15, "--material", "oak_planks", "--skirt", "off",
                         library=True)
    plynth.run("railing add", "--around", balcony["id"], "--style", "glass", "--height", 1.05,
               "--glass-material", "clear_glass", "--material", METAL, library=True)

    plynth.run("light-strip add", "--floor", "f1", "--kind", "soffit", "--points", "6.0,13.4,13.8,13.4")
    plynth.run("light-strip add", "--floor", "f1", "--kind", "cove", "--points",
               "5.6,3.6,13.7,3.6,13.7,11.7,5.6,11.7,5.6,3.6")
    plynth.run("light-strip add", "--floor", upper_id, "--kind", "soffit", "--points",
               "4.7,3.6,19.6,3.6,19.6,14.4,4.7,14.4,4.7,3.6", "--power", 14)
    plynth.run("light-strip add", "--floor", "f1", "--kind", "edge", "--z", 2.6, "--points", "15.0,0.9,18.4,0.9")
    stair = plynth.run("stair list", "--floor", "f1")["stairs"][0]
    plynth.run("light-strip add", "--floor", "f1", "--kind", "step", "--stair", stair["id"])

    plynth.run("material set", "%s.floor" % ground["living"]["id"], "oak_planks", library=True)
    plynth.run("material set", "%s.floor" % ground["hall"]["id"], "grey_tile", library=True)
    plynth.run("material set", "%s.floor" % ground["guest"]["id"], "oak_planks", library=True)
    plynth.run("material set", "%s.floor" % upper["bath"]["id"], "grey_tile", library=True)
    for key in ("study", "master", "bed3"):
        plynth.run("material set", "%s.floor" % upper[key]["id"], "oak_planks", library=True)
    plynth.run("material set", "%s.floor" % upper["landing"]["id"], "grey_tile", library=True)

    plynth.run("foundation set", "--height", 0.25, "--step-out", 0.03, "--material", "concrete", library=True)
    plynth.run("site ground set", "--margin", 12, "--material", "grass", library=True)
    plynth.run("site surface add", "--kind", "path", "--points", "16.1,-1.5", "17.2,-1.5", "17.2,3.0", "16.1,3.0",
               "--material", "concrete", "--thickness", 0.04, library=True)
    plynth.run("site surface add", "--kind", "paving", "--points", "19.6,3.2", "20.8,3.2", "20.8,13.0", "19.6,13.0",
               "--material", "grey_tile", "--thickness", 0.04, library=True)
    plynth.run("site surface add", "--kind", "paving", "--points", "14.4,12.3", "20.8,12.3", "20.8,13.0", "14.4,13.0",
               "--material", "grey_tile", "--thickness", 0.04, library=True)
    for points in (("2.0,0.4", "9.5,0.4", "9.5,2.2", "2.0,2.2"), ("12.0,0.4", "14.4,0.4", "14.4,2.2", "12.0,2.2"),
                   ("1.8,15.0", "4.6,15.0", "4.6,18.2", "1.8,18.2"), ("15.4,15.6", "21.0,15.6", "21.0,18.2", "15.4,18.2")):
        plynth.run("site surface add", "--kind", "lawn", "--points", *points, "--material", "grass",
                   "--thickness", 0.18, library=True)
    wall = plynth.run("site wall add", "--points", "1.0,-1.5", "22.0,-1.5", "--height", 1.0, "--thickness", 0.25,
                      "--material", "concrete", library=True)
    plynth.run("site gate add", "--boundary", wall["id"], "--offset", 15.65, "--width", 1.4, "--kind", "swing",
               "--material", GATE, library=True)
    plynth.run("site fence add", "--points", "1.0,-1.5", "1.0,19.0", "22.0,19.0", "22.0,-1.5", "--height", 1.6,
               "--style", "flat_bars", "--material", METAL, library=True)

    down = {key: base.Room(plynth, "f1", room, sizes) for key, room in ground.items()}
    down["living"].lounge(["top", "right", "left"])
    down["living"].dining()
    down["living"].against("shelf", ["left", "top"])
    down["living"].on_wall("picture", ["left", "top"])
    down["hall"].on_wall("picture", ["right", "top"])
    down["guest"].against("bed", ["right", "bottom", "top", "left"], spots=(0.5, 0.3, 0.7, 0.15, 0.85, 0.1, 0.9))
    down["guest"].against("shelf", ["bottom", "right"])
    up = {key: base.Room(plynth, upper_id, room, sizes) for key, room in upper.items()}
    plynth.run("place", "bed", "--floor", upper_id, "--room", upper["master"]["id"], "--x", 12.0, "--y", 10.3,
               "--rot", 0, "--strict", library=True)
    plynth.run("place", "bed", "--floor", upper_id, "--room", upper["bed3"]["id"], "--x", 15.3, "--y", 11.9,
               "--rot", 270, "--strict", library=True)
    for key in ("master", "bed3"):
        up[key].against("shelf", ["right", "top", "left", "bottom"])
        up[key].on_wall("picture", ["top", "right", "left", "bottom"])
    up["study"].against("table", ["top", "left"])
    up["study"].against("shelf", ["left", "right"])
    up["landing"].on_wall("picture", ["right", "top"])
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
    folder = os.path.join(scratch, PROJECT["id"])
    if os.path.exists(folder):
        raise SystemExit("%s already exists. Use an empty scratch folder." % folder)
    make_villa(plynth, folder, sizes)
    plynth.run("export licenses", "on")
    problems = plynth.run("build", "--check", library=True)
    print("build check: %s" % json.dumps(problems.get("problems", problems))[:1500])
    if args.no_copy:
        return
    base.copy_project(folder, os.path.join(base.SAMPLES, "projects", PROJECT["id"]))
    index = json.load(open(os.path.join(base.SAMPLES, "samples.json"), encoding="utf-8"))
    entries = [p for p in index["projects"] if p["id"] != PROJECT["id"]]
    entries.append({"id": PROJECT["id"], "name": PROJECT["name"], "description": PROJECT["description"],
                    "folder": "projects/%s" % PROJECT["id"],
                    "image": "projects/%s/plans/%s" % (PROJECT["id"], PROJECT["image"])})
    base.write_index(entries)
    print("Wrote samples/projects/%s and samples.json." % PROJECT["id"])


if __name__ == "__main__":
    sys.exit(main())
