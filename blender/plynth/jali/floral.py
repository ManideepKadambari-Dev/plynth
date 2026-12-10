import math

from . import JaliPattern, repeats
from ..registry import JALI_PATTERNS

PETALS = 6
POINTS = 72


# Returns one flower about (cu, cv): six rounded petals joined at the middle.
def flower(cu, cv, radius):
    points = []
    for i in range(POINTS):
        angle = 2.0 * math.pi * i / POINTS
        r = radius * (0.4 + 0.6 * abs(math.cos(PETALS / 2.0 * angle)) ** 0.8)
        points.append((cu + r * math.cos(angle), cv + r * math.sin(angle)))
    return points


# Flowers in rows, every other row shifted by half a flower.
def holes(box, cell):
    u0, u1, v0, v1 = box
    pitch = cell * 1.6
    nu, pu = repeats(u0, u1 - pitch / 2.0, pitch)
    nv, pv = repeats(v0, v1, pitch * 0.9)
    found = []
    for j in range(nv):
        for i in range(nu):
            cu = u0 + (i + 0.5) * pu + (pu / 2.0 if j % 2 else 0.0)
            found.append(flower(cu, v0 + (j + 0.5) * pv, min(pu, pv) * 0.45))
    return found


JALI_PATTERNS.register("floral", JaliPattern("Floral", holes))
