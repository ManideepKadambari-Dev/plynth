import math

# The vertex colour layer the build paints: red dirt, green streaks, blue edge wear, alpha 1.
LAYER = "Plynth_Weathering"

# The surfaces that weather: those only found outside. Surfaces found inside as well, such as trim, frames and
# doors, are left clean so rooms never get dirt or worn corners.
OUTDOOR_SURFACES = frozenset({"Wall_Outside", "Wall_Top", "Roof", "Flat_Roof", "Soffit", "Fascia", "Deck", "Foundation",
                              "Paving", "Fence", "Boundary_Wall", "Awning"})

# Faces steeper than this (the up part of their normal below it) count as walls for dirt and streaks.
VERTICAL = 0.5
# Streaks run this far down from the bottom of an opening, never below the ground.
STREAK_LENGTH = 0.9
# Vertical cut lines under an opening are at most this far apart, so a streak can vary across it.
STREAK_SPACING = 0.25
# Edge wear fades out this far from an outside corner.
EDGE_BAND = 0.06
# Edges whose faces meet at more than this many degrees are corners for edge wear.
CORNER_ANGLE = 30.0
# Noise features are about this many metres across.
NOISE_CELL = 0.35


# Returns True when a face of a surface weathers. A slot the job does not know never does.
def weathers(surface):
    return surface in OUTDOOR_SURFACES


# Returns a number from 0 to 1 for a point of the integer lattice, always the same for the same seed.
def lattice(ix, iy, iz, seed):
    h = (ix * 374761393 + iy * 668265263 + iz * 2147483647 + seed * 2246822519) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    h ^= h >> 16
    return (h & 0xFFFFFF) / float(0x1000000)


# Returns smooth noise from 0 to 1 at a point in metres, the same each time for the same seed.
def noise(x, y, z, seed, cell=NOISE_CELL):
    fx, fy, fz = x / cell, y / cell, z / cell
    ix, iy, iz = math.floor(fx), math.floor(fy), math.floor(fz)
    tx, ty, tz = fx - ix, fy - iy, fz - iz
    tx, ty, tz = (t * t * (3.0 - 2.0 * t) for t in (tx, ty, tz))
    total = 0.0
    for dx in (0, 1):
        wx = tx if dx else 1.0 - tx
        for dy in (0, 1):
            wy = ty if dy else 1.0 - ty
            for dz in (0, 1):
                wz = tz if dz else 1.0 - tz
                total += wx * wy * wz * lattice(ix + dx, iy + dy, iz + dz, seed)
    return total


# Clamps a number to 0 to 1.
def unit(value):
    return 0.0 if value < 0.0 else 1.0 if value > 1.0 else value


# Returns the dirt at height z: full at the ground, fading out at ground plus height, scaled by amount and varied by
# the noise n (0 to 1).
def dirt(z, ground, height, amount, n):
    if height <= 0.0:
        return 0.0
    t = (z - ground) / height
    if t >= 1.0:
        return 0.0
    t = max(t, 0.0)
    return unit(amount * (1.0 - t) ** 1.5 * (0.75 + 0.5 * n))


# Returns the streak at u across an opening (0 at its middle) and v below its bottom (0 there, negative further
# down): full at the bottom edge, fading out at length below it, scaled by amount and varied by the noise n.
def streak(u, v, half_width, length, amount, n):
    if length <= 0.0 or abs(u) > half_width + 1e-6 or v > 1e-6 or v < -length - 1e-6:
        return 0.0
    fall = 1.0 + max(v, -length) / length
    return unit(amount * fall * (0.35 + 0.65 * n))


# Returns the edge wear at a point on an outside corner, scaled by amount and varied by the noise n.
def wear(amount, n):
    return unit(amount * (0.4 + 0.6 * n))


# Returns the places along an opening's width where streak cut lines go: both edges and evenly between them, at
# most STREAK_SPACING apart.
def streak_cuts(half_width, spacing=STREAK_SPACING):
    if half_width <= 0.0:
        return []
    pieces = max(1, int(math.ceil(2.0 * half_width / spacing - 1e-9)))
    return [-half_width + 2.0 * half_width * i / pieces for i in range(pieces + 1)]


# Returns the length of the streaks under an opening whose bottom is at bottom, never below the ground.
def streak_length(bottom, ground):
    return max(0.0, min(STREAK_LENGTH, bottom - ground))


# Returns the openings of the job floors that get streaks, each as a dict with the centre, tangent and right
# directions, half width, half thickness and the height of its bottom: windows and plain openings with a sill,
# never doors.
def streak_openings(floors):
    found = []
    for floor in floors:
        level = float(floor.get("elevation", 0.0))
        for opening in floor.get("openings", []):
            if opening.get("type") == "door" or opening.get("ruined"):
                continue
            sill = float(opening.get("sill", 0.0))
            if sill <= 0.0:
                continue
            found.append({
                "centre": (float(opening["centre"][0]), float(opening["centre"][1])),
                "tangent": (float(opening["tangent"][0]), float(opening["tangent"][1])),
                "right": (float(opening["right"][0]), float(opening["right"][1])),
                "half_width": float(opening["width"]) / 2.0,
                "half_thickness": float(opening.get("thickness", 0.2)) / 2.0,
                "bottom": level + sill,
            })
    return found


# Returns the streak at a point (x, y, z) from every opening, the strongest one.
def streak_at(point, openings, ground, amount, n):
    best = 0.0
    x, y, z = point
    for opening in openings:
        dx, dy = x - opening["centre"][0], y - opening["centre"][1]
        across = dx * opening["right"][0] + dy * opening["right"][1]
        if abs(across) > opening["half_thickness"] + 0.05:
            continue
        u = dx * opening["tangent"][0] + dy * opening["tangent"][1]
        length = streak_length(opening["bottom"], ground)
        best = max(best, streak(u, z - opening["bottom"], opening["half_width"], length, amount, n))
    return best


# Returns the level of the ground: the elevation of the plan's ground floor, or of the first floor when the plan
# names none.
def ground_level(floors, ground_floor=None):
    if not floors:
        return 0.0
    for floor in floors:
        if ground_floor is not None and floor.get("id") == ground_floor:
            return float(floor.get("elevation", 0.0))
    return float(floors[0].get("elevation", 0.0))


# Returns the colour of one face corner as (red, green, blue, alpha) from 0 to 1. vertical says the face is a wall,
# on_corner that the corner lies on an outside corner edge of the face.
def corner_colour(point, vertical, on_corner, weathering, openings, ground):
    amount = float(weathering["amount"])
    seed = int(weathering.get("seed", 1))
    x, y, z = point
    red = green = blue = 0.0
    if vertical:
        red = dirt(z, ground, float(weathering["dirt_height"]), amount, noise(x, y, z, seed))
        if weathering.get("streaks", True):
            green = streak_at(point, openings, ground, amount, noise(x * 4.0, y * 4.0, z * 0.5, seed + 1))
    if on_corner and weathering.get("edge_wear", True):
        blue = wear(amount, noise(x, y, z, seed + 2, NOISE_CELL * 0.5))
    return (red, green, blue, 1.0)
