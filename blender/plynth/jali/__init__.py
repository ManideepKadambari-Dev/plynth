import math
from collections import namedtuple

# What each jali pattern module registers: a function holes(box, cell) that returns the openings of the screen as
# polygons of (u, v) points, anticlockwise. box is (u0, u1, v0, v1), the space the pattern may use, and cell is the
# size in metres of one repeat of the pattern. A hole that does not fit wholly inside the panel is dropped by the
# fill, so a pattern need not clip itself.
# The pattern "image" is the exception: it sets needs_image and its function is holes(box, mask), where mask is a
# MaskImage (jali/image.py) read from the user's picture.
JaliPattern = namedtuple("JaliPattern", "name holes needs_image", defaults=(False,))

# The size in metres of one repeat of a registry pattern.
CELL = 0.16


# Returns the points of a regular polygon with count corners about (cu, cv), the first corner at angle start.
def regular(cu, cv, radius, count, start=0.0):
    return [(cu + radius * math.cos(start + 2.0 * math.pi * i / count),
             cv + radius * math.sin(start + 2.0 * math.pi * i / count)) for i in range(count)]


# Returns how many repeats of size cell fit between a and b and the size of one repeat that fills it evenly.
def repeats(a, b, cell):
    count = max(1, int(round((b - a) / cell)))
    return count, (b - a) / count
