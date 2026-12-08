import numpy as np

from . import Step, share_repeats
from .lightmap_rules import LIGHTMAP_UV_NAME
from ..meshes import UV_NAME
from ..quality._common import read_ints, read_points, read_uvs
from ..quality.uvs import EMPTY_UV_AREA, MIN_FACE_AREA
from ..registry import EXPORT_STEPS

ORDER = 42


# Reads the area of every face of a mesh twice: in its UV map and in square metres. Returns two arrays.
def face_areas(mesh, layer):
    count = len(mesh.polygons)
    area = np.zeros(count, dtype=np.float64)
    mesh.polygons.foreach_get("area", area)
    uv_area = np.zeros(count, dtype=np.float64)
    mesh.calc_loop_triangles()
    triangles = len(mesh.loop_triangles)
    if triangles == 0:
        return uv_area, area
    loops = read_ints(mesh.loop_triangles, "loops", triangles * 3)
    polygon = read_ints(mesh.loop_triangles, "polygon_index", triangles)
    corners = read_uvs(mesh, layer)[loops.reshape(-1, 3)]
    first = corners[:, 1] - corners[:, 0]
    second = corners[:, 2] - corners[:, 0]
    tri_area = np.abs(first[:, 0] * second[:, 1] - first[:, 1] * second[:, 0]) * 0.5
    uv_area = np.bincount(polygon, weights=tri_area, minlength=count)
    return uv_area, area


# Returns the corner indexes of the given faces, and for each corner the face it belongs to.
def face_loops(mesh, faces):
    count = len(mesh.polygons)
    starts = read_ints(mesh.polygons, "loop_start", count)
    totals = read_ints(mesh.polygons, "loop_total", count)
    faces = np.asarray(faces, dtype=np.int64)
    if not len(faces):
        return np.zeros(0, dtype=np.int64), np.zeros(0, dtype=np.int64)
    owner = np.repeat(faces, totals[faces])
    offsets = np.arange(len(owner)) - np.repeat(np.cumsum(totals[faces]) - totals[faces], totals[faces])
    return starts[owner] + offsets, owner


# Gives the faces new UVs in metres on the world plane their normal is closest to, the same rule the build
# uses for its own parts (meshes.project_face). With a frame (the placement of an item placed more than once) the
# planes are the asset's own, so every copy gets the same UVs and the copies can share one mesh (issue 182).
def project(mesh, layer, faces, frame=None):
    loops, owner = face_loops(mesh, faces)
    if not len(loops):
        return
    normals = np.zeros(len(mesh.polygons) * 3, dtype=np.float64)
    mesh.polygons.foreach_get("normal", normals)
    normal = normals.reshape(-1, 3)[owner]
    vertex_of = read_ints(mesh.loops, "vertex_index", len(mesh.loops))
    co = read_points(mesh)[vertex_of[loops]]
    if frame is not None:
        placement = np.array(frame, dtype=np.float64)
        inverse = np.linalg.inv(placement)
        co = co @ inverse[:3, :3].T + inverse[:3, 3]
        normal = normal @ placement[:3, :3]
    normal = np.abs(normal)
    on_z = (normal[:, 2] >= normal[:, 0]) & (normal[:, 2] >= normal[:, 1])
    on_x = ~on_z & (normal[:, 0] >= normal[:, 1])
    uv = read_uvs(mesh, layer)
    uv[loops, 0] = np.where(on_z, co[:, 0], np.where(on_x, co[:, 1], co[:, 0]))
    uv[loops, 1] = np.where(on_z, co[:, 1], co[:, 2])
    layer.uv.foreach_set("vector", uv.ravel())


# Returns the faces whose UVs have no area in the map while the face itself has some.
def empty_faces(mesh, layer):
    uv_area, area = face_areas(mesh, layer)
    return np.flatnonzero((uv_area < EMPTY_UV_AREA) & (area > MIN_FACE_AREA))


# Copies the UVs of the faces from another map of the mesh where those faces have area, which is where a part
# joined from pieces whose maps had other names keeps its real UVs. Returns the faces no map could give.
def borrow(mesh, layer, faces):
    left = np.asarray(faces, dtype=np.int64)
    for other in mesh.uv_layers:
        if not len(left):
            break
        if other.name in (layer.name, LIGHTMAP_UV_NAME):
            continue
        other_area, _ = face_areas(mesh, other)
        usable = left[other_area[left] >= EMPTY_UV_AREA]
        if not len(usable):
            continue
        loops, _ = face_loops(mesh, usable)
        uv = read_uvs(mesh, layer)
        uv[loops] = read_uvs(mesh, other)[loops]
        layer.uv.foreach_set("vector", uv.ravel())
        left = np.setdiff1d(left, usable)
    return left


# Returns the UV maps of a mesh that show: the one the viewport uses and the one that renders, never the lightmap.
def shown_layers(mesh):
    found = []
    for layer in (mesh.uv_layers.active, next((entry for entry in mesh.uv_layers if entry.active_render), None)):
        if layer is not None and layer.name != LIGHTMAP_UV_NAME and layer not in found:
            found.append(layer)
    return found


# Gives one exported object usable UVs: a mesh without a UV map gets one projected in metres, and a face whose
# UVs have no area takes them from another map of the mesh or gets them projected. A mesh shared with other
# objects or read from a library file is copied first, so no asset file or other object changes. Returns what
# was done as {"object", "made", "faces"}, or None when nothing was needed. frame is as project takes it.
def fix_object(obj, frame=None):
    mesh = obj.data
    if mesh is None or not len(mesh.polygons):
        return None
    needs_map = not len(mesh.uv_layers)
    empty = {} if needs_map else {layer.name: empty_faces(mesh, layer) for layer in shown_layers(mesh)}
    if not needs_map and not any(len(faces) for faces in empty.values()):
        return None
    if mesh.users > 1 or mesh.library is not None:
        obj.data = mesh.copy()
        mesh = obj.data
    if needs_map:
        layer = mesh.uv_layers.new(name=UV_NAME)
        project(mesh, layer, np.arange(len(mesh.polygons)), frame)
        mesh.update()
        return {"object": obj.name, "made": True, "faces": len(mesh.polygons)}
    fixed = set()
    for name, faces in empty.items():
        if not len(faces):
            continue
        layer = mesh.uv_layers[name]
        project(mesh, layer, borrow(mesh, layer, faces), frame)
        fixed.update(faces.tolist())
    mesh.update()
    return {"object": obj.name, "made": False, "faces": len(fixed)}


# Makes sure every exported mesh has usable UVs before the checks run: a mesh without a UV map, such as a library
# asset that came without one, gets a map projected in metres, and faces whose UVs have no area get new ones.
# Only the export's copy of building.blend changes; it is never saved and library asset files are never
# touched. An item placed more than once is projected in its own frame when repeats share a mesh. What was done
# is kept in ctx.state["fixed_uvs"], in name order.
def run(ctx):
    done = []
    frames = repeated_frames(ctx)
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH":
            continue
        fixed = fix_object(obj, frames.get(obj.name))
        if fixed is not None:
            done.append(fixed)
    ctx.state["fixed_uvs"] = done


# Returns {object name: placement} for the items whose asset is placed more than once, when the job lets repeated
# placements share one mesh, else an empty dict.
def repeated_frames(ctx):
    if (ctx.params.get("shaping") or {}).get("share_repeats", True) is False:
        return {}
    counts = {}
    for obj in ctx.state["meshes"]:
        source = obj.get(share_repeats.SOURCE_PROPERTY)
        if source is not None:
            counts[source] = counts.get(source, 0) + 1
    frames = {}
    for obj in ctx.state["meshes"]:
        if counts.get(obj.get(share_repeats.SOURCE_PROPERTY), 0) > 1:
            placement = share_repeats.placement_of(obj)
            if placement is not None:
                frames[obj.name] = placement
    return frames


EXPORT_STEPS.register("fix_uvs", Step(ORDER, "Giving every mesh usable UVs", run))
