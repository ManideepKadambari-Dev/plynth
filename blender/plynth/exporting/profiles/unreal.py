import os

import bpy

from . import Profile
from .. import COLLISION_KIND, sanitize, unique_name, will_write
from .. import shape_rules as rules
from .. import glass_rules, kit_merge, part_glass, part_kinds, part_merge, part_merge_rules, part_models, seams
from .. import split_meshes
from .. import rooms, zone_rules
from ..groups import assign, is_standalone
from ..name_objects import (ENGINE_COLLISION_PREFIX, ENGINE_MESH_PREFIX, name_materials, plan_mesh_names,
                            rename_meshes)
from ... import scene
from ...meshes import UV_NAME
from ...registry import EXPORT_PROFILES

JOINED_KIND = "group"
DEFAULT_SMALL_SIZE = 0.5


# Names every mesh SM_<name> and every collision mesh UCX_<its mesh>_<NN>, and names the materials. The scene
# checks then see each built object on its own; finish_objects joins them afterwards.
def name_objects(ctx):
    wanted, new_of = plan_mesh_names(ctx.state["meshes"], ctx.state["collision"])
    rename_meshes(wanted, new_of)
    ctx.state["materials"] = name_materials(ctx, ctx.state["meshes"])


# Gives the UV map each part shows (or its first) the one shared name, so joining keeps every part's UVs in the
# same map. A different map that already has the name is renamed out of the way.
def share_uv_names(parts):
    for obj in parts:
        layers = obj.data.uv_layers
        if not len(layers):
            continue
        main = next((layer for layer in layers if layer.active_render), layers[0])
        if main.name == UV_NAME:
            continue
        other = layers.get(UV_NAME)
        if other is not None:
            other.name = UV_NAME + "_Other"
        main.name = UV_NAME


# Joins the parts into one mesh object with the name and returns it, with the points where the parts meet welded
# (seams.weld_joined). A part whose first UV map is the shared one leads the join, so that map stays the first of the
# result. counts, when given, are the triangles each floor gives the mesh, for parts that are already meshes of
# several floors.
def join_parts(parts, name, group_id, counts=None):
    kinds = sorted({o.get("plynth_kind") or "" for o in parts})
    floors = counts if counts is not None else split_meshes.floor_triangles(parts)
    share_uv_names(parts)
    lead = next((o for o in parts if len(o.data.uv_layers) and o.data.uv_layers[0].name == UV_NAME), parts[0])
    ordered = [lead] + [o for o in parts if o != lead]
    if len(ordered) > 1:
        with bpy.context.temp_override(active_object=lead, object=lead, selected_objects=ordered,
                                       selected_editable_objects=ordered):
            bpy.ops.object.join()
        seams.weld_joined(lead)
    for key in [k for k in lead.keys() if k.startswith("plynth_")]:
        del lead[key]
    lead.name = name
    lead.data.name = name
    lead["plynth_kind"] = JOINED_KIND
    lead["plynth_id"] = group_id
    lead["plynth_part_kinds"] = kinds
    split_meshes.mark_floors(lead, floors)
    layer = lead.data.uv_layers.get(UV_NAME)
    if layer is not None:
        lead.data.uv_layers.active = layer
        layer.active_render = True
    return lead


# Returns the floors of the job's shaping when it asks for a split by floor, or for the inside of the building to
# be apart (which is one set of meshes for each floor), and lists any, else an empty list.
def floors_of(shaping):
    floors = shaping.get("floors") or []
    return floors if (shaping.get("split_by_floor") or shaping.get("split_interior")) and floors else []


# Sorts the parts of one floor into the outside and the inside of the building by the zone each was given, outside
# first. Returns a list of (zone word or None, parts). Without the split every part is in one entry with no zone.
def bucket_by_zone(parts, shaping):
    if not shaping.get("split_interior"):
        return [(None, parts)]
    found = {zone_rules.OUTSIDE: [], zone_rules.INSIDE: []}
    for obj in parts:
        found[obj.get(zone_rules.ZONE_PROPERTY) or zone_rules.OUTSIDE].append(obj)
    return [(zone, found[zone]) for zone in (zone_rules.OUTSIDE, zone_rules.INSIDE) if found[zone]]


# Sorts the parts of one floor and zone into the surfaces of the shell when the job asks for them apart: walls, floors
# (slabs with them) and ceilings (roofs with them), in that order, then whatever else is in the group. Returns a
# list of (surface word or None, parts). Without the cut every part is in one entry with no surface.
def bucket_by_surface(parts, shaping):
    if not shaping.get("surfaces_apart"):
        return [(None, parts)]
    found = {}
    for obj in parts:
        found.setdefault(rules.surface_of(obj.get("plynth_kind")), []).append(obj)
    return [(word, found[word]) for word in rules.SURFACE_ORDER if word in found]


# Sorts the parts of a group into floors by the height of the middle of each one's box; a copy of a placed kit piece
# goes to the floor its placement names, since a floor tile lies in the slab below its floor. Returns a list of
# (floor id, parts) in plan order, leaving out a floor with no part. With no floors every part is in one entry with
# no floor id.
def bucket_by_floor(parts, floors):
    if not floors:
        return [(None, parts)]
    found = {floor["id"]: [] for floor in floors}
    for obj in parts:
        named = obj.get("plynth_floor") if obj.get(part_merge_rules.KIT_COPY_MARK) else None
        if named in found:
            found[named].append(obj)
            continue
        found[rules.floor_of(split_meshes.centre_height(obj), floors)].append(obj)
    return [(floor["id"], found[floor["id"]]) for floor in floors if found[floor["id"]]]


# Joins the parts of one floor of a group into a mesh named from the group's mesh name (with the surface word after
# the floor when the shell is cut by surface, _Inside after that for the rooms' side of a split building, and the zone
# kept on the mesh), then cuts translucent faces into a mesh of their own and any mesh with too many slots into
# several. Returns the meshes in the order of the file: the opaque ones, then the translucent ones. Every name is
# reserved in taken. With a glass_pool list the translucent mesh is not returned: it is added to the pool for the
# caller to join with those of the other floors.
def make_floor_meshes(shaping, base, floor_id, parts, group_id, taken, zone=None, surface=None, glass_pool=None):
    floor_id = sanitize(floor_id) if floor_id else None
    inside = zone == zone_rules.INSIDE
    name = unique_name(rules.floor_mesh_name(base, floor_id, inside=inside, surface=surface), taken)
    joined = join_parts(parts, name, group_id)
    if zone:
        joined[zone_rules.ZONE_PROPERTY] = zone
    translucent = set(shaping.get("translucent_slots") or [])
    limit = int(shaping.get("max_mesh_slots") or 0)

    def namer(wanted):
        return unique_name(wanted, taken)

    main, glass = joined, None
    if shaping.get("translucent_apart") and translucent:
        glass_name = unique_name(rules.floor_mesh_name(base, floor_id, glass=True, inside=inside, surface=surface),
                                 taken)
        main, glass = split_meshes.split_translucent(joined, translucent, glass_name)
        if glass is None:
            taken.discard(glass_name.lower())
        if main is None:
            taken.discard(name.lower())
    found = []
    for piece in (main, glass):
        if piece is None:
            continue
        if piece is glass and glass_pool is not None:
            glass_pool.append(piece)
        else:
            found += split_meshes.cut_slots(piece, limit, namer)
    return found


# Returns the sum of the triangles each floor gave the meshes, as {floor id: triangles}.
def floor_sum(pieces):
    counts = {}
    for piece in pieces:
        for floor, number in split_meshes.floor_counts(piece).items():
            counts[floor] = counts.get(floor, 0) + number
    return counts


# Returns the middle of an object's corners in world space, for a building whose walls gave no bounds.
def glass_middle(obj):
    points = [obj.matrix_world @ v.co for v in obj.data.vertices] or [obj.matrix_world.translation]
    return tuple((min(p[axis] for p in points) + max(p[axis] for p in points)) / 2.0 for axis in range(3))


# Joins the glass meshes of the floors of one zone into the one glass mesh of the building named name. Faces, UVs and
# materials are as they were; the mesh keeps the floors' triangle counts for the performance report, and its second UV
# map marks the panes of the leaves that swing (glass_rules.LEAF_UV) and holds each window's lit value, found from the
# building's middle. Returns it.
def join_glass(pieces, name, group_id, zone, middle=None, room_of=None):
    kinds = sorted({str(kind) for piece in pieces
                    for kind in (piece.get("plynth_part_kinds") or [piece.get("plynth_kind")]) if kind})
    counts = floor_sum(pieces)
    for piece in pieces:
        if glass_rules.LEAF_UV not in piece.data.uv_layers:
            part_glass.mark_leaf_panes(piece, 0.0)
    if len(pieces) == 1:
        glass = pieces[0]
        glass.name = name
        glass.data.name = name
        for key in [k for k in glass.keys() if k.startswith("plynth_")]:
            del glass[key]
        glass["plynth_kind"] = JOINED_KIND
        glass["plynth_id"] = group_id
        split_meshes.mark_floors(glass, counts)
    else:
        glass = join_parts(pieces, name, group_id, counts)
        split_meshes.tidy_slots(glass)
    glass["plynth_part_kinds"] = kinds
    part_glass.order_glass_uvs(glass)
    part_glass.mark_window_values(glass, middle if middle is not None else glass_middle(glass), room_of)
    if glass_rules.MARK in glass.keys():
        del glass[glass_rules.MARK]
    if zone:
        glass[zone_rules.ZONE_PROPERTY] = zone
    return glass


# Joins the pooled glass of a group, one mesh for each zone (outside first), cut by the slot limit. entries lists
# (glass mesh, zone, the bounds of the walls of its floor or None). Returns (the meshes, {name: bounds}).
def make_glass(shaping, base, entries, group_id, taken, room_of=None):
    limit = int(shaping.get("max_mesh_slots") or 0)
    made, bounds = [], {}

    def namer(wanted):
        return unique_name(wanted, taken)

    for zone in (None, zone_rules.OUTSIDE, zone_rules.INSIDE):
        chosen = [entry for entry in entries if entry[1] == zone]
        if not chosen:
            continue
        name = unique_name(rules.glass_mesh_name(base, inside=zone == zone_rules.INSIDE), taken)
        seen = [entry[2] for entry in entries if entry[2] is not None]
        middle = None
        if seen:
            middle = tuple((min(b[0][axis] for b in seen) + max(b[1][axis] for b in seen)) / 2.0 for axis in range(3))
        glass = join_glass([entry[0] for entry in chosen], name, group_id, zone, middle, room_of)
        seen = [entry[2] for entry in chosen if entry[2] is not None]
        box = None
        if seen:
            box = ([min(b[0][axis] for b in seen) for axis in range(3)],
                   [max(b[1][axis] for b in seen) for axis in range(3)])
        for piece in split_meshes.cut_slots(glass, limit, namer):
            made.append(piece)
            piece[glass_rules.BUILDING_MARK] = 1
            if box is not None:
                bounds[piece.name] = box
    return made, bounds


# Makes the meshes of one group by the job's shaping: one set per floor, in plan order. Returns (the meshes in file
# order, {the name a part had before joining: the first mesh holding faces of it}) and keeps the bounds the walls
# of each floor had in wall_bounds for every mesh of that floor. With glass_together the translucent faces of all
# floors are one mesh at the end, one more for the rooms' side of a split building, and the glass the part_glass step
# took out of the parts joins it as it is.
def shape_group(shaping, base, parts, names, group_id, taken, wall_bounds, room_of=None):
    split_meshes.mark_parts(parts, range(len(parts)))
    number_of = {obj: number for number, obj in enumerate(parts)}
    owners = {number: names[obj] for obj, number in number_of.items()}
    together = glass_rules.merges(shaping)
    pool, entries = [], []
    pieces = []
    home = {}
    for floor_id, floor_parts in bucket_by_floor(parts, floors_of(shaping)):
        walls = [o for o in floor_parts if o.get("plynth_kind") in glass_rules.WALL_BOUND_KINDS]
        bounds = scene.world_bounds(walls) if walls else None
        box = (list(bounds[0]), list(bounds[1])) if bounds is not None else None
        for zone, zone_parts in bucket_by_zone(floor_parts, shaping):
            if together:
                entries += [(o, zone, box) for o in zone_parts if o.get(glass_rules.MARK) is not None]
                zone_parts = [o for o in zone_parts if o.get(glass_rules.MARK) is None]
            for surface, surface_parts in bucket_by_surface(zone_parts, shaping):
                if not surface_parts:
                    continue
                before = len(pool)
                made = make_floor_meshes(shaping, base, floor_id, surface_parts, group_id, taken, zone, surface,
                                         pool if together else None)
                entries += [(glass, zone, box) for glass in pool[before:]]
                for piece in made:
                    for number in sorted(split_meshes.part_numbers(piece)):
                        home.setdefault(owners.get(number), piece)
                    split_meshes.drop_part_marks(piece)
                    if box is not None:
                        wall_bounds[piece.name] = (list(box[0]), list(box[1]))
                pieces += made
    if entries:
        glass_pieces, glass_bounds = make_glass(shaping, base, entries, group_id, taken, room_of)
        for piece in glass_pieces:
            for number in sorted(split_meshes.part_numbers(piece)):
                home.setdefault(owners.get(number), piece)
            split_meshes.drop_part_marks(piece)
        wall_bounds.update(glass_bounds)
        pieces += glass_pieces
    return pieces, home


# Names a group's collision meshes UCX_<mesh>_<NN> after the mesh each one goes with: the first mesh that holds
# faces of its object (home, by the object's name before joining), else the group's first mesh. Returns them.
def place_hulls(hulls, pieces, home, taken):
    counts = {}
    placed = []
    for hull in hulls:
        piece = home.get(hull.get("plynth_collision_for"), pieces[0])
        number = counts.get(piece.name, 0)
        counts[piece.name] = number + 1
        hull_name = unique_name("%s%s_%02d" % (ENGINE_COLLISION_PREFIX, piece.name, number), taken)
        hull.name = hull_name
        hull.data.name = hull_name
        hull["plynth_collision_for"] = piece.name
        placed.append(hull)
    return placed


# Joins the objects of every group into meshes: SM_<file stem> for a single export and SM_<Stem>_<Group> for a
# grouped one, as the group's file is named. With the job's shaping.split_by_floor a group is one mesh per floor,
# SM_<Stem>_<floor id>; with translucent_apart its translucent faces are apart in a mesh ending _Glass (with
# glass_together one SM_<Stem>_Glass for the whole group); with surfaces_apart each floor is cut into _Walls, _Floors
# and _Ceilings meshes; with max_mesh_slots no mesh has more slots than that (_2, _3 hold the rest). A collision mesh goes with the first mesh
# that holds faces of its object and becomes UCX_<that mesh>_<NN>. A group's lights stay as they are. A group's
# collision without any mesh is left out. Kit pieces and instance meshes stay apart. With merge_parts the placed kit
# pieces join the shell as copies (kit_merge) and the small parts of each floor join one merged mesh in a parts file of
# that floor (part_merge), while the other parts become part models. Runs only when the files will
# be written. Keeps the bounds the walls had in each joined mesh for the file check.
def finish_objects(ctx):
    if not will_write(ctx):
        return
    params = ctx.params
    shaping = params.get("shaping") or {}
    shaped = (bool(floors_of(shaping)) or bool(shaping.get("translucent_apart"))
              or int(shaping.get("max_mesh_slots") or 0) > 0 or bool(shaping.get("surfaces_apart")))
    kit_copies, kit_hulls, kit_merged = kit_merge.make_copies(ctx)
    ctx.state["meshes"] += kit_copies
    ctx.state["collision"] += kit_hulls
    ctx.state["kit_merged"] = kit_merged
    standalone = [o for o in ctx.state["meshes"] if is_standalone(o)]
    standalone_collision = [o for o in ctx.state["collision"] if is_standalone(o)]
    found, _ = assign(params["groups"], ctx.state["meshes"] + ctx.state.get("lights", []), ctx.state["collision"],
                      ctx.state.get("kit_covers") or (), ctx.state.get("kit_covers_ids"))
    moving = [o for objects in found.values() for o in objects if o.type == "MESH"]
    names = {obj: obj.name for obj in moving}
    for number, obj in enumerate(moving):
        obj.name = "__plynth_join_%d" % number
    taken = {o.name.lower() for o in bpy.data.objects if o not in moving}
    meshes, collision, by_group, wall_bounds, parts_by_group = [], [], {}, {}, {}
    apart = bool(shaping.get("parts_apart"))
    merging = apart and bool(shaping.get("merge_parts"))
    merged_files = {}
    small_size = float((params.get("texture_budget") or {}).get("small_item_size", DEFAULT_SMALL_SIZE))
    model_records, no_collision = [], []

    # Joins the given parts and their hulls into the meshes of one file. Returns (meshes, placed hulls).
    def make_pieces(group, stem, parts, hulls):
        if not parts:
            for hull in hulls:
                bpy.data.objects.remove(hull, do_unlink=True)
            return [], []
        if shaped:
            pieces, home = shape_group(shaping, ENGINE_MESH_PREFIX + stem, parts, names, group["id"], taken,
                                       wall_bounds, rooms.room_finder(ctx))
        else:
            walls = [o for o in parts if o.get("plynth_kind") in glass_rules.WALL_BOUND_KINDS]
            bounds = scene.world_bounds(walls) if walls else None
            joined = join_parts(parts, unique_name(ENGINE_MESH_PREFIX + stem, taken), group["id"])
            if bounds is not None:
                wall_bounds[joined.name] = (list(bounds[0]), list(bounds[1]))
            pieces, home = [joined], {}
        return pieces, place_hulls(hulls, pieces, home, taken)

    for group in params["groups"]:
        objects = found[group["id"]]
        parts = [o for o in objects if o.type == "MESH" and o.get("plynth_kind") != COLLISION_KIND]
        hulls = [o for o in objects if o.type == "MESH" and o.get("plynth_kind") == COLLISION_KIND]
        written = [o for o in objects if o.type == "LIGHT"]
        part_parts, part_hulls = [], []
        if apart:
            part_parts = [o for o in parts if not part_kinds.is_shell(o.get("plynth_kind"))
                          and o.get(glass_rules.MARK) is None]
            parts = [o for o in parts if part_kinds.is_shell(o.get("plynth_kind"))
                     or o.get(glass_rules.MARK) is not None]
            part_names = {names[o] for o in part_parts}
            part_hulls = [h for h in hulls if h.get("plynth_collision_for") in part_names]
            hulls = [h for h in hulls if h.get("plynth_collision_for") not in part_names]
        stem = sanitize(os.path.splitext(group["file"])[0])
        pieces, placed = make_pieces(group, stem, parts, hulls)
        meshes += pieces
        collision += placed
        by_group[group["id"]] = pieces + placed + written
        if apart:
            joining = []
            if merging:
                joining, part_parts = part_merge.pick(part_parts)
            joining_names = {names[o] for o in joining}
            joining_hulls = [h for h in part_hulls if h.get("plynth_collision_for") in joining_names]
            part_hulls = [h for h in part_hulls if h.get("plynth_collision_for") not in joining_names]
            part_pieces, part_placed, records, bare = part_models.make(part_parts, part_hulls, names, stem,
                                                                      group["id"], small_size, taken)
            meshes += part_pieces
            collision += part_placed
            model_records += records
            no_collision += bare
            parts_by_group[group["id"]] = part_pieces + part_placed
            if joining:
                merged, merged_hulls, merged_records, by_floor = part_merge.make(
                    joining, joining_hulls, names, stem, group["id"], small_size, taken, shaping.get("floors") or [],
                    join_parts)
                meshes += merged
                collision += merged_hulls
                model_records += merged_records
                merged_files[group["id"]] = by_floor
    ctx.state["meshes"] = meshes + standalone
    ctx.state["collision"] = collision + standalone_collision
    ctx.state["group_objects"] = by_group
    ctx.state["parts_group_objects"] = parts_by_group
    ctx.state["merged_part_files"] = merged_files
    ctx.state["part_model_records"] = model_records
    ctx.state["no_collision"] = no_collision
    ctx.state["joined_wall_bounds"] = wall_bounds


EXPORT_PROFILES.register("unreal", Profile(
    name="Unreal Engine", collision=True, lights=True, kit=True, texture_prefix="T_", mesh_prefix=ENGINE_MESH_PREFIX,
    collision_prefix=ENGINE_COLLISION_PREFIX, refused_prefixes=(), name_objects=name_objects,
    finish_objects=finish_objects, lods=True))
