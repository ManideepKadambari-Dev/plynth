# Plain rules for the lightmap and distance version settings of a static mesh, with no engine code so they can
# be tested alone.

# The share of the screen height a mesh covers when each distance version starts to show, nearest first. The
# first is always 1.0, the mesh itself. A mesh with more versions than the list keeps halving the last one.
SCREEN_SIZES = (1.0, 0.5, 0.25, 0.1, 0.05)
LIGHTMAP_MIN = 32
LIGHTMAP_MAX = 2048
TEXELS_PER_METRE = 16


# Returns the screen size at which each of count versions shows, nearest first.
def lod_screen_sizes(count):
    sizes = list(SCREEN_SIZES[:max(count, 0)])
    while len(sizes) < count:
        sizes.append(sizes[-1] / 2.0)
    return sizes


# Returns the index of the lightmap UV map of a mesh with this many UV channels: Plynth writes it last, after the
# mesh's own map. None when the mesh has only one channel and so no lightmap map of its own.
def lightmap_index(channels):
    return channels - 1 if channels >= 2 else None


# Returns the lightmap resolution for a mesh from the size of its box in centimetres (width, depth, height):
# about 16 texels for each metre of the square root of the box surface, rounded up to a power of two between
# 32 and 2048. The same rule as the export's, so the gap the export left between islands is the right one.
def lightmap_resolution(size_cm):
    x, y, z = (max(float(v), 0.0) / 100.0 for v in size_cm)
    wanted = ((2.0 * (x * y + y * z + z * x)) ** 0.5) * TEXELS_PER_METRE
    resolution = LIGHTMAP_MIN
    while resolution < wanted and resolution < LIGHTMAP_MAX:
        resolution *= 2
    return resolution


LOD_FOLDER = "Textures/Lods"


# Returns the file of one distance version of a mesh, relative to the export folder: the export writes each one
# on its own, named after the mesh, level 1 being the nearest.
def lod_file(asset, level):
    return "%s/%s_LOD%d.fbx" % (LOD_FOLDER, asset, level)
