import math
import os

import bmesh
import bpy
from mathutils import Matrix

STEP_COUNT = 16
TOP = 3.0
STRAIGHT_WIDTH = 1.0
STRAIGHT_DEPTH = 4.32
U_WIDTH = 2.0
U_DEPTH = 2.4
RAIL = 0.05
RAIL_HEIGHT = 0.9


# Returns a material of one flat colour with the given name.
def flat_material(name, colour):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    mat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*colour, 1.0)
    return mat


# Adds a box between two corners to a bmesh and returns its faces.
def add_box(bm, low, high):
    made = bmesh.ops.create_cube(bm, size=1.0, calc_uvs=True)
    for vert in made["verts"]:
        vert.co = tuple(low[i] + (high[i] - low[i]) * (vert.co[i] + 0.5) for i in range(3))
    return made["verts"]


# Makes a mesh object from a bmesh in the given collection.
def object_from(name, bm, collection, materials):
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for mat in materials:
        mesh.materials.append(mat)
    obj = bpy.data.objects.new(name, mesh)
    collection.objects.link(obj)
    return obj


# Saves a blend file with one collection named after the asset, made by fill(collection, wood, metal) with its y from 0 to depth, then moved so the pivot is the box centre, and
# empties the session. Returns the path. The asset's pivot is the bottom centre of its box, its front at -y.
def save_asset(path, asset_id, fill, depth):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    collection = bpy.data.collections.new(asset_id)
    bpy.context.scene.collection.children.link(collection)
    fill(collection, flat_material("Wood", (0.55, 0.35, 0.18)), flat_material("Metal", (0.7, 0.7, 0.72)))
    for obj in collection.objects:
        obj.data.transform(Matrix.Translation((0.0, -depth / 2, 0.0)))
    bpy.ops.wm.save_as_mainfile(filepath=path)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    return path


# Fills a straight stair asset: sixteen wooden steps climbing along +y over 4.32 m to 3.0 m, and a sloping
# rail of metal along its left edge that rises above the top step.
def fill_straight(collection, wood, metal):
    rise = TOP / STEP_COUNT
    tread = STRAIGHT_DEPTH / STEP_COUNT
    bm = bmesh.new()
    for k in range(1, STEP_COUNT + 1):
        add_box(bm, (-STRAIGHT_WIDTH / 2, (k - 1) * tread, 0.0), (STRAIGHT_WIDTH / 2, k * tread, k * rise))
    object_from("steps", bm, collection, [wood])
    bm = bmesh.new()
    for vert in bmesh.ops.create_cube(bm, size=1.0, calc_uvs=True)["verts"]:
        x, y, z = vert.co
        along = y + 0.5
        vert.co = (-STRAIGHT_WIDTH / 2 + (x + 0.5) * RAIL, along * STRAIGHT_DEPTH,
                   RAIL_HEIGHT + rise + along * (TOP - rise) + (z + 0.5) * RAIL)
    object_from("rail", bm, collection, [metal])


# Fills a U stair asset, 2.0 m wide and 2.4 m deep, turning right: eight steps up the left side to a landing at
# the back, eight more down the right side to the front, and a metal newel at the turn.
def fill_u(collection, wood, metal):
    rise = TOP / STEP_COUNT
    half = STEP_COUNT // 2
    flight = U_DEPTH * 0.75
    tread = flight / half
    bm = bmesh.new()
    for k in range(1, half + 1):
        back = U_DEPTH if k == half else k * tread
        add_box(bm, (-U_WIDTH / 2, (k - 1) * tread, 0.0), (0.0, back, k * rise))
    add_box(bm, (0.0, flight, 0.0), (U_WIDTH / 2, U_DEPTH, half * rise))
    for j in range(1, half + 1):
        add_box(bm, (0.0, flight - j * tread, 0.0), (U_WIDTH / 2, flight - (j - 1) * tread, (half + j) * rise))
    object_from("steps", bm, collection, [wood])
    bm = bmesh.new()
    add_box(bm, (-0.03, flight - 0.03, half * rise), (0.03, flight + 0.03, half * rise + 1.0))
    object_from("newel", bm, collection, [metal])


# Returns the points a box of the asset covers on the plan once it is turned a quarter to climb along +x: the
# world x range and y range of a hole for an asset of width and depth centred at plan (x, y).
def box_rect(x, y, width, depth):
    return (x - depth / 2, x + depth / 2), (y - width / 2, y + width / 2)


# Returns the world turn that makes an asset's +y (its climb) run along world +x.
def climb_along_x():
    return -math.pi / 2
