import bmesh
import bpy
from mathutils import Matrix

from . import Step, far_rules, kit_pieces, part_kinds, room_rules, sanitize, split_meshes, will_write
from . import glass_rules as rules
from .hidden_faces import is_translucent
from .instances import asset_matrix, asset_meshes
from ..meshes import UV_NAME, transform_mesh
from ..registry import EXPORT_STEPS

# After the checks and the wear bake, before finish_objects joins the shell, so the glass joins the shell's glass.
ORDER = 54.8
# The mark of a door leaf or window sash that swings (opening_pieces.PIECE): leaf_glass copies its glass, it keeps its own.
PIECE = "plynth_piece"


# Returns the job's translucent slot names.
def translucent_names(ctx):
    return set((ctx.params.get("shaping") or {}).get("translucent_slots") or [])


# Says whether a material of a part is glass: a slot the job lists as translucent or a material marked glass when it was
# imported (plynth_glass). A blended material is not enough, as a decal or a leaf card is blended without being a pane.
# With blended (a placed library asset, whose glass the library export cut off by that rule) a blended material is glass.
def is_glass(material, names, blended=False):
    if material is None:
        return False
    if blended:
        return is_translucent(material, names)
    return material.name in names or sanitize(material.name) in names or bool(material.get("plynth_glass"))


# Returns the names of the slots of a mesh that show glass: by the job's list and the glass mark, or with blended also
# by the blended mode (the rule of the library export).
def glass_slots(mesh, names, blended=False):
    return {m.name for m in mesh.materials if m is not None and is_glass(m, names, blended)}


# Returns the names of the glass slots an object's faces use.
def used_glass(obj, names):
    return glass_slots(obj.data, names) & set(split_meshes.used_slots(obj))


# Makes an object of the glass faces of a mesh, moved by matrix (faces turned back out when it mirrors), linked into
# the collections, holding only its glass slots: those given, else those the export's rule finds. Returns None when the
# mesh shows no glass.
def glass_copy(mesh, names, matrix, name, collections, glass=None):
    glass = glass_slots(mesh, names) if glass is None else set(glass)
    if not glass:
        return None
    slots = [m.name if m is not None else "" for m in mesh.materials]
    data = mesh.copy()
    data.name = name
    bm = bmesh.new()
    bm.from_mesh(data)
    gone = [f for f in bm.faces if not (0 <= f.material_index < len(slots) and slots[f.material_index] in glass)]
    if len(gone) == len(bm.faces):
        bm.free()
        bpy.data.meshes.remove(data)
        return None
    bmesh.ops.delete(bm, geom=gone, context="FACES")
    bm.to_mesh(data)
    bm.free()
    transform_mesh(data, matrix)
    data.update()
    obj = bpy.data.objects.new(name, data)
    for collection in collections:
        collection.objects.link(obj)
    split_meshes.tidy_slots(obj)
    return obj


# Copies the glass of every library placement into objects of glass in the building, placed as the asset is, before
# the placements leave the scene (parts.run). The library mesh the engine places is the asset without its glass (the
# library export cuts it off by the same kind of rule), so the glass is drawn once, in the building's glass mesh.
# placed is the list parts.library_placements returns. The glass of an asset is what the library export cut off it, by the
# shared rule with no job list (a blended material), not the building's own list of glass slots. Returns the objects
# made; none unless the job merges glass.
def library_glass(ctx, placed):
    if not rules.merges(ctx.params.get("shaping") or {}):
        return []
    names = set()
    made = []
    for entry in placed:
        obj = entry["object"]
        if obj.type == "EMPTY":
            sources = [(m.data, obj.matrix_world @ asset_matrix(obj.instance_collection, m))
                       for m in asset_meshes(obj.instance_collection)]
        else:
            sources = [(obj.data, obj.matrix_world.copy())]
        collections = list(obj.users_collection) or [bpy.context.scene.collection]
        for mesh, matrix in sources:
            glass = glass_copy(mesh, names, matrix, obj.name + rules.GLASS_WORD, collections,
                               glass_slots(mesh, names, blended=True))
            if glass is None:
                continue
            glass["plynth_kind"] = entry["kind"]
            glass["plynth_id"] = obj.get("plynth_id") or ""
            glass["plynth_asset"] = entry["asset"]
            glass[rules.MARK] = entry["asset"]
            made.append(glass)
    return made


# Takes the glass faces out of a Plynth-made part into an object of their own, marked for the building's glass mesh.
# A part of glass alone is marked itself. Returns the object of glass, or None when the part has no glass.
def take_glass(obj, names):
    glass = used_glass(obj, names)
    if not glass:
        return None
    taken = split_meshes.take_faces(obj, glass, obj.name + rules.GLASS_WORD)
    target = taken if taken is not None else obj
    target[rules.MARK] = obj.name
    return target


# Returns the slots of a kit piece's object that show glass: those the export's rule finds, and the generic slots the
# job's piece names as the glass of its openings, which carry no look the rule could read.
def kit_piece_glass(obj, piece, names):
    return used_glass(obj, names) | (rules.kit_glass_slots(piece) & set(split_meshes.used_slots(obj)))


# Puts the building's glass slot (glass_rules.kit_glass_slot, of the job's glass slots the scene has a material for
# first) on the generic glass slots of a copy of a kit piece's glass, so the building's glass mesh shows it with the
# glass material the placements give it. Slots that end up with the same material become one.
def name_kit_glass(ctx, obj, generic):
    names = translucent_names(ctx)
    slot = rules.kit_glass_slot({name for name in names if name in bpy.data.materials}) or rules.kit_glass_slot(names)
    if slot is None:
        return
    material = bpy.data.materials[kit_pieces.resolve_slot(ctx, slot)]
    mesh = obj.data
    materials = [material if m is not None and m.name in generic else m for m in mesh.materials]
    order = []
    for m in materials:
        if m not in order:
            order.append(m)
    moved = [order.index(m) for m in materials]
    indexes = split_meshes.face_indexes(mesh).tolist()
    mesh.polygons.foreach_set("material_index", [moved[i] if 0 <= i < len(moved) else 0 for i in indexes])
    mesh.materials.clear()
    for m in order:
        mesh.materials.append(m)
    mesh.update()


# Takes the glass out of every kit piece the building places (the kit replaces its walls) and puts a copy of it at
# each placement of the piece, so the kit piece is opaque and its glass joins the building's glass mesh. The glass of a
# piece is what the export's rule finds and the generic slots the job's piece names as its openings' glass; the copies
# show the building's glass slot instead of those. A kit that is only listed keeps its glass, since nothing places it.
# Returns the copies.
def kit_glass(ctx, names):
    placements = rules.kit_placements(ctx.params.get("kit"))
    pieces = ctx.state.get("kit_pieces") or {}
    made = []
    for mesh_name in sorted(pieces):
        obj = bpy.data.objects.get(mesh_name)
        spots = placements.get(pieces[mesh_name]["id"])
        if obj is None or not spots:
            continue
        glass = kit_piece_glass(obj, pieces[mesh_name], names)
        if not glass:
            continue
        generic = rules.kit_glass_slots(pieces[mesh_name]) & glass
        taken = split_meshes.take_faces(obj, glass, mesh_name + rules.GLASS_WORD)
        if taken is None:
            continue
        for number, spot in enumerate(spots):
            matrix = Matrix(rules.kit_matrix(spot["location"], float(spot.get("rotation_z") or 0.0)))
            copy = glass_copy(taken.data, names, matrix, "%s_%d" % (taken.name, number),
                              [bpy.context.scene.collection], glass)
            if copy is None:
                continue
            if generic:
                name_kit_glass(ctx, copy, generic)
            if spot.get("floor"):
                copy["plynth_floor"] = str(spot["floor"])
            copy["plynth_kind"] = rules.KIT_GLASS_KIND
            copy["plynth_id"] = spot.get("wall") or ""
            copy[rules.MARK] = mesh_name
            made.append(copy)
        data = taken.data
        bpy.data.objects.remove(taken, do_unlink=True)
        if not data.users:
            bpy.data.meshes.remove(data)
    return made


# Gives an object a UV map of leaf marks holding value in U on every corner, or sets the one it has.
def mark_leaf_panes(obj, value):
    layer = obj.data.uv_layers.get(rules.LEAF_UV)
    if layer is None:
        layer = obj.data.uv_layers.new(name=rules.LEAF_UV, do_init=False)
    layer.data.foreach_set("uv", [float(value), 0.0] * len(obj.data.loops))


# Writes each window's lit value into V of the leaf marks map of a building glass mesh: 1 plus the value the far
# version's glow bakes for the window (far_rules.window_values, from the bounds of the window's panes and the way it
# faces out from the building's middle), 0 on glass that faces no wall. The engine lights a window by it, so every pane
# of a window is lit or dark alike and the same windows as on the far version. With room_of (rooms.room_finder) the
# room map (room_rules.ROOM_UV) holds the index of the room each window lights in U, 0 for none.
def mark_window_values(obj, middle, room_of=None):
    mesh = obj.data
    layer = mesh.uv_layers.get(rules.LEAF_UV)
    if layer is None or not len(mesh.polygons):
        return
    matrix = obj.matrix_world
    turn = matrix.to_3x3()
    points = [tuple(matrix @ v.co) for v in mesh.vertices]
    faces = list(mesh.polygons)
    groups = far_rules.face_groups([list(face.vertices) for face in faces])
    panes = []
    for group in groups:
        members = [faces[i] for i in group]
        biggest = max(members, key=lambda face: face.area)
        panes.append(([points[i] for face in members for i in face.vertices], tuple(turn @ biggest.normal)))
    found = [0.0] * len(mesh.loops)
    rooms = [0.0] * (2 * len(mesh.loops))
    for group, (value, room) in zip(groups, far_rules.window_marks(panes, middle, room_of)):
        if value is None:
            continue
        for i in group:
            for loop in faces[i].loop_indices:
                found[loop] = 1.0 + value
                rooms[2 * loop] = float(room)
    uvs = [0.0] * (2 * len(mesh.loops))
    layer.data.foreach_get("uv", uvs)
    uvs[1::2] = found
    layer.data.foreach_set("uv", uvs)
    if room_of is None:
        return
    room_layer = mesh.uv_layers.get(room_rules.ROOM_UV) or mesh.uv_layers.new(name=room_rules.ROOM_UV, do_init=False)
    room_layer.data.foreach_set("uv", rooms)
    order_glass_uvs(obj)


# Puts the UV maps of a building glass mesh in the order glass_rules.glass_uv_order gives, so the leaf marks are the
# second map whatever the joined pieces held. Blender cannot move a map, so every map is read and made again.
def order_glass_uvs(obj):
    mesh = obj.data
    if rules.LEAF_UV not in mesh.uv_layers:
        mark_leaf_panes(obj, 0.0)
    names = [layer.name for layer in mesh.uv_layers]
    wanted = rules.glass_uv_order(names, UV_NAME)
    if names == wanted:
        return
    values = {}
    for layer in mesh.uv_layers:
        found = [0.0] * (2 * len(mesh.loops))
        layer.data.foreach_get("uv", found)
        values[layer.name] = found
    while len(mesh.uv_layers):
        mesh.uv_layers.remove(mesh.uv_layers[0])
    for name in wanted:
        mesh.uv_layers.new(name=name, do_init=False).data.foreach_set("uv", values[name])
    main = mesh.uv_layers.get(UV_NAME) or mesh.uv_layers[0]
    mesh.uv_layers.active = main
    main.active_render = True


# Copies the glass of every door leaf and window sash that swings into an object of glass for the building's glass
# mesh, with its panes marked in the leaf UV map, and adds a still copy of the leaf without its glass to the moving
# pieces (opening_pieces writes it beside the leaf). The engine shows the still copy, opaque and so Nanite, while
# nobody is near, and the real door with the whole leaf near the player, when it hides the marked panes. The leaf
# itself keeps its glass. A leaf of glass alone, such as the sash of a Plynth window, gets no still copy and is marked
# glass only, since its panes in the building's glass are all there is to show away from the player. Returns the
# objects of glass made.
def leaf_glass(ctx, names):
    held = ctx.state.get("opening_pieces")
    if not held:
        return []
    made = []
    for piece in sorted((o for o in held if o.type == "MESH" and o.get(PIECE) and o.get(rules.STILL_MARK) is None
                         and o.get("plynth_kind") != "collision"), key=lambda o: o.name):
        glass = used_glass(piece, names)
        if not glass:
            continue
        collections = list(piece.users_collection) or [bpy.context.scene.collection]
        pane = glass_copy(piece.data, names, piece.matrix_world.copy(), piece.name + rules.GLASS_WORD, collections)
        if pane is None:
            continue
        for key in ("plynth_kind", "plynth_id", "plynth_zone"):
            if key in piece.keys():
                pane[key] = piece[key]
        pane[rules.MARK] = piece.name
        mark_leaf_panes(pane, 1.0)
        made.append(pane)
        if set(split_meshes.used_slots(piece)) <= glass:
            piece[rules.GLASS_ONLY_MARK] = 1
            continue
        still = piece.copy()
        still.data = piece.data.copy()
        for collection in collections:
            collection.objects.link(still)
        still.name = piece.name + rules.STILL_WORD
        still.data.name = still.name
        drop_faces(still, glass)
        still[rules.STILL_MARK] = piece.name
        if not len(still.data.polygons):
            data = still.data
            bpy.data.objects.remove(still, do_unlink=True)
            bpy.data.meshes.remove(data)
            piece[rules.GLASS_ONLY_MARK] = 1
            continue
        held.append(still)
    return made


# Removes the faces of an object that show one of the slots named, and the slots no face uses any more.
def drop_faces(obj, slots):
    names = split_meshes.slot_names(obj)
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    gone = [f for f in bm.faces if 0 <= f.material_index < len(names) and names[f.material_index] in slots]
    bmesh.ops.delete(bm, geom=gone, context="FACES")
    bm.to_mesh(obj.data)
    bm.free()
    obj.data.update()
    split_meshes.tidy_slots(obj)


# With the building glass on (an Unreal send), takes the glass out of every part that never moves and of every kit
# piece the building places, marked so finish_objects joins it into the building's glass mesh, which leaves every
# other mesh opaque and so Nanite. Any kind of part gets this, a new one too. The glass of the door leaves and window
# sashes that swing is copied in too, marked as theirs (leaf_glass), and each such leaf gets a still copy without its
# glass. Keeps the number of objects of glass made in ctx.state["part_glass"].
def run(ctx):
    ctx.state["part_glass"] = 0
    if not rules.merges(ctx.params.get("shaping") or {}) or not will_write(ctx):
        return
    names = translucent_names(ctx)
    made = []
    for obj in list(ctx.state["meshes"]):
        if obj.type != "MESH" or obj.get(rules.MARK) is not None or obj.get(PIECE):
            continue
        if not part_kinds.is_part(obj.get("plynth_kind")) or obj.get("plynth_kind") in rules.NOT_GLASS_KINDS:
            continue
        glass = take_glass(obj, names)
        if glass is not None and glass is not obj:
            made.append(glass)
    made += kit_glass(ctx, names)
    made += leaf_glass(ctx, names)
    ctx.state["meshes"] += made
    ctx.state["part_glass"] = len(made)


EXPORT_STEPS.register("part_glass", Step(ORDER, "Putting the glass of the parts into the building's glass", run))
