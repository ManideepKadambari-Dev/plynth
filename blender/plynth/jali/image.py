from collections import namedtuple

import numpy as np

from . import JaliPattern
from ..registry import JALI_PATTERNS

# The cells across the longer side of the picture after it is made smaller, and the lightness at and above which
# a pixel is cut out.
MOST_CELLS = 96
THRESHOLD = 0.5

# A picture as a grid of cut out cells: cut[row][column] is true where the screen is open, row 0 the bottom row.
MaskImage = namedtuple("MaskImage", "cut")


# Returns the mask of a loaded Blender image: a pixel is cut out where it is opaque and light, so white shapes on
# black or on a transparent ground are the openings. The picture is made smaller to at most MOST_CELLS cells
# across, by the average of each block.
def mask_of(image):
    width, height = image.size
    if width < 2 or height < 2:
        raise ValueError("the picture is too small")
    pixels = np.empty(width * height * 4, dtype=np.float32)
    image.pixels.foreach_get(pixels)
    pixels = pixels.reshape(height, width, 4)
    light = (pixels[:, :, 0] * 0.2126 + pixels[:, :, 1] * 0.7152 + pixels[:, :, 2] * 0.0722) * pixels[:, :, 3]
    step = max(1, int(np.ceil(max(width, height) / float(MOST_CELLS))))
    rows = height // step
    columns = width // step
    if rows < 2 or columns < 2:
        raise ValueError("the picture is too small")
    blocks = light[:rows * step, :columns * step].reshape(rows, step, columns, step).mean(axis=(1, 3))
    return MaskImage(blocks >= THRESHOLD)


# Returns the closed outlines round the cut out areas of a mask, as lists of (x, y) points in cell units with the
# mask's lower left corner at (0, 0). The outlines of the cut out areas run clockwise and the outlines of
# islands inside them run anticlockwise. Corners are cut across, as marching squares does.
def outlines(cut):
    rows, columns = cut.shape
    grid = np.zeros((rows + 2, columns + 2), dtype=bool)
    grid[1:-1, 1:-1] = cut
    segments = {}
    for r in range(rows + 1):
        for c in range(columns + 1):
            bl, br = grid[r, c], grid[r, c + 1]
            tl, tr = grid[r + 1, c], grid[r + 1, c + 1]
            index = int(bl) | (int(br) << 1) | (int(tr) << 2) | (int(tl) << 3)
            if index in (0, 15):
                continue
            bottom, right, top, left = (c + 0.5, r), (c + 1.0, r + 0.5), (c + 0.5, r + 1.0), (c, r + 0.5)
            table = {1: [(left, bottom)], 2: [(bottom, right)], 3: [(left, right)], 4: [(right, top)],
                     6: [(bottom, top)], 7: [(left, top)], 8: [(top, left)], 9: [(top, bottom)],
                     11: [(top, right)], 12: [(right, left)], 13: [(right, bottom)], 14: [(bottom, left)]}
            if index == 5:
                pairs = [(left, top), (right, bottom)]
            elif index == 10:
                pairs = [(bottom, left), (top, right)]
            else:
                pairs = table[index]
            for a, b in pairs:
                segments.setdefault(a, []).append(b)
    loops = []
    while segments:
        start = next(iter(segments))
        loop = [start]
        here = start
        while True:
            targets = segments.get(here)
            if not targets:
                break
            nxt = targets.pop()
            if not targets:
                del segments[here]
            if nxt == start:
                break
            loop.append(nxt)
            here = nxt
        if len(loop) >= 3:
            loops.append([(x - 1.0, y - 1.0) for x, y in loop])
    return loops


# Returns the openings of a mask fitted into the box, the whole picture kept in proportion and centred, as polygons
# anticlockwise. Islands left inside an opening are not kept: they would hang loose.
def holes(box, mask):
    u0, u1, v0, v1 = box
    rows, columns = mask.cut.shape
    scale = min((u1 - u0) / columns, (v1 - v0) / rows)
    left = (u0 + u1) / 2.0 - columns * scale / 2.0
    bottom = (v0 + v1) / 2.0 - rows * scale / 2.0
    found = []
    for loop in outlines(mask.cut):
        area = sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(loop, loop[1:] + loop[:1])) / 2.0
        if area >= 0.0:
            continue
        found.append([(left + x * scale, bottom + y * scale) for x, y in reversed(loop)])
    return found


JALI_PATTERNS.register("image", JaliPattern("Image", holes, True))
