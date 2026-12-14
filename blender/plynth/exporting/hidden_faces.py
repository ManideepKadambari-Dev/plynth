import math

import numpy as np

from . import Step, sanitize
from ..registry import EXPORT_STEPS

ORDER = 23
KINDS = ("walls", "slab", "floor", "ceiling", "roof", "stair")
SOLID_KINDS = ("walls", "slab", "stair")
# Faces that stay when a face of the other kind lies against them: a wall top under a slab and the slab's cover on it
# both stay, so the walls and the slab are each closed along the floor line and no gap opens between them in an
# engine (issue 287).
KEPT_AGAINST = {"slab": ("walls",), "walls": ("slab",)}
BEHIND = 0.001
INSET = 0.01
GRID = 0.25
MAX_SAMPLES = 2000
MAX_HOPS = 16
MAX_DISTANCE = 1000.0
OPPOSING = -0.5
EPSILON = 1e-6
SINK = 1e-5


# Holds the faces that may hide or be hidden, from every part: arrays with one row for each face.
class World:
    # Makes a world of the given arrays. normals (F,3) are unit normals, island (F,) the island each face is
    # in, solid (F,) says the face is in a closed solid of a kind that can contain a point, corners hold the
    # corner positions of every face one after the other (corners, with corner_count each), tris (T,3,3) are
    # triangles with the face each belongs to in tri_face, sorted by face, and where each face's triangles start
    # in tri_start with tri_count each. cast_tris are the same triangles each moved SINK metres into its own
    # solid, so two faces that lie on each other never tie when a ray looks for the nearest. part and polygon say
    # where a face came from.
    def __init__(self, **arrays):
        self.__dict__.update(arrays)

    # Returns how many faces the world has.
    def __len__(self):
        return len(self.island)


# Returns the unit normals of the polygons of a part, from the order of their corners (counter clockwise seen
# from outside), by Newell's method. starts and totals give where each polygon's corners are in loop_vertices.
def polygon_normals(vertices, loop_vertices, starts, totals):
    if not len(starts):
        return np.zeros((0, 3))
    corners = vertices[loop_vertices]
    following = np.roll(corners, -1, axis=0)
    following[starts + totals - 1] = corners[starts]
    normals = np.add.reduceat(np.cross(corners, following), starts, axis=0)
    lengths = np.linalg.norm(normals, axis=1)
    lengths[lengths < 1e-12] = 1.0
    return normals / lengths[:, None]


# Returns, for each polygon, the island it is in (polygons that share a vertex are one island, given as the
# number of the island) and whether the island is a closed surface (every edge of it shared by exactly two of
# its polygons).
def polygon_islands(loop_vertices, starts, totals, vertex_count):
    parent = list(range(vertex_count))

    def find(item):
        while parent[item] != item:
            parent[item] = parent[parent[item]]
            item = parent[item]
        return item

    members = loop_vertices.tolist()
    for start, total in zip(starts.tolist(), totals.tolist()):
        first = find(members[start])
        for position in range(start + 1, start + total):
            root = find(members[position])
            if root != first:
                parent[root] = first
    roots = [find(members[start]) for start in starts.tolist()]
    numbers = {}
    islands = np.array([numbers.setdefault(root, len(numbers)) for root in roots], dtype=np.int64)
    if not len(islands):
        return islands, np.zeros(0, dtype=bool)
    following = np.roll(loop_vertices, -1)
    following[starts + totals - 1] = loop_vertices[starts]
    low = np.minimum(loop_vertices, following)
    high = np.maximum(loop_vertices, following)
    pairs = np.stack([low, high], axis=1)
    _, inverse, counts = np.unique(pairs, axis=0, return_inverse=True, return_counts=True)
    loop_island = np.repeat(islands, totals)
    open_loops = counts[inverse.reshape(-1)] != 2
    closed = np.ones(len(numbers), dtype=bool)
    closed[np.unique(loop_island[open_loops])] = False
    return islands, closed[islands]


# Makes the world of the parts. Each part is a dictionary with: vertices (V,3) positions in the building's frame,
# loop_vertices, starts and totals (the corners of each polygon), tris (T,3) vertex numbers of the triangles with
# tri_poly (T,) the polygon of each, eligible (P,) true for a polygon that is opaque, and kind. Only the faces
# of a kind in KINDS that are eligible are in the world.
def build_world(parts):
    columns = {key: [] for key in ("normals", "island", "solid", "part", "polygon", "corners", "corner_count",
                                   "tris", "tri_face", "tri_count", "kind")}
    offset = 0
    face_total = 0
    for number, part in enumerate(parts):
        vertices = np.asarray(part["vertices"], dtype=np.float64)
        loop_vertices = np.asarray(part["loop_vertices"], dtype=np.int64)
        starts = np.asarray(part["starts"], dtype=np.int64)
        totals = np.asarray(part["totals"], dtype=np.int64)
        islands, closed = polygon_islands(loop_vertices, starts, totals, len(vertices))
        if part["kind"] not in KINDS or not len(starts):
            offset += int(islands.max()) + 1 if len(islands) else 0
            continue
        normals = polygon_normals(vertices, loop_vertices, starts, totals)
        tris = vertices[np.asarray(part["tris"], dtype=np.int64)].reshape(-1, 3, 3)
        tri_poly = np.asarray(part["tri_poly"], dtype=np.int64)
        eligible = np.asarray(part["eligible"], dtype=bool)
        chosen = np.flatnonzero(eligible)
        face_of_polygon = np.full(len(starts), -1, dtype=np.int64)
        face_of_polygon[chosen] = np.arange(len(chosen)) + face_total
        order = np.argsort(face_of_polygon[tri_poly], kind="stable")
        tri_face = face_of_polygon[tri_poly][order]
        keep = tri_face >= 0
        columns["tris"].append(tris[order][keep])
        columns["tri_face"].append(tri_face[keep])
        columns["tri_count"].append(np.bincount(tri_face[keep] - face_total, minlength=len(chosen)))
        columns["normals"].append(normals[chosen])
        columns["island"].append(islands[chosen] + offset)
        columns["solid"].append(closed[chosen] & (part["kind"] in SOLID_KINDS))
        columns["part"].append(np.full(len(chosen), number, dtype=np.int64))
        columns["kind"].append(np.full(len(chosen), part["kind"], dtype=object))
        columns["polygon"].append(chosen)
        corners = [vertices[loop_vertices[starts[i]:starts[i] + totals[i]]] for i in chosen]
        columns["corners"].extend(corners)
        columns["corner_count"].append(totals[chosen])
        offset += int(islands.max()) + 1
        face_total += len(chosen)

    def join(key, shape, dtype):
        found = columns[key]
        return np.concatenate(found) if found else np.zeros(shape, dtype=dtype)

    tri_count = join("tri_count", (0,), np.int64)
    corner_count = join("corner_count", (0,), np.int64)
    normals = join("normals", (0, 3), np.float64)
    tris = join("tris", (0, 3, 3), np.float64)
    tri_face = join("tri_face", (0,), np.int64)
    return World(normals=normals, island=join("island", (0,), np.int64),
                 solid=join("solid", (0,), bool), part=join("part", (0,), np.int64), kind=join("kind", (0,), object),
                 polygon=join("polygon", (0,), np.int64), tris=tris,
                 tri_face=tri_face, tri_count=tri_count, cast_tris=tris - normals[tri_face][:, None, :] * SINK,
                 tri_start=np.concatenate([[0], np.cumsum(tri_count)[:-1]]).astype(np.int64) if len(tri_count)
                 else tri_count, corners=columns["corners"], corner_count=corner_count)


# Says, for each point, whether it lies in one of the triangles (the points are taken to be in their plane).
def inside_triangles(points, tris):
    origin = tris[:, 0]
    first = tris[:, 1] - origin
    second = tris[:, 2] - origin
    d00 = np.einsum("mi,mi->m", first, first)
    d01 = np.einsum("mi,mi->m", first, second)
    d11 = np.einsum("mi,mi->m", second, second)
    denominator = d00 * d11 - d01 * d01
    usable = denominator > 1e-18
    denominator = np.where(usable, denominator, 1.0)
    offsets = points[:, None, :] - origin[None, :, :]
    d20 = np.einsum("nmi,mi->nm", offsets, first)
    d21 = np.einsum("nmi,mi->nm", offsets, second)
    v = (d11 * d20 - d01 * d21) / denominator
    w = (d00 * d21 - d01 * d20) / denominator
    inside = (v >= -1e-9) & (w >= -1e-9) & (1.0 - v - w >= -1e-9) & usable
    return inside.any(axis=1)


# Returns the first sample points of a face: its centre (a point in the face even when the face is not
# convex), and each corner moved INSET metres towards the middle of a triangle that holds it.
def first_samples(corners, tris):
    areas = 0.5 * np.linalg.norm(np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0]), axis=1)
    centroids = tris.mean(axis=1)
    total = areas.sum()
    if total <= 1e-14:
        return centroids[:1]
    centre = (centroids * areas[:, None]).sum(axis=0) / total
    if not inside_triangles(centre[None, :], tris)[0]:
        centre = centroids[int(np.argmax(areas))]
    points = [centre]
    for corner in corners:
        near = np.flatnonzero(np.linalg.norm(tris - corner, axis=2).min(axis=1) < 1e-7)
        index = int(near[0]) if len(near) else int(np.argmax(areas))
        direction = centroids[index] - corner
        length = float(np.linalg.norm(direction))
        points.append(corner + direction / length * min(INSET, length) if length > 1e-12 else corner)
    return np.array(points)


# Returns a grid of points over a face larger than the grid step, each cell at most the step wide (more steps
# when the face would need more than MAX_SAMPLES), keeping the points that lie in the face. Empty for a face
# no larger than one cell.
def grid_samples(corners, tris, normal):
    axis = np.cross(normal, [0.0, 0.0, 1.0])
    if np.linalg.norm(axis) < 1e-6:
        axis = np.array([1.0, 0.0, 0.0])
    axis = axis / np.linalg.norm(axis)
    other = np.cross(normal, axis)
    local = np.stack([(corners - corners[0]) @ axis, (corners - corners[0]) @ other], axis=1)
    low = local.min(axis=0)
    size = local.max(axis=0) - low
    if size.max() <= GRID:
        return np.zeros((0, 3))
    step = max(GRID, math.sqrt(size[0] * size[1] / MAX_SAMPLES))
    cells = np.maximum(np.ceil(size / step).astype(int), 1)
    across = low[0] + (np.arange(cells[0]) + 0.5) * size[0] / cells[0]
    up = low[1] + (np.arange(cells[1]) + 0.5) * size[1] / cells[1]
    mesh = np.stack(np.meshgrid(across, up), axis=-1).reshape(-1, 2)
    points = corners[0] + mesh[:, :1] * axis + mesh[:, 1:] * other
    return points[inside_triangles(points, tris)]


# Says whether the space just beyond a point of face number index is taken: a ray from BEHIND metres behind the
# point along the face's normal, going past its own island, first meets either the inside of a closed solid
# (the face is buried in it) or, within gap, an opaque face turned towards it (the faces touch). Touching does not
# count for the pairs in KEPT_AGAINST.
def point_covered(world, caster, index, point, gap):
    normal = world.normals[index]
    origin = point - normal * BEHIND
    travelled = 0.0
    for _ in range(MAX_HOPS):
        found = caster.cast(origin, normal, MAX_DISTANCE - travelled)
        if found is None:
            return False
        other, distance = found
        if world.island[other] == world.island[index]:
            step = distance + EPSILON
            origin = origin + normal * step
            travelled += step
            continue
        facing = float(np.dot(world.normals[other], normal))
        if facing > 0.0:
            return bool(world.solid[other])
        if world.kind[other] in KEPT_AGAINST.get(world.kind[index], ()):
            return False
        return travelled + distance <= BEHIND + gap and facing < OPPOSING
    return False


# Returns a true for each face of the world that nobody can see: every sample point of it (see
# first_samples and grid_samples) is covered. A face covered in part stays.
def find_hidden(world, caster, gap):
    hidden = np.zeros(len(world), dtype=bool)
    for index in range(len(world)):
        start = world.tri_start[index]
        tris = world.tris[start:start + world.tri_count[index]]
        if not len(tris):
            continue
        corners = world.corners[index]
        points = first_samples(corners, tris)
        if not all(point_covered(world, caster, index, point, gap) for point in points):
            continue
        extra = grid_samples(corners, tris, world.normals[index])
        hidden[index] = all(point_covered(world, caster, index, point, gap) for point in extra)
    return hidden


# Finds the nearest triangle a ray meets, taking every triangle by brute force. Used by tests that run without
# Blender; the export uses the BVH tree of Blender.
class BruteCaster:
    # Keeps the triangles (T,3,3) and the face each belongs to.
    def __init__(self, tris, tri_face):
        self.tris = tris
        self.tri_face = tri_face

    # Returns (face, distance) of the nearest hit within the distance, or None. A triangle is hit from either side.
    def cast(self, origin, direction, distance):
        if not len(self.tris):
            return None
        first = self.tris[:, 1] - self.tris[:, 0]
        second = self.tris[:, 2] - self.tris[:, 0]
        pvec = np.cross(direction, second)
        determinant = np.einsum("ti,ti->t", first, pvec)
        usable = np.abs(determinant) > 1e-12
        determinant = np.where(usable, determinant, 1.0)
        offset = origin - self.tris[:, 0]
        u = np.einsum("ti,ti->t", offset, pvec) / determinant
        qvec = np.cross(offset, first)
        v = (qvec @ direction) / determinant
        t = np.einsum("ti,ti->t", second, qvec) / determinant
        hit = usable & (u >= -1e-9) & (v >= -1e-9) & (u + v <= 1.0 + 1e-9) & (t > 1e-9) & (t <= distance)
        if not hit.any():
            return None
        nearest = int(np.argmin(np.where(hit, t, np.inf)))
        return int(self.tri_face[nearest]), float(t[nearest])


# Casts rays with Blender's BVH tree.
class BvhCaster:
    # Builds the tree of the world's triangles.
    def __init__(self, tris, tri_face):
        from mathutils import Vector
        from mathutils.bvhtree import BVHTree
        self.vector = Vector
        self.tri_face = tri_face
        points = tris.reshape(-1, 3)
        self.tree = BVHTree.FromPolygons(points.tolist(), [(3 * i, 3 * i + 1, 3 * i + 2) for i in range(len(tris))],
                                         all_triangles=True)

    # Returns (face, distance) of the nearest hit within the distance, or None.
    def cast(self, origin, direction, distance):
        location, _, index, hit = self.tree.ray_cast(self.vector(origin.tolist()), self.vector(direction.tolist()),
                                                     distance)
        if location is None:
            return None
        return int(self.tri_face[index]), float(hit)


# Says whether a material shows through: its slot is named in the job's list of translucent slots, or it is in a
# blended mode. Newer Blender keeps the mode in surface_render_method (dithered is the plain opaque one), and its
# old blend_method then reads "HASHED" for every opaque material, so the old property is used only without it.
def is_translucent(material, names):
    if material is None:
        return False
    if material.name in names or sanitize(material.name) in names:
        return True
    if hasattr(material, "surface_render_method"):
        return material.surface_render_method == "BLENDED"
    return getattr(material, "blend_method", None) in ("BLEND", "HASHED")


# Reads one mesh object into a part for build_world.
def read_part(obj, translucent_names):
    mesh = obj.data
    mesh.calc_loop_triangles()
    count = len(mesh.vertices)
    polygons = len(mesh.polygons)
    vertices = np.zeros(count * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", vertices)
    matrix = np.array(obj.matrix_world, dtype=np.float64)
    vertices = vertices.reshape(-1, 3) @ matrix[:3, :3].T + matrix[:3, 3]
    loop_vertices = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_vertices)
    starts = np.zeros(polygons, dtype=np.int64)
    totals = np.zeros(polygons, dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    mesh.polygons.foreach_get("loop_total", totals)
    indexes = np.zeros(polygons, dtype=np.int64)
    mesh.polygons.foreach_get("material_index", indexes)
    shows = [is_translucent(m, translucent_names) for m in mesh.materials]
    eligible = np.array([not (0 <= i < len(shows) and shows[i]) for i in indexes.tolist()], dtype=bool)
    triangles = len(mesh.loop_triangles)
    tris = np.zeros(triangles * 3, dtype=np.int64)
    tri_poly = np.zeros(triangles, dtype=np.int64)
    mesh.loop_triangles.foreach_get("vertices", tris)
    mesh.loop_triangles.foreach_get("polygon_index", tri_poly)
    return {"vertices": vertices, "loop_vertices": loop_vertices, "starts": starts, "totals": totals,
            "tris": tris.reshape(-1, 3), "tri_poly": tri_poly, "eligible": eligible, "kind": obj.get("plynth_kind")}


# Returns how many triangles the given polygons of an object make: each has its corners less two.
def triangles_of(obj, polygons):
    return sum(len(obj.data.polygons[i].vertices) - 2 for i in polygons)


# Takes the polygons out of an object's mesh. Returns how many went.
def remove_polygons(obj, polygons):
    import bmesh
    mesh = obj.data
    holder = bmesh.new()
    try:
        holder.from_mesh(mesh)
        holder.faces.ensure_lookup_table()
        doomed = [holder.faces[i] for i in polygons]
        bmesh.ops.delete(holder, geom=doomed, context="FACES")
        holder.to_mesh(mesh)
    finally:
        holder.free()
    mesh.update()
    return len(polygons)


# Takes out the faces nobody can see (DESIGN: the export's shaping.remove_hidden_faces): on the walls, slab,
# floors, ceilings, roofs and stairs, never on items, instances, kit pieces, fills, glass or collision, nor on anything made from a catalog asset (an
# asset stair keeps every face). Faces
# are judged on the scene as the step finds it, all at once, so removing a face never changes another's answer.
# An object that would lose every face is left as it is. The count goes to ctx.state["hidden_faces_removed"].
def run(ctx):
    ctx.state["hidden_faces_removed"] = 0
    ctx.state["hidden_triangles_removed"] = 0
    shaping = ctx.params.get("shaping") or {}
    if not shaping.get("remove_hidden_faces"):
        return
    names = set(shaping.get("translucent_slots") or [])
    gap = float((ctx.params.get("limits") or {}).get("hidden_face_gap", 0.02))
    objects = sorted((o for o in ctx.state["meshes"] if o.get("plynth_kind") in KINDS and not o.get("plynth_asset")),
                     key=lambda o: o.name)
    if not objects:
        return
    parts = [read_part(obj, names) for obj in objects]
    world = build_world(parts)
    if not len(world):
        return
    hidden = find_hidden(world, BvhCaster(world.cast_tris, world.tri_face), gap)
    removed = 0
    for number, obj in enumerate(objects):
        doomed = sorted(int(p) for p in world.polygon[hidden & (world.part == number)])
        if doomed and len(doomed) < len(obj.data.polygons):
            ctx.state["hidden_triangles_removed"] += triangles_of(obj, doomed)
            removed += remove_polygons(obj, doomed)
    ctx.state["hidden_faces_removed"] = removed


EXPORT_STEPS.register("hidden_faces", Step(ORDER, "Removing hidden faces", run))
