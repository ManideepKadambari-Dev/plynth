import copy
import math

from build_helpers import load_params

LOW = -0.45
HIGH = 0.3
STUDY_CEILING = 2.8
WALL_HEIGHT = 3.0


# Returns the edges of a ring of wall faces: one entry for each point, all alike.
def edges(count, wall, side, room, slot):
    return [{"wall": wall, "side": side, "room": room, "material": None, "slot": slot} for _ in range(count)]


# Returns a ring of a wall solid.
def ring(points, wall, side, room, slot):
    return {"points": points, "edges": edges(len(points), wall, side, room, slot)}


# Returns an opening of the job on the dividing wall (a door) or on the front wall (a window). sill is what core gives
# in the job: the plan's sill plus the level the opening stands on.
def opening(oid, wall, kind, centre, tangent, right, width, height, sill):
    half = width / 2.0
    outline = [[-half, 0.0], [half, 0.0], [half, height], [-half, height]]
    inner = [[-half + 0.05, 0.0 if kind == "door" else 0.05], [half - 0.05, 0.0 if kind == "door" else 0.05],
             [half - 0.05, height - 0.05], [-half + 0.05, height - 0.05]]
    reach = 0.15
    cut = {"right": [], "left": []}
    for u, v in outline:
        z = sill + v - (0.05 if kind == "door" and v == 0.0 else 0.0)
        x = centre[0] + tangent[0] * u
        y = centre[1] + tangent[1] * u
        cut["right"].append([x + right[0] * reach, y + right[1] * reach, z])
        cut["left"].append([x - right[0] * reach, y - right[1] * reach, z])
    threshold = []
    if kind == "door":
        threshold = [[centre[0] - 0.1, centre[1] + 0.45], [centre[0] - 0.1, centre[1] - 0.45],
                     [centre[0] + 0.1, centre[1] - 0.45], [centre[0] + 0.1, centre[1] + 0.45]]
    return {"id": oid, "wall": wall, "type": kind, "shape": "rectangle", "width": width, "height": height,
            "sill": sill, "hinge": "start", "swing": "right", "frame": None, "centre": list(centre),
            "tangent": list(tangent), "right": list(right), "thickness": 0.2, "curved": False, "outline": outline,
            "inner_outline": inner, "cutter": cut, "threshold": threshold,
            "materials": {"reveal": None, "threshold": None, "door": None, "frame": None, "glass": None, "handle": None},
            "slots": {"reveal": "Living_Wall", "threshold": "Study_Floor", "door": "Door", "frame": "Frame",
                      "glass": "Glass", "handle": "Handle"}}


# Returns the room of the job with its floor and ceiling polygon.
def room(rid, x0, x1, floor_z, ceiling_z, prefix):
    outline = [[x0, -0.1], [x0, -3.9], [x1, -3.9], [x1, -0.1]]
    polygon = [{"outline": outline, "holes": []}]
    return {"id": rid, "type": "living", "area": 14.44, "floor_z": floor_z, "ceiling_z": ceiling_z,
            "floor_material": None, "ceiling_material": None, "floor_slot": prefix + "_Floor",
            "ceiling_slot": prefix + "_Ceiling", "polygons": polygon, "ceiling_polygons": copy.deepcopy(polygon)}


# Returns the steps part core makes at the door: three blocks on the sunken side, as LevelStepParts.cpp lays them.
def steps_part():
    rise = HIGH - LOW
    risers = math.ceil(rise / 0.19 - 1e-9)
    riser = rise / risers
    prisms = []
    for j in range(1, risers):
        d0 = 0.1 + (j - 1) * 0.28 - (0.01 if j == 1 else 0.0)
        d1 = 0.1 + j * 0.28
        x0, x1 = 4.0 - d1, 4.0 - d0
        outline = [[x0, -1.55], [x0, -2.45], [x1, -2.45], [x1, -1.55]]
        prisms.append({"outline": outline, "holes": [], "bottom": LOW, "top": HIGH - j * riser, "slot": "Stair",
                       "side_slot": None})
    return {"object": "f1_o1_Steps", "plynth_kind": "level_step", "plynth_id": "o1", "bevel": True, "uv": "world",
            "prisms": prisms, "faces": [], "sweeps": [], "collision": [], "hulls": []}


# Returns the job params of a sunken living room (x 0 to 4) and a raised study (x 4 to 8) joined by a door with steps
# on the living room's side, built the way core describes them.
def split_level_params():
    params = copy.deepcopy(load_params("square_room"))
    floor = params["floors"][0]
    outer = ring([[-0.1, 0.1], [-0.1, -4.1], [8.1, -4.1], [8.1, 0.1]], "w1", "right", None, "Exterior_Wall")
    living = ring([[0.1, -0.1], [3.9, -0.1], [3.9, -3.9], [0.1, -3.9]], "w1", "left", "ra", "Living_Wall")
    study = ring([[4.1, -0.1], [7.9, -0.1], [7.9, -3.9], [4.1, -3.9]], "w2", "left", "rb", "Living_Wall")
    floor["wall_solids"] = [{"height": WALL_HEIGHT, "bottom": LOW, "top_material": None, "top_slot": "Wall_Top",
                             "outline": outer, "holes": [living, study]}]
    floor["openings"] = [
        opening("o1", "w7", "door", (4.0, -2.0), (0.0, -1.0), (-1.0, 0.0), 0.9, 2.1, HIGH),
        opening("o2", "w1", "window", (2.0, 0.0), (1.0, 0.0), (0.0, -1.0), 1.6, 1.2, 0.9),
        opening("o3", "w2", "window", (6.0, 0.0), (1.0, 0.0), (0.0, -1.0), 1.6, 1.2, 0.9 + HIGH),
    ]
    floor["rooms"] = [room("ra", 0.1, 3.9, LOW, WALL_HEIGHT, "Living"),
                      room("rb", 4.1, 7.9, HIGH, HIGH + 2.5, "Study")]
    floor["parts"] = [steps_part()]
    names = [slot["name"] for slot in params["slots"]]
    for name, surface in (("Study_Floor", "Floor"), ("Study_Ceiling", "Ceiling"), ("Stair", "Stair"),
                          ("Door", "Door"), ("Frame", "Frame"), ("Glass", "Glass"), ("Handle", "Handle")):
        if name not in names:
            params["slots"].append({"name": name, "material": None, "surface": surface})
    return params
