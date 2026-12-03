"""Texture placement on built surfaces in plain Python, tested without Blender in tests/plain/test_uv_placement.py."""
import math


# Returns the placement of a library material entry of the job (uv_offset and uv_rotation), or None when it moves
# nothing.
def material_placement(entry):
    if not entry:
        return None
    offset = entry.get("uv_offset") or (0.0, 0.0)
    rotation = entry.get("uv_rotation") or 0.0
    return placement_of(offset, rotation)


# Returns a placement from an offset pair and a rotation, or None when it moves nothing.
def placement_of(offset, rotation):
    u, v, turn = float(offset[0]), float(offset[1]), float(rotation)
    if u == 0.0 and v == 0.0 and turn == 0.0:
        return None
    return (u, v, turn)


# Returns what a surface_uvs entry of the job does: its placement (or None) and its tile size (or None).
def surface_change(entry):
    tile = entry.get("tile_size")
    return placement_of(entry.get("offset") or (0.0, 0.0), entry.get("rotation") or 0.0), (float(tile) if tile else None)


# Returns the tile size a face uses: the material's, or the surface's width with the material's proportion.
def face_tile(tile, surface_tile):
    width, height = tile
    if not surface_tile:
        return width, height
    return surface_tile, height * surface_tile / width


# Returns a point of the surface, in metres, as it lies on the texture before the placement moved it.
def undo_placement(u, v, placement):
    du, dv, degrees = placement
    u -= du
    v -= dv
    if degrees:
        angle = -math.radians(degrees)
        c, s = math.cos(angle), math.sin(angle)
        u, v = u * c - v * s, u * s + v * c
    return u, v


# Returns the UV of a point of a surface given in metres: the surface's placement and then the material's undone,
# then divided by the tile size.
def place(u, v, tile, material=None, surface=None):
    for placement in (surface, material):
        if placement is not None:
            u, v = undo_placement(u, v, placement)
    return u / tile[0], v / tile[1]
