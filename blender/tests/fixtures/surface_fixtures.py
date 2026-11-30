"""Small .blend models for the upright turn and the surface bake checks: a chair made with Y up that lies on its
back, a cube and a curved bench with a procedural brick on generated coordinates, and a cube whose colour mixes with
a Fresnel. The tests make them in a temporary folder. Run with Blender to write them all into a folder:

    blender --background --factory-startup --python surface_fixtures.py -- <folder>
"""
import math
import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from import_fixtures import add_box, add_mesh, new_material, reset, save  # noqa: E402

# The chair: a body 0.5 wide (X), 1.0 along Y and 0.4 along Z, and a knob 0.1 high on its Y end. Made with Y up, so it
# lies on its back once Z is up; a quarter turn about X stands it upright, 1.1 high.
CHAIR_BODY = (0.5, 1.0, 0.4)
CHAIR_KNOB = (0.1, 0.1, 0.1)
CHAIR_HEIGHT = 1.1
BENCH_RADII = (0.6, 1.0)
BENCH_HEIGHTS = (0.4, 0.45)
BENCH_SEGMENTS = 24


# Makes a material whose colour and roughness are a procedural brick. With coordinates "object" the Texture Coordinate
# Object output feeds it; otherwise nothing is linked to Vector, so it reads the generated coordinates.
def brick_material(name, coordinates="generated"):
    material, principled = new_material(name)
    tree = material.node_tree
    brick = tree.nodes.new("ShaderNodeTexBrick")
    brick.inputs["Scale"].default_value = 6.0
    brick.inputs["Color1"].default_value = (0.7, 0.2, 0.1, 1.0)
    brick.inputs["Color2"].default_value = (0.55, 0.15, 0.08, 1.0)
    brick.inputs["Mortar"].default_value = (0.9, 0.9, 0.85, 1.0)
    if coordinates == "object":
        source = tree.nodes.new("ShaderNodeTexCoord")
        tree.links.new(source.outputs["Object"], brick.inputs["Vector"])
    tree.links.new(brick.outputs["Color"], principled.inputs["Base Color"])
    tree.links.new(brick.outputs["Fac"], principled.inputs["Roughness"])
    return material


# Makes a material whose colour mixes two colours by a Fresnel, which depends on the view.
def fresnel_material(name):
    material, principled = new_material(name)
    tree = material.node_tree
    fresnel = tree.nodes.new("ShaderNodeFresnel")
    mix = tree.nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.inputs[6].default_value = (0.8, 0.1, 0.1, 1.0)
    mix.inputs[7].default_value = (0.1, 0.1, 0.8, 1.0)
    tree.links.new(fresnel.outputs["Fac"], mix.inputs[0])
    tree.links.new(mix.outputs[2], principled.inputs["Base Color"])
    return material


# Returns the points and faces of a curved bench: a seat 0.4 wide and 0.05 thick bent through half a circle.
def bench_shape():
    points = []
    faces = []
    for step in range(BENCH_SEGMENTS + 1):
        angle = math.pi * step / BENCH_SEGMENTS
        for radius in BENCH_RADII:
            for height in BENCH_HEIGHTS:
                points.append((radius * math.cos(angle), radius * math.sin(angle), height))
    for step in range(BENCH_SEGMENTS):
        a = step * 4
        b = a + 4
        faces += [(a, b, b + 1, a + 1), (a + 2, a + 3, b + 3, b + 2), (a, a + 2, b + 2, b),
                  (a + 1, b + 1, b + 3, a + 3)]
    faces += [(0, 1, 3, 2), (BENCH_SEGMENTS * 4, BENCH_SEGMENTS * 4 + 2, BENCH_SEGMENTS * 4 + 3,
                             BENCH_SEGMENTS * 4 + 1)]
    return points, faces


# Writes the chair lying on its back.
def make_lying_chair(path):
    reset()
    body = add_box("body", CHAIR_BODY)
    knob = add_box("knob", CHAIR_KNOB, (0.0, CHAIR_BODY[1] / 2.0 + CHAIR_KNOB[1] / 2.0, 0.0))
    material, _ = new_material("Paint")
    for obj in (body, knob):
        obj.data.materials.append(material)
    save(path)


# Writes a cube with the brick on generated coordinates and no UV map at all.
def make_brick_cube(path):
    reset()
    cube = add_box("cube", (0.5, 0.5, 0.5), (0.0, 0.0, 0.25))
    cube.data.uv_layers.remove(cube.data.uv_layers[0])
    cube.data.materials.append(brick_material("Brick"))
    save(path)


# Writes the curved bench with the brick on the Texture Coordinate Object output.
def make_brick_bench(path):
    reset()
    points, faces = bench_shape()
    bench = add_mesh("bench", points, faces)
    bench.data.uv_layers.remove(bench.data.uv_layers[0])
    bench.data.materials.append(brick_material("BenchBrick", "object"))
    save(path)


# Writes a cube whose colour mixes with a Fresnel.
def make_fresnel_cube(path):
    reset()
    cube = add_box("cube", (0.5, 0.5, 0.5), (0.0, 0.0, 0.25))
    cube.data.materials.append(fresnel_material("Glow"))
    save(path)


KINDS = {
    "lying_chair": make_lying_chair,
    "brick_cube": make_brick_cube,
    "brick_bench": make_brick_bench,
    "fresnel_cube": make_fresnel_cube,
}


# Writes every fixture into a folder, each in a folder of its own named after it.
def main(folder):
    for name, make in KINDS.items():
        make(os.path.join(folder, name, "model.blend"))


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if not arguments:
        print("Give the folder to write the fixtures into after --.")
        sys.exit(1)
    main(os.path.abspath(arguments[0]))
