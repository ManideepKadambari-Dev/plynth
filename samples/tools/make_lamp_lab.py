"""Writes the lamp lab sample project, samples/projects/lamp-lab, from the sample lamp models.

Two rooms under one flat ceiling with eleven lamps of different kinds, each hung, fixed or stood the way it is meant
to be: pendants, a three bulb pendant, a ceiling tube, a strip, a downlight, wall sconces, a wall spot, a floor lamp
and a table lamp. Two of them are stored the wrong way round in their files (a pendant upside down and a sconce with
its wall plate at the bottom), so the import's mount check has to turn them. The script also writes lamps.json, what
the lab's checks expect of each lamp: its mount, its bulbs, its light and a fixed camera. It needs only the Python
standard library, and the output is the same bytes every run:

    python samples/tools/make_lamp_lab.py
"""
import importlib.util
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SAMPLES = os.path.normpath(os.path.join(HERE, ".."))
FOLDER = os.path.join(SAMPLES, "projects", "lamp-lab")
sys.path.insert(0, HERE)

from make_sample_plans import Canvas  # noqa: E402

spec = importlib.util.spec_from_file_location("make_sample_models", os.path.join(SAMPLES, "models", "make_sample_models.py"))
models = importlib.util.module_from_spec(spec)
spec.loader.exec_module(models)

PIXELS_PER_METRE = 100
IMAGE_SIZE = (1100, 600)
CEILING = 2.8
THICKNESS = 0.2
BULB = "Bulb"
LAB_FORMAT = "plynth-lamp-lab"
LAB_VERSION = 1

POINTS = [("p1", 0.5, 0.5), ("p2", 6.5, 0.5), ("p3", 10.5, 0.5), ("p4", 10.5, 5.5), ("p5", 6.5, 5.5), ("p6", 0.5, 5.5)]
WALLS = [("w1", "p1", "p2"), ("w2", "p2", "p3"), ("w3", "p3", "p4"), ("w4", "p4", "p5"), ("w5", "p5", "p6"),
         ("w6", "p6", "p1"), ("w7", "p2", "p5")]
ROOMS = [("living", "living", ["w1", "w7", "w5", "w6"]), ("bedroom", "bedroom", ["w2", "w3", "w4", "w7"])]
DOOR = {"id": "door", "wall": "w7", "offset": 4.2, "width": 0.9, "height": 2.1}
# The inside face of the wall the wall lamps hang on (w1, along the top of the plan).
WALL_FACE_Y = 0.5 + THICKNESS / 2.0

# The ceiling strip runs along wall w4 15 cm off its inside face, clear of the 8 cm cornice where the wall meets the
# ceiling, which would cover a strip fixed tight to the wall. Its camera stands in front of it and below, looking up at
# its glowing underside.
STRIP_Y = 5.5 - THICKNESS / 2.0 - 0.15 - 0.01

# Each lamp: item id, asset, room, how it is placed (ceiling, wall or stand), x, y, the height of its bottom for a wall
# lamp or a standing one, its mount kind, the face the mount is on in the file as stored, the light each bulb gets,
# and the camera's place from the first bulb in plan metres (x right, y down the plan, z up).
LAMPS = [
    ("pendant", "lamp_pendant", "living", "ceiling", 1.5, 2.2, None, "ceiling", "top", "point", (0.0, 1.2, -1.0)),
    ("pendant_upside_down", "lamp_pendant_upside_down", "living", "ceiling", 3.0, 2.2, None, "ceiling", "bottom", "point",
     (0.0, 1.2, -1.0)),
    ("three_bulb", "lamp_three_bulb", "living", "ceiling", 4.9, 2.2, None, "ceiling", "top", "point", (0.0, 1.2, -0.9)),
    ("tube", "lamp_tube", "living", "ceiling", 3.2, 3.6, None, "ceiling", "top", "tube", (0.0, 1.0, -0.8)),
    ("sconce", "lamp_sconce", "living", "wall", 1.5, None, 1.6, "wall", "back", "point", (0.0, 1.2, -0.2)),
    ("sconce_plate_down", "lamp_sconce_plate_down", "living", "wall", 3.0, None, 1.6, "wall", "bottom", "point",
     (0.0, 1.2, -0.2)),
    ("wall_spot", "lamp_wall_spot", "living", "wall", 4.6, None, 1.8, "wall", "back", "rect", (0.0, 0.8, -0.9)),
    ("floor_lamp", "lamp_floor", "bedroom", "stand", 10.0, 5.0, 0.0, "stand", "bottom", "point", (-0.6, -0.6, 1.0)),
    ("table_lamp", "lamp_table", "bedroom", "stand", 8.5, 3.0, None, "stand", "bottom", "point", (0.0, 0.6, 0.8)),
    ("strip", "lamp_strip", "bedroom", "ceiling", 8.5, STRIP_Y, None, "ceiling", "top", "rect", (0.0, -0.6, -1.0)),
    ("downlight", "lamp_downlight", "bedroom", "ceiling", 7.5, 1.5, None, "ceiling", "top", "rect", (0.0, 1.0, -1.2)),
]
# The table the table lamp stands on.
TABLE = {"id": "table", "asset": "table", "room": "bedroom", "x": 8.5, "y": 3.0, "size": (1.2, 0.8, 0.75)}

# The boxes of each lamp the way it is meant to stand. The two stored the wrong way round are expected to come out of
# the import like their upright twins.
UPRIGHT = {"lamp_pendant_upside_down": "lamp_pendant", "lamp_sconce_plate_down": "lamp_sconce"}


# Returns the boxes of a sample lamp model by its folder name.
def boxes_of(asset):
    return dict(models.LAMPS)[asset]


# Returns the low and high corners of a list of boxes.
def bounds(boxes):
    low = [min(box[1 + axis][0] for box in boxes) for axis in range(3)]
    high = [max(box[1 + axis][1] for box in boxes) for axis in range(3)]
    return low, high


# Returns the size of an asset as the cleanup measures it: width, depth and height in metres.
def asset_size(asset):
    low, high = bounds(boxes_of(UPRIGHT.get(asset, asset)))
    return tuple(round(high[axis] - low[axis], 6) for axis in range(3))


# Returns each bulb of an asset as (centre, size) in the asset's own frame: x right, y back, z up, from its bottom
# centre, as the cleanup leaves it.
def bulbs_of(asset):
    boxes = boxes_of(UPRIGHT.get(asset, asset))
    low, high = bounds(boxes)
    pivot = ((low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0, low[2])
    found = []
    for _, x, y, z, material in boxes:
        if material != BULB:
            continue
        centre = tuple((r[0] + r[1]) / 2.0 - pivot[axis] for axis, r in enumerate((x, y, z)))
        size = tuple(r[1] - r[0] for r in (x, y, z))
        found.append((centre, size))
    return sorted(found)


# Rounds a number to a millimetre, dropping a fraction of zero, so the files stay short and stable.
def mm(value):
    value = round(value, 4)
    return int(value) if float(value).is_integer() else value


# Returns the plan item of a lamp.
def lamp_item(lamp):
    item_id, asset, room, placed, x, y, bottom, *_ = lamp
    width, depth, height = asset_size(asset)
    item = {"id": item_id, "asset": asset, "room": room}
    if placed == "wall":
        y = WALL_FACE_Y + depth / 2.0
    z = CEILING - height if placed == "ceiling" else (bottom if bottom is not None else TABLE["size"][2])
    item.update({"x": mm(x), "y": mm(y), "z": mm(z), "rotation": 0.0, "wall": "w1" if placed == "wall" else None,
                 "size": {"width": mm(width), "depth": mm(depth), "height": mm(height)}, "generator": None})
    if placed == "ceiling":
        item["on_ceiling"] = True
    if item_id == "table_lamp":
        item["on"] = TABLE["id"]
    return item


# Returns where each bulb of a placed lamp is, as (centre, size) in plan metres: x right, y down the plan and z the
# height above the floor. Every lamp is placed at rotation 0, where the asset's back (+y) points up the plan (-y).
def placed_bulbs(item):
    found = []
    for centre, size in bulbs_of(item["asset"]):
        world = (item["x"] + centre[0], item["y"] - centre[1], item["z"] + centre[2])
        found.append(([mm(v) for v in world], [mm(v) for v in size]))
    return found


# Returns the plan of the lamp lab.
def plan():
    lamp_items = [lamp_item(lamp) for lamp in LAMPS]
    table = {"id": TABLE["id"], "asset": TABLE["asset"], "room": TABLE["room"], "x": TABLE["x"], "y": TABLE["y"],
             "z": 0.0, "rotation": 0.0, "wall": None,
             "size": {"width": TABLE["size"][0], "depth": TABLE["size"][1], "height": TABLE["size"][2]},
             "generator": None}
    floor = {
        "id": "f1",
        "name": "Floor 1",
        "image": "plans/lamp-lab-01.png",
        "ceiling_height": CEILING,
        "points": [{"id": pid, "x": x, "y": y, "corner_radius": 0.0} for pid, x, y in POINTS],
        "walls": [{"id": wid, "from": a, "to": b, "thickness": THICKNESS, "height": None, "bulge": 0.0,
                   "material_inside": None, "material_outside": None} for wid, a, b in WALLS],
        "rooms": [{"id": rid, "type": kind, "walls": walls, "floor_material": None, "wall_material": None,
                   "ceiling_material": None} for rid, kind, walls in ROOMS],
        "openings": [{"id": DOOR["id"], "wall": DOOR["wall"], "offset": DOOR["offset"], "type": "door",
                      "shape": "rectangle", "width": DOOR["width"], "height": DOOR["height"], "sill": 0.0,
                      "hinge": "start", "swing": "left", "frame": None, "auto_frame": True}],
        "items": [table] + lamp_items,
        "slab_thickness": 0.2,
        "image_offset": {"x": 0.0, "y": 0.0},
        "stairs": [],
        "lights": [],
    }
    return {"format": "plynth-plan", "version": 17, "scale": {"pixels_per_metre": float(PIXELS_PER_METRE)},
            "floors": [floor], "roof": {"type": "flat", "pitch": 30.0, "overhang": 0.3, "parapet": 0.6, "direction": None}}


# Returns what the lab's checks expect of each lamp.
def lamps_file():
    entries = []
    for lamp in LAMPS:
        item = lamp_item(lamp)
        item_id, asset, _, placed, *_rest = lamp
        kind, stored_face, light, camera = lamp[7], lamp[8], lamp[9], lamp[10]
        bulbs = placed_bulbs(item)
        entries.append({"item": item_id, "asset": asset, "placed": placed, "kind": kind, "stored_face": stored_face,
                        "bulb_slots": [BULB], "light": light, "bulbs": [{"centre": c, "size": s} for c, s in bulbs],
                        "asset_bulbs": [{"centre": [mm(v) for v in c], "size": [mm(v) for v in s]}
                                        for c, s in bulbs_of(asset)],
                        "camera": [mm(v) for v in camera]})
    return {"format": LAB_FORMAT, "version": LAB_VERSION, "ceiling_height": CEILING, "lamps": entries}


# Returns project.json of the lamp lab, the apartment's settings with its own name and ceiling height.
def project():
    with open(os.path.join(SAMPLES, "projects", "apartment", "project.json"), "r", encoding="utf-8") as handle:
        settings = json.load(handle)
    settings["name"] = "Lamp Lab"
    settings["defaults"]["ceiling_height"] = CEILING
    return settings


# Draws the plan picture: the walls in black with the door's gap and leaf.
def picture():
    canvas = Canvas(*IMAGE_SIZE)
    half = THICKNESS * PIXELS_PER_METRE / 2.0
    where = {pid: (x * PIXELS_PER_METRE, y * PIXELS_PER_METRE) for pid, x, y in POINTS}
    for _, a, b in WALLS:
        (x0, y0), (x1, y1) = where[a], where[b]
        canvas.rect(int(min(x0, x1) - half), int(min(y0, y1) - half), int(max(x0, x1) + half), int(max(y0, y1) + half))
    x, y0 = where["p2"]
    start = y0 + (DOOR["offset"] - DOOR["width"] / 2.0) * PIXELS_PER_METRE
    end = start + DOOR["width"] * PIXELS_PER_METRE
    canvas.rect(int(x - half), int(start), int(x + half) + 1, int(end), 255)
    canvas.rect(int(x - half) - int(DOOR["width"] * PIXELS_PER_METRE), int(start), int(x - half), int(start) + 2, 0)
    canvas.arc(x - half, start, DOOR["width"] * PIXELS_PER_METRE, 1.5707963, 3.1415927, 2)
    return canvas.png_bytes()


# Returns the JSON text of a file: two space indents and a newline at the end.
def json_text(value):
    return (json.dumps(value, indent=2) + "\n").encode("utf-8")


# Writes bytes to a file below the lamp lab folder, making the folder when needed.
def write(name, data):
    path = os.path.join(FOLDER, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(data)


# Writes every file of the lamp lab.
def main():
    write("project.json", json_text(project()))
    write("plan.json", json_text(plan()))
    with open(os.path.join(SAMPLES, "projects", "apartment", "export-options.json"), "rb") as handle:
        write("export-options.json", handle.read().replace(b"\r\n", b"\n"))
    write("lamps.json", json_text(lamps_file()))
    write(os.path.join("plans", "lamp-lab-01.png"), picture())
    print("Wrote the lamp lab to " + FOLDER)


if __name__ == "__main__":
    sys.exit(main())
