import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "samples", "tools")))
from make_sample_plans import Canvas, door, door_marks, whole  # noqa: E402

PPM = 100
W, H = 1000, 700


# Draws a straight wall as a filled bar between two centre points, leaving the given gaps open. Both ends
# reach half the thickness past the centre point so corners and junctions fill.
def wall(c, x0, y0, x1, y1, t, gaps=()):
    h = t // 2
    if y0 == y1:
        a0, a1 = min(x0, x1), max(x0, x1)
        pieces, at = [], a0 - h
        for g0, g1 in sorted(gaps):
            pieces.append((at, g0))
            at = g1
        pieces.append((at, a1 + h))
        for p0, p1 in pieces:
            c.rect(p0, y0 - h, p1, y0 - h + t, 0)
    else:
        a0, a1 = min(y0, y1), max(y0, y1)
        pieces, at = [], a0 - h
        for g0, g1 in sorted(gaps):
            pieces.append((at, g0))
            at = g1
        pieces.append((at, a1 + h))
        for p0, p1 in pieces:
            c.rect(x0 - h, p0, x0 - h + t, p1, 0)


# Draws a thin line between two points.
def line(c, x0, y0, x1, y1, width=2):
    c.segment(x0, y0, x1, y1, width)


# Window symbol: thin lines across a gap on a horizontal or vertical wall, at the given cross offsets.
def window(c, horizontal, centre, g0, g1, offsets):
    for o in offsets:
        if horizontal:
            line(c, g0, centre + o, g1, centre + o)
        else:
            line(c, centre + o, g0, centre + o, g1)


# Sliding door symbol: two thin panels on different sides of the wall centre, overlapping in the middle.
def sliding(c, horizontal, centre, g0, g1, overlap, offset=5):
    mid = (g0 + g1) / 2.0
    a_end, b_start = mid + overlap / 2.0, mid - overlap / 2.0
    for start, end, o in ((g0, a_end, -offset), (b_start, g1, offset)):
        if horizontal:
            c.rect(int(start), int(centre + o - 1), int(end), int(centre + o + 2), 0)
        else:
            c.rect(int(centre + o - 1), int(start), int(centre + o + 2), int(end), 0)


# A door with a leaf line and swing arc. hinge is the hinge point on the centre line, d the direction toward
# the gap, n the direction the open leaf points. leaf and arc turn the two parts off.
def door_symbol(c, hinge, d, n, w, leaf=True, arc=True):
    hx, hy = hinge
    if leaf:
        ex, ey = hx + n[0] * w, hy + n[1] * w
        if n[0] == 0:
            c.rect(hx - 1, int(min(hy, ey)), hx + 2, int(max(hy, ey)), 0)
        else:
            c.rect(int(min(hx, ex)), hy - 1, int(max(hx, ex)), hy + 2, 0)
    if arc:
        base = math.atan2(n[1], n[0])
        other = math.atan2(d[1], d[0])
        diff = (other - base + math.pi) % (2 * math.pi) - math.pi
        c.arc(hx, hy, w, base, base + diff, 2)


# The expected record of a door.
def door_record(hinge, d, n, w):
    centre = (hinge[0] + d[0] * w / 2.0, hinge[1] + d[1] * w / 2.0)
    rec = {"type": "door", "x": whole(centre[0]), "y": whole(centre[1]), "width": w}
    rec.update(door_marks(hinge, d, n, w))
    return rec


# The expected record of an opening with no hinge.
def opening_record(kind, horizontal, centre, g0, g1, fill=None):
    mid = (g0 + g1) / 2.0
    rec = {"type": kind, "x": whole(mid if horizontal else centre), "y": whole(centre if horizontal else mid),
           "width": g1 - g0}
    if fill:
        rec["fill"] = fill
    return rec


def wall_record(a, b, t):
    return {"from": list(a), "to": list(b), "thickness": t}


# Keeps only the outline of everything drawn, two pixels wide, like a plan whose walls are two thin lines.
def outline_only(c):
    w, h = c.w, c.h
    src = bytes(c.pix)
    dark = [1 if v < 128 else 0 for v in src]
    # separable minimum over a 5 by 5 box
    horiz = [0] * (w * h)
    for y in range(h):
        row = dark[y * w:(y + 1) * w]
        for x in range(2, w - 2):
            horiz[y * w + x] = 1 if all(row[x - 2:x + 3]) else 0
    inner = [0] * (w * h)
    for x in range(w):
        for y in range(2, h - 2):
            ok = 1
            for k in range(-2, 3):
                if not horiz[(y + k) * w + x]:
                    ok = 0
                    break
            inner[y * w + x] = ok
    for i in range(w * h):
        c.pix[i] = 0 if dark[i] and not inner[i] else 255


# Room with a partition drawn from solid bars: walls of thickness t and a partition of thickness p.
def room(c, t, p):
    wall(c, 150, 150, 450, 150, t)
    wall(c, 450, 150, 750, 150, t)
    wall(c, 150, 550, 450, 550, t)
    wall(c, 450, 550, 750, 550, t)
    wall(c, 150, 150, 150, 550, t)
    wall(c, 750, 150, 750, 550, t)
    wall(c, 450, 150, 450, 550, p)


def room_walls(t, p):
    return [
        wall_record((150, 150), (450, 150), t), wall_record((450, 150), (750, 150), t),
        wall_record((150, 550), (450, 550), t), wall_record((450, 550), (750, 550), t),
        wall_record((150, 150), (150, 550), t), wall_record((750, 150), (750, 550), t),
        wall_record((450, 150), (450, 550), p),
    ]


def case_thick():
    c = Canvas(W, H)
    room(c, 30, 45)
    return c, room_walls(30, 45), []


def case_outlines():
    c = Canvas(W, H)
    room(c, 20, 20)
    outline_only(c)
    return c, room_walls(20, 20), []


def case_doors():
    c = Canvas(W, H)
    walls, openings = [], []
    t = 20
    rows = [
        # y, hinge x, direction toward the gap, open leaf direction, leaf, arc
        (120, 300, (1, 0), (0, 1), True, True),
        (270, 390, (-1, 0), (0, -1), True, True),
        (420, 300, (1, 0), (0, 1), True, False),
        (570, 390, (-1, 0), (0, 1), False, True),
    ]
    for y, hx, d, n, leaf, arc in rows:
        g0, g1 = (hx, hx + 90) if d[0] > 0 else (hx - 90, hx)
        wall(c, 50, y, 700, y, t, [(g0, g1)])
        door_symbol(c, (hx, y), d, n, 90, leaf, arc)
        walls.append(wall_record((50, y), (700, y), t))
        openings.append(door_record((hx, y), d, n, 90))
    wall(c, 850, 50, 850, 650, t, [(300, 390)])
    door_symbol(c, (850, 300), (0, 1), (-1, 0), 90)
    walls.append(wall_record((850, 50), (850, 650), t))
    openings.append(door_record((850, 300), (0, 1), (-1, 0), 90))
    return c, walls, openings


def case_windows():
    c = Canvas(W, H)
    walls, openings = [], []
    wall(c, 50, 120, 700, 120, 20, [(300, 420)])
    window(c, True, 120, 300, 420, (-6, 6))
    walls.append(wall_record((50, 120), (700, 120), 20))
    openings.append(opening_record("window", True, 120, 300, 420))
    wall(c, 50, 270, 700, 270, 30, [(250, 400)])
    window(c, True, 270, 250, 400, (-11, 0, 11))
    walls.append(wall_record((50, 270), (700, 270), 30))
    openings.append(opening_record("window", True, 270, 250, 400))
    wall(c, 50, 420, 700, 420, 20, [(300, 450)])
    walls.append(wall_record((50, 420), (700, 420), 20))
    openings.append(opening_record("plain", True, 420, 300, 450))
    wall(c, 850, 50, 850, 650, 20, [(200, 330)])
    window(c, False, 850, 200, 330, (-6, 6))
    walls.append(wall_record((850, 50), (850, 650), 20))
    openings.append(opening_record("window", False, 850, 200, 330))
    return c, walls, openings


def case_sliding():
    c = Canvas(W, H)
    walls, openings = [], []
    wall(c, 50, 120, 700, 120, 20, [(250, 450)])
    sliding(c, True, 120, 250, 450, 40)
    walls.append(wall_record((50, 120), (700, 120), 20))
    openings.append(opening_record("door", True, 120, 250, 450, "sliding_door"))
    wall(c, 50, 320, 700, 320, 30, [(200, 440)])
    sliding(c, True, 320, 200, 440, 60, 7)
    walls.append(wall_record((50, 320), (700, 320), 30))
    openings.append(opening_record("door", True, 320, 200, 440, "sliding_door"))
    wall(c, 850, 50, 850, 650, 20, [(250, 450)])
    sliding(c, False, 850, 250, 450, 40)
    walls.append(wall_record((850, 50), (850, 650), 20))
    openings.append(opening_record("door", False, 850, 250, 450, "sliding_door"))
    wall(c, 50, 520, 700, 520, 20, [(300, 440)])
    walls.append(wall_record((50, 520), (700, 520), 20))
    openings.append(opening_record("plain", True, 520, 300, 440))
    return c, walls, openings


def case_mixed():
    c = Canvas(W, H)
    walls, openings = [], []
    o, p = 30, 12
    # outer walls
    wall(c, 100, 100, 500, 100, o, [(190, 310)])
    wall(c, 500, 100, 900, 100, o)
    wall(c, 100, 600, 500, 600, o, [(180, 300)])
    wall(c, 500, 600, 900, 600, o, [(640, 840)])
    wall(c, 100, 100, 100, 600, o, [(330, 450)])
    wall(c, 900, 100, 900, 350, o)
    wall(c, 900, 350, 900, 600, o)
    # partitions
    wall(c, 500, 100, 500, 350, p, [(180, 270)])
    wall(c, 500, 350, 500, 600, p)
    wall(c, 500, 350, 900, 350, p, [(650, 740)])
    window(c, True, 100, 190, 310, (-8, 8))
    window(c, True, 600, 180, 300, (-8, 8))
    sliding(c, True, 600, 640, 840, 40, 6)
    door_symbol(c, (500, 180), (0, 1), (1, 0), 90)
    door_symbol(c, (740, 350), (-1, 0), (0, -1), 90)
    walls += [
        wall_record((100, 100), (500, 100), o), wall_record((500, 100), (900, 100), o),
        wall_record((100, 600), (500, 600), o), wall_record((500, 600), (900, 600), o),
        wall_record((100, 100), (100, 600), o), wall_record((900, 100), (900, 350), o),
        wall_record((900, 350), (900, 600), o),
        wall_record((500, 100), (500, 350), p), wall_record((500, 350), (500, 600), p),
        wall_record((500, 350), (900, 350), p),
    ]
    openings += [
        opening_record("window", True, 100, 190, 310), opening_record("window", True, 600, 180, 300),
        opening_record("door", True, 600, 640, 840, "sliding_door"),
        opening_record("plain", False, 100, 330, 450),
        door_record((500, 180), (0, 1), (1, 0), 90), door_record((740, 350), (-1, 0), (0, -1), 90),
    ]
    return c, walls, openings


CASES = {
    "thick-walls": case_thick,
    "outline-walls": case_outlines,
    "doors": case_doors,
    "windows": case_windows,
    "sliding-doors": case_sliding,
    "mixed": case_mixed,
}


def expected_json(name, walls, openings):
    d = {
        "format": "plynth-detection-set",
        "version": 1,
        "image": name + ".png",
        "pixels_per_metre": PPM,
        "walls": walls,
        "rooms": [],
        "openings": openings,
    }
    return json.dumps(d, indent=1) + "\n"


def main():
    out = os.path.normpath(os.path.join(HERE, "..", "data", "detection"))
    os.makedirs(out, exist_ok=True)
    for name, build in CASES.items():
        c, walls, openings = build()
        with open(os.path.join(out, name + ".png"), "wb") as f:
            f.write(c.png_bytes())
        with open(os.path.join(out, name + ".expected.json"), "w", newline="\n") as f:
            f.write(expected_json(name, walls, openings))
        print("wrote", name)


if __name__ == "__main__":
    sys.exit(main())
