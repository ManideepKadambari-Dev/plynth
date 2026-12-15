import math

import bmesh
import bpy
from mathutils import Matrix, Vector

from . import Step, slot_table
from . import bevel
from . import materials as materials_step
from . import weathering_rules as rules
from .. import partial
from ..registry import BUILD_STEPS

ORDER = 107
NODE_PREFIX = "plynth_weathering"
# Colours the preview materials blend towards, linear: brown dirt, dark streaks, pale worn edges.
DIRT_COLOUR = (0.16, 0.12, 0.08, 1.0)
STREAK_COLOUR = (0.35, 0.34, 0.32, 1.0)
WEAR_COLOUR = (0.78, 0.76, 0.72, 1.0)
CUT_DISTANCE = 1e-5
MIN_SPAN = 1e-4
UP = Vector((0.0, 0.0, 1.0))


# Paints the job's weathering into the vertex colour layer Plynth_Weathering of every built object, after cutting
# the faces where dirt, streaks and edge wear need a line to fade to, then blends the layer into the preview
# materials so renders show it. Without weathering in the job any blend an earlier build saved is taken out.
def run(ctx):
    look = ctx.params.get("look") or {}
    weathering = look.get("weathering")
    if not weathering:
        unblend_all()
        return
    floors = ctx.state.get("all_floors") or ctx.params.get("floors", [])
    plan = ctx.params.get("plan") or {}
    ground = rules.ground_level(floors, plan.get("ground_floor"))
    openings = rules.streak_openings(ctx.params.get("floors", [])) if weathering.get("streaks", True) else []
    surfaces = {name: entry.get("surface") for name, entry in slot_table(ctx).items()}
    painted = []
    for obj in partial.own_objects(ctx, materials_step.built_objects()):
        if paint_object(obj, weathering, openings, ground, surfaces):
            painted.append(obj)
    used = {mat for obj in painted for mat in obj.data.materials if mat is not None}
    for mat in sorted(used, key=lambda m: m.name):
        blend_material(mat)


# Holds one object's mesh while it is cut and painted: which material slots weather, in world space.
class Work:
    # Reads the object's mesh into a bmesh in world space and notes the slots that weather.
    def __init__(self, obj, surfaces):
        self.obj = obj
        self.bm = bmesh.new()
        self.bm.from_mesh(obj.data)
        self.moved = obj.matrix_world != Matrix.Identity(4)
        if self.moved:
            self.bm.transform(obj.matrix_world)
        self.slots = {i for i, mat in enumerate(obj.data.materials)
                      if mat is not None and rules.weathers(surfaces.get(mat.name))}
        self.sides = self.bm.faces.layers.int.get("plynth_side")
        self.flush = self.bm.faces.layers.int.get(bevel.FLUSH)
        self.cover = self.bm.faces.layers.int.get(bevel.COVER)

    # Returns True when a face weathers.
    def weathers(self, face):
        return face.material_index in self.slots

    # Returns True when the edge lies along a floor line: the edge of a wall's top or bottom face, a slab edge a
    # wall face meets in one plane, or the edge of a slab's cover on the walls. A slab, a floor or the wall above covers
    # it, so it is no corner that wears.
    def covered(self, edge):
        if self.sides is not None and any(face[self.sides] == bevel.TOP_SIDE for face in edge.link_faces):
            return True
        if self.cover is not None and any(face[self.cover] for face in edge.link_faces):
            return True
        return self.flush is not None and bevel.flush_edge(edge, self.flush)

    # Returns the faces that weather.
    def faces(self):
        return [face for face in self.bm.faces if face.material_index in self.slots]

    # Writes the mesh back in the object's own space and frees the bmesh.
    def finish(self, write):
        try:
            if write:
                if self.moved:
                    self.bm.transform(self.obj.matrix_world.inverted())
                self.bm.to_mesh(self.obj.data)
                self.obj.data.update()
        finally:
            self.bm.free()


# Cuts the faces by a plane, keeping UVs and materials, and returns the faces the cut left. Only faces in the
# list are cut.
def cut(bm, faces, point, normal):
    if not faces:
        return []
    verts = {v for f in faces for v in f.verts}
    edges = {e for f in faces for e in f.edges}
    result = bmesh.ops.bisect_plane(bm, geom=list(verts) + list(edges) + list(faces), dist=CUT_DISTANCE,
                                    plane_co=point, plane_no=normal)
    made = [item for item in result["geom"] if isinstance(item, bmesh.types.BMFace)]
    for face in made:
        face.normal_update()
    return made


# Returns the lowest and highest value of the face's corners along a direction.
def span(face, direction):
    values = [v.co.dot(direction) for v in face.verts]
    return min(values), max(values)


# Returns True when a face reaches across the plane at value along the direction.
def crosses(face, direction, value):
    low, high = span(face, direction)
    return low < value - MIN_SPAN and high > value + MIN_SPAN


# Returns True when the face's bounds overlap the box between the low and high corners.
def in_box(face, low, high):
    for axis in range(3):
        values = [v.co[axis] for v in face.verts]
        if max(values) < low[axis] or min(values) > high[axis]:
            return False
    return True


# Returns True for a face that stands up like a wall.
def is_vertical(face):
    return abs(face.normal.z) < rules.VERTICAL


# Cuts the walls where dirt fades: at the dirt height and at a third of it, so the fade follows a curve.
def cut_dirt(work, ground, height):
    if height <= 0.0:
        return
    for z in (ground + height / 3.0, ground + height):
        faces = [f for f in work.faces() if is_vertical(f) and crosses(f, UP, z)]
        cut(work.bm, faces, Vector((0.0, 0.0, z)), UP)


# Cuts the wall faces under one opening: upright lines across its width and a line where the streaks end.
def cut_streak(work, opening, ground):
    length = rules.streak_length(opening["bottom"], ground)
    if length <= 0.0:
        return
    cx, cy = opening["centre"]
    tx, ty = opening["tangent"]
    rx, ry = opening["right"]
    reach = opening["half_width"] + 0.02
    depth = opening["half_thickness"] + 0.05
    corners = [(cx + tx * a + rx * b, cy + ty * a + ry * b) for a in (-reach, reach) for b in (-depth, depth)]
    low = (min(c[0] for c in corners), min(c[1] for c in corners), opening["bottom"] - length - 0.01)
    high = (max(c[0] for c in corners), max(c[1] for c in corners), opening["bottom"] + 0.01)
    near = {f for f in work.faces() if is_vertical(f) and in_box(f, low, high)}
    if not near:
        return
    along = Vector((tx, ty, 0.0))
    planes = [(Vector((cx + tx * u, cy + ty * u, 0.0)), along) for u in rules.streak_cuts(opening["half_width"])]
    planes.append((Vector((0.0, 0.0, opening["bottom"] - length)), UP))
    for point, normal in planes:
        value = point.dot(normal)
        faces = [f for f in near if f.is_valid and crosses(f, normal, value)]
        near |= set(cut(work.bm, faces, point, normal))


# Returns True when the edge is an outside corner with a weathered face on it: the faces meet at a sharp angle
# and the second falls away behind the first. Edges along a floor line are not corners.
def is_outside_corner(edge, work):
    faces = edge.link_faces
    if len(faces) != 2 or not (work.weathers(faces[0]) or work.weathers(faces[1])):
        return False
    if work.covered(edge):
        return False
    if math.degrees(edge.calc_face_angle(0.0)) < rules.CORNER_ANGLE:
        return False
    middle = (edge.verts[0].co + edge.verts[1].co) / 2.0
    return (faces[1].calc_center_median() - middle).dot(faces[0].normal) < -1e-6


# Cuts a band along each outside corner into the weathered faces beside it, so wear fades out close to the corner.
# A face narrower than two bands, such as a bevel strip, is left whole: its far side is a corner too.
def cut_corners(work):
    jobs = []
    for edge in work.bm.edges:
        if not is_outside_corner(edge, work):
            continue
        a, b = edge.verts[0].co.copy(), edge.verts[1].co.copy()
        direction = b - a
        if direction.length < MIN_SPAN:
            continue
        direction.normalize()
        for face in edge.link_faces:
            if not work.weathers(face):
                continue
            inward = face.normal.cross(direction)
            if inward.length < MIN_SPAN:
                continue
            inward.normalize()
            if (face.calc_center_median() - a).dot(inward) < 0.0:
                inward = -inward
            low, high = span(face, inward)
            if high - low <= 2.0 * rules.EDGE_BAND:
                continue
            jobs.append((edge.verts[0], edge.verts[1], face.normal.copy(), inward, a.dot(inward)))
    for first, second, normal, inward, start in jobs:
        value = start + rules.EDGE_BAND
        faces = {f for v in (first, second) if v.is_valid for f in v.link_faces}
        faces = [f for f in faces if work.weathers(f) and f.normal.dot(normal) > 0.999 and crosses(f, inward, value)
                 and abs(span(f, inward)[0] - start) < 1e-4]
        cut(work.bm, faces, first.co + inward * rules.EDGE_BAND, inward)


# Cuts and paints one object. Returns False when no face of it weathers, so it gets no layer. A mesh other
# objects share is left alone, since cutting it would change them too.
def paint_object(obj, weathering, openings, ground, surfaces):
    if obj.data.users > 1 or not obj.data.polygons:
        return False
    work = Work(obj, surfaces)
    painted = False
    try:
        if not work.slots or not work.faces():
            return False
        cut_dirt(work, ground, float(weathering["dirt_height"]))
        for opening in openings:
            cut_streak(work, opening, ground)
        wear = weathering.get("edge_wear", True)
        if wear:
            cut_corners(work)
        work.bm.normal_update()
        corners = {e for e in work.bm.edges if is_outside_corner(e, work)} if wear else set()
        layer = work.bm.loops.layers.color.get(rules.LAYER) or work.bm.loops.layers.color.new(rules.LAYER)
        for face in work.bm.faces:
            if not work.weathers(face):
                for loop in face.loops:
                    loop[layer] = (0.0, 0.0, 0.0, 1.0)
                continue
            vertical = is_vertical(face)
            for loop in face.loops:
                on_corner = loop.edge in corners or loop.link_loop_prev.edge in corners
                co = loop.vert.co
                loop[layer] = rules.corner_colour((co.x, co.y, co.z), vertical, on_corner, weathering, openings, ground)
        painted = True
    finally:
        work.finish(painted)
    return painted


# Returns the material's Principled BSDF node, or None.
def principled(tree):
    for node in tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            return node
    return None


# Returns the colour input or output of a Mix node by name.
def colour_socket(sockets, name):
    for socket in sockets:
        if socket.name == name and socket.type == "RGBA":
            return socket
    return None


# Adds a Mix node in colour mode with a blend type, named after the step.
def mix_node(tree, name, blend, colour, x, y):
    node = tree.nodes.new("ShaderNodeMix")
    node.name = "%s_%s" % (NODE_PREFIX, name)
    node.label = "Weathering %s" % name
    node.data_type = "RGBA"
    node.blend_type = blend
    node.location = (x, y)
    colour_socket(node.inputs, "B").default_value = colour
    return node


# Blends the weathering layer into a material's base colour: dirt mixes towards brown, streaks darken, worn edges
# lighten. Done once; the source of the base colour stays linked into the first Mix node so it can be taken out.
def blend_material(mat):
    tree = mat.node_tree
    if tree is None or any(n.name.startswith(NODE_PREFIX) for n in tree.nodes):
        return
    bsdf = principled(tree)
    if bsdf is None:
        return
    base = bsdf.inputs["Base Color"]
    x, y = bsdf.location.x - 700, bsdf.location.y + 300
    attribute = tree.nodes.new("ShaderNodeVertexColor")
    attribute.name = NODE_PREFIX + "_layer"
    attribute.layer_name = rules.LAYER
    attribute.location = (x - 600, y)
    gamma = tree.nodes.new("ShaderNodeGamma")
    gamma.name = NODE_PREFIX + "_gamma"
    gamma.inputs["Gamma"].default_value = 1.0 / 2.2
    gamma.location = (x - 400, y)
    tree.links.new(attribute.outputs["Color"], gamma.inputs["Color"])
    parts = tree.nodes.new("ShaderNodeSeparateColor")
    parts.name = NODE_PREFIX + "_parts"
    parts.location = (x - 200, y)
    tree.links.new(gamma.outputs["Color"], parts.inputs["Color"])
    dirt = mix_node(tree, "dirt", "MIX", DIRT_COLOUR, x, y)
    streaks = mix_node(tree, "streaks", "MULTIPLY", STREAK_COLOUR, x + 200, y)
    wear = mix_node(tree, "wear", "SCREEN", WEAR_COLOUR, x + 400, y)
    if base.is_linked:
        tree.links.new(base.links[0].from_socket, colour_socket(dirt.inputs, "A"))
    else:
        colour_socket(dirt.inputs, "A").default_value = tuple(base.default_value)
    for node, channel, strength in ((dirt, "Red", 0.85), (streaks, "Green", 0.7), (wear, "Blue", 0.6)):
        scale = tree.nodes.new("ShaderNodeMath")
        scale.name = "%s_%s_amount" % (NODE_PREFIX, channel.lower())
        scale.operation = "MULTIPLY"
        scale.inputs[1].default_value = strength
        scale.location = (node.location.x, node.location.y - 250)
        tree.links.new(parts.outputs[channel], scale.inputs[0])
        tree.links.new(scale.outputs["Value"], node.inputs["Factor"])
    tree.links.new(colour_socket(dirt.outputs, "Result"), colour_socket(streaks.inputs, "A"))
    tree.links.new(colour_socket(streaks.outputs, "Result"), colour_socket(wear.inputs, "A"))
    tree.links.new(colour_socket(wear.outputs, "Result"), base)


# Takes the weathering blend out of a material and puts the base colour back as it was. Exporters call this, so
# file formats that read the Principled BSDF's inputs see the plain material.
def unblend_material(mat):
    tree = mat.node_tree
    if tree is None:
        return
    ours = [n for n in tree.nodes if n.name.startswith(NODE_PREFIX)]
    if not ours:
        return
    source = None
    dirt = tree.nodes.get(NODE_PREFIX + "_dirt")
    if dirt is not None:
        first = colour_socket(dirt.inputs, "A")
        if first is not None and first.is_linked:
            source = first.links[0].from_socket
    bsdf = principled(tree)
    for node in ours:
        tree.nodes.remove(node)
    if bsdf is not None and source is not None:
        tree.links.new(source, bsdf.inputs["Base Color"])


# Takes the weathering blend out of every material of the file.
def unblend_all():
    for mat in bpy.data.materials:
        unblend_material(mat)


BUILD_STEPS.register("weathering", Step(ORDER, "Weathering surfaces", run))
