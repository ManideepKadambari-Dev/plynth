import bmesh
from mathutils import Vector

from . import Step, clean_faces, count, report, slot_name
from .. import meshes
from ..registry import BUILD_STEPS

ORDER = 50
WELD_DISTANCE = 1e-6
FLAT_LIMIT = 1e-9
ON_LINE = 1e-4
# The face attribute that marks an edge face lying flat on the outside wall below: 1 for a flush face.
FLUSH_LAYER = "plynth_roof_flush"


# Makes one mesh object for every roof section of every floor, in the floor's collection. A section that cannot
# be built is reported as roof_failed and the others still are.
def run(ctx):
    count(ctx, "roofs", 0)
    for floor in ctx.params["floors"]:
        collection = ctx.state["collections"][floor["id"]]
        for roof in floor["roofs"]:
            try:
                make_roof(ctx, floor, roof, collection)
            except Exception as error:
                report(ctx, "roof_failed", "error",
                       "Roof section %d of %s could not be built: %s" % (roof["index"], floor["id"], error),
                       floor["id"], roof["section"] or floor["id"])


# Returns the unit normal of a ring of 3D points (Newell's method), pointing the way the ring runs anticlockwise.
def ring_normal(points):
    normal = Vector((0.0, 0.0, 0.0))
    for i, p in enumerate(points):
        q = points[(i + 1) % len(points)]
        normal.x += (p[1] - q[1]) * (p[2] + q[2])
        normal.y += (p[2] - q[2]) * (p[0] + q[0])
        normal.z += (p[0] - q[0]) * (p[1] + q[1])
    if normal.length < 1e-12:
        raise ValueError("a face has no area")
    return normal.normalized()


# Returns triangles (index triples over the outline followed by the holes) that fill a planar face, each running
# anticlockwise seen from the side the face looks toward.
def tessellate(outline, holes, normal):
    first = Vector(outline[1]) - Vector(outline[0])
    across = (first - normal * first.dot(normal))
    if across.length < 1e-12:
        raise ValueError("a face has a degenerate edge")
    across.normalize()
    up = normal.cross(across)
    rings = [[(Vector(p).dot(across), Vector(p).dot(up)) for p in ring] for ring in [outline] + list(holes)]
    return meshes.triangulate(rings[0], rings[1:])


# Gives a covering face UVs in metres on its own plane: u along the level line, v up the slope. A flat face
# takes the world X and Y.
def covering_uvs(face, layer, normal):
    level = Vector((-normal.y, normal.x, 0.0))
    if level.length < FLAT_LIMIT:
        for loop in face.loops:
            loop[layer].uv = (loop.vert.co.x, loop.vert.co.y)
        return
    level.normalize()
    slope = normal.cross(level)
    for loop in face.loops:
        loop[layer].uv = (loop.vert.co.dot(level), loop.vert.co.dot(slope))


# Returns the outside faces of the floor's walls as (start, end, slot, u) in plan: the wall edges no room looks at,
# with the u of the edge's start from core, or None when the job has none.
def outer_lines(floor):
    lines = []
    for solid in floor.get("wall_solids", []):
        for ring in [solid["outline"]] + list(solid["holes"]):
            points = ring["points"]
            for i, edge in enumerate(ring["edges"]):
                if edge.get("room") is None and edge.get("side") is not None and edge.get("slot"):
                    a = Vector(points[i][:2])
                    b = Vector(points[(i + 1) % len(points)][:2])
                    if (b - a).length > ON_LINE:
                        lines.append((a, b, edge["slot"], edge.get("u")))
    return lines


# Returns the outside wall face a plan point lies on as its entry of outer_lines, or None.
def line_at(lines, point):
    for line in lines:
        a, b = line[0], line[1]
        along = b - a
        t = (point - a).dot(along) / along.length_squared
        if -ON_LINE <= t * along.length <= along.length + ON_LINE and abs(along.cross(point - a)) / along.length < ON_LINE:
            return line
    return None


# Returns the slot of the outside wall face a plan point lies on, or None.
def line_slot(lines, point):
    line = line_at(lines, point)
    return line[2] if line else None


# Gives a roof edge face that lies flat on an outside wall face the wall's UVs: u along the wall's line from the
# wall's own u, v the height, so the wall's texture runs on across it. Returns False when the wall has no u.
def wall_line_uvs(face, layer, lines, source):
    plan = [Vector(p[:2]) for p in source["outline"]]
    line = line_at(lines, sum(plan, Vector((0.0, 0.0))) / len(plan))
    if line is None or line[3] is None:
        return False
    a, b = line[0], line[1]
    along = (b - a).normalized()
    for loop in face.loops:
        co = loop.vert.co
        loop[layer].uv = (float(line[3]) + (Vector((co.x, co.y)) - a).dot(along), co.z)
    return True


# Returns the outside wall slot for a roof edge face that lies flat on the outside face of the walls below, so a
# flush slab edge reads as part of the wall, or None for an edge that stands clear of the walls (an eave).
def flush_wall_slot(lines, source, normal):
    if source["part"] != "edge" or abs(normal.z) > ON_LINE or not lines:
        return None
    plan = [Vector(p[:2]) for p in source["outline"]]
    middle = sum(plan, Vector((0.0, 0.0))) / len(plan)
    slots = {line_slot(lines, p) for p in plan + [middle]}
    if len(slots) != 1:
        return None
    return slots.pop()


# Builds the object of one roof section. Where a corner of one face lies on the open edge of another, the edge is
# split there and joined to it, so no crack shows between them.
def make_roof(ctx, floor, roof, collection):
    if not roof["faces"]:
        raise ValueError("the section has no faces")
    bm = bmesh.new()
    layer = meshes.uv_layer(bm)
    face_layer = bm.faces.layers.int.new("plynth_roof_face")
    flush_layer = bm.faces.layers.int.new(FLUSH_LAYER)
    lines = outer_lines(floor)
    names = []
    made = []
    skipped = []
    for source_index, source in enumerate(roof["faces"]):
        before = len(bm.verts)
        try:
            outline = source["outline"]
            holes = source["holes"]
            normal = ring_normal(outline)
            triangles = tessellate(outline, holes, normal)
            points = [p for ring in [outline] + list(holes) for p in ring]
            verts = [bm.verts.new(p) for p in points]
            flush = flush_wall_slot(lines, source, normal)
            name = slot_name(ctx, flush or source["slot"])
            slot = names.index(name) if name in names else len(names)
            added = []
            for a, b, c in triangles:
                face = bm.faces.new([verts[a], verts[b], verts[c]])
                face.material_index = slot
                face[face_layer] = source_index
                face[flush_layer] = 1 if flush is not None else 0
                added.append((face, source, normal, flush is not None))
        except Exception as error:
            meshes.drop_new_verts(bm, before)
            skipped.append("face %d (%s): %s" % (source_index, source.get("part", "?"), error))
            continue
        if name not in names:
            names.append(name)
        made += added
    if not made:
        bm.free()
        raise ValueError("no face of the section can be built: %s" % (skipped[0] if skipped else "it has no faces"))
    if skipped:
        report(ctx, "roof_face_skipped", "warning",
               "Roof section %d of %s was built without %d faces that could not be built (%s)." % (
                   roof["index"], floor["id"], len(skipped), "; ".join(skipped[:3])),
               floor["id"], roof["section"] or floor["id"])
    bm.normal_update()
    for face, source, normal, flush in made:
        if source["part"] == "covering":
            covering_uvs(face, layer, normal)
        elif not (flush and wall_line_uvs(face, layer, lines, source)):
            meshes.project_face(face, layer)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=WELD_DISTANCE)
    name = "%s_Roof_%02d" % (floor["id"], roof["index"])
    obj = meshes.make_object(name, bm, collection, floor["id"], "roof")
    obj["plynth_roof_index"] = roof["index"]
    obj["plynth_roof_section"] = roof["section"] or ""
    meshes.add_slots(obj, names)
    meshes.heal_t_junctions(obj)
    clean_faces.clean_object(obj)
    count(ctx, "roofs", floor=floor["id"])


BUILD_STEPS.register("roofs", Step(ORDER, "Building roofs", run))
