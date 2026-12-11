import json
import os
import struct
import traceback

import bpy

from . import file_format
from . import reuse_rules
from .reuse_rules import Digest

SIMPLE_TYPES = ("BOOLEAN", "INT", "FLOAT", "STRING", "ENUM")
# Properties that only say where a node sits in the editor or what is selected; no writer reads them.
SKIPPED = {"rna_type", "select", "location", "width", "height", "dimensions", "width_hidden", "show_options",
           "show_preview", "show_texture", "hide", "name", "session_uid", "is_evaluated", "original", "users",
           "use_fake_user", "tag", "is_runtime_data", "preview", "bl_description", "bl_icon", "bl_label",
           "bl_width_default", "bl_width_min", "bl_width_max", "bl_height_default", "bl_height_min", "bl_height_max"}
SKIPPED_ATTRIBUTES = (".select", ".hide", ".uv_seam")


# Returns the reuse record of the job, or None when it has none.
def record_of(ctx):
    reuse = ctx.params.get("reuse")
    return reuse if isinstance(reuse, dict) else None


# Returns the simple values of an RNA struct as a list of (name, value) in name order. A property that cannot be read
# is left out; the same struct always gives the same list.
def rna_values(struct_):
    found = []
    for prop in sorted(struct_.bl_rna.properties, key=lambda p: p.identifier):
        if prop.identifier in SKIPPED or prop.type not in SIMPLE_TYPES:
            continue
        try:
            value = getattr(struct_, prop.identifier)
        except (AttributeError, RuntimeError, TypeError, ValueError):
            continue
        if prop.type == "ENUM" and prop.is_enum_flag:
            value = sorted(value)
        elif getattr(prop, "is_array", False) or hasattr(value, "__len__") and not isinstance(value, str):
            try:
                value = [list(v) if hasattr(v, "__len__") else v for v in value]
            except TypeError:
                pass
        found.append((prop.identifier, value))
    return found


# Returns the custom properties of an ID or object as sorted (key, value) pairs, with arrays and groups turned into
# plain lists and dictionaries.
def custom_values(item):
    found = []
    try:
        keys = sorted(item.keys())
    except (AttributeError, TypeError):
        return found
    for key in keys:
        found.append((key, plain(item[key])))
    return found


# Turns a custom property value into JSON friendly numbers, text, lists and dictionaries.
def plain(value):
    if hasattr(value, "to_dict"):
        return plain(value.to_dict())
    if hasattr(value, "to_list"):
        return plain(value.to_list())
    if isinstance(value, dict):
        return {str(k): plain(v) for k, v in sorted(value.items(), key=lambda pair: str(pair[0]))}
    if isinstance(value, (list, tuple)):
        return [plain(v) for v in value]
    return value if isinstance(value, (int, float, str, bool)) or value is None else repr(value)


# Adds one value to the digest under a label, as JSON text with exact numbers.
def add_json(digest, label, value):
    digest.text(label, json.dumps(value, sort_keys=True, default=repr))


# Adds the exact numbers of a 4 by 4 matrix.
def add_matrix(digest, label, matrix):
    digest.data(label, struct.pack("<16d", *[matrix[row][column] for row in range(4) for column in range(4)]))


# Adds what a node holds: its type and name, its simple settings, every input's value and link state, and the picture it
# shows.
def add_node(digest, node, depth, textures_at):
    digest.text("node", node.bl_idname, node.name, node.label, node.mute)
    add_json(digest, "node_values", rna_values(node))
    for socket in node.inputs:
        value = getattr(socket, "default_value", None)
        if value is not None and hasattr(value, "__len__"):
            value = list(value)
        add_json(digest, "input", [socket.identifier, socket.is_linked, value])
    image = getattr(node, "image", None)
    if image is not None:
        digest.text("image", image.colorspace_settings.name, image.alpha_mode, image.source)
        digest.text("image_file", textures_at(image))
    group = getattr(node, "node_tree", None)
    if group is not None and depth < 4:
        add_tree(digest, group, depth + 1, textures_at)


# Adds a node tree: its nodes in name order and its links.
def add_tree(digest, tree, depth, textures_at):
    digest.text("tree", tree.name, len(tree.nodes))
    for node in sorted(tree.nodes, key=lambda n: n.name):
        add_node(digest, node, depth, textures_at)
    links = sorted((l.from_node.name, l.from_socket.identifier, l.to_node.name, l.to_socket.identifier) for l in tree.links)
    add_json(digest, "links", links)


# Adds a material: its settings, custom properties and node tree.
def add_material(digest, material, textures_at):
    digest.text("material", material.name)
    add_json(digest, "material_values", rna_values(material))
    add_json(digest, "material_props", custom_values(material))
    if material.node_tree is not None:
        add_tree(digest, material.node_tree, 0, textures_at)


# Adds the mesh of an object as exact numbers: points, corners, faces, every attribute and UV map, the shading
# normals, the edges and the material slots.
def add_mesh(digest, obj):
    import numpy as np
    from .mesh_hash import corner_normals
    from .share_repeats import read_attribute
    mesh = obj.data
    points = np.zeros(len(mesh.vertices) * 3, dtype=np.float64)
    mesh.vertices.foreach_get("co", points)
    digest.array("points", points)
    corners = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", corners)
    digest.array("corners", corners)
    edges = np.zeros(len(mesh.edges) * 2, dtype=np.int64)
    mesh.edges.foreach_get("vertices", edges)
    digest.array("edges", edges)
    starts = np.zeros(len(mesh.polygons), dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    digest.array("starts", starts)
    digest.array("normals", corner_normals(mesh))
    for attribute in sorted(mesh.attributes, key=lambda a: a.name):
        if attribute.name == "position" or attribute.name.startswith(SKIPPED_ATTRIBUTES):
            continue
        values = read_attribute(attribute)
        digest.text("attribute", attribute.name, attribute.domain, attribute.data_type)
        if values is not None:
            digest.array("attribute", values)
    digest.text("uv_maps", *[layer.name for layer in mesh.uv_layers])
    add_json(digest, "mesh_props", custom_values(mesh))
    add_json(digest, "modifiers", [[m.name, m.type, rna_values(m)] for m in obj.modifiers])


# Adds one object: its name, place, custom properties and what its data holds (a mesh, a light or an empty).
def add_object(digest, obj, textures_at, seen):
    digest.text("object", obj.name, obj.type, obj.parent.name if obj.parent else "", obj.parent_type)
    add_matrix(digest, "matrix_world", obj.matrix_world)
    add_matrix(digest, "matrix_local", obj.matrix_local)
    add_json(digest, "object_values", rna_values(obj))
    add_json(digest, "object_props", custom_values(obj))
    if obj.type == "MESH":
        add_mesh(digest, obj)
        for slot in obj.material_slots:
            digest.text("slot", slot.link, slot.material.name if slot.material else "")
            if slot.material is not None and slot.material.name not in seen:
                seen.add(slot.material.name)
                add_material(digest, slot.material, textures_at)
    elif obj.type == "LIGHT" and obj.data is not None:
        add_json(digest, "light_values", rna_values(obj.data))
        add_json(digest, "light_props", custom_values(obj.data))


# Returns the hash of everything a file written from these objects depends on, or None when it cannot be worked out
# (the file is then written as usual and has no hash). Takes in the format, the textures-inside switch, Blender's
# version, the package's code and, for each object, its exact mesh, place, custom properties and materials; a picture
# is named by its place relative to the file, and its bytes join in when they go inside the file.
def file_hash(ctx, objects, target):
    try:
        embed = file_format.embeds(ctx.params)
        digest = Digest("file", file_format.format_of(ctx.params), embed, bpy.app.version_string, len(objects))
        if ctx.params.get("lod_groups"):
            digest.text("lod_groups", sum(1 for o in objects if o.get("plynth_kind") == "lod"))
        scene = bpy.context.scene
        add_json(digest, "scene", [rna_values(scene.unit_settings), scene.render.fps, scene.render.fps_base,
                                   scene.frame_start, scene.frame_end])
        folder = os.path.dirname(os.path.abspath(target))
        bytes_of = {}

        def textures_at(image):
            path = os.path.abspath(bpy.path.abspath(image.filepath)) if image.filepath else ""
            name = os.path.relpath(path, folder).replace("\\", "/") if path else ""
            if embed and path:
                if path not in bytes_of:
                    bytes_of[path] = reuse_rules.file_sha1(path) or "missing"
                name += "|" + bytes_of[path]
            return name

        seen = set()
        for obj in objects:
            add_object(digest, obj, textures_at, seen)
        return digest.hex()
    except Exception:
        traceback.print_exc()
        return None


# Writes one file through writer(), or copies the last export's file when the record holds its name with the hash of
# what it is made from. Returns (hash, reused); the hash is None when it could not be worked out. Reuse is only
# tried when the job has a record.
def write_or_copy(ctx, name, objects, target, writer):
    wanted = file_hash(ctx, objects, target)
    reused = False
    if wanted is not None and record_of(ctx) is not None:
        reused = reuse_rules.copy_old(record_of(ctx), ctx.params["textures_folder"], "files", name, wanted, target)
    if not reused:
        writer()
    return wanted, reused


# Puts the hash and the reused flag of a written file on its entry for the result.
def mark(entry, wanted, reused):
    if wanted:
        entry["hash"] = wanted
    if reused:
        entry["reused"] = True
