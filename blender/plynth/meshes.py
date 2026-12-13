import bmesh
import bpy
import numpy as np
from mathutils import Vector, kdtree
KDTree = kdtree.KDTree
from mathutils.geometry import tessellate_polygon

from . import surfaces

UV_NAME = "UVMap"
# The UV map that keeps what the first UV map held before unify_uv_maps changed it, and the most UV maps a mesh
# can have.
SOURCE_UV_NAME = "PlynthSource"
MAX_UV_MAPS = 8
# An upright face whose normal is this close to a world axis (sine of the angle) is laid on that axis plane.
AXIS_TOLERANCE = 0.01
# The most passes heal_t_junctions makes; each pass splits every crack it can find.
MAX_HEAL_PASSES = 1000
# A face whose normal leans this little up or down (the z of the unit normal) counts as upright.
UPRIGHT = 0.25


# Moves a mesh's points by a matrix. A mirroring matrix turns the faces inside out, so their winding is turned back,
# and custom normals are made to point out of their faces again: the move already mirrors them and turning the
# faces back turns them round once more, which left mirrored copies lit from behind and black in Unreal.
def transform_mesh(mesh, matrix):
    mesh.transform(matrix)
    if matrix.determinant() >= 0:
        return
    mesh.flip_normals()
    if mesh.has_custom_normals:
        custom_normals_outward(mesh)


# Makes the first UV map of a mesh hold, on the faces of each material, the UV map that material's pictures are
# laid out in. names is {slot number: UV map name}. A game engine reads the first UV map for every material, so a
# material laid out in a second map (a bake over the surface, a file's second set of UVs) would show its pictures
# with the wrong UVs there. Each face has one material, so the first map can hold the right UVs for all of them.
# The UVs the first map had on those faces are kept in a map named SOURCE_UV_NAME when there is room for one.
# Returns True when the first map was changed.
def unify_uv_maps(mesh, names):
    layers = mesh.uv_layers
    if not len(layers) or not len(mesh.polygons):
        return False
    first = layers[0].name
    wanted = {slot: name for slot, name in names.items() if name and name != first and layers.get(name) is not None}
    if not wanted:
        return False
    slots = np.empty(len(mesh.polygons), dtype=np.int32)
    mesh.polygons.foreach_get("material_index", slots)
    totals = np.empty(len(mesh.polygons), dtype=np.int32)
    mesh.polygons.foreach_get("loop_total", totals)
    starts = np.empty(len(mesh.polygons), dtype=np.int32)
    mesh.polygons.foreach_get("loop_start", starts)
    corner_slots = np.empty(len(mesh.loops), dtype=np.int32)
    for start, total, slot in zip(starts, totals, slots):
        corner_slots[start:start + total] = slot
    target = np.empty(len(mesh.loops) * 2, dtype=np.float32)
    layers[first].uv.foreach_get("vector", target)
    target = target.reshape(-1, 2)
    before = target.copy()
    for slot, name in wanted.items():
        source = np.empty(len(mesh.loops) * 2, dtype=np.float32)
        layers[name].uv.foreach_get("vector", source)
        mask = corner_slots == slot
        target[mask] = source.reshape(-1, 2)[mask]
    if np.array_equal(before, target):
        return False
    if layers.get(SOURCE_UV_NAME) is None and len(layers) < MAX_UV_MAPS:
        kept = layers.new(name=SOURCE_UV_NAME, do_init=False)
        kept.uv.foreach_set("vector", before.ravel())
    layers[first].uv.foreach_set("vector", target.ravel())
    layers.active = layers[first]
    layers[first].active_render = True
    mesh.update()
    return True


# Unifies the UV maps of every mesh among the objects for the materials that name one. uv_of is {material name:
# UV map name}; afterwards each of those materials reads its pictures from the first UV map of every mesh.
def unify_object_uv_maps(objects, uv_of):
    done = set()
    for obj in objects:
        if obj.type != "MESH" or obj.data.name in done:
            continue
        done.add(obj.data.name)
        names = {slot: uv_of.get(material.name) for slot, material in enumerate(obj.data.materials)
                 if material is not None and uv_of.get(material.name)}
        if names:
            unify_uv_maps(obj.data, names)


# Turns a mesh's custom normals round when most of them point into their faces. Returns True when it did.
def custom_normals_outward(mesh):
    count = len(mesh.loops)
    if count == 0 or not mesh.polygons:
        return False
    corner = np.empty(count * 3)
    mesh.corner_normals.foreach_get("vector", corner)
    corner = corner.reshape(-1, 3)
    totals = np.empty(len(mesh.polygons), dtype=np.int64)
    mesh.polygons.foreach_get("loop_total", totals)
    face = np.empty(len(mesh.polygons) * 3)
    mesh.polygons.foreach_get("normal", face)
    starts = np.empty(len(mesh.polygons), dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    order = np.argsort(starts)
    per_corner = np.repeat(face.reshape(-1, 3)[order], totals[order], axis=0)
    backwards = int((np.einsum("ij,ij->i", corner, per_corner) < 0.0).sum())
    if backwards * 2 <= count:
        return False
    mesh.normals_split_custom_set([tuple(-n) for n in corner])
    return True


# Returns triangles (index triples) that fill a polygon with holes, over the points of the outline followed by
# the points of each hole. Every triangle runs anticlockwise seen from above.
def triangulate(outline, holes):
    rings = [[Vector((p[0], p[1], 0.0)) for p in ring] for ring in [outline] + list(holes)]
    flat = [point for ring in rings for point in ring]
    triangles = []
    for a, b, c in tessellate_polygon(rings):
        cross = (flat[b] - flat[a]).cross(flat[c] - flat[a]).z
        triangles.append((a, b, c) if cross >= 0 else (a, c, b))
    return triangles


# Adds a flat polygon with holes at height z to the mesh, facing up or down, and returns its faces.
def add_flat(bm, outline, holes, z, up=True):
    points = list(outline) + [p for hole in holes for p in hole]
    verts = [bm.verts.new((p[0], p[1], z)) for p in points]
    faces = []
    for a, b, c in triangulate(outline, holes):
        order = (a, b, c) if up else (a, c, b)
        faces.append(bm.faces.new([verts[i] for i in order]))
    return faces


# Adds a solid to the mesh: a bottom cap at z0, a top cap at z1 and one side face per ring edge. rings is the
# outline followed by the holes. Returns a list of (face, kind, edge) where kind is side, top or bottom and
# edge is the index of the ring edge (counted over the outline, then each hole) for side faces. slopes, when given,
# holds for each ring the sideways move per metre of height of each point (the corner at the top is that times the
# height further), so the side faces lean.
def add_prism(bm, rings, z0, z1, slopes=None):
    bottom = []
    top = []
    tops = []
    rise = z1 - z0
    for k, ring in enumerate(rings):
        slope = slopes[k] if slopes and k < len(slopes) else None
        bottom.append([bm.verts.new((p[0], p[1], z0)) for p in ring])
        moved = [(p[0] + slope[i][0] * rise, p[1] + slope[i][1] * rise) for i, p in enumerate(ring)] if slope else ring
        tops.append(moved)
        top.append([bm.verts.new((p[0], p[1], z1)) for p in moved])
    made = []
    flat_bottom = [v for ring in bottom for v in ring]
    flat_top = [v for ring in top for v in ring]
    top_triangles = triangulate(tops[0], tops[1:])
    bottom_triangles = top_triangles if slopes is None else triangulate(rings[0], rings[1:])
    for k in range(max(len(top_triangles), len(bottom_triangles))):
        if k < len(top_triangles):
            a, b, c = top_triangles[k]
            made.append((bm.faces.new([flat_top[a], flat_top[b], flat_top[c]]), "top", None))
        if k < len(bottom_triangles):
            a, b, c = bottom_triangles[k]
            made.append((bm.faces.new([flat_bottom[a], flat_bottom[c], flat_bottom[b]]), "bottom", None))
    edge_index = 0
    for ring_bottom, ring_top in zip(bottom, top):
        total = len(ring_bottom)
        for i in range(total):
            j = (i + 1) % total
            face = bm.faces.new([ring_bottom[i], ring_bottom[j], ring_top[j], ring_top[i]])
            made.append((face, "side", edge_index))
            edge_index += 1
    return made


# Makes an object from a bmesh in the collection, with the plynth custom properties, and frees the bmesh.
def make_object(name, bm, collection, plynth_id, kind):
    bm.normal_update()
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj["plynth_id"] = plynth_id
    obj["plynth_kind"] = kind
    collection.objects.link(obj)
    return obj


# Returns the volume of an object mesh in cubic metres, for a closed mesh.
def volume(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    result = bm.calc_volume(signed=True)
    bm.free()
    return result


# Returns true when every edge of the object mesh has exactly two faces.
def is_manifold(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    ok = all(len(edge.link_faces) == 2 for edge in bm.edges)
    bm.free()
    return ok


# Returns the total face area of the object mesh.
def area(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    result = sum(face.calc_area() for face in bm.faces)
    bm.free()
    return result


# Returns the UV layer of the bmesh, making it when it is missing.
def uv_layer(bm):
    return bm.loops.layers.uv.get(UV_NAME) or bm.loops.layers.uv.new(UV_NAME)


# Returns the level unit direction of u in a frame given as a function from (u, v, w) to world points, or None when u
# does not run level.
def frame_along(place):
    a = Vector(place(0.0, 0.0, 0.0))
    b = Vector(place(1.0, 0.0, 0.0))
    flat = Vector((b.x - a.x, b.y - a.y, 0.0))
    return flat.normalized() if flat.length > 1e-6 else None


# Gives the face UVs in metres on the world plane its normal is closest to: X and Y for faces that look up or down,
# Y and Z for faces that look along X, X and Z for the rest. A face on a diagonal wall would be squeezed that way, so
# along (the level direction of the wall or frame the face belongs to, when known) turns the top and bottom faces to
# it, and an upright face that is not square to an axis is laid on its own level direction (along itself when the face
# runs the way along does) with v the height.
def project_face(face, layer, along=None):
    normal = face.normal
    ax, ay, az = abs(normal.x), abs(normal.y), abs(normal.z)
    turned = along is not None and min(abs(along.x), abs(along.y)) > AXIS_TOLERANCE
    level = Vector((normal.x, normal.y, 0.0))
    if az <= UPRIGHT:
        if level.length > 1e-9 and min(abs(level.x), abs(level.y)) / level.length > AXIS_TOLERANCE:
            tangent = Vector((-level.y, level.x, 0.0)).normalized()
            if turned and abs(tangent.dot(along)) > 1.0 - 1e-4:
                tangent = along
            elif tangent.x < 0.0 or (abs(tangent.x) < 1e-9 and tangent.y < 0.0):
                tangent = -tangent
            for loop in face.loops:
                loop[layer].uv = (loop.vert.co.dot(tangent), loop.vert.co.z)
            return
    for loop in face.loops:
        co = loop.vert.co
        if az >= ax and az >= ay:
            if turned:
                loop[layer].uv = (co.x * along.x + co.y * along.y, -co.x * along.y + co.y * along.x)
            else:
                loop[layer].uv = (co.x, co.y)
        elif ax >= ay:
            loop[layer].uv = (co.y, co.z)
        else:
            loop[layer].uv = (co.x, co.z)


# Gives every face whose UVs cover far less than the face itself new UVs in metres on the world plane its normal
# is closest to, and returns how many were changed. The UVs must still be in metres. A bevel makes such faces:
# the small corner pieces where rounded edges meet take their UVs from a side face, so all their points land on
# one line and a texture or baked map gets no room on them.
def reproject_flat_uvs(obj, ratio=0.1):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    layer = bm.loops.layers.uv.get(UV_NAME)
    changed = 0
    if layer is not None:
        for face in bm.faces:
            area = face.calc_area()
            if area <= 1e-12:
                continue
            if abs(polygon_area([tuple(loop[layer].uv) for loop in face.loops])) < area * ratio:
                project_face(face, layer)
                changed += 1
        if changed:
            bm.to_mesh(obj.data)
    bm.free()
    return changed


# Gives the faces UVs equal to the world X and Y, or X and minus Y when flip_y is true (ceilings).
def world_uvs(bm, faces, flip_y=False):
    layer = uv_layer(bm)
    sign = -1.0 if flip_y else 1.0
    for face in faces:
        for loop in face.loops:
            loop[layer].uv = (loop.vert.co.x, sign * loop.vert.co.y)


# Adds the surface materials to the object in the order of names.
def add_slots(obj, names):
    for name in names:
        surfaces.slot_index(obj, name)


# Removes the vertices added after the first `kept` of the mesh (its vertex count before the piece was added), with
# the faces on them, so a piece that failed half way leaves nothing behind.
def drop_new_verts(bm, kept):
    bm.verts.ensure_lookup_table()
    fresh = [bm.verts[i] for i in range(kept, len(bm.verts))]
    if fresh:
        bmesh.ops.delete(bm, geom=fresh, context="VERTS")


# Returns the area of a polygon given as (u, v) points, positive when anticlockwise.
def polygon_area(points):
    total = 0.0
    for i, (x0, y0) in enumerate(points):
        x1, y1 = points[(i + 1) % len(points)]
        total += x0 * y1 - x1 * y0
    return total / 2.0


# Replaces the object mesh by what its modifiers make of it and removes the modifier. The new mesh keeps the
# name of the old one.
def apply_modifier(obj, modifier):
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    new_mesh = bpy.data.meshes.new_from_object(obj.evaluated_get(depsgraph))
    old = obj.data
    name = old.name
    obj.modifiers.remove(modifier)
    obj.data = new_mesh
    if old.users == 0:
        bpy.data.meshes.remove(old)
    new_mesh.name = name


# Adds a prism whose cross section is a polygon with holes in the (u, v) plane, extruded between w0 and w1.
# place(u, v, w) gives the world point. Every face gets the material index slot. Returns the new faces.
def add_prism_uv(bm, outline, holes, w0, w1, place, slot):
    rings = [outline] + list(holes)
    back = [[bm.verts.new(place(u, v, w0)) for u, v in ring] for ring in rings]
    front = [[bm.verts.new(place(u, v, w1)) for u, v in ring] for ring in rings]
    flat_back = [vert for ring in back for vert in ring]
    flat_front = [vert for ring in front for vert in ring]
    faces = []
    for a, b, c in triangulate(outline, holes):
        faces.append(bm.faces.new([flat_front[a], flat_front[b], flat_front[c]]))
        faces.append(bm.faces.new([flat_back[a], flat_back[c], flat_back[b]]))
    for ring_back, ring_front in zip(back, front):
        total = len(ring_back)
        for i in range(total):
            j = (i + 1) % total
            faces.append(bm.faces.new([ring_back[i], ring_back[j], ring_front[j], ring_front[i]]))
    bmesh.ops.recalc_face_normals(bm, faces=faces)
    layer = uv_layer(bm)
    along = frame_along(place)
    for face in faces:
        face.material_index = slot
        project_face(face, layer, along)
    return faces


# Closes the cracks an Exact Boolean can leave where a merged face skips a vertex that its neighbour still has.
# Each boundary edge with a vertex lying on it is split there and the new vertex is welded to the old one. Every pass
# splits every such edge at every vertex that lies on it and the passes go on until none is left to split, so a mesh
# with many cracks is healed whole. Returns true when the mesh is closed afterwards.
def heal_t_junctions(obj, tolerance=1e-5):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    for _ in range(MAX_HEAL_PASSES):
        bad = [edge for edge in bm.edges if len(edge.link_faces) == 1]
        if not bad:
            break
        bm.verts.index_update()
        bm.verts.ensure_lookup_table()
        tree = KDTree(len(bm.verts))
        for vert in bm.verts:
            tree.insert(vert.co, vert.index)
        tree.balance()
        splits = []
        for edge in bad:
            a, b = edge.verts[0], edge.verts[1]
            direction = b.co - a.co
            length = direction.length
            if length < 1e-9:
                continue
            found = []
            for _, index, _ in tree.find_range((a.co + b.co) / 2.0, length / 2.0 + tolerance):
                vert = bm.verts[index]
                if vert is a or vert is b:
                    continue
                t = (vert.co - a.co).dot(direction) / (length * length)
                if t <= 1e-6 or t >= 1.0 - 1e-6:
                    continue
                if (a.co + direction * t - vert.co).length <= tolerance:
                    found.append((t, vert))
            if found:
                splits.append((a, b, [vert for _, vert in sorted(found, key=lambda pair: pair[0])]))
        done = 0
        for start, end, verts in splits:
            current = start
            for vert in verts:
                if not (current.is_valid and end.is_valid and vert.is_valid):
                    break
                edge = bm.edges.get((current, end))
                if edge is None:
                    break
                span = end.co - current.co
                fraction = (vert.co - current.co).dot(span) / max(span.length_squared, 1e-18)
                if fraction <= 1e-6 or fraction >= 1.0 - 1e-6:
                    continue
                _, fresh = bmesh.utils.edge_split(edge, current, fraction)
                bmesh.ops.weld_verts(bm, targetmap={fresh: vert})
                current = vert
                done += 1
        if not done:
            break
    closed = all(len(edge.link_faces) == 2 for edge in bm.edges)
    bm.to_mesh(obj.data)
    bm.free()
    return closed



# Makes a mesh safe for every viewer that reads the FBX: removes points and edges that belong to no face, and
# splits each face with more than four corners into triangles chosen for their shape. A part of a mesh made only of
# such large faces is
# otherwise refused by the 3D view, which reads it as a shape that is not made of triangles. Returns how many
# faces were split.
def make_viewer_safe(mesh):
    bm = bmesh.new()
    bm.from_mesh(mesh)
    loose_edges = [edge for edge in bm.edges if not edge.link_faces]
    if loose_edges:
        bmesh.ops.delete(bm, geom=loose_edges, context="EDGES_FACES")
    loose_verts = [vert for vert in bm.verts if not vert.link_faces]
    if loose_verts:
        bmesh.ops.delete(bm, geom=loose_verts, context="VERTS")
    big = [face for face in bm.faces if len(face.verts) > 4]
    if big:
        bmesh.ops.triangulate(bm, faces=big, quad_method="BEAUTY", ngon_method="BEAUTY")
    if loose_edges or loose_verts or big:
        bm.to_mesh(mesh)
        mesh.update()
    bm.free()
    return len(big)
