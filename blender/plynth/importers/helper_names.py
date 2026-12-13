# Which objects of a model file are helpers for a game engine and not the model itself, told by their names, with
# nothing from Blender, so it can be checked without it.
import re

# Blender's own number for a second object of the same name (Chair.001).
COPY_SUFFIX = re.compile(r"\.\d{3}$")
# A level of detail at the end of a name: Chair_LOD1, Chair.lod2, ChairLOD3, LOD_1.
LOD = re.compile(r"^(.*?)[ _.\-]?lod[ _.\-]?(\d+)$", re.IGNORECASE)
# Collision shapes by Unreal's prefixes and Godot's endings for shapes that are never shown.
COLLISION_PREFIX = re.compile(r"^(ucx|ubx|usp|ucp|mcdcx|mcdsp|mcdbx|mcdcp)_", re.IGNORECASE)
COLLISION_SUFFIX = re.compile(r"-(colonly|convcolonly)$", re.IGNORECASE)


# Returns a name without Blender's copy number.
def plain_name(name):
    return COPY_SUFFIX.sub("", name)


# Says whether a name is a collision shape of a game engine.
def is_collision(name):
    name = plain_name(name)
    return bool(COLLISION_PREFIX.match(name) or COLLISION_SUFFIX.search(name))


# Shapes with volume a convex hull can stand for: Unreal's convex, box, sphere and capsule shapes and Godot's convex
# one. Godot's -colonly is a hollow triangle mesh, which a hull would fill, so it is not one of them.
SOLID_PREFIX = COLLISION_PREFIX
SOLID_SUFFIX = re.compile(r"-convcolonly$", re.IGNORECASE)
# Shapes the author drew as a convex mesh, which must be closed and convex to be used as they are.
DRAWN_PREFIX = re.compile(r"^(ucx|mcdcx)_", re.IGNORECASE)


# Says whether a collision shape can be kept as a convex hull of its points.
def is_solid_shape(name):
    name = plain_name(name)
    return bool(SOLID_PREFIX.match(name) or SOLID_SUFFIX.search(name))


# Says whether a collision shape is one the author drew as a convex mesh, and not a box, sphere or capsule.
def is_drawn_convex(name):
    name = plain_name(name)
    return bool(DRAWN_PREFIX.match(name) or SOLID_SUFFIX.search(name))


# Returns (base, level) for a name that ends in a level of detail, or None.
def lod_of(name):
    found = LOD.match(plain_name(name))
    return (found.group(1).lower(), int(found.group(2))) if found else None


# Sorts the mesh names of a model into what to leave out. Returns (lods, collisions), both sorted: the lower
# levels of detail of a model that also holds a finer level of the same name, and the collision shapes. When every
# name is a collision shape none is left out, so a file of such shapes alone still imports.
def helpers(names):
    names = list(names)
    collisions = [name for name in names if is_collision(name)]
    if len(collisions) == len(names):
        collisions = []
    held = set(collisions)
    levels = {}
    for name in names:
        found = lod_of(name) if name not in held else None
        if found is not None:
            levels.setdefault(found[0], {}).setdefault(found[1], []).append(name)
    lods = []
    for by_level in levels.values():
        if len(by_level) > 1:
            finest = min(by_level)
            lods.extend(name for level, found in by_level.items() if level != finest for name in found)
    return sorted(lods), sorted(collisions)
