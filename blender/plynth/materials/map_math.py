# Plain number work of the import maps (height ranges, specular levels, UV maps, tiles, UDIM layouts), with nothing
# from Blender but numpy, so it can be checked without Blender.
import numpy as np

# The largest side of a baked map and of a UDIM layout.
MAX_BAKE_SIZE = 8192
MAX_LAYOUT_SIZE = 16384
# The ranges core accepts for the numbers a map change touches.
MAX_HEIGHT_SCALE = 100.0
MAX_EMISSION_STRENGTH = 1000.0
LUMINANCE = (0.2126, 0.7152, 0.0722)
# How far apart red, green and blue of a specular map may be and still count as grey.
GREY_TOLERANCE = 2.0 / 255.0
# How well a normal map's red and green must follow the slopes of a height map before the two decide its convention.
NORMAL_AGREEMENT = 0.25
UDIM_FIRST = 1001
UDIM_LAST = 1999


# Brings a height plane that goes below 0 or above 1 into 0 to 1. Returns (plane, low, high): low and high are
# the values that became 0 and 1, or None and None when the plane was already inside. The range always holds 0
# and 1, so any midlevel from 0 to 1 still lands inside it.
def normalise_height(plane):
    plane = np.asarray(plane, dtype=np.float64)
    finite = plane[np.isfinite(plane)]
    if finite.size == 0 or (finite.min() >= 0.0 and finite.max() <= 1.0):
        return plane, None, None
    low = min(float(finite.min()), 0.0)
    high = max(float(finite.max()), 1.0)
    return np.clip((np.nan_to_num(plane, nan=low) - low) / (high - low), 0.0, 1.0), low, high


# Brings colour values above 1 (an EXR or HDR emission) into 0 to 1. Returns (values, peak): peak is what the
# values were divided by, or None when none was above 1.
def normalise_peak(values):
    values = np.asarray(values, dtype=np.float64)
    peak = float(np.nanmax(values)) if values.size else 0.0
    if not peak > 1.0:
        return values, None
    return values / peak, peak


# Changes the surface numbers so a map that was brought into 0 to 1 gives the same result: a height range keeps
# the depth in metres, an emission peak the brightness. change is ("height", low, high) or ("emission", peak).
# Only numbers that are there are changed. Returns False when a number had to be cut to core's range.
def apply_change(numbers, change):
    exact = True
    if change[0] == "height":
        low, high = change[1], change[2]
        span = high - low
        if "height_scale" in numbers:
            scale = float(numbers["height_scale"]) * span
            exact = scale <= MAX_HEIGHT_SCALE
            numbers["height_scale"] = min(scale, MAX_HEIGHT_SCALE)
        if "height_midlevel" in numbers:
            numbers["height_midlevel"] = min(max((float(numbers["height_midlevel"]) - low) / span, 0.0), 1.0)
    elif change[0] == "emission" and "emission_strength" in numbers:
        strength = float(numbers["emission_strength"]) * change[1]
        exact = strength <= MAX_EMISSION_STRENGTH
        numbers["emission_strength"] = min(strength, MAX_EMISSION_STRENGTH)
    return exact


# Turns the reflectance at straight view (F0, linear) of a specular map into Principled's Specular IOR Level for a
# material of the given IOR. rgb is (height, width, 3). Returns (levels, exact): exact is False when the map is
# coloured (as a metal's specular is) or asks for more than the level can give.
def specular_levels(rgb, ior=1.5):
    rgb = np.asarray(rgb, dtype=np.float64)
    reflectance = ((ior - 1.0) / (ior + 1.0)) ** 2
    grey = rgb @ np.asarray(LUMINANCE, dtype=np.float64)
    levels = grey / (2.0 * reflectance)
    coloured = bool(np.any(np.abs(rgb - rgb[..., :1]) > GREY_TOLERANCE))
    exact = not coloured and bool(np.all(levels <= 1.0 + 1e-6))
    return np.clip(levels, 0.0, 1.0), exact


# Says whether a picture looks like a tangent space normal map: mostly blue, red and green around the middle and
# not grey. rgb is floats from 0 to 1.
def looks_like_normal(rgb):
    rgb = np.asarray(rgb, dtype=np.float64)[..., :3]
    if rgb.size == 0:
        return False
    red, green, blue = (float(rgb[..., index].mean()) for index in range(3))
    grey = float(np.abs(rgb - rgb[..., :1]).max()) <= GREY_TOLERANCE
    return not grey and blue > 0.7 and 0.3 <= red <= 0.7 and 0.3 <= green <= 0.7


# Says which convention a tangent space normal map follows by comparing it with the height map of the same
# surface: "opengl" when its green rises where the height rises towards the top of the picture, "directx" when it
# falls there, None when the two do not agree clearly enough to tell. rgb is (height, width, 3) and height
# (height, width), floats from 0 to 1 of the same size, top row first. The red, which both conventions share, must
# follow the height too, so a height that belongs to another surface decides nothing.
def normal_convention(rgb, height, least=NORMAL_AGREEMENT):
    rgb = np.asarray(rgb, dtype=np.float64)
    height = np.asarray(height, dtype=np.float64)
    if rgb.ndim != 3 or height.shape != rgb.shape[:2] or min(height.shape) < 4:
        return None
    down, across = np.gradient(height)

    # Returns how well two planes follow each other, from -1 to 1, or 0 when one of them is flat.
    def agreement(left, right):
        left = left - left.mean()
        right = right - right.mean()
        size = float(np.sqrt((left * left).sum() * (right * right).sum()))
        return float((left * right).sum()) / size if size > 1e-12 else 0.0

    red = agreement(rgb[:, :, 0], across)
    green = agreement(rgb[:, :, 1], down)
    if red > -least or abs(green) < least:
        return None
    return "opengl" if green > 0 else "directx"


# Picks the UV map a material's maps are laid out in from the UV maps its images read (None for the mesh's own
# render UV map). Returns (name, mixed): name is the one other UV map every image reads, or None; mixed is True
# when the images read more than one.
def choose_uv_map(used):
    found = set(used)
    if len(found) > 1:
        return None, True
    name = next(iter(found)) if found else None
    return name, False


# Returns the pixels across a bake of a 0 to 1 tile should have so each repeat of each image keeps its own
# pixels: the largest of side times repeats, rounded up to a power of two from smallest, stopping at largest.
# sides is a list of (image side, repeats). 0 when there are none.
def tiled_size(sides, smallest=256, largest=MAX_BAKE_SIZE):
    wanted = max((side * max(1.0, repeats) for side, repeats in sides), default=0)
    if wanted <= 0:
        return 0
    size = smallest
    while size < wanted and size < largest:
        size *= 2
    return size


# Returns the UDIM tile number of a file name's last number (Wood_BaseColor.1002.png gives 1002), or None.
def udim_of(words):
    for word in reversed(list(words)):
        if word.isdigit():
            number = int(word)
            return number if len(word) == 4 and UDIM_FIRST <= number <= UDIM_LAST else None
    return None


# Returns how UDIM tiles fit in one picture: (columns, rows, {number: (column, row)}), row 0 at the bottom as
# in UV space. Tile 1001 is column 0 row 0, 1002 column 1, 1011 column 0 row 1.
def udim_grid(numbers):
    places = {}
    for number in sorted(set(numbers)):
        offset = number - UDIM_FIRST
        places[number] = (offset % 10, offset // 10)
    columns = max((column for column, _ in places.values()), default=0) + 1
    rows = max((row for _, row in places.values()), default=0) + 1
    return columns, rows, places


# Moves UVs from UDIM tiles into the one picture of udim_grid: u / columns and v / rows. uv is (count, 2).
def move_udim_uvs(uv, columns, rows):
    uv = np.asarray(uv, dtype=np.float64)
    return np.stack([uv[:, 0] / columns, uv[:, 1] / rows], axis=1)


# Says whether every face tile (column, row) is one the picture holds.
def tiles_held(tiles, places):
    held = {(column, row) for column, row in places.values()}
    return all((int(t[0]), int(t[1])) in held for t in np.asarray(tiles).reshape(-1, 2))


# Returns the tile (column, row) each face of a UDIM mesh lies in, from the centre of its UVs. face_uvs is a list
# of (count, 2) arrays.
def face_tiles(face_uvs):
    return np.array([np.floor(np.asarray(points, dtype=np.float64).mean(axis=0)) for points in face_uvs]
                    ).reshape(-1, 2)


# Lays tile pictures out in one picture. tiles is {number: pixels (height, width, channels)} of one size; returns
# (height * rows, width * columns, channels), top row first, empty places black. None when the tiles differ in
# size or the picture would be larger than MAX_LAYOUT_SIZE.
def layout_tiles(tiles):
    shapes = {np.asarray(p).shape for p in tiles.values()}
    if len(shapes) != 1:
        return None
    height, width, channels = shapes.pop()
    columns, rows, places = udim_grid(tiles)
    if width * columns > MAX_LAYOUT_SIZE or height * rows > MAX_LAYOUT_SIZE:
        return None
    first = np.asarray(next(iter(tiles.values())))
    picture = np.zeros((height * rows, width * columns, channels), dtype=first.dtype)
    for number, pixels in tiles.items():
        column, row = places[number]
        top = (rows - 1 - row) * height
        picture[top:top + height, column * width:(column + 1) * width] = pixels
    return picture


# Returns the file of one UDIM tile from the pattern of a tiled image: its <UDIM> token, or else its last 1001,
# replaced by the tile number.
def udim_tile_path(pattern, number):
    if "<UDIM>" in pattern:
        return pattern.replace("<UDIM>", str(number))
    head, found, tail = pattern.rpartition(str(UDIM_FIRST))
    return head + str(number) + tail if found else pattern


# How far apart red, green and blue of a picture must be, on average, for it to count as a packed map and not one
# grey channel.
PACKED_SPREAD = 0.02


# Says whether the red, green and blue planes of a picture differ clearly, as the three maps of a packed picture
# do, and a grey picture's do not. rgb has shape (height, width, 3 or more), values from 0 to 1.
def planes_differ(rgb):
    rgb = np.asarray(rgb, dtype=np.float64)[..., :3]
    if rgb.size == 0:
        return False
    spread = max(float(np.abs(rgb[..., 0] - rgb[..., 1]).mean()), float(np.abs(rgb[..., 1] - rgb[..., 2]).mean()),
                 float(np.abs(rgb[..., 0] - rgb[..., 2]).mean()))
    return spread > PACKED_SPREAD
