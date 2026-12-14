import math

# The rules of the building glass (0.6.0): in an Unreal send the glass of every part that never moves, Plynth-made or a
# library asset, and of the kit pieces placed in the building goes into the building's one glass mesh, so every
# opaque mesh can be Nanite and only the glass and the leaves that swing draw without it. Plain Python with no Blender.

# The mark on an object that holds glass taken out of a part; its value names where the glass came from.
MARK = "plynth_glass_from"
# The mark on the building's joined glass mesh. It gets no distance versions: decimating its panes together breaks them.
BUILDING_MARK = "plynth_building_glass"
# The kinds of part that never give glass to the building's glass mesh, whatever their material: a decal is a blended
# picture on a wall, not a pane.
NOT_GLASS_KINDS = ("decal",)
# The end of the name of an object of glass taken out of a part.
GLASS_WORD = "_Glass"
# The kind of the glass a kit piece gives the building. It has its own kind so nothing that reads the walls (the
# surface cut, the bounds checks) takes it for a wall; it goes to the group the walls go to and counts with them for the
# bounds of a floor's meshes.
KIT_GLASS_KIND = "kit_glass"
# The kinds whose faces give the bounds a floor's meshes are checked against.
WALL_BOUND_KINDS = ("walls", KIT_GLASS_KIND)
# The UV map of the building's glass mesh that marks the panes of the door leaves and window sashes that swing: 1 in U
# on their faces, 0 elsewhere; V holds 1 plus each window's lit value (part_glass.mark_window_values), 0 where none. It is the second map (index LEAF_UV_INDEX), so the engine's material finds it; the
# engine hides those panes while the real doors, which carry their own glass, stand in the leaves' place.
LEAF_UV = "Plynth_Leaf"
LEAF_UV_INDEX = 1
# The room map of the building's glass (room_rules.ROOM_UV), kept third.
ROOM_UV = "Plynth_Room"
# The mark on the copy of a door leaf or window sash without its glass, the still leaf the engine shows away from the
# player; its value names the leaf.
STILL_MARK = "plynth_still_of"
STILL_WORD = "_Still"
# The slot the glass of a placed kit piece takes in the building's glass mesh: the build's slot name the kit gives every
# placement's glass (the kit layout's slots), which the materials file maps to the building's glass material.
KIT_GLASS_SLOT = "Glass"
# The mark on a door leaf or window sash of glass alone, such as the pane of a Plynth window: it has no still copy, as
# nothing is left without its glass, and away from the player the building's glass mesh alone shows it.
GLASS_ONLY_MARK = "plynth_glass_only"


# The start of an engine mesh name, left off the name of a glass mesh's own file.
MESH_PREFIX = "SM_"


# Returns the file a building glass mesh is written to on its own (issue 285): the mesh name without SM_ and the
# extension of its group's file, made unique against the lower case names in taken, which it joins. The glass holds the
# glass of every placed library asset, so moving one item changes it, and in a file of its own it is the only mesh the
# engine imports again.
def glass_file_name(group_file, mesh_name, taken):
    dot = group_file.rfind(".")
    extension = group_file[dot:] if dot > 0 else ".fbx"
    stem = mesh_name[len(MESH_PREFIX):] if mesh_name.startswith(MESH_PREFIX) else mesh_name
    name = stem + extension
    number = 2
    while name.lower() in taken:
        name = "%s_%d%s" % (stem, number, extension)
        number += 1
    taken.add(name.lower())
    return name


# Returns the kind a group is chosen by: the glass of a kit piece goes where the walls go, any other kind as it is.
def group_kind(kind):
    return "walls" if kind == KIT_GLASS_KIND else kind


# Returns the names of the UV maps of the building's glass in the order they are written: the main map first, the
# leaf marks second, the room map third when there is one, then any other map in the order it had. main is the name
# of the main map.
def glass_uv_order(names, main):
    rest = [name for name in names if name not in (main, LEAF_UV, ROOM_UV)]
    rooms = [ROOM_UV] if ROOM_UV in names else []
    return ([main] if main in names else []) + [LEAF_UV] + rooms + rest


# Says whether the job puts the glass of every part into the building's glass mesh: when the shell's translucent
# faces are apart and joined into one mesh for the building (glass_together), as the Unreal link asks.
def merges(shaping):
    return bool(shaping.get("glass_together") and shaping.get("translucent_apart") and shaping.get("translucent_slots"))


# Says whether a mesh mixes glass with other surfaces: flags says for each of its used slots whether it is glass.
def mixed(flags):
    flags = list(flags)
    return any(flags) and not all(flags)


# Returns the rows of the matrix that puts a kit piece at a placement: turned by rotation_z radians about Z
# (anticlockwise seen from above), then moved to location.
def kit_matrix(location, rotation_z):
    c, s = math.cos(rotation_z), math.sin(rotation_z)
    x, y, z = (float(v) for v in location)
    return [[c, -s, 0.0, x], [s, c, 0.0, y], [0.0, 0.0, 1.0, z], [0.0, 0.0, 0.0, 1.0]]


# Returns the placements of a job's kit by piece id, in the order the job lists them. Empty when the kit does not
# replace the walls (its pieces are then only listed, not placed, so they keep their glass) or has no placements.
def kit_placements(kit):
    if not kit or "walls" not in (kit.get("covers") or ()):
        return {}
    found = {}
    for placement in kit.get("placements") or []:
        found.setdefault(placement["piece"], []).append(placement)
    return found


# Returns the generic slots of a kit piece (S0, S1 and so on) that hold the glass of its openings, by the job's piece.
# A kit piece's slots carry no look of their own, so the export's rule for see-through faces cannot tell its glass.
def kit_glass_slots(piece):
    found = set()
    for opening in (piece or {}).get("openings") or []:
        name = (opening.get("slots") or {}).get("glass")
        if name:
            found.add(str(name))
    return found


# Returns the slot the glass of a kit piece takes in the building's glass mesh: KIT_GLASS_SLOT when the job lists it as
# translucent, else the first translucent slot the job lists, else None.
def kit_glass_slot(translucent):
    if KIT_GLASS_SLOT in translucent:
        return KIT_GLASS_SLOT
    return sorted(translucent)[0] if translucent else None
