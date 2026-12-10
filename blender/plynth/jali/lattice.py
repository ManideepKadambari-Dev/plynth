from . import JaliPattern, repeats
from ..registry import JALI_PATTERNS

BAR = 0.34


# Square openings in rows and columns, like a trellis. Bars take BAR of each repeat.
def holes(box, cell):
    u0, u1, v0, v1 = box
    nu, pu = repeats(u0, u1, cell)
    nv, pv = repeats(v0, v1, cell)
    half_u = pu * (1.0 - BAR) / 2.0
    half_v = pv * (1.0 - BAR) / 2.0
    found = []
    for i in range(nu):
        for j in range(nv):
            cu = u0 + (i + 0.5) * pu
            cv = v0 + (j + 0.5) * pv
            found.append([(cu - half_u, cv - half_v), (cu + half_u, cv - half_v), (cu + half_u, cv + half_v),
                          (cu - half_u, cv + half_v)])
    return found


JALI_PATTERNS.register("lattice", JaliPattern("Lattice", holes))
