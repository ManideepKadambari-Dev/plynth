import os
import struct
import sys
import zlib

# The chair is built in Blender axes (X right, Y back, Z up) and written in OBJ axes (Y up, -Z back).
# It is moved off the origin so the cleanup has something to do: after Blender's default OBJ import the
# bounding box minimum is at (1.0, 2.0, 0.5).
OFFSET = (1.0, 2.0, 0.5)

# Name, then x range, y range, z range in metres, and the material.
BOXES = [
    ("Back", (0.00, 0.45), (0.46, 0.50), (0.47, 0.90), "Wood"),
    ("Leg_BL", (0.00, 0.04), (0.46, 0.50), (0.00, 0.43), "Wood"),
    ("Leg_BR", (0.41, 0.45), (0.46, 0.50), (0.00, 0.43), "Wood"),
    ("Leg_FL", (0.00, 0.04), (0.00, 0.04), (0.00, 0.43), "Wood"),
    ("Leg_FR", (0.41, 0.45), (0.00, 0.04), (0.00, 0.43), "Wood"),
    ("Seat", (0.00, 0.45), (0.00, 0.50), (0.43, 0.47), "Fabric"),
]

# Corner indices of the six faces of a box, seen from outside in counter clockwise order. Corner index bits:
# 1 is the high x, 2 the high y, 4 the high z.
FACES = [
    (0, 2, 3, 1),  # bottom, normal -Z
    (4, 5, 7, 6),  # top, +Z
    (0, 1, 5, 4),  # front, -Y
    (2, 6, 7, 3),  # back, +Y
    (0, 4, 6, 2),  # left, -X
    (1, 3, 7, 5),  # right, +X
]

# Space in UV units between the faces and round the edge of the UV square: 4 pixels of a 256 pixel bake, so no
# two faces share a pixel of a baked map or a lightmap.
UV_PADDING = 4.0 / 256.0
UV_STEPS = 40


# Returns the eight corners of a box in Blender axes, with the offset added.
def box_corners(x, y, z):
    corners = []
    for index in range(8):
        px = x[1] if index & 1 else x[0]
        py = y[1] if index & 2 else y[0]
        pz = z[1] if index & 4 else z[0]
        corners.append((px + OFFSET[0], py + OFFSET[1], pz + OFFSET[2]))
    return corners


# Returns the distance between two points.
def distance(a, b):
    return sum((p - q) ** 2 for p, q in zip(a, b)) ** 0.5


# Returns the six faces of a box as (corner indices, width, height in metres). A side face is turned so its
# second edge runs upwards, so a texture on it stands upright.
def box_faces(corners):
    faces = []
    for face in FACES:
        chosen = face
        for turn in range(4):
            turned = face[turn:] + face[:turn]
            if corners[turned[3]][2] - corners[turned[0]][2] > 1e-9:
                chosen = turned
                break
        first, second, last = corners[chosen[0]], corners[chosen[1]], corners[chosen[3]]
        faces.append((chosen, distance(first, second), distance(first, last)))
    return faces


# Places rectangles of (width, height) in metres in rows on the UV square at a scale in UV units per metre.
# Returns the lower left corner of each, or None when they do not fit.
def shelf_pack(sizes, scale):
    order = sorted(range(len(sizes)), key=lambda i: (-sizes[i][1], -sizes[i][0], i))
    places = [None] * len(sizes)
    x = y = UV_PADDING
    row = 0.0
    for index in order:
        width, height = sizes[index][0] * scale, sizes[index][1] * scale
        if x + width + UV_PADDING > 1.0 and x > UV_PADDING:
            x = UV_PADDING
            y += row + UV_PADDING
            row = 0.0
        if x + width + UV_PADDING > 1.0 or y + height + UV_PADDING > 1.0:
            return None
        places[index] = (x, y)
        x += width + UV_PADDING
        row = max(row, height)
    return places


# Returns the largest scale at which all rectangles fit on the UV square, so every face of a model has the same
# texture sharpness, with the places at that scale.
def uv_layout(sizes):
    low, high = 0.0, 1.0 / max(max(size) for size in sizes)
    for _ in range(UV_STEPS):
        middle = (low + high) / 2.0
        if shelf_pack(sizes, middle) is None:
            high = middle
        else:
            low = middle
    return low, shelf_pack(sizes, low)


# Builds the text of an OBJ file for a list of boxes. Every face has its own place on the UV square, at the
# same scale for the whole model, so the faces never share UV space.
def boxes_obj(label, mtl_name, boxes):
    lines = ["# Sample %s for Plynth, made by make_sample_models.py" % label, "mtllib " + mtl_name]
    boxes = [(name, box_corners(x, y, z), material) for name, x, y, z, material in boxes]
    faces = [box_faces(corners) for _, corners, _ in boxes]
    scale, places = uv_layout([(width, height) for box in faces for _, width, height in box])
    base = 0
    uv_base = 0
    for (name, corners, material), box in zip(boxes, faces):
        lines.append("o " + name)
        for px, py, pz in corners:
            lines.append("v %.6f %.6f %.6f" % (px, pz, -py))
        for _, width, height in box:
            u, v = places[uv_base // 4]
            for du, dv in ((0, 0), (1, 0), (1, 1), (0, 1)):
                lines.append("vt %.6f %.6f" % (u + du * width * scale, v + dv * height * scale))
            uv_base += 4
        lines.append("usemtl " + material)
        lines.append("s off")
        for face_index, (corner_order, _, _) in enumerate(box):
            first = uv_base - 24 + face_index * 4
            corners_text = " ".join("%d/%d" % (base + corner + 1, first + slot + 1)
                                    for slot, corner in enumerate(corner_order))
            lines.append("f " + corners_text)
        base += 8
    return "\n".join(lines) + "\n"


# Builds the text of chair.obj.
def chair_obj():
    return boxes_obj("chair", "chair.mtl", BOXES)


# Builds the text of chair.mtl.
def chair_mtl():
    lines = [
        "# Materials of the sample chair",
        "newmtl Wood",
        "Kd 0.800000 0.800000 0.800000",
        "map_Kd chair_wood.png",
        "",
        "newmtl Fabric",
        "Kd 0.450000 0.120000 0.100000",
        "",
    ]
    return "\n".join(lines)


# Front is -Y and the back is +Y in every model below. Boxes of a model only touch, never overlap: two faces in one
# place flicker in a game engine and hidden faces waste lighting. Sizes in metres:
# sofa 2.00 x 0.90 x 0.85, bed 1.60 x 2.10 x 1.00, table 1.20 x 0.80 x 0.75, tv 1.23 x 0.06 x 0.71, and the
# finishing models below.
SOFA_BOXES = [
    ("Foot_FL", (0.05, 0.11), (0.05, 0.11), (0.00, 0.08), "Legs"),
    ("Foot_FR", (1.89, 1.95), (0.05, 0.11), (0.00, 0.08), "Legs"),
    ("Foot_BL", (0.05, 0.11), (0.79, 0.85), (0.00, 0.08), "Legs"),
    ("Foot_BR", (1.89, 1.95), (0.79, 0.85), (0.00, 0.08), "Legs"),
    ("Seat", (0.15, 1.85), (0.00, 0.70), (0.08, 0.42), "Fabric"),
    ("Back", (0.00, 2.00), (0.70, 0.90), (0.08, 0.85), "Fabric"),
    ("Arm_L", (0.00, 0.15), (0.00, 0.70), (0.08, 0.62), "Fabric"),
    ("Arm_R", (1.85, 2.00), (0.00, 0.70), (0.08, 0.62), "Fabric"),
]

BED_BOXES = [
    ("Frame", (0.00, 1.60), (0.00, 2.02), (0.00, 0.30), "Wood"),
    ("Mattress", (0.05, 1.55), (0.05, 2.02), (0.30, 0.55), "Linen"),
    ("Headboard", (0.00, 1.60), (2.02, 2.10), (0.00, 1.00), "Wood"),
]

TABLE_BOXES = [
    ("Top", (0.00, 1.20), (0.00, 0.80), (0.71, 0.75), "Wood"),
    ("Leg_BL", (0.04, 0.10), (0.70, 0.76), (0.00, 0.71), "Wood"),
    ("Leg_BR", (1.10, 1.16), (0.70, 0.76), (0.00, 0.71), "Wood"),
    ("Leg_FL", (0.04, 0.10), (0.04, 0.10), (0.00, 0.71), "Wood"),
    ("Leg_FR", (1.10, 1.16), (0.04, 0.10), (0.00, 0.71), "Wood"),
]

TV_BOXES = [
    ("Body", (0.00, 1.23), (0.005, 0.06), (0.00, 0.71), "Plastic"),
    ("Screen", (0.03, 1.20), (0.00, 0.005), (0.03, 0.68), "Screen"),
]

# Door 0.90 x 0.05 x 2.10: the leaf hangs on its left jamb seen from the front (low x), the handle on the right.
DOOR_BOXES = [
    ("Frame_L", (0.00, 0.05), (0.00, 0.05), (0.00, 2.10), "Wood"),
    ("Frame_R", (0.85, 0.90), (0.00, 0.05), (0.00, 2.10), "Wood"),
    ("Frame_T", (0.05, 0.85), (0.00, 0.05), (2.05, 2.10), "Wood"),
    ("Leaf", (0.05, 0.85), (0.015, 0.04), (0.00, 2.05), "Wood"),
    ("Handle", (0.72, 0.80), (0.00, 0.015), (1.00, 1.04), "Metal"),
]

# Window 1.20 x 0.08 x 1.20: a frame round one pane of glass.
WINDOW_BOXES = [
    ("Frame_B", (0.00, 1.20), (0.00, 0.08), (0.00, 0.06), "Frame"),
    ("Frame_T", (0.00, 1.20), (0.00, 0.08), (1.14, 1.20), "Frame"),
    ("Frame_L", (0.00, 0.06), (0.00, 0.08), (0.06, 1.14), "Frame"),
    ("Frame_R", (1.14, 1.20), (0.00, 0.08), (0.06, 1.14), "Frame"),
    ("Glass", (0.06, 1.14), (0.035, 0.045), (0.06, 1.14), "Glass"),
]

# Shelf 0.80 x 0.30 x 1.80: two sides, a back and four boards below the top.
SHELF_BOXES = [
    ("Side_L", (0.00, 0.02), (0.00, 0.30), (0.00, 1.78), "Wood"),
    ("Side_R", (0.78, 0.80), (0.00, 0.30), (0.00, 1.78), "Wood"),
    ("Back", (0.02, 0.78), (0.29, 0.30), (0.00, 1.78), "Wood"),
    ("Board_1", (0.02, 0.78), (0.00, 0.29), (0.00, 0.02), "Wood"),
    ("Board_2", (0.02, 0.78), (0.00, 0.29), (0.45, 0.47), "Wood"),
    ("Board_3", (0.02, 0.78), (0.00, 0.29), (0.90, 0.92), "Wood"),
    ("Board_4", (0.02, 0.78), (0.00, 0.29), (1.35, 1.37), "Wood"),
    ("Top", (0.00, 0.80), (0.00, 0.30), (1.78, 1.80), "Wood"),
]

# Books 0.30 x 0.20 x 0.25: a short row of five, for shelves.
BOOKS_BOXES = [
    ("Book_1", (0.00, 0.05), (0.00, 0.20), (0.00, 0.25), "Red"),
    ("Book_2", (0.05, 0.11), (0.01, 0.20), (0.00, 0.22), "Blue"),
    ("Book_3", (0.11, 0.16), (0.00, 0.20), (0.00, 0.24), "Green"),
    ("Book_4", (0.16, 0.24), (0.02, 0.20), (0.00, 0.20), "Red"),
    ("Book_5", (0.24, 0.30), (0.00, 0.20), (0.00, 0.23), "Blue"),
]

# Vase 0.15 x 0.15 x 0.30, for tables.
VASE_BOXES = [
    ("Body", (0.00, 0.15), (0.00, 0.15), (0.00, 0.20), "Clay"),
    ("Neck", (0.045, 0.105), (0.045, 0.105), (0.20, 0.30), "Clay"),
]

# Picture 0.60 x 0.03 x 0.45: a frame and a canvas, the back flat for hanging on a wall.
PICTURE_BOXES = [
    ("Frame", (0.00, 0.60), (0.01, 0.03), (0.00, 0.45), "Frame"),
    ("Canvas", (0.03, 0.57), (0.00, 0.01), (0.03, 0.42), "Canvas"),
]

# Lamps for the lamp lab sample. The glowing part of each is the material Bulb, which the lab sets as the bulb slot.
# Each covers one case the mount and bulb checks must get right.
# Pendant 0.30 x 0.30 x 0.90: a canopy plate on top, a cord, an open shade and one round bulb in it.
PENDANT_BOXES = [
    ("Canopy", (0.09, 0.21), (0.09, 0.21), (0.87, 0.90), "Metal"),
    ("Cord", (0.145, 0.155), (0.145, 0.155), (0.40, 0.87), "Cord"),
    ("Shade_Top", (0.00, 0.30), (0.00, 0.30), (0.38, 0.40), "Shade"),
    ("Shade_L", (0.00, 0.01), (0.00, 0.30), (0.20, 0.38), "Shade"),
    ("Shade_R", (0.29, 0.30), (0.00, 0.30), (0.20, 0.38), "Shade"),
    ("Shade_F", (0.01, 0.29), (0.00, 0.01), (0.20, 0.38), "Shade"),
    ("Shade_B", (0.01, 0.29), (0.29, 0.30), (0.20, 0.38), "Shade"),
    ("Socket", (0.13, 0.17), (0.13, 0.17), (0.30, 0.38), "Metal"),
    ("Bulb", (0.11, 0.19), (0.11, 0.19), (0.22, 0.30), "Bulb"),
]

# Three bulb pendant 0.60 x 0.12 x 0.60: a canopy, a stem, a bar and three bulbs hanging from it, each its own piece.
CHANDELIER_BOXES = [
    ("Canopy", (0.24, 0.36), (0.00, 0.12), (0.57, 0.60), "Metal"),
    ("Stem", (0.29, 0.31), (0.05, 0.07), (0.30, 0.57), "Metal"),
    ("Bar", (0.00, 0.60), (0.04, 0.08), (0.28, 0.30), "Metal"),
    ("Socket_L", (0.03, 0.07), (0.04, 0.08), (0.22, 0.28), "Metal"),
    ("Socket_M", (0.28, 0.32), (0.04, 0.08), (0.22, 0.28), "Metal"),
    ("Socket_R", (0.53, 0.57), (0.04, 0.08), (0.22, 0.28), "Metal"),
    ("Bulb_L", (0.01, 0.09), (0.02, 0.10), (0.14, 0.22), "Bulb"),
    ("Bulb_M", (0.26, 0.34), (0.02, 0.10), (0.14, 0.22), "Bulb"),
    ("Bulb_R", (0.51, 0.59), (0.02, 0.10), (0.14, 0.22), "Bulb"),
]

# Ceiling tube 1.20 x 0.06 x 0.06: a batten fixed by its top with one long thin tube under it.
TUBE_BOXES = [
    ("Batten", (0.00, 1.20), (0.00, 0.06), (0.03, 0.06), "Metal"),
    ("Tube", (0.02, 1.18), (0.015, 0.045), (0.00, 0.03), "Bulb"),
]

# Wall sconce 0.12 x 0.15 x 0.20: a back plate at +Y, an arm and a bare bulb on a socket.
SCONCE_BOXES = [
    ("Plate", (0.00, 0.12), (0.20, 0.22), (0.00, 0.20), "Metal"),
    ("Arm", (0.05, 0.07), (0.10, 0.20), (0.09, 0.11), "Metal"),
    ("Socket", (0.04, 0.08), (0.08, 0.12), (0.11, 0.14), "Metal"),
    ("Bulb", (0.03, 0.09), (0.07, 0.13), (0.14, 0.20), "Bulb"),
]

# Wall spot 0.08 x 0.18 x 0.12: a back plate at +Y, an arm and a head that shines down through a flat lens.
WALL_SPOT_BOXES = [
    ("Plate", (0.00, 0.08), (0.16, 0.18), (0.00, 0.08), "Metal"),
    ("Arm", (0.03, 0.05), (0.06, 0.16), (0.03, 0.05), "Metal"),
    ("Head", (0.01, 0.07), (0.00, 0.06), (0.05, 0.12), "Metal"),
    ("Lens", (0.015, 0.065), (0.005, 0.055), (0.04, 0.05), "Bulb"),
]

# Floor lamp 0.30 x 0.30 x 1.60: a base, a pole, a bulb on a socket and an open shade round it.
FLOOR_LAMP_BOXES = [
    ("Base", (0.00, 0.30), (0.00, 0.30), (0.00, 0.03), "Metal"),
    ("Pole", (0.14, 0.16), (0.14, 0.16), (0.03, 1.40), "Metal"),
    ("Socket", (0.13, 0.17), (0.13, 0.17), (1.40, 1.45), "Metal"),
    ("Bulb", (0.11, 0.19), (0.11, 0.19), (1.45, 1.53), "Bulb"),
    ("Shade_L", (0.00, 0.01), (0.00, 0.30), (1.40, 1.60), "Shade"),
    ("Shade_R", (0.29, 0.30), (0.00, 0.30), (1.40, 1.60), "Shade"),
    ("Shade_F", (0.01, 0.29), (0.00, 0.01), (1.40, 1.60), "Shade"),
    ("Shade_B", (0.01, 0.29), (0.29, 0.30), (1.40, 1.60), "Shade"),
]

# Table lamp 0.28 x 0.28 x 0.45: a base, a stem, a bulb on a socket and an open shade round it.
TABLE_LAMP_BOXES = [
    ("Base", (0.00, 0.16), (0.00, 0.16), (0.00, 0.02), "Metal"),
    ("Stem", (0.07, 0.09), (0.07, 0.09), (0.02, 0.30), "Metal"),
    ("Socket", (0.06, 0.10), (0.06, 0.10), (0.30, 0.33), "Metal"),
    ("Bulb", (0.05, 0.11), (0.05, 0.11), (0.33, 0.39), "Bulb"),
    ("Shade_L", (-0.06, -0.05), (-0.06, 0.22), (0.30, 0.45), "Shade"),
    ("Shade_R", (0.21, 0.22), (-0.06, 0.22), (0.30, 0.45), "Shade"),
    ("Shade_F", (-0.05, 0.21), (-0.06, -0.05), (0.30, 0.45), "Shade"),
    ("Shade_B", (-0.05, 0.21), (0.21, 0.22), (0.30, 0.45), "Shade"),
]

# Light strip 1.00 x 0.02 x 0.012: a channel fixed by its top with a flat diffuser under it.
STRIP_BOXES = [
    ("Channel", (0.00, 1.00), (0.00, 0.02), (0.003, 0.012), "Metal"),
    ("Diffuser", (0.005, 0.995), (0.002, 0.018), (0.00, 0.003), "Bulb"),
]

# Downlight 0.14 x 0.14 x 0.015: a flush trim fixed by its top with a flat square diffuser under it.
DOWNLIGHT_BOXES = [
    ("Trim", (0.00, 0.14), (0.00, 0.14), (0.005, 0.015), "Metal"),
    ("Diffuser", (0.02, 0.12), (0.02, 0.12), (0.00, 0.005), "Bulb"),
]


# Returns boxes turned half a turn about Y inside their bounds, so what was on top is at the bottom: a pendant
# stored upside down, as some store models are.
def upside_down(boxes):
    low_x = min(box[1][0] for box in boxes)
    high_x = max(box[1][1] for box in boxes)
    low_z = min(box[3][0] for box in boxes)
    high_z = max(box[3][1] for box in boxes)
    return [(name, (low_x + high_x - x[1], low_x + high_x - x[0]), y, (low_z + high_z - z[1], low_z + high_z - z[0]),
             material) for name, x, y, z, material in boxes]


# Returns boxes turned a quarter turn about X so the back (+Y) faces down: a wall lamp stored with its mounting plate
# at the bottom.
def back_down(boxes):
    return [(name, x, z, (-y[1], -y[0]), material) for name, x, y, z, material in boxes]


LAMP_MATERIALS = {
    "Metal": (0.55, 0.55, 0.57),
    "Cord": (0.05, 0.05, 0.05),
    "Shade": (0.85, 0.80, 0.70),
}
# The bulb is near white and glows warm (Ke), so it reads as lit before a light is set.
BULB_MATERIAL = ("Bulb", (1.00, 0.97, 0.90), (1.00, 0.92, 0.80))


# Returns the materials of a lamp's boxes in the order they first appear, the bulb with its glow.
def lamp_materials(boxes):
    found = []
    for box in boxes:
        name = box[4]
        if any(entry[0] == name for entry in found):
            continue
        found.append(BULB_MATERIAL if name == BULB_MATERIAL[0] else (name, LAMP_MATERIALS[name]))
    return found


LAMPS = [
    ("lamp_pendant", PENDANT_BOXES),
    ("lamp_pendant_upside_down", upside_down(PENDANT_BOXES)),
    ("lamp_three_bulb", CHANDELIER_BOXES),
    ("lamp_tube", TUBE_BOXES),
    ("lamp_sconce", SCONCE_BOXES),
    ("lamp_sconce_plate_down", back_down(SCONCE_BOXES)),
    ("lamp_wall_spot", WALL_SPOT_BOXES),
    ("lamp_floor", FLOOR_LAMP_BOXES),
    ("lamp_table", TABLE_LAMP_BOXES),
    ("lamp_strip", STRIP_BOXES),
    ("lamp_downlight", DOWNLIGHT_BOXES),
]

# Folder name, label, boxes, and the material colors (Kd) in the order they first appear. A material may have a
# third value, the color it glows (Ke).
MODELS = [
    ("sofa", SOFA_BOXES, [("Fabric", (0.25, 0.32, 0.42)), ("Legs", (0.12, 0.09, 0.07))]),
    ("bed", BED_BOXES, [("Wood", (0.40, 0.27, 0.17)), ("Linen", (0.85, 0.84, 0.80))]),
    ("table", TABLE_BOXES, [("Wood", (0.55, 0.38, 0.24))]),
    ("tv", TV_BOXES, [("Plastic", (0.05, 0.05, 0.06)), ("Screen", (0.02, 0.03, 0.05))]),
    ("door", DOOR_BOXES, [("Wood", (0.62, 0.48, 0.34)), ("Metal", (0.60, 0.60, 0.62))]),
    ("window", WINDOW_BOXES, [("Frame", (0.90, 0.90, 0.88)), ("Glass", (0.70, 0.82, 0.88))]),
    ("shelf", SHELF_BOXES, [("Wood", (0.50, 0.35, 0.22))]),
    ("books", BOOKS_BOXES, [("Red", (0.55, 0.12, 0.10)), ("Blue", (0.12, 0.22, 0.45)), ("Green", (0.15, 0.40, 0.20))]),
    ("vase", VASE_BOXES, [("Clay", (0.72, 0.45, 0.30))]),
    ("picture", PICTURE_BOXES, [("Frame", (0.20, 0.15, 0.10)), ("Canvas", (0.80, 0.70, 0.45))]),
] + [(name, boxes, lamp_materials(boxes)) for name, boxes in LAMPS]


# Builds the text of a color only .mtl file, with the glow color of a material that has one.
def colors_mtl(label, materials):
    lines = ["# Materials of the sample " + label]
    for name, color, *glow in materials:
        lines += ["newmtl " + name, "Kd %.6f %.6f %.6f" % color]
        if glow:
            lines.append("Ke %.6f %.6f %.6f" % glow[0])
        lines.append("")
    return "\n".join(lines)


# Packs one PNG chunk.
def png_chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


# Builds a 1024 by 1024 wood grain picture with fixed values: upright grain lines of about 1.5 cm with their own
# shade each, and wider bands. The chair's UV layout spreads it over about 1.6 metres, which is as sharp as the
# sample wall and floor textures, so the export's texture sharpness check passes.
def wood_png():
    size = 1024
    grain = 10
    seed = 12345
    shades = []
    for _ in range(size // grain + 64):
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        shades.append((seed >> 16) % 13 - 6)
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        shift = ((y // 96) * 7) % 23
        for x in range(size):
            line = (x + shift) // grain
            stripe = 18 if line % 3 == 0 else 0
            band = 6 if ((x + shift // 2) // 176) % 2 == 0 else 0
            base = 150 - stripe + band + shades[line]
            rows += bytes([max(0, min(255, base + 40)), max(0, min(255, base)), max(0, min(255, base - 60))])
    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header)
            + png_chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + png_chunk(b"IEND", b""))


# Writes bytes to a file, making the folder when needed.
def write_file(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(data)


# Writes the sample model files next to this script.
def main():
    here = os.path.dirname(os.path.abspath(__file__))
    folder = os.path.join(here, "chair")
    write_file(os.path.join(folder, "chair.obj"), chair_obj().encode("ascii"))
    write_file(os.path.join(folder, "chair.mtl"), chair_mtl().encode("ascii"))
    write_file(os.path.join(folder, "chair_wood.png"), wood_png())
    for name, boxes, materials in MODELS:
        folder = os.path.join(here, name)
        write_file(os.path.join(folder, name + ".obj"), boxes_obj(name, name + ".mtl", boxes).encode("ascii"))
        write_file(os.path.join(folder, name + ".mtl"), colors_mtl(name, materials).encode("ascii"))
    print("Wrote the sample models to " + here)


if __name__ == "__main__":
    sys.exit(main())
