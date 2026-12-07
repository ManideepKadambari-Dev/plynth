import math

ON_LINE = 1e-4
TURN = 1e-5


# Returns the unit direction from a to b, or None for an edge too short to have one.
def direction(a, b):
    length = math.hypot(b[0] - a[0], b[1] - a[1])
    if length < ON_LINE:
        return None
    return ((b[0] - a[0]) / length, (b[1] - a[1]) / length)


# Returns the wall ring edge of a floor that lies in the plane of the edge a to b, looks the same way and holds its
# middle, on a solid whose top (top true) or bottom is at z, or None. Mirrors core's flushWallEdge.
def wall_edge_on(floor, a, b, z, top):
    along = direction(a, b)
    if along is None:
        return None
    middle = ((a[0] + b[0]) / 2.0, (a[1] + b[1]) / 2.0)
    for solid in floor["wall_solids"]:
        level = floor["elevation"] + solid["height"] if top else floor["elevation"]
        if abs(level - z) > ON_LINE:
            continue
        for ring in [solid["outline"]] + list(solid["holes"]):
            points = ring["points"]
            for i, edge in enumerate(ring["edges"]):
                if edge.get("side") is None:
                    continue
                p, q = points[i], points[(i + 1) % len(points)]
                dir_ = direction(p, q)
                if dir_ is None or math.hypot(dir_[0] - along[0], dir_[1] - along[1]) > TURN:
                    continue
                across = (middle[0] - p[0]) * dir_[1] - (middle[1] - p[1]) * dir_[0]
                t = (middle[0] - p[0]) * dir_[0] + (middle[1] - p[1]) * dir_[1]
                if abs(across) <= ON_LINE and -ON_LINE <= t <= math.hypot(q[0] - p[0], q[1] - p[1]) + ON_LINE:
                    return edge
    return None


# Returns the u at a point of the line an edge a to b stands on: how far the point lies along the line's direction.
# Every face on one line shares it, as core's u does; core also carries u round corners, which this stand-in skips.
def line_u(a, b, point):
    along = direction(a, b)
    return 0.0 if along is None else point[0] * along[0] + point[1] * along[1]


# Gives every wall edge of a job the "u" core writes since 0.4.3, by line_u.
def add_wall_u(params):
    for floor in params["floors"]:
        for solid in floor["wall_solids"]:
            for ring in [solid["outline"]] + list(solid["holes"]):
                points = ring["points"]
                for i, edge in enumerate(ring["edges"]):
                    edge["u"] = line_u(points[i], points[(i + 1) % len(points)], points[i])
    return params


# Gives every slab of a job the side_faces core writes since 0.4.3, for fixtures made before it: each edge face that
# lies in the plane of a wall face below or above takes that wall's slot and is flush there.
def add_slab_joins(params):
    floors = params["floors"]
    for floor in floors:
        slab = floor["slab"]
        above = next((f for f in floors if f is not floor and abs(f["elevation"] - slab["top"]) <= ON_LINE), None)

        def ring_joins(ring, kinds):
            out = []
            for i, kind in enumerate(kinds):
                a, b = ring[i], ring[(i + 1) % len(ring)]
                join = {"u": line_u(a, b, a), "slot": None, "flush_bottom": False, "flush_top": False}
                if kind == "edge":
                    below = wall_edge_on(floor, a, b, slab["bottom"], True)
                    if below is not None:
                        join["flush_bottom"] = True
                        join["slot"] = below["slot"]
                    upper = wall_edge_on(above, a, b, slab["top"], False) if above is not None else None
                    if upper is not None:
                        join["flush_top"] = True
                        join["slot"] = join["slot"] or upper["slot"]
                out.append(join)
            return out

        slab["side_faces"] = [{"outline": ring_joins(polygon["outline"], sides["outline"]),
                               "holes": [ring_joins(h, s) for h, s in zip(polygon["holes"], sides["holes"])]}
                              for polygon, sides in zip(slab["polygons"], slab["sides"])]
    return params
