# Plain number work of the surface bake, with nothing from Blender but numpy.
import numpy as np


# Grows the covered pixels of an image outwards by up to steps pixels, each new pixel taking the colour of a covered
# neighbour, so the gaps between the islands of a map do not show as seams. rgb is (height, width, channels), mask
# is (height, width) of booleans. Returns the new image and mask.
def dilate(rgb, mask, steps):
    rgb = np.array(rgb, copy=True)
    mask = np.array(mask, dtype=bool, copy=True)
    height, width = mask.shape
    for _ in range(int(steps)):
        if mask.all() or not mask.any():
            break
        out = rgb.copy()
        grown = mask.copy()
        padded_mask = np.pad(mask, 1)
        padded_rgb = np.pad(rgb, ((1, 1), (1, 1), (0, 0)))
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if dy == 0 and dx == 0:
                    continue
                near = padded_mask[1 + dy:1 + dy + height, 1 + dx:1 + dx + width]
                take = near & ~grown
                out[take] = padded_rgb[1 + dy:1 + dy + height, 1 + dx:1 + dx + width][take]
                grown |= take
        rgb, mask = out, grown
    return rgb, mask


# Gives the pixels still not covered after dilating one flat value: the given neutral one, or the average of the
# covered pixels.
def fill_rest(rgb, mask, neutral=None):
    out = np.array(rgb, copy=True)
    if mask.all():
        return out
    if neutral is None:
        neutral = out[mask].mean(axis=0) if mask.any() else np.zeros(out.shape[2])
    out[~mask] = neutral
    return out


# Returns the scale and shift that bring UV points into the unit square with the margin kept at its edges, or
# None when they already lie inside. uv is (count, 2).
def fit_into_square(uv, margin):
    low = uv.min(axis=0)
    high = uv.max(axis=0)
    if (low >= -1e-4).all() and (high <= 1.0 + 1e-4).all():
        return None
    span = float((high - low).max())
    if span <= 0.0:
        return None
    scale = min(1.0, (1.0 - 2.0 * margin) / span)
    return scale, margin - low * scale


# Returns the generated coordinates (0 to 1 across the bounding box) of points, given the corners of the box.
def generated_coordinates(points, low, high):
    size = np.maximum((np.asarray(high) - np.asarray(low)), 1e-5)
    return (np.asarray(points) - np.asarray(low)) / size


# Returns the index of every loop of the faces in faces: starts and totals say where each face's loops are.
def loops_of(starts, totals, faces):
    counts = totals[faces]
    first = starts[faces] - (np.cumsum(counts) - counts)
    return np.arange(int(counts.sum())) + np.repeat(first, counts)
