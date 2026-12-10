import math

from . import JaliPattern, repeats
from ..registry import JALI_PATTERNS


# Returns an eight pointed star about (cu, cv): corners alternate between the outer and the inner radius.
def star(cu, cv, outer, inner):
    points = []
    for i in range(16):
        radius = outer if i % 2 == 0 else inner
        angle = math.pi / 8.0 * i
        points.append((cu + radius * math.cos(angle), cv + radius * math.sin(angle)))
    return points


# Eight pointed stars on a square grid with a small diamond in each gap between four of them.
def holes(box, cell):
    u0, u1, v0, v1 = box
    nu, pu = repeats(u0, u1, cell * 1.5)
    nv, pv = repeats(v0, v1, cell * 1.5)
    size = min(pu, pv)
    found = []
    for i in range(nu):
        for j in range(nv):
            cu = u0 + (i + 0.5) * pu
            cv = v0 + (j + 0.5) * pv
            found.append(star(cu, cv, size * 0.43, size * 0.2))
    for i in range(1, nu):
        for j in range(1, nv):
            cu = u0 + i * pu
            cv = v0 + j * pv
            found.append([(cu, cv - size * 0.13), (cu + size * 0.13, cv), (cu, cv + size * 0.13), (cu - size * 0.13, cv)])
    return found


JALI_PATTERNS.register("star", JaliPattern("Star", holes))
