"""Small lamps for the mount check, made of plain cylinders and boxes: a pendant with its ceiling rose at the bottom
and the same pendant the right way up, a wall light whose back plate faces the front, and a floor lamp standing on
its head. Each glowing part has an Emission material. Run with Blender to write them all into a folder:

    blender --background --factory-startup --python mount_fixtures.py -- <folder>
"""
import math
import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from import_fixtures import add_box, add_mesh, new_material, reset, save  # noqa: E402

SEGMENTS = 32
PENDANT_HEIGHT = 0.9


# Adds a cylinder about the Z axis from z0 to z1, with end discs when caps is set, and returns it.
def add_cylinder(name, radius, z0, z1, caps=True):
    points, faces = [], []
    for z in (z0, z1):
        for k in range(SEGMENTS):
            angle = 2.0 * math.pi * k / SEGMENTS
            points.append((radius * math.cos(angle), radius * math.sin(angle), z))
    for k in range(SEGMENTS):
        nxt = (k + 1) % SEGMENTS
        faces.append((k, nxt, SEGMENTS + nxt, SEGMENTS + k))
    if caps:
        faces.append(tuple(reversed(range(SEGMENTS))))
        faces.append(tuple(range(SEGMENTS, 2 * SEGMENTS)))
    return add_mesh(name, points, faces)


# Returns a material that glows with an Emission node.
def glow_material(name="Glass"):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    nodes = material.node_tree.nodes
    emission = nodes.new("ShaderNodeEmission")
    emission.inputs["Strength"].default_value = 5.0
    output = next(n for n in nodes if n.bl_idname == "ShaderNodeOutputMaterial")
    material.node_tree.links.new(emission.outputs[0], output.inputs[0])
    return material


# Gives every object a plain material, and the glowing ones the glow.
def paint(plain_objects, glowing_objects):
    plain, _ = new_material("Metal")
    glow = glow_material()
    for obj in plain_objects:
        obj.data.materials.append(plain)
    for obj in glowing_objects:
        obj.data.materials.append(glow)


# Builds a pendant in the open scene: a rose 0.12 across and a thin cable, a closed shade 0.6 across and a bulb inside
# it. upside_down puts the rose at the bottom, as some store files have it.
def build_pendant(upside_down):
    flip = (lambda z: z) if upside_down else (lambda z: PENDANT_HEIGHT - z)
    span = lambda a, b: (min(flip(a), flip(b)), max(flip(a), flip(b)))  # noqa: E731
    rose = add_cylinder("rose", 0.06, *span(0.0, 0.03))
    cable = add_cylinder("cable", 0.004, *span(0.03, 0.5), caps=False)
    shade = add_cylinder("shade", 0.3, *span(0.5, 0.9))
    bulb = add_cylinder("bulb", 0.04, *span(0.62, 0.72))
    paint([rose, cable, shade], [bulb])


# Builds a wall light in the open scene with its back plate on the front (-Y) and its glowing bulb toward the back.
def build_wall_light():
    plate = add_box("plate", (0.12, 0.02, 0.2), (0.0, -0.09, 0.1))
    arm = add_box("arm", (0.02, 0.1, 0.02), (0.0, -0.03, 0.1))
    bulb = add_box("bulb", (0.06, 0.06, 0.06), (0.0, 0.03, 0.1))
    paint([plate, arm], [bulb])


# Builds a floor lamp standing on its head: the round base on top, a thin pole, an open shade at the bottom with its
# bulb.
def build_head_down_floor_lamp():
    base = add_cylinder("base", 0.15, 1.47, 1.5)
    pole = add_cylinder("pole", 0.01, 0.3, 1.47, caps=False)
    shade = add_cylinder("shade", 0.2, 0.0, 0.3, caps=False)
    bulb = add_cylinder("bulb", 0.03, 0.1, 0.2)
    paint([base, pole, shade], [bulb])


# Builds a chair-like stool on four thin legs that does not glow.
def build_stool():
    seat = add_box("seat", (0.4, 0.4, 0.04), (0.0, 0.0, 0.45))
    legs = [add_box("leg_%d" % k, (0.02, 0.02, 0.43), (x, y, 0.215))
            for k, (x, y) in enumerate(((-0.18, -0.18), (0.18, -0.18), (-0.18, 0.18), (0.18, 0.18)))]
    paint([seat] + legs, [])


KINDS = {
    "pendant_upside_down": lambda: build_pendant(True),
    "pendant": lambda: build_pendant(False),
    "wall_light": build_wall_light,
    "floor_lamp_head_down": build_head_down_floor_lamp,
    "stool": build_stool,
}


# Writes one fixture as a .blend file.
def make(kind, path):
    reset()
    KINDS[kind]()
    save(path)


# Writes every fixture into a folder, each in a folder of its own named after it.
def main(folder):
    for name in KINDS:
        make(name, os.path.join(folder, name, "model.blend"))


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if not arguments:
        print("Give the folder to write the fixtures into after --.")
        sys.exit(1)
    main(os.path.abspath(arguments[0]))
