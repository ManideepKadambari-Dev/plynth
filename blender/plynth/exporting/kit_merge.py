import bmesh
import bpy
from mathutils import Matrix

from . import glass_rules, kit_pieces, sanitize, split_meshes
from . import part_merge_rules as rules
from ..building import materials as build_materials

# The plynth kind a hull copy of a kit piece gets, so the groups place it with the copy it belongs to.
COLLISION_KIND = "collision"
# A corner whose shading normal points up by more than this (the z of its unit normal) faces up, as the ceilings check
# counts; a face whose own normal points up by more than FLAT faces up at all.
UP = 0.5
FLAT = 0.01


# Says whether the job asks for the small parts and the placed kit pieces to be merged (an Unreal send).
def merging(ctx):
    return bool((ctx.params.get("shaping") or {}).get("merge_parts"))


# Returns the generic slots (S0, S1 and so on) a kit piece's faces show.
def used_generic(obj):
    return set(split_meshes.used_slots(obj))


# Adds the build material of every slot the placed wall, floor and ceiling pieces show on their faces to the export's
# materials, before the textures step, so their textures are collected. A kit that replaces the walls leaves those
# materials on no face of the building, as the build makes no walls of its own then, so the export would not know
# them and no piece could join the shell. Runs with the kit pieces, only when the job merges.
def register_slots(ctx):
    kit = ctx.params.get("kit")
    if not merging(ctx) or not kit:
        return
    spots_of = glass_rules.kit_placements(kit)
    for mesh_name, piece in sorted((ctx.state.get("kit_pieces") or {}).items()):
        obj = bpy.data.objects.get(mesh_name)
        if rules.kit_surface(piece.get("kind")) is None or obj is None:
            continue
        used = used_generic(obj)
        for spot in spots_of.get(piece["id"]) or []:
            for generic, slot in rules.kit_slot_map(spot.get("slots")).items():
                name = next((n for n in (slot, sanitize(slot)) if n in bpy.data.materials), None)
                if generic in used and name is not None:
                    kit_pieces.register_known(ctx, bpy.data.materials[name])


# Returns the Blender material of each build slot a piece's placements show on its faces, by slot name, or None when
# one has no material the export knows (so its textures were not collected) and the piece keeps its placements.
def slot_materials(ctx, spots, used=None):
    found = {}
    known = ctx.state.get("materials") or {}
    for spot in spots:
        for generic, slot in rules.kit_slot_map(spot.get("slots")).items():
            if slot in found or (used is not None and generic not in used):
                continue
            name = next((n for n in (slot, sanitize(slot)) if n in bpy.data.materials and n in known), None)
            if name is None:
                return None
            found[slot] = bpy.data.materials[name]
    return found


# Returns the matrix that puts a kit piece at a placement.
def spot_matrix(spot):
    return Matrix(glass_rules.kit_matrix(spot["location"], float(spot.get("rotation_z") or 0.0)))


# Gives a copy of a kit piece at one placement the build slots the placement names in place of the piece's generic
# slots. The UVs of the faces that change are divided by the tile size of their new material and get its texture
# placement first, as the build does for the shell, since a kit piece's generic slots keep their UVs in metres.
def show_slots(ctx, copy, spot, materials):
    chosen = rules.kit_slot_map(spot.get("slots"))
    generic = {name: materials[slot] for name, slot in chosen.items() if slot in materials}
    tiles = kit_pieces.tile_sizes(ctx)
    places = kit_pieces.placements(ctx)
    copy_tiles = {name: tiles[m.name] for name, m in generic.items() if m.name in tiles}
    copy_places = {name: places[m.name] for name, m in generic.items() if m.name in places}
    build_materials.scale_uvs([copy], copy_tiles, copy_places)
    data = copy.data
    for index, material in enumerate(list(data.materials)):
        if material is not None and material.name in generic:
            data.materials[index] = generic[material.name]
    data.update()


# Removes the faces of a placed ceiling piece that face up at all, or have a corner whose shading normal points up: they
# lie inside the floor slab above, and the building's own ceilings face only down into their rooms, as the ceilings
# check asks. The rounded edges of a piece leave side faces whose corners lean up.
def drop_upward_faces(data):
    normals = [n.vector.z for n in data.corner_normals]
    gone = {p.index for p in data.polygons
            if p.normal.z > FLAT or any(normals[i] > UP for i in p.loop_indices)}
    if not gone:
        return
    bm = bmesh.new()
    bm.from_mesh(data)
    bm.faces.ensure_lookup_table()
    bmesh.ops.delete(bm, geom=[bm.faces[i] for i in sorted(gone)], context="FACES")
    bm.to_mesh(data)
    bm.free()
    data.update()


# Copies a piece's collision meshes to one placement, each made for the copy named owner. Returns the copies.
def placed_hulls(hulls, spot, owner, collection):
    matrix = spot_matrix(spot)
    made = []
    for number, hull in enumerate(hulls):
        data = hull.data.copy()
        data.transform(matrix)
        copy = bpy.data.objects.new("%s_Hull_%02d" % (owner, number), data)
        data.name = copy.name
        copy["plynth_kind"] = COLLISION_KIND
        copy["plynth_id"] = hull.get("plynth_id") or ""
        copy["plynth_collision_for"] = owner
        copy.display_type = "WIRE"
        copy.hide_render = True
        collection.objects.link(copy)
        made.append(copy)
    return made


# With merge_parts on and a kit that replaces the walls, makes a copy of every placed wall, corner, opening, floor and
# ceiling piece (part_merge_rules.kit_surface) at its placement, as a part of the shell of that kind and floor, so
# finish_objects joins the copies into the walls, floors and ceilings meshes of their floor: one mesh component instead
# of one instanced component for each piece and set of materials. The glass of the pieces already went into the
# building's glass mesh (part_glass). A piece whose placements name a build slot the export has no material for keeps
# its placements, as do stairs and the other kinds. Returns (copies, their collision, the ids of the pieces copied).
def make_copies(ctx):
    kit = ctx.params.get("kit")
    if not merging(ctx) or not kit:
        return [], [], []
    spots_of = glass_rules.kit_placements(kit)
    pieces = ctx.state.get("kit_pieces") or {}
    kit_objects = ctx.state.get("kit_objects") or []
    collection = bpy.context.scene.collection
    copies, hulls, merged = [], [], []
    for mesh_name in sorted(pieces):
        piece = pieces[mesh_name]
        surface = rules.kit_surface(piece.get("kind"))
        spots = spots_of.get(piece["id"])
        obj = bpy.data.objects.get(mesh_name)
        if surface is None or not spots or obj is None or not len(obj.data.polygons):
            continue
        materials = slot_materials(ctx, spots, used_generic(obj))
        if materials is None:
            continue
        own_hulls = [o for o in kit_objects if o is not obj and o.type == "MESH"
                     and o.get("plynth_collision_for") == mesh_name]
        for number, spot in enumerate(spots):
            name = "%s_Placed_%d" % (mesh_name, number)
            data = obj.data.copy()
            data.name = name
            data.transform(spot_matrix(spot))
            if surface == "ceiling":
                drop_upward_faces(data)
            copy = bpy.data.objects.new(name, data)
            collection.objects.link(copy)
            show_slots(ctx, copy, spot, materials)
            copy["plynth_kind"] = surface
            copy["plynth_id"] = spot.get("wall") or ""
            copy[rules.KIT_COPY_MARK] = piece["id"]
            if spot.get("floor"):
                copy["plynth_floor"] = str(spot["floor"])
            copies.append(copy)
            hulls += placed_hulls(own_hulls, spot, copy.name, collection)
        merged.append(piece["id"])
    return copies, hulls, sorted(merged)
