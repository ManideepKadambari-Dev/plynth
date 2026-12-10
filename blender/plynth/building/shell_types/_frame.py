import math

# Helpers the shell types share: the ray from the centre to the outline, the curve of the outer surface cut at even
# steps of its length, and the offset of that curve for the inner surface.

TAU = 2.0 * math.pi
FINE = 2000


# Returns how far the outline is from the centre in the direction of an angle (radians, world). The outline must be
# star shaped round the centre, so there is one crossing; the farthest is taken when there are several.
def radius_at(recipe, theta):
    cx, cy = recipe["centre"]
    dx, dy = math.cos(theta), math.sin(theta)
    best = 0.0
    ring = recipe["outline"]
    for i, a in enumerate(ring):
        b = ring[(i + 1) % len(ring)]
        ex, ey = b[0] - a[0], b[1] - a[1]
        det = dx * ey - dy * ex
        if abs(det) < 1e-12:
            continue
        ax, ay = a[0] - cx, a[1] - cy
        t = (ax * ey - ay * ex) / det
        s = (ax * dy - ay * dx) / det
        if t > 1e-9 and -1e-9 <= s <= 1.0 + 1e-9:
            best = max(best, t)
    return best


# Returns the mean distance from the centre to the outline.
def mean_radius(recipe, samples=72):
    return sum(radius_at(recipe, TAU * k / samples) for k in range(samples)) / samples


# Returns the fractions t (1 at the foot, 0 at the top) of rings + 1 stations spread evenly along the length of the
# curve (t * radius, rise * profile(t)), foot first. The curve is read at FINE steps, closer together near the foot
# where a dome is steep.
def stations(profile, radius, rise, rings):
    ts = [math.sin(0.5 * math.pi * (1.0 - j / FINE)) for j in range(FINE + 1)]
    lengths = [0.0]
    for a, b in zip(ts, ts[1:]):
        lengths.append(lengths[-1] + math.hypot((a - b) * radius, (profile(a) - profile(b)) * rise))
    total = lengths[-1]
    out = []
    j = 0
    for i in range(rings + 1):
        want = total * i / rings
        while j < FINE and lengths[j + 1] < want:
            j += 1
        if j >= FINE:
            out.append(ts[FINE])
        else:
            span = lengths[j + 1] - lengths[j]
            f = 0.0 if span <= 0 else (want - lengths[j]) / span
            out.append(ts[j] + (ts[j + 1] - ts[j]) * f)
    out[0] = 1.0
    out[-1] = 0.0
    return out


# Returns the arc length from the foot to fraction t on the same curve, for the polar UVs: a function of t.
def length_table(profile, radius, rise):
    ts = [math.sin(0.5 * math.pi * (1.0 - j / FINE)) for j in range(FINE + 1)]
    lengths = [0.0]
    for a, b in zip(ts, ts[1:]):
        lengths.append(lengths[-1] + math.hypot((a - b) * radius, (profile(a) - profile(b)) * rise))

    def length(t):
        t = min(1.0, max(0.0, t))
        # ts runs from 1 down to 0, so search from the end
        lo, hi = 0, FINE
        while hi - lo > 1:
            mid = (lo + hi) // 2
            if ts[mid] >= t:
                lo = mid
            else:
                hi = mid
        span = ts[lo] - ts[hi]
        f = 0.0 if span <= 0 else (ts[lo] - t) / span
        return lengths[lo] + (lengths[hi] - lengths[lo]) * f
    return length


# Returns the inner curve of an outer curve: points (r, z) from the foot to the top, moved inward by d. The foot is
# put on the level z = 0 and the top on the axis r = 0.
def offset_curve(points, d):
    count = len(points)
    dirs = []
    normals = []
    for a, b in zip(points, points[1:]):
        dr, dz = b[0] - a[0], b[1] - a[1]
        length = math.hypot(dr, dz) or 1e-12
        dirs.append((dr / length, dz / length))
        normals.append((dz / length, -dr / length))
    inner = []
    for i in range(count):
        if i == 0:
            n, e = normals[0], dirs[0]
            s = d * n[1] / e[1] if abs(e[1]) > 1e-9 else 0.0
            inner.append((points[0][0] - d * n[0] + s * e[0], 0.0))
        elif i == count - 1:
            n, e = normals[-1], dirs[-1]
            s = d * n[0] / e[0] if abs(e[0]) > 1e-9 else 0.0
            inner.append((0.0, points[i][1] - d * n[1] + s * e[1]))
        else:
            na, nb = normals[i - 1], normals[i]
            mx, mz = na[0] + nb[0], na[1] + nb[1]
            length = math.hypot(mx, mz) or 1.0
            mx, mz = mx / length, mz / length
            scale = d / max(0.3, mx * na[0] + mz * na[1])
            inner.append((points[i][0] - mx * scale, points[i][1] - mz * scale))
    return inner
