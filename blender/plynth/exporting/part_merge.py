import bpy

from . import sanitize, unique_name
from . import mesh_hash, split_meshes
from . import part_merge_rules as rules
from . import part_model_rules as model_rules
from . import shape_rules
from .name_objects import ENGINE_COLLISION_PREFIX, ENGINE_MESH_PREFIX
from .part_models import box_mesh, drop_objects, hull_object, object_points, size_of
from .. import scene
from ..building import collision as build_collision

# Marks a merged mesh and its collision with the floor whose file they go into.
FLOOR_PROPERTY = "plynth_merged_floor"
# Marks a part the export must keep in a component of its own, for whatever reason a later step has.
KEEP_PROPERTY = "plynth_keep_apart"


# Says whether a material glows: its shader gives off light of a colour that is not black.
def material_glows(material):
    if material is None or not material.use_nodes or material.node_tree is None:
        return False
    for node in material.node_tree.nodes:
        if node.type == "EMISSION":
            strength = node.inputs.get("Strength")
            if strength is None or strength.is_linked or float(strength.default_value) > 0.0:
                return True
        if node.type != "BSDF_PRINCIPLED":
            continue
        strength = node.inputs.get("Emission Strength")
        colour = node.inputs.get("Emission Color") or node.inputs.get("Emission")
        if strength is None or colour is None:
            continue
        if not strength.is_linked and float(strength.default_value) <= 0.0:
            continue
        if colour.is_linked or any(float(v) > 0.0 for v in list(colour.default_value)[:3]):
            return True
    return False


# Says whether a part shows a material that glows.
def glows(obj):
    return any(material_glows(m) for m in obj.data.materials)


# Says whether a part moves or must stay apart: a door leaf or window sash that swings, its still copy, or a part a
# step marked to keep apart.
def moves(obj):
    return bool(obj.get("plynth_piece") or obj.get("plynth_still_of") or obj.get(KEEP_PROPERTY))


# Returns the size of a part along the axes, from its box in the building's frame.
def part_size(obj):
    bounds = scene.world_bounds([obj])
    return [float(bounds[1][axis] - bounds[0][axis]) for axis in range(3)] if bounds else [0.0, 0.0, 0.0]


# Sorts Plynth-made parts into those that join their floor's merged mesh and those that keep their own model, by
# part_merge_rules.merges. Returns (joining, apart) in the order given.
def pick(parts):
    joining, apart = [], []
    for obj in parts:
        wanted = rules.merges(obj.get("plynth_kind"), part_size(obj), glows(obj), moves(obj))
        (joining if wanted else apart).append(obj)
    return joining, apart


# Works out the simple collision one part brings into its merged mesh, in the building's frame, before the parts are
# joined: the build's own hulls when the part rules want them, else a box or a convex hull by its kind, or none for a
# part that is walked through or tiny. Returns (hull objects, hulls of the build not used).
def part_hulls(obj, own, small_size, taken):
    points = object_points(obj)
    if not len(points):
        return [], list(own)
    kind = obj.get("plynth_kind") or "part"
    word = model_rules.collision_for(kind, size_of(points), bool(own), small_size)
    if word == "ucx":
        return list(own), []
    if word not in ("box", "convex"):
        return [], list(own)
    name = unique_name("__plynth_merge_hull", taken)
    mesh = build_collision.hull_points_mesh(name, points) if word == "convex" else None
    if mesh is None:
        mesh = box_mesh(name, points)
    return [hull_object(name, mesh, obj)], list(own)


# Returns the floor id each part stands on, by the middle of its box, or None when the job has no floors.
def floor_of(obj, floors):
    return shape_rules.floor_of(split_meshes.centre_height(obj), floors)


# Joins the small parts of one group into merged meshes: the parts of each floor become one mesh, cut into meshes of
# at most part_merge_rules.MAX_SLOTS materials in name order (SM_<stem>_Merged_<floor>, then _2, _3), each in the
# building's frame with every face, UV and material as it was. Each part keeps the simple collision it would have had
# on its own, as UCX_ meshes of the merged mesh that holds its first face. join(parts, name, group_id) joins objects
# into one (the Unreal profile's join_parts). Returns (merged meshes, their collision, the records of the parts file,
# {floor id or None: the objects of that floor's file}). The parts and the hulls not used leave the scene.
def make(parts, hulls, names, stem, group_id, small_size, taken, floors, join):
    hulls_of = {}
    for hull in hulls:
        hulls_of.setdefault(hull.get("plynth_collision_for"), []).append(hull)
    by_floor = {}
    for obj in parts:
        by_floor.setdefault(floor_of(obj, floors), []).append(obj)
    order = [floor["id"] for floor in floors or [] if floor["id"] in by_floor]
    order += [key for key in by_floor if key not in order]
    meshes, collision, records, files, gone = [], [], [], {}, []
    for floor_id in order:
        floor_parts = sorted(by_floor[floor_id], key=lambda o: names.get(o, o.name))
        facts = []
        for number, obj in enumerate(floor_parts):
            made, unused = part_hulls(obj, hulls_of.pop(names.get(obj, obj.name), []), small_size, taken)
            gone += unused
            facts.append({"id": obj.get("plynth_id") or "", "kind": obj.get("plynth_kind") or "part", "hulls": made})
        split_meshes.mark_parts(floor_parts, range(len(floor_parts)))
        name = unique_name(rules.mesh_name(ENGINE_MESH_PREFIX, sanitize(stem), floor_id), taken)
        joined = join(floor_parts, name, group_id)

        def namer(wanted):
            return unique_name(wanted, taken)

        pieces = split_meshes.cut_slots(joined, rules.MAX_SLOTS, namer)
        home = {}
        held = {}
        for piece in pieces:
            for number in sorted(split_meshes.part_numbers(piece)):
                home.setdefault(number, piece)
                held.setdefault(piece.name, []).append(number)
            split_meshes.drop_part_marks(piece)
        floor_objects = []
        for piece in pieces:
            numbers = held.get(piece.name, [])
            placed = []
            for number in numbers:
                if home.get(number) is not piece:
                    continue
                for hull in facts[number]["hulls"]:
                    hull_name = unique_name("%s%s_%02d" % (ENGINE_COLLISION_PREFIX, piece.name, len(placed)), taken)
                    hull.name = hull_name
                    hull.data.name = hull_name
                    hull["plynth_kind"] = "collision"
                    hull["plynth_collision_for"] = piece.name
                    hull[FLOOR_PROPERTY] = rules.floor_word(floor_id)
                    placed.append(hull)
            word = rules.collision_word(len(placed))
            piece["plynth_collision_kind"] = word
            piece[FLOOR_PROPERTY] = rules.floor_word(floor_id)
            kinds = sorted({facts[n]["kind"] for n in numbers})
            piece["plynth_part_kinds"] = kinds
            piece.data.calc_loop_triangles()
            records.append({"mesh": piece.name, "asset": model_rules.asset_word(rules.MERGED_KIND), "kind": "part",
                            "mirrored": False,
                            "slots": len({m.name for m in piece.data.materials if m is not None}),
                            "triangles": len(piece.data.loop_triangles),
                            "model": {"kind": rules.MERGED_KIND, "hash": mesh_hash.object_hash(piece),
                                      "collision": word},
                            "merged": {"floor": str(floor_id or ""),
                                       "parts": sorted({facts[n]["id"] for n in numbers if facts[n]["id"]}),
                                       "kinds": kinds},
                            "placements": [{"id": None, "group": group_id, "matrix": rules.identity_matrix()}]})
            meshes.append(piece)
            collision += placed
            floor_objects += [piece] + placed
        files[floor_id] = floor_objects
    gone += [hull for found in hulls_of.values() for hull in found]
    drop_objects(gone)
    records.sort(key=lambda r: r["mesh"])
    return meshes, collision, records, files
