# Plain rules for the lightmap UV map, with no Blender code so they can be tested alone.

LIGHTMAP_UV_NAME = "LightmapUV"
UNIT_SQUARE_TOLERANCE = 1e-4
PADDING_TEXELS = 2
MIN_RESOLUTION = 32
MAX_RESOLUTION = 2048
TEXELS_PER_METRE = 16


# Returns the surface area in square metres of the box that holds a mesh, from its size (width, depth, height).
def box_area(size):
    x, y, z = (max(float(v), 0.0) for v in size)
    return 2.0 * (x * y + y * z + z * x)


# Returns the lightmap resolution for a mesh: about 16 texels for each metre of its box surface edge length,
# rounded up to a power of two between 32 and 2048. Small things get a small map and a building a large one.
def lightmap_resolution(size):
    wanted = (box_area(size) ** 0.5) * TEXELS_PER_METRE
    resolution = MIN_RESOLUTION
    while resolution < wanted and resolution < MAX_RESOLUTION:
        resolution *= 2
    return resolution


# Returns the gap to leave between islands, as a share of the 0 to 1 square: PADDING_TEXELS texels of the
# resolution, so a small map gets a wider share than a large one.
def island_margin(resolution):
    return PADDING_TEXELS / float(resolution)


# Returns the (u, v) corners of a triangle list as a flat check: says whether every coordinate lies inside the
# 0 to 1 square within a small tolerance.
def inside_unit_square(points, tolerance=UNIT_SQUARE_TOLERANCE):
    return all(-tolerance <= u <= 1.0 + tolerance and -tolerance <= v <= 1.0 + tolerance for u, v in points)
