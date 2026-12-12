import math

import bmesh
import bpy
from mathutils import Vector

from . import Step, report
from ..registry import BUILD_STEPS

ORDER = 85
KIND = "decal"


# Returns the plan's decals by id, from the plan the job carries.
def plan_decals(ctx):
    found = {}
    for floor in ctx.params.get("plan", {}).get("floors", []):
        for decal in floor.get("decals", []):
            found[decal["id"]] = decal
    return found


# Returns the two directions in the plane of a decal and its rotation: right and up, as core lays them out. A wall
# decal stands up along the world's z, a floor or ceiling decal along y (a wall decal on a level face takes the floor
# axes, and a floor decal on an upright face the wall ones), then both are turned about the face's normal by
# the decal's rotation, anticlockwise seen from the front.
def plane_axes(normal, surface, rotation):
    up = Vector((0.0, 0.0, 1.0)) if surface == "wall" else Vector((0.0, 1.0, 0.0))
    if up.cross(normal).length < 1e-6:
        up = Vector((0.0, 1.0, 0.0)) if surface == "wall" else Vector((0.0, 0.0, 1.0))
    right = up.cross(normal).normalized()
    angle = math.radians(rotation)
    cos, sin = math.cos(angle), math.sin(angle)
    return right * cos + up * sin, up * cos - right * sin


# Gives a decal object UVs from 0 to 1 over its quad, in the directions the decal's rotation says, so the whole picture
# is on it once, and returns true. A quad with no face gives false.
def fit_uvs(obj, decal):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    try:
        layer = bm.loops.layers.uv.get("UVMap") or bm.loops.layers.uv.new("UVMap")
        if not bm.faces:
            return False
        normal = Vector((0.0, 0.0, 0.0))
        centre = Vector((0.0, 0.0, 0.0))
        for face in bm.faces:
            normal += face.normal * face.calc_area()
        for vert in bm.verts:
            centre += vert.co
        centre /= len(bm.verts)
        right, up = plane_axes(normal.normalized(), decal["surface"], decal.get("rotation", 0.0))
        for face in bm.faces:
            for loop in face.loops:
                offset = loop.vert.co - centre
                loop[layer].uv = (offset.dot(right) / decal["width"] + 0.5, offset.dot(up) / decal["height"] + 0.5)
        bm.to_mesh(obj.data)
    finally:
        bm.free()
    return True


# Returns true when the material of a decal object has an opacity map, the picture's cut out.
def has_opacity(ctx, obj):
    names = {m.name for m in obj.data.materials if m is not None}
    for entry in ctx.state.get("built_materials", []):
        if entry["name"] in names and (entry.get("maps") or {}).get("opacity"):
            return True
    return False


# Takes a decal object out of the build and its lists.
def drop(ctx, obj):
    ctx.state.get("part_objects", {}).pop(obj.name, None)
    ctx.state["built_objects"] = [e for e in ctx.state.get("built_objects", []) if e["name"] != obj.name]
    mesh = obj.data
    bpy.data.objects.remove(obj)
    if mesh.users == 0:
        bpy.data.meshes.remove(mesh)


# Gives every decal object of the build its picture: UVs from 0 to 1 over its quad, in the decal's own turn. A decal whose
# material is not the library material of a picture with an opacity map (the library has none under the decal's id) is
# taken out, with a warning, because a flat quad of a wall's look would hide the wall instead of marking it.
def run(ctx):
    decals = plan_decals(ctx)
    for name, obj in sorted(ctx.state.get("part_objects", {}).items()):
        if obj.get("plynth_kind") != KIND:
            continue
        decal = decals.get(obj.get("plynth_id"))
        if decal is None:
            continue
        if not has_opacity(ctx, obj):
            report(ctx, "decal_picture_missing", "warning",
                   "The decal %s has no picture in the library (the material %s with an opacity map), so it is left out." % (
                       decal["id"], decal["decal"]), None, decal["id"])
            drop(ctx, obj)
            continue
        fit_uvs(obj, decal)


BUILD_STEPS.register("decals", Step(ORDER, "Laying decals", run))
