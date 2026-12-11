# Plain rules for the distance versions a plain FBX or GLB carries as an LOD group, with no Blender code so they can be
# tested alone. numpy is used for the vertex rules.

GROUP_RATIOS = (0.5, 0.25)
MIN_TRIANGLES = 200
MIN_GAIN = 0.85
LEVEL_SUFFIX = "_LOD"
GROUP_TYPE = "LodGroup"
GROUP_KIND = "lodgroup"
SKIPPED_KINDS = ("collision", "light", "sun", "kit", "instance", "lod", "decal", "group", "lodgroup")
SHARP_DEGREES = 30.0
SEAM_GAP = 0.0001


# Returns the share of triangles each distance version should keep, nearest first: none for a mesh under the
# triangle threshold, else half and a quarter. limit, when given, is the most versions it gets.
def level_ratios(triangles, limit=None):
    if triangles < MIN_TRIANGLES:
        return []
    ratios = list(GROUP_RATIOS)
    return ratios if limit is None else ratios[:max(int(limit), 0)]


# Says whether a mesh of this plynth_kind and class (lod_rules.lod_class: furniture, translucent, mixed or None)
# gets distance versions: not decals, glass panes, meshes that hold glass beside solid faces, collision, lights or
# anything that already stands apart.
def wants_levels(kind, lod_class=None):
    if kind in SKIPPED_KINDS:
        return False
    return lod_class not in ("translucent", "mixed")


# Says whether a version with the new triangle count is simpler enough than the one before it to be worth keeping.
def worth_keeping(before, after):
    return after > 0 and after <= before * MIN_GAIN


# Returns the name of one level: the mesh name with _LOD and the level, where 0 is the full mesh.
def level_name(name, level):
    return "%s%s%d" % (name, LEVEL_SUFFIX, level)


# Adds up what the entries made: the triangles of the meshes that have each level, level 0 first. An entry is
# {"triangles": [full, lod1, ...]}; a mesh with fewer levels adds only to the levels it has.
def level_totals(entries):
    totals = []
    for entry in entries:
        for level, count in enumerate(entry["triangles"]):
            while len(totals) <= level:
                totals.append(0)
            totals[level] += int(count)
    return totals


# Returns which points of a mesh must stay where they are: points on a border edge (an edge of one face or more
# than two, so the rim of every opening and the outline of a flat piece), on a seam, on a sharp edge (the faces
# either side turn by more than SHARP_DEGREES, which is the silhouette), and points whose corners have different
# UV places (an island border). edges is (edges, 2) point numbers, loop_edges and loop_faces the edge and the face
# of every corner, loop_points its point, face_normals (faces, 3), seams the seam flag of each edge and uv (corners,
# 2) or None. Returns a boolean array with one entry for each point.
def pinned_points(point_count, edges, loop_edges, loop_faces, loop_points, face_normals, seams, uv=None):
    import numpy as np
    edge_count = len(edges)
    pinned = np.zeros(point_count, dtype=bool)
    if edge_count and len(loop_edges):
        uses = np.bincount(loop_edges, minlength=edge_count)
        keep = (uses != 2) | np.asarray(seams, dtype=bool)
        two = np.nonzero(uses == 2)[0]
        if len(two):
            order = np.argsort(loop_edges, kind="stable")
            faces = loop_faces[order]
            first = np.searchsorted(loop_edges[order], two)
            dots = np.einsum("ij,ij->i", face_normals[faces[first]], face_normals[faces[first + 1]])
            keep[two[dots < np.cos(np.radians(SHARP_DEGREES))]] = True
        pinned[edges[keep].ravel()] = True
    elif edge_count:
        pinned[edges.ravel()] = True
    if uv is not None and len(uv) == len(loop_points) and len(uv):
        low = np.full((point_count, 2), np.inf)
        high = np.full((point_count, 2), -np.inf)
        np.minimum.at(low, loop_points, uv)
        np.maximum.at(high, loop_points, uv)
        used = np.isfinite(low[:, 0])
        pinned |= used & ((high - low) > SEAM_GAP).any(axis=1)
    return pinned
