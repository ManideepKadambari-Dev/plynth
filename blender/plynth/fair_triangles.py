"""Splits one flat face, given as its corner points in order, into triangles chosen so the thinnest triangle is as
fat as it can be. Plain Python only, so it runs and is tested without Blender.
"""
import math

# Faces with more corners than this are left to other methods: the search grows with the cube of the corners.
MAX_CORNERS = 48
# How near, relative to the face's size, a point must be to a line to count as on it.
ON_LINE = 1e-9


# The difference of two points.
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


# The cross product of two vectors.
def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


# The dot product of two vectors.
def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


# The face's points laid flat in its own plane, turning the same way as the face. None when the face has no area.
def _flat(points):
    normal = [0.0, 0.0, 0.0]
    count = len(points)
    for i in range(count):
        p, q = points[i], points[(i + 1) % count]
        normal[0] += (p[1] - q[1]) * (p[2] + q[2])
        normal[1] += (p[2] - q[2]) * (p[0] + q[0])
        normal[2] += (p[0] - q[0]) * (p[1] + q[1])
    size = math.sqrt(_dot(normal, normal))
    if size == 0.0:
        return None
    n = (normal[0] / size, normal[1] / size, normal[2] / size)
    helper = (1.0, 0.0, 0.0) if abs(n[0]) < 0.9 else (0.0, 1.0, 0.0)
    a = _cross(n, helper)
    a_size = math.sqrt(_dot(a, a))
    a = (a[0] / a_size, a[1] / a_size, a[2] / a_size)
    b = _cross(n, a)
    return [(_dot(p, a), _dot(p, b)) for p in points]


# Twice the signed area of a flat triangle, positive when it turns left.
def _turn(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


# How many times the longest edge of a triangle is longer than its height on that edge: infinite with no area.
def thinness(a, b, c):
    longest = max((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2, (c[0] - b[0]) ** 2 + (c[1] - b[1]) ** 2,
                  (a[0] - c[0]) ** 2 + (a[1] - c[1]) ** 2)
    twice_area = _turn(a, b, c)
    if twice_area <= 0.0:
        return math.inf
    return longest / twice_area


# Says whether segments p-q and r-s cross or touch, other than at a shared end.
def _meet(p, q, r, s, eps):
    d1, d2 = _turn(r, s, p), _turn(r, s, q)
    d3, d4 = _turn(p, q, r), _turn(p, q, s)
    if ((d1 > eps and d2 < -eps) or (d1 < -eps and d2 > eps)) and \
            ((d3 > eps and d4 < -eps) or (d3 < -eps and d4 > eps)):
        return True
    for a, b, c, d in ((r, s, p, d1), (r, s, q, d2), (p, q, r, d3), (p, q, s, d4)):
        if abs(d) <= eps and c != a and c != b and min(a[0], b[0]) - 1e-15 <= c[0] <= max(a[0], b[0]) + 1e-15 \
                and min(a[1], b[1]) - 1e-15 <= c[1] <= max(a[1], b[1]) + 1e-15:
            return True
    return False


# Says whether the line from corner i to corner j runs inside the face: it leaves i into the face, reaches j from
# inside and meets no edge of the face on the way.
def _inside(flat, i, j, eps):
    count = len(flat)
    for a, b in ((i, j), (j, i)):
        prev, here, nxt, there = flat[a - 1], flat[a], flat[(a + 1) % count], flat[b]
        if _turn(here, nxt, prev) >= 0.0:
            if not (_turn(here, there, prev) > eps and _turn(there, here, nxt) > eps):
                return False
        elif _turn(here, there, nxt) >= -eps and _turn(there, here, prev) >= -eps:
            return False
    p, q = flat[i], flat[j]
    for k in range(count):
        k1 = (k + 1) % count
        if k in (i, j) or k1 in (i, j):
            continue
        if _meet(p, q, flat[k], flat[k1], eps):
            return False
    return True


# Returns the triangles (index triples into points, turning as the face does) that split a flat face of points so
# its thinnest triangle is as fat as it can be, ties going to the smaller sum of thinness. None when the face has
# more than MAX_CORNERS corners, no area or no split without crossing edges.
def triangles(points):
    count = len(points)
    if count < 3 or count > MAX_CORNERS:
        return None
    if count == 3:
        return [(0, 1, 2)]
    flat = _flat(points)
    if flat is None:
        return None
    size = max(max(p[0] for p in flat) - min(p[0] for p in flat), max(p[1] for p in flat) - min(p[1] for p in flat))
    eps = ON_LINE * size * size
    if len(set(flat)) != count:
        return None
    usable = [[False] * count for _ in range(count)]
    for i in range(count):
        usable[i][(i + 1) % count] = usable[(i + 1) % count][i] = True
        for j in range(i + 2, count):
            if i == 0 and j == count - 1:
                continue
            usable[i][j] = usable[j][i] = _inside(flat, i, j, eps)
    best = {}
    choice = {}
    for gap in range(2, count):
        for i in range(0, count - gap):
            j = i + gap
            if not usable[i][j]:
                continue
            found = None
            for k in range(i + 1, j):
                if not usable[i][k] or not usable[k][j]:
                    continue
                left = best.get((i, k), (0.0, 0.0)) if k - i > 1 else (0.0, 0.0)
                right = best.get((k, j), (0.0, 0.0)) if j - k > 1 else (0.0, 0.0)
                if (k - i > 1 and (i, k) not in best) or (j - k > 1 and (k, j) not in best):
                    continue
                own = thinness(flat[i], flat[k], flat[j])
                cost = (max(left[0], right[0], own), left[1] + right[1] + min(own, 1e12))
                if found is None or cost < found:
                    found = cost
                    choice[(i, j)] = k
            if found is not None:
                best[(i, j)] = found
    if (0, count - 1) not in best or best[(0, count - 1)][0] == math.inf:
        return None
    out = []
    stack = [(0, count - 1)]
    while stack:
        i, j = stack.pop()
        if j - i < 2:
            continue
        k = choice[(i, j)]
        out.append((i, k, j))
        stack.append((i, k))
        stack.append((k, j))
    return out


# The worst thinness of the triangles of a face, measured in the face's plane.
def worst(points, tris):
    flat = _flat(points)
    if flat is None:
        return math.inf
    return max(thinness(flat[a], flat[b], flat[c]) for a, b, c in tris)
