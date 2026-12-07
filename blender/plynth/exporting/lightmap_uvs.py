import bpy
import numpy as np

from . import Step, will_write
from .lightmap_rules import (LIGHTMAP_UV_NAME, PADDING_TEXELS, UNIT_SQUARE_TOLERANCE, island_margin,
                             lightmap_resolution)
from ..meshes import UV_NAME
from ..quality.uvs import has_overlap
from ..registry import EXPORT_STEPS

ORDER = 57
CHECK_LIMIT = 20000


# Returns the size of the box around an object as (width, depth, height).
def object_size(obj):
    low = [min(c[i] for c in obj.bound_box) for i in range(3)]
    high = [max(c[i] for c in obj.bound_box) for i in range(3)]
    scale = obj.matrix_world.to_scale()
    return [(high[i] - low[i]) * abs(scale[i]) for i in range(3)]


# Returns the UV triangles of one layer as an array of shape (triangles, 3, 2), or None for a mesh without any.
def layer_triangles(mesh, layer):
    mesh.calc_loop_triangles()
    count = len(mesh.loop_triangles)
    if count == 0:
        return None
    loops = np.empty(count * 3, dtype=np.int64)
    mesh.loop_triangles.foreach_get("loops", loops)
    uv = np.empty(len(mesh.loops) * 2, dtype=np.float64)
    layer.uv.foreach_get("vector", uv)
    return uv.reshape(-1, 2)[loops.reshape(-1, 3)]


# Unwraps the active UV map of an object with the given gap between islands.
def unwrap(obj, margin, lightmap_pack=False):
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    with bpy.context.temp_override(active_object=obj, object=obj, selected_objects=[obj],
                                   selected_editable_objects=[obj]):
        bpy.ops.object.mode_set(mode="EDIT")
        try:
            bpy.ops.mesh.select_all(action="SELECT")
            if lightmap_pack:
                bpy.ops.uv.lightmap_pack(PREF_CONTEXT="ALL_FACES", PREF_PACK_IN_ONE=True, PREF_NEW_UVLAYER=False,
                                         PREF_BOX_DIV=48, PREF_MARGIN_DIV=max(margin * 4.0, 0.05))
            else:
                bpy.ops.uv.smart_project(angle_limit=1.15192, island_margin=margin, area_weight=0.0,
                                         correct_aspect=True, scale_to_bounds=False)
        finally:
            bpy.ops.object.mode_set(mode="OBJECT")
    obj.select_set(False)


# Says whether a lightmap layer is usable: every UV in the 0 to 1 square and, for a mesh small enough to test,
# no two triangles on the same spot. Returns (clean, checked).
def layer_is_clean(mesh):
    triangles = layer_triangles(mesh, mesh.uv_layers[LIGHTMAP_UV_NAME])
    if triangles is None:
        return True, True
    corners = triangles.reshape(-1, 2)
    if not bool(((corners >= -UNIT_SQUARE_TOLERANCE) & (corners <= 1.0 + UNIT_SQUARE_TOLERANCE)).all()):
        return False, True
    if len(triangles) > CHECK_LIMIT:
        return True, False
    return not has_overlap(triangles), True


# Gives one mesh object its lightmap UV map: a new map after its own, unwrapped into islands that do not overlap
# and stay PADDING_TEXELS apart at the mesh's lightmap resolution. The mesh's own maps and which one is used
# for shading stay as they were. Returns (overlapping, checked).
def add_lightmap(obj):
    mesh = obj.data
    layers = mesh.uv_layers
    old = layers.get(LIGHTMAP_UV_NAME)
    if old is not None:
        layers.remove(old)
    if len(layers) == 0:
        layers.new(name=UV_NAME)
    shown = layers.active.name
    rendered = next((layer for layer in layers if layer.active_render), layers[0]).name
    layer = layers.new(name=LIGHTMAP_UV_NAME)
    layers.active = layer
    margin = island_margin(lightmap_resolution(object_size(obj)))
    try:
        unwrap(obj, margin)
        clean, checked = layer_is_clean(mesh)
        if not clean:
            unwrap(obj, margin, lightmap_pack=True)
            clean, checked = layer_is_clean(mesh)
    finally:
        layers = mesh.uv_layers
        layers.active = layers[shown]
        layers[rendered].active_render = True
    return not clean, checked


# Adds a lightmap UV map to every exported mesh, building meshes, kit pieces and distance versions alike, in
# both profiles, so a game engine can bake light into a map where no two surfaces share a spot. Runs only when
# the files will be written. Collision meshes and lights have none.
def run(ctx):
    report = {"meshes": 0, "padding_texels": PADDING_TEXELS, "overlapping": [], "unchecked": 0}
    ctx.state["lightmap_report"] = report
    if not will_write(ctx):
        return
    targets = [o for o in ctx.state["meshes"] + ctx.state.get("lod_objects", [])
               if o.type == "MESH" and len(o.data.polygons)]
    for obj in sorted(targets, key=lambda o: o.name):
        overlapping, checked = add_lightmap(obj)
        report["meshes"] += 1
        if overlapping:
            report["overlapping"].append(obj.name)
        if not checked:
            report["unchecked"] += 1


EXPORT_STEPS.register("lightmap_uvs", Step(ORDER, "Making the lightmap UVs", run))
