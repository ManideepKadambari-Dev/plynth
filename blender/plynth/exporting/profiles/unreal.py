import os

import bpy

from . import Profile
from .. import COLLISION_KIND, sanitize, unique_name, will_write
from .. import shape_rules as rules
from .. import part_kinds, part_models, split_meshes, zone_rules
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


# Joins the parts into one mesh object with the name and returns it. A part whose first UV map is the shared
# one leads the join, so that map stays the first of the result.
def join_parts(parts, name, group_id):
    kinds = sorted({o.get("plynth_kind") or "" for o in parts})
    floors = split_meshes.floor_triangles(parts)
    share_uv_names(parts)
    lead = next((o for o in parts if len(o.data.uv_layers) and o.data.uv_layers[0].name == UV_NAME), parts[0])
    ordered = [lead] + [o for o in parts if o != lead]
    if len(ordered) > 1:
        with bpy.context.temp_override(active_object=lead, object=lead, selected_objects=ordered,
                                       selected_editable_objects=ordered):
            bpy.ops.object.join()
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


# Sorts the parts of a group into floors by the height of the middle of each one's box. Returns a list of
# (floor id, parts) in plan order, leaving out a floor with no part. With no floors every part is in one entry with
# no floor id.
def bucket_by_floor(parts, floors):
    if not floors:
        return [(None, parts)]
    found = {floor["id"]: [] for floor in floors}
    for obj in parts:
        found[rules.floor_of(split_meshes.centre_height(obj), floors)].append(obj)
    return [(floor["id"], found[floor["id"]]) for floor in floors if found[floor["id"]]]


# Joins the parts of one floor of a group into a mesh named from the group's mesh name (with _Inside after the floor
# for the rooms' side of a split building, and the zone kept on the mesh), then cuts translucent faces into a mesh of
# their own and any mesh with too many slots into several. Returns the meshes in the order of the file: the opaque
# ones, then the translucent ones. Every name is reserved in taken.
def make_floor_meshes(shaping, base, floor_id, parts, group_id, taken, zone=None):
    floor_id = sanitize(floor_id) if floor_id else None
    inside = zone == zone_rules.INSIDE
    name = unique_name(rules.floor_mesh_name(base, floor_id, inside=inside), taken)
    joined = join_parts(parts, name, group_id)
    if zone:
        joined[zone_rules.ZONE_PROPERTY] = zone
    translucent = set(shaping.get("translucent_slots") or [])
    limit = int(shaping.get("max_mesh_slots") or 0)

    def namer(wanted):
        return unique_name(wanted, taken)

    main, glass = joined, None
    if shaping.get("translucent_apart") and translucent:
        glass_name = unique_name(rules.floor_mesh_name(base, floor_id, glass=True, inside=inside), taken)
        main, glass = split_meshes.split_translucent(joined, translucent, glass_name)
        if glass is None:
            taken.discard(glass_name.lower())
        if main is None:
            taken.discard(name.lower())
    found = []
    for piece in (main, glass):
        if piece is not None:
            found += split_meshes.cut_slots(piece, limit, namer)
    return found


# Makes the meshes of one group by the job's shaping: one set per floor, in plan order. Returns (the meshes in file
# order, {the name a part had before joining: the first mesh holding faces of it}) and keeps the bounds the walls
# of each floor had in wall_bounds for every mesh of that floor.
def shape_group(shaping, base, parts, names, group_id, taken, wall_bounds):
    split_meshes.mark_parts(parts, range(len(parts)))
    number_of = {obj: number for number, obj in enumerate(parts)}
    pieces = []
    home = {}
    for floor_id, floor_parts in bucket_by_floor(parts, floors_of(shaping)):
        walls = [o for o in floor_parts if o.get("plynth_kind") == "walls"]
        bounds = scene.world_bounds(walls) if walls else None
        owners = {number_of[o]: names[o] for o in floor_parts}
        for zone, zone_parts in bucket_by_zone(floor_parts, shaping):
            made = make_floor_meshes(shaping, base, floor_id, zone_parts, group_id, taken, zone)
            for piece in made:
                for number in sorted(split_meshes.part_numbers(piece)):
                    home.setdefault(owners.get(number), piece)
                split_meshes.drop_part_marks(piece)
                if bounds is not None:
                    wall_bounds[piece.name] = (list(bounds[0]), list(bounds[1]))
            pieces += made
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
# SM_<Stem>_<floor id>; with translucent_apart its translucent faces are apart in a mesh ending _Glass; with
# max_mesh_slots no mesh has more slots than that (_2, _3 hold the rest). A collision mesh goes with the first mesh
# that holds faces of its object and becomes UCX_<that mesh>_<NN>. A group's lights stay as they are. A group's
# collision without any mesh is left out. Kit pieces and instance meshes stay apart. Runs only when the files will
# be written. Keeps the bounds the walls had in each joined mesh for the file check.
def finish_objects(ctx):
    if not will_write(ctx):
        return
    params = ctx.params
    shaping = params.get("shaping") or {}
    shaped = (bool(floors_of(shaping)) or bool(shaping.get("translucent_apart"))
              or int(shaping.get("max_mesh_slots") or 0) > 0)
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
                                       wall_bounds)
        else:
            walls = [o for o in parts if o.get("plynth_kind") == "walls"]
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
            part_parts = [o for o in parts if not part_kinds.is_shell(o.get("plynth_kind"))]
            parts = [o for o in parts if part_kinds.is_shell(o.get("plynth_kind"))]
            part_names = {names[o] for o in part_parts}
            part_hulls = [h for h in hulls if h.get("plynth_collision_for") in part_names]
            hulls = [h for h in hulls if h.get("plynth_collision_for") not in part_names]
        stem = sanitize(os.path.splitext(group["file"])[0])
        pieces, placed = make_pieces(group, stem, parts, hulls)
        meshes += pieces
        collision += placed
        by_group[group["id"]] = pieces + placed + written
        if apart:
            part_pieces, part_placed, records, bare = part_models.make(part_parts, part_hulls, names, stem,
                                                                      group["id"], small_size, taken)
            meshes += part_pieces
            collision += part_placed
            model_records += records
            no_collision += bare
            parts_by_group[group["id"]] = part_pieces + part_placed
    ctx.state["meshes"] = meshes + standalone
    ctx.state["collision"] = collision + standalone_collision
    ctx.state["group_objects"] = by_group
    ctx.state["parts_group_objects"] = parts_by_group
    ctx.state["part_model_records"] = model_records
    ctx.state["no_collision"] = no_collision
    ctx.state["joined_wall_bounds"] = wall_bounds


EXPORT_PROFILES.register("unreal", Profile(
    name="Unreal Engine", collision=True, lights=True, kit=True, texture_prefix="T_", mesh_prefix=ENGINE_MESH_PREFIX,
    collision_prefix=ENGINE_COLLISION_PREFIX, refused_prefixes=(), name_objects=name_objects,
    finish_objects=finish_objects, lods=True))
