import math

from . import JaliPattern, regular
from ..registry import JALI_PATTERNS

FILL = 0.84


# Honeycomb: pointed topped hexagons, every other row shifted by half a hexagon, a thin wall between them.
def holes(box, cell):
    u0, u1, v0, v1 = box
    radius = cell * 0.62
    step_u = math.sqrt(3.0) * radius
    step_v = 1.5 * radius
    columns = max(1, int((u1 - u0 - step_u * 0.5) / step_u))
    rows = max(1, int((v1 - v0) / step_v))
    start_u = (u0 + u1) / 2.0 - (columns - 1) * step_u / 2.0 - step_u / 4.0
    start_v = (v0 + v1) / 2.0 - (rows - 1) * step_v / 2.0
    found = []
    for j in range(rows):
        for i in range(columns):
            cu = start_u + i * step_u + (step_u / 2.0 if j % 2 else 0.0)
            found.append(regular(cu, start_v + j * step_v, radius * FILL, 6, math.pi / 6.0))
    return found


JALI_PATTERNS.register("hexagonal", JaliPattern("Hexagonal", holes))
