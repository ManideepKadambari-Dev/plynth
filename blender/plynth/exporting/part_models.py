import bmesh
import bpy
import numpy as np
from mathutils import Matrix

from . import COLLISION_KIND, sanitize, unique_name
from . import lighten_rules, mesh_hash, part_kinds
from . import part_model_rules as rules
from . import shape_rules
from .instances import placement_id
from .name_objects import ENGINE_COLLISION_PREFIX, ENGINE_MESH_PREFIX
from .share_repeats import local_arrays
from ..building import collision as build_collision

MODEL_KIND = "group"
HULL_MIN_THICKNESS = 0.02


# Returns the points of a mesh object as an (n, 3) array. Parts are at the origin with their points in the building's
# frame by now, so these are world points.
def object_points(obj):
    points = np.zeros(len(obj.data.vertices) * 3, dtype=np.float64)
    obj.data.vertices.foreach_get("co", points)
    return points.reshape(-1, 3)


# Returns the inverse of the frame at origin turned by angle, as a Matrix.
def frame_inverse(origin, angle):
    return Matrix(rules.frame_rows(origin, angle)).inverted()


# Returns the key two parts must share to be one model: kind, counts of points, faces and corners, and slot names.
def model_key(obj):
    mesh = obj.data
    return (obj.get("plynth_kind"), len(mesh.vertices), len(mesh.polygons), len(mesh.loops),
            tuple(m.name if m is not None else "" for m in mesh.materials))


# Returns the arrays of a part in a model's frame (inverse takes the building's frame to it) with the UV maps that were
# projected on the world planes projected on the model's own planes, so copies in other places still compare equal.
def model_arrays(obj, points, inverse, own=True):
    arrays = local_arrays(obj, inverse)
    if arrays is None or not own:
        return arrays
    layers = dict(arrays["layers"])
    for layer in obj.data.uv_layers:
        if layer.name in layers:
            layers[layer.name] = rules.own_frame_uv(layers[layer.name], points, arrays["points"], arrays["corners"],
                                                    arrays["starts"])
    return dict(arrays, layers=layers)


# Says whether a part's arrays (None when unreadable) are those of the model, after the part's UV maps are moved by whole
# tiles. own says whether the arrays have their UVs on the model's own planes or as they are.
def matches(model, arrays, own):
    reference = model["arrays" if own else "plain_arrays"]
    if arrays is None or reference is None:
        return False
    arrays = dict(arrays, layers=rules.align_uv_layers(reference["layers"], arrays["layers"], model["uv_names"]))
    return arrays["materials"] == reference["materials"] and lighten_rules.same_mesh(reference, arrays)


# Sorts parts into models. Returns a list of dicts {"rep", "origin", "arrays", "points", "uv_names", "members"} where
# members is [(object, turn, origin)] and the first member is the representative, in the order of names (the name each
# part had before the export renamed it), so the representative, and with it the model's frame, does not change when
# something unrelated is added to the building. A part that matches no model so far is the representative of a new one.
def find_models(parts, names):
    models = []
    by_key = {}
    for obj in sorted(parts, key=lambda o: names.get(o, o.name)):
        points = object_points(obj)
        origin = rules.frame_origin(points) if len(points) else np.zeros(3)
        key = model_key(obj)
        joined = False
        for model in by_key.get(key, []):
            if model["arrays"] is None or not len(points):
                continue
            angle = rules.match_turn(model["points"], points)
            if angle is None:
                continue
            inverse = frame_inverse(origin, angle)
            if matches(model, model_arrays(obj, points, inverse), True):
                model["members"].append((obj, angle, origin))
                joined = True
                break
            if matches(model, model_arrays(obj, points, inverse, own=False), False):
                model["members"].append((obj, angle, origin))
                model["plain"] = True
                joined = True
                break
        if joined:
            continue
        model = {"rep": obj, "origin": origin, "points": points,
                 "uv_names": [layer.name for layer in obj.data.uv_layers],
                 "arrays": model_arrays(obj, points, frame_inverse(origin, 0.0)) if len(points) else None,
                 "plain": False,
                 "plain_arrays": model_arrays(obj, points, frame_inverse(origin, 0.0), own=False) if len(points) else None,
                 "members": [(obj, 0.0, origin)]}
        by_key.setdefault(key, []).append(model)
        models.append(model)
    return models


# Makes the mesh object of a model in its own frame: the representative's mesh moved so the frame's origin is the
# object's origin. It keeps the representative's collections and gets the plan marks every joined mesh has.
def make_model_object(model, name, group_id, kind):
    rep = model["rep"]
    data = rep.data.copy()
    data.transform(frame_inverse(model["origin"], 0.0))
    if model["arrays"] is not None and not model["plain"]:
        for layer in data.uv_layers:
            if layer.name in model["arrays"]["layers"]:
                layer.uv.foreach_set("vector", model["arrays"]["layers"][layer.name].ravel())
    data.update()
    data.name = name
    obj = bpy.data.objects.new(name, data)
    for collection in rep.users_collection or [bpy.context.scene.collection]:
        collection.objects.link(obj)
    obj["plynth_kind"] = MODEL_KIND
    obj["plynth_id"] = group_id
    obj["plynth_part_kinds"] = [kind]
    obj["plynth_model"] = 1
    return obj


# Returns the size of a set of points along the axes.
def size_of(points):
    return [float(v) for v in (points.max(axis=0) - points.min(axis=0))] if len(points) else [0.0, 0.0, 0.0]


# Makes a closed box mesh round the points, at least HULL_MIN_THICKNESS thick on every side.
def box_mesh(name, points):
    low, high = points.min(axis=0), points.max(axis=0)
    for axis in range(3):
        if high[axis] - low[axis] < HULL_MIN_THICKNESS:
            middle = (high[axis] + low[axis]) / 2.0
            low[axis], high[axis] = middle - HULL_MIN_THICKNESS / 2.0, middle + HULL_MIN_THICKNESS / 2.0
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    corners = [bm.verts.new((x, y, z)) for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])]
    bmesh.ops.convex_hull(bm, input=corners)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    bm.to_mesh(mesh)
    bm.free()
    return mesh


# Makes the collision object of a model from a mesh and links it where the model is.
def hull_object(name, mesh, model_obj):
    hull = bpy.data.objects.new(name, mesh)
    hull["plynth_kind"] = COLLISION_KIND
    hull["plynth_collision_for"] = model_obj.name
    hull.display_type = "WIRE"
    hull.hide_render = True
    for collection in model_obj.users_collection or [bpy.context.scene.collection]:
        collection.objects.link(hull)
    return hull


# Gives a model its collision meshes, UCX_<model>_<NN>, and returns (the hull objects, the collision word). The
# representative's own hulls from the build move into the model's frame and are used when it has any and the model is
# neither tiny nor walked through; otherwise a box or a convex hull is made by the part's kind. A model with none gets no
# collision mesh and the word "none". Hulls the model does not use are left for the caller to remove.
def make_hulls(model, model_obj, kind, rep_hulls, small_size, taken):
    inverse = frame_inverse(model["origin"], 0.0)
    local = model["points"] - model["origin"]
    word = rules.collision_for(kind, size_of(local), bool(rep_hulls), small_size)
    made = []
    if word == "ucx":
        for number, hull in enumerate(sorted(rep_hulls, key=lambda o: o.name)):
            hull.data.transform(inverse)
            hull.data.update()
            name = unique_name("%s%s_%02d" % (ENGINE_COLLISION_PREFIX, model_obj.name, number), taken)
            hull.name = name
            hull.data.name = name
            hull["plynth_collision_for"] = model_obj.name
            made.append(hull)
    elif word in ("box", "convex"):
        name = unique_name("%s%s_00" % (ENGINE_COLLISION_PREFIX, model_obj.name), taken)
        mesh = build_collision.hull_points_mesh(name, local) if word == "convex" else None
        if mesh is None:
            mesh = box_mesh(name, local)
            word = "box"
        made.append(hull_object(name, mesh, model_obj))
    return made, word


# Takes objects out of the scene, with the mesh data nobody uses any more.
def drop_objects(objects):
    for obj in objects:
        data = obj.data
        bpy.data.objects.remove(obj, do_unlink=True)
        if isinstance(data, bpy.types.Mesh) and data.users == 0:
            bpy.data.meshes.remove(data)


# Turns the Plynth-made parts of one group into part models. parts are the part meshes and hulls their collision meshes,
# names the name each part had before the export renamed it (hulls point at those names), stem the group's file stem and
# taken the names in use. Every distinct model becomes one mesh object in its own frame,
# named SM_<stem>_<Kind>_<first six digits of its hash>, with its collision, and every part becomes a placement of it.
# Returns (the model objects, their collision objects, the records of the parts file, the model names left without
# collision). The part objects and the collision meshes that were not kept are removed from the scene.
def make(parts, hulls, names, stem, group_id, small_size, taken):
    hulls_of = {}
    for hull in hulls:
        hulls_of.setdefault(hull.get("plynth_collision_for"), []).append(hull)
    objects, collision, records, bare, gone = [], [], [], [], []
    for number, model in enumerate(find_models(parts, names)):
        rep = model["rep"]
        kind = rep.get("plynth_kind") or "part"
        obj = make_model_object(model, unique_name("__plynth_model_%d" % number, taken), group_id, kind)
        digest = mesh_hash.object_hash(obj)
        name = unique_name(rules.model_name(ENGINE_MESH_PREFIX, sanitize(stem), sanitize(kind), digest), taken)
        obj.name = name
        obj.data.name = name
        rep_hulls = hulls_of.pop(names.get(rep, rep.name), [])
        made, word = make_hulls(model, obj, kind, rep_hulls, small_size, taken)
        if word != "ucx":
            gone += rep_hulls
        obj["plynth_collision_kind"] = word
        if word == "none":
            bare.append(name)
        obj.data.calc_loop_triangles()
        placements = [{"id": placement_id(member, kind), "group": group_id,
                       "matrix": shape_rules.flatten(rules.frame_rows(origin, angle))}
                      for member, angle, origin in model["members"]]
        placements.sort(key=lambda p: (p["id"] or "", p["matrix"]))
        records.append({"mesh": name, "asset": rules.asset_word(kind), "kind": part_kinds.parts_file_kind(kind),
                        "mirrored": False, "slots": len({m.name for m in obj.data.materials if m is not None}),
                        "triangles": len(obj.data.loop_triangles),
                        "model": {"kind": kind, "hash": digest, "collision": word}, "placements": placements})
        objects.append(obj)
        collision += made
        gone += [member for member, _, _ in model["members"]]
    gone += [hull for found in hulls_of.values() for hull in found]
    drop_objects(gone)
    records.sort(key=lambda r: r["mesh"])
    return objects, collision, records, sorted(bare)
