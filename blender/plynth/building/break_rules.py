"""The rules that turn a ruin's wall break into an opening the cut step takes. Plain Python, no Blender."""

CUT_MARGIN = 0.05


# Returns the flat ring of a break: its outline from the job, or the right ring laid along the wall when the job has
# none.
def break_flat(wall_break):
    outline = wall_break.get("outline")
    if outline and len(outline) == len(wall_break["right"]):
        return [(float(p[0]), float(p[1])) for p in outline]
    right = wall_break["right"]
    left = wall_break["left"]
    across = (left[0][0] - right[0][0], left[0][1] - right[0][1])
    length = (across[0] ** 2 + across[1] ** 2) ** 0.5 or 1.0
    tangent = (across[1] / length, -across[0] / length)
    start = right[0]
    return [((p[0] - start[0]) * tangent[0] + (p[1] - start[1]) * tangent[1], float(p[2])) for p in right]


# Returns the wall thickness of a break: from the job, or from how far apart its two rings are.
def break_thickness(wall_break):
    thickness = wall_break.get("thickness")
    if thickness:
        return float(thickness)
    right = wall_break["right"][0]
    left = wall_break["left"][0]
    apart = ((left[0] - right[0]) ** 2 + (left[1] - right[1]) ** 2) ** 0.5
    return max(apart - 2.0 * CUT_MARGIN, 0.0)


# Returns a break as an opening for the cut step: the wall's id stands as its id, so a problem names the wall, and
# reveal is the slot its cut faces take.
def break_opening(wall_break, reveal):
    right = wall_break["right"]
    left = wall_break["left"]
    flat = break_flat(wall_break)
    return {
        "id": wall_break["wall"],
        "wall": wall_break["wall"],
        "cutter": {"right": right, "left": left},
        "flat": flat,
        "outline": flat,
        "thickness": break_thickness(wall_break),
        "centre": [(right[0][0] + left[0][0]) / 2.0, (right[0][1] + left[0][1]) / 2.0],
        "tangent": [1.0, 0.0],
        "threshold": [],
        "slots": {"reveal": reveal},
    }


# Returns the slot the cut faces of a break on a wall take: the one most of the wall's outside faces show, else the
# one most of its faces show, else fallback. faces lists (wall index, room index, side code, slot) for every face.
def break_slot(faces, wall_index, skip_sides, fallback):
    outside = {}
    any_side = {}
    for wall, room, side, slot in faces:
        if wall != wall_index or side in skip_sides or not slot:
            continue
        any_side[slot] = any_side.get(slot, 0) + 1
        if room < 0:
            outside[slot] = outside.get(slot, 0) + 1
    for counts in (outside, any_side):
        if counts:
            return sorted(counts.items(), key=lambda item: (-item[1], item[0]))[0][0]
    return fallback
