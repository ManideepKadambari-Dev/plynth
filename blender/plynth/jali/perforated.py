import math

from . import JaliPattern, regular
from ..registry import JALI_PATTERNS


# Round holes in staggered rows, as in a perforated metal sheet.
def holes(box, cell):
    u0, u1, v0, v1 = box
    pitch = cell * 0.75
    radius = pitch * 0.31
    step_v = pitch * math.sqrt(3.0) / 2.0
    columns = max(1, int((u1 - u0 - pitch / 2.0) / pitch))
    rows = max(1, int((v1 - v0) / step_v))
    start_u = (u0 + u1) / 2.0 - (columns - 1) * pitch / 2.0 - pitch / 4.0
    start_v = (v0 + v1) / 2.0 - (rows - 1) * step_v / 2.0
    found = []
    for j in range(rows):
        for i in range(columns):
            cu = start_u + i * pitch + (pitch / 2.0 if j % 2 else 0.0)
            found.append(regular(cu, start_v + j * step_v, radius, 16))
    return found


JALI_PATTERNS.register("perforated", JaliPattern("Perforated", holes))
