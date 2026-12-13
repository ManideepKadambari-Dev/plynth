import bmesh
import bpy
import numpy as np

from . import Step
from . import lighten_rules as rules
from . import texture_budget
from ..materials import colour_layers
from ..registry import EXPORT_STEPS

ORDER = 27
BASE_PROPERTY = "plynth_base_slot"
# Node properties that only place or show a node in the editor, left out of a material's print.
EDITOR_PROPERTIES = {"rna_type", "name", "location", "location_absolute", "width", "width_hidden", "height",
                     "dimensions", "select", "show_options", "show_preview", "hide", "show_texture",
                     "use_custom_color", "color", "parent", "inputs", "outputs", "internal_links", "type",
                     "bl_idname", "bl_label", "bl_description", "bl_icon", "bl_static_type", "bl_width_default",
                     "bl_width_min", "bl_width_max", "bl_height_default", "bl_height_min", "bl_height_max",
                     "warning_propagation", "color_tag"}
# Nodes that name a UV map or attribute by its name.
NAMING_PROPERTIES = ("uv_map", "attribute_name", "layer_name")


# Returns a value that compares equal for equal pictures: the hash of the file's bytes or of the packed data.
def image_print(image):
    if image is None:
        return None
    if image.packed_file is not None:
        import hashlib
        return ["packed", hashlib.sha1(bytes(image.packed_file.data)).hexdigest(), image.colorspace_settings.name,
                image.alpha_mode]
    path = bpy.path.abspath(image.filepath)
    try:
        content = texture_budget.content_hash(path)
    except OSError:
        return ["datablock", image.name]
    return ["file", content, image.colorspace_settings.name, image.alpha_mode, image.source]


# Returns a plain value of one property of a node or material for a print.
def property_value(owner, prop):
    value = getattr(owner, prop.identifier, None)
    if prop.type == "POINTER":
        if isinstance(value, bpy.types.Image):
            return image_print(value)
        return getattr(value, "name", None)
    if hasattr(value, "__len__") and not isinstance(value, str):
        return [round(float(v), 7) if isinstance(v, float) else v for v in value]
    return round(value, 7) if isinstance(value, float) else value


# Returns a print of a material that is equal for two materials that look the same: its settings, every node with
# its settings and unlinked input values, every picture by content and every link. None when the material cannot be
# printed, so its slot is never merged.
def material_print(material):
    try:
        found = {"settings": [property_value(material, p) for p in material.bl_rna.properties
                              if p.identifier in ("blend_method", "surface_render_method", "use_backface_culling",
                                                  "alpha_threshold", "displacement_method", "diffuse_color",
                                                  "roughness", "metallic", "use_transparency_overlap",
                                                  "use_screen_refraction", "pass_index")],
                 "custom": sorted((k, str(material[k])) for k in material.keys()),
                 "nodes": [], "links": []}
        tree = material.node_tree if material.use_nodes else None
        if tree is None:
            return found
        for node in sorted(tree.nodes, key=lambda n: n.name):
            values = [node.name, node.bl_idname]
            for prop in node.bl_rna.properties:
                if prop.identifier not in EDITOR_PROPERTIES and prop.type != "COLLECTION":
                    values.append([prop.identifier, property_value(node, prop)])
            for socket in node.inputs:
                if not socket.is_linked and hasattr(socket, "default_value"):
                    value = socket.default_value
                    if hasattr(value, "__len__"):
                        value = [round(float(v), 7) for v in value]
                    elif isinstance(value, float):
                        value = round(value, 7)
                    values.append([socket.identifier, value])
            found["nodes"].append(values)
        found["links"] = sorted([link.from_node.name, link.from_socket.identifier, link.to_node.name,
                                 link.to_socket.identifier] for link in tree.links if link.is_valid)
        return found
    except Exception:
        return None


# Merges the slots of one placed asset's mesh whose materials look the same into the first of them, so the engine
# draws them in one call. Building surfaces keep their slots (the user picks their materials by slot), and so do
# part slots and objects whose materials sit on the object. Returns the number of slots taken away.
def merge_equal_slots(obj, prints):
    mesh = obj.data
    if not obj.get("plynth_asset") or len(mesh.materials) < 2:
        return 0
    if any(slot.link == "OBJECT" for slot in obj.material_slots):
        return 0
    found = []
    for material in mesh.materials:
        if material is None or material.get(BASE_PROPERTY):
            found.append(None)
            continue
        if material.name not in prints:
            prints[material.name] = material_print(material)
        found.append(prints[material.name])
    targets = rules.merge_targets(found)
    gone = [index for index, target in enumerate(targets) if target != index]
    if not gone:
        return 0
    count = len(mesh.polygons)
    indexes = np.zeros(count, dtype=np.int64)
    if count:
        mesh.polygons.foreach_get("material_index", indexes)
    mesh.polygons.foreach_set("material_index", rules.remap_slots(indexes, targets).astype(np.int32))
    for index in sorted(gone, reverse=True):
        mesh.materials.pop(index=index)
    mesh.update()
    return len(gone)


# Removes the faces of a mesh that are exact copies of another face (the same points, slot and UVs). A mesh with
# custom normals is left as it is, since taking faces out could change them. Returns the number of faces removed and
# the triangles they held.
def remove_duplicate_faces(obj):
    mesh = obj.data
    if len(mesh.polygons) < 2 or getattr(mesh, "has_custom_normals", False):
        return 0, 0
    corners = len(mesh.loops)
    points = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    loop_vertices = np.zeros(corners, dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_vertices)
    starts = np.zeros(len(mesh.polygons), dtype=np.int64)
    totals = np.zeros(len(mesh.polygons), dtype=np.int64)
    slots = np.zeros(len(mesh.polygons), dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    mesh.polygons.foreach_get("loop_total", totals)
    mesh.polygons.foreach_get("material_index", slots)
    layers = []
    for layer in mesh.uv_layers:
        uv = np.zeros(corners * 2, dtype=np.float64)
        layer.uv.foreach_get("vector", uv)
        layers.append(uv.reshape(-1, 2))
    gone = rules.duplicate_faces(points.reshape(-1, 3)[loop_vertices], starts, totals, slots, layers)
    if not gone:
        return 0, 0
    triangles = int(sum(int(totals[i]) - 2 for i in gone))
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bm.faces.ensure_lookup_table()
        bmesh.ops.delete(bm, geom=[bm.faces[i] for i in gone], context="FACES")
        bm.to_mesh(mesh)
    finally:
        bm.free()
    mesh.update()
    return len(gone), triangles


# Returns the names of the UV maps and attributes the object's materials read by name.
def named_layers(obj):
    used = set()
    for material in obj.data.materials:
        tree = material.node_tree if material is not None and material.use_nodes else None
        if tree is None:
            continue
        for node in tree.nodes:
            for name in NAMING_PROPERTIES:
                value = getattr(node, name, None)
                if isinstance(value, str) and value:
                    used.add(value)
    return used


# Removes the UV maps and colour layers at the end of a mesh's lists that no material reads: not the one the
# pictures are drawn with, not one a node names, and not Plynth's own. Returns (UV maps, colour layers) removed.
def remove_unused_layers(obj):
    mesh = obj.data
    used = named_layers(obj)
    uv_layers = mesh.uv_layers
    shown = {layer.name for layer in uv_layers if layer.active_render}
    uv_gone = rules.trailing_unused([layer.name for layer in uv_layers], used | shown)
    for name in uv_gone:
        uv_layers.remove(uv_layers[name])
    colours = mesh.color_attributes
    colour_gone = rules.trailing_unused([layer.name for layer in colours], used, colour_layers.marked_names(mesh))
    for name in colour_gone:
        colours.remove(colours[name])
    return len(uv_gone), len(colour_gone)


# Takes from every exported mesh what costs an engine but shows nothing (issue 182): slots of a placed asset whose
# materials look the same become one, exact copies of a face go, and UV maps and colour layers no material reads go.
# Runs unless the job's shaping turns lighten off. What it took is kept in ctx.state["lighten_cuts"].
def run(ctx):
    cuts = {"merged_slots": 0, "duplicate_faces": 0, "duplicate_triangles": 0, "unused_uv_layers": 0,
            "unused_colour_layers": 0}
    ctx.state["lighten_cuts"] = cuts
    if (ctx.params.get("shaping") or {}).get("lighten", True) is False:
        return
    prints = {}
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH":
            continue
        cuts["merged_slots"] += merge_equal_slots(obj, prints)
        faces, triangles = remove_duplicate_faces(obj)
        cuts["duplicate_faces"] += faces
        cuts["duplicate_triangles"] += triangles
        uv_gone, colour_gone = remove_unused_layers(obj)
        cuts["unused_uv_layers"] += uv_gone
        cuts["unused_colour_layers"] += colour_gone


EXPORT_STEPS.register("lighten", Step(ORDER, "Taking out what the engine would not show", run))
