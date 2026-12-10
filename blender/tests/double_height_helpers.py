import copy

from build_helpers import load_params
from split_level_helpers import opening, ring

STOREY = 3.0
SLAB = 0.2
UPPER = STOREY + SLAB
REACH = UPPER + STOREY
RAIL_X = 4.95
RAIL_HEIGHT = 1.0


# Returns a prism of a part of the job.
def prism(outline, bottom, top, slot):
    return {"outline": outline, "holes": [], "bottom": bottom, "top": top, "slot": slot, "side_slot": None}


# Returns the gallery rail core makes along the free edge of the opening, as a glass panel between posts under a hand
# rail, standing on the upper floor at x = RAIL_X from y -0.1 to -5.9.
def gallery_rail():
    prisms = [prism([[RAIL_X - 0.01, -0.1], [RAIL_X - 0.01, -5.9], [RAIL_X + 0.01, -5.9], [RAIL_X + 0.01, -0.1]],
                    UPPER + 0.08, UPPER + RAIL_HEIGHT - 0.05, "Glass_Pane")]
    prisms.append(prism([[RAIL_X - 0.025, -0.1], [RAIL_X - 0.025, -5.9], [RAIL_X + 0.025, -5.9], [RAIL_X + 0.025, -0.1]],
                        UPPER + RAIL_HEIGHT - 0.05, UPPER + RAIL_HEIGHT, "Rail_Metal"))
    for y in (-0.1, -1.5, -3.0, -4.5, -5.9):
        prisms.append(prism([[RAIL_X - 0.04, y - 0.04], [RAIL_X + 0.04, y - 0.04], [RAIL_X + 0.04, y + 0.04],
                             [RAIL_X - 0.04, y + 0.04]], UPPER, UPPER + RAIL_HEIGHT, "Rail_Metal"))
    return {"object": "f2_dh_r1_VoidRailing", "plynth_kind": "void_railing", "plynth_id": "dh_r1", "bevel": False,
            "uv": "world", "prisms": prisms, "faces": [], "sweeps": [], "collision": [], "hulls": []}


# Returns a room of the job: its floor and ceiling polygons between x0 and x1 on the whole depth, at the heights given.
def room(rid, x0, x1, floor_z, ceiling_z, floor_slot, ceiling_slot):
    outline = [[x0, -0.1], [x0, -5.9], [x1, -5.9], [x1, -0.1]]
    polygon = [{"outline": outline, "holes": []}]
    return {"id": rid, "type": "living", "area": (x1 - x0) * 5.8, "floor_z": floor_z, "ceiling_z": ceiling_z,
            "floor_material": None, "ceiling_material": None, "floor_slot": floor_slot, "ceiling_slot": ceiling_slot,
            "polygons": polygon, "ceiling_polygons": copy.deepcopy(polygon)}


# Returns the slab above a floor: the whole footprint, with the opening over the double height room cut out of the
# slab between the floors.
def slab(bottom, with_opening):
    outer = [[-0.1, 0.1], [-0.1, -6.1], [8.1, -6.1], [8.1, 0.1]]
    hole = [[0.1, -0.1], [4.9, -0.1], [4.9, -5.9], [0.1, -5.9]]
    return {"bottom": bottom, "top": bottom + SLAB,
            "polygons": [{"outline": outer, "holes": [hole] if with_opening else []}],
            "undersides": [], "sides": [{"outline": ["edge"] * 4, "holes": [["well"] * 4] if with_opening else []}],
            "tops": [], "materials": {"edge": None, "well": None, "underside": None},
            "slots": {"edge": "Exterior_Wall", "well": "Stair_Well", "underside": "Soffit"}}


# Returns the job params of a double height living room (x 0 to 5, ceiling at REACH) next to a kitchen (x 5 to 8) under a
# loft, built the way core describes them: the loft floor is cut over the living room, the slab between the floors has
# the same hole, the living room keeps its real ceiling, and the opening has a gallery rail on its free edge, where the
# loft has no wall. The walls of the living room are continued by the walls of the loft, and the partition between the
# living room and the kitchen stays at the storey.
def double_height_params():
    params = copy.deepcopy(load_params("square_room"))
    ground = params["floors"][0]
    outer = ring([[-0.1, 0.1], [-0.1, -6.1], [8.1, -6.1], [8.1, 0.1]], "w1", "right", None, "Exterior_Wall")
    living = ring([[0.1, -0.1], [4.9, -0.1], [4.9, -5.9], [0.1, -5.9]], "w1", "left", "r1", "Living_Wall")
    kitchen = ring([[5.1, -0.1], [7.9, -0.1], [7.9, -5.9], [5.1, -5.9]], "w2", "left", "r2", "Living_Wall")
    ground["wall_solids"] = [{"height": STOREY, "bottom": 0.0, "top_material": None, "top_slot": "Wall_Top",
                              "outline": outer, "holes": [living, kitchen]}]
    ground["openings"] = [
        opening("o1", "w7", "door", (5.0, -3.0), (0.0, -1.0), (-1.0, 0.0), 0.9, 2.1, 0.0),
        opening("o2", "w1", "window", (1.5, 0.0), (1.0, 0.0), (0.0, -1.0), 1.2, 1.4, 0.8),
        opening("o3", "w1", "window", (3.5, 0.0), (1.0, 0.0), (0.0, -1.0), 1.2, 1.4, 0.8),
    ]
    ground["rooms"] = [room("r1", 0.1, 4.9, 0.0, REACH, "Living_Floor", "Living_Ceiling"),
                       room("r2", 5.1, 7.9, 0.0, STOREY, "Living_Floor", "Living_Ceiling")]
    ground["slab"] = slab(STOREY, True)

    upper = copy.deepcopy(ground)
    upper["id"] = "f2"
    upper["elevation"] = UPPER
    loft_outer = ring([[-0.1, 0.1], [-0.1, -6.1], [8.1, -6.1], [8.1, 0.1]], "f2w1", "right", None, "Exterior_Wall")
    loft = ring([[0.1, -0.1], [7.9, -0.1], [7.9, -5.9], [0.1, -5.9]], "f2w1", "left", "r3", "Living_Wall")
    upper["wall_solids"] = [{"height": STOREY, "bottom": 0.0, "top_material": None, "top_slot": "Wall_Top",
                             "outline": loft_outer, "holes": [loft]}]
    upper["openings"] = [
        opening("o4", "f2w1", "window", (6.5, 0.0), (1.0, 0.0), (0.0, -1.0), 1.2, 1.2, 0.9),
    ]
    loft_room = room("r3", 4.9, 7.9, UPPER, UPPER + STOREY, "Living_Floor", "Living_Ceiling")
    loft_room["id"] = "r3"
    upper["rooms"] = [loft_room]
    upper["slab"] = slab(UPPER + STOREY, False)
    upper["parts"] = [gallery_rail()]
    ground["parts"] = []
    params["floors"] = [ground, upper]

    names = [s["name"] for s in params["slots"]]
    for name, surface in (("Study_Floor", "Floor"), ("Door", "Door"), ("Frame", "Frame"), ("Glass", "Glass"),
                          ("Handle", "Handle"), ("Glass_Pane", "Glass"), ("Rail_Metal", "Railing")):
        if name not in names:
            params["slots"].append({"name": name, "material": None, "surface": surface})
    return params
