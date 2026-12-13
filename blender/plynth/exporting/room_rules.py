# The rules of the room switch: which room a window lights and how rooms are switched on. Plain Python with no
# Blender, so the export and its tests share them.

# The openings file lists the building's rooms in index order under "rooms": a window's room index is its place in the
# list plus 1, 0 for a window that opens into no room. The engine finds the index of a light's room by its Room: tag.
# The UV map of the building's glass mesh that holds each pane's room index in U (0 for none). It comes after the leaf
# marks, so the engine finds it as the third map (index ROOM_UV_INDEX).
ROOM_UV = "Plynth_Room"
ROOM_UV_INDEX = 2
# How far behind a window's glass, in metres, the room it lights is looked for, and how high above a room's floor a
# window may stand and still be in that room.
INSIDE_STEP = 0.35
STOREY_REACH = 4.0
# The most rooms a building can switch by: four custom data floats of 24 bits each.
MAX_ROOMS = 96
BITS_PER_FLOAT = 24


# Says whether a point (x, y) lies inside a closed outline of (x, y) points, by the even-odd rule.
def inside(point, outline):
    x, y = point
    found = False
    count = len(outline)
    for i in range(count):
        x1, y1 = outline[i][0], outline[i][1]
        x2, y2 = outline[(i + 1) % count][0], outline[(i + 1) % count][1]
        if (y1 > y) != (y2 > y):
            cross = x1 + (y - y1) * (x2 - x1) / (y2 - y1)
            if x < cross:
                found = not found
    return found


# Returns the room ids in index order: sorted, each once, at most MAX_ROOMS.
def room_order(ids):
    return sorted(set(str(i) for i in ids if i))[:MAX_ROOMS]


# Returns the room index (1 and up, 0 for none) of a window: the room whose floor lies under a point INSIDE_STEP
# behind the window's middle, going against its outward normal, the highest such floor up to STOREY_REACH below it.
# When that point finds no room (a pane turned open, or a normal that points along the wall), the window's middle
# itself and then points INSIDE_STEP and twice that around it in eight directions are tried in turn, so the building's
# glass and the far version, whose panes may stand differently, find the same room for one window. rooms is a list of
# {"id", "z", "outlines"}; order is room_order of the ids.
def room_index(rooms, order, centre, normal):
    length = (normal[0] ** 2 + normal[1] ** 2) ** 0.5
    points = []
    if length > 0.0:
        points.append((centre[0] - normal[0] / length * INSIDE_STEP, centre[1] - normal[1] / length * INSIDE_STEP))
    points.append((centre[0], centre[1]))
    for reach in (INSIDE_STEP, 2.0 * INSIDE_STEP):
        for dx, dy in ((1, 0), (0, 1), (-1, 0), (0, -1), (1, 1), (-1, 1), (-1, -1), (1, -1)):
            scale = reach / (dx * dx + dy * dy) ** 0.5
            points.append((centre[0] + dx * scale, centre[1] + dy * scale))
    for point in points:
        found = room_at(rooms, point, centre[2])
        if found is not None and found in order:
            return order.index(found) + 1
    return 0


# Returns the id of the room whose floor lies under a point (x, y) at a height, the highest floor up to STOREY_REACH
# below it, or None.
def room_at(rooms, point, height):
    best, best_z = None, None
    for room in rooms:
        z = float(room["z"])
        if z > height + 0.01 or height - z > STOREY_REACH:
            continue
        if not any(inside(point, outline) for outline in room["outlines"]):
            continue
        if best_z is None or z > best_z:
            best, best_z = room["id"], z
    return best


# Returns the custom data floats that switch rooms on: for each room index from 1 that is on, bit (index - 1) % 24 of
# float (index - 1) // 24. Each float stays an exact whole number under 2 ** 24.
def room_bits(indices, floats=MAX_ROOMS // BITS_PER_FLOAT):
    values = [0.0] * floats
    for index in sorted(set(int(i) for i in indices if 0 < int(i) <= floats * BITS_PER_FLOAT)):
        values[(index - 1) // BITS_PER_FLOAT] += float(2 ** ((index - 1) % BITS_PER_FLOAT))
    return values
