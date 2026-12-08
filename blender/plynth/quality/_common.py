import re
from contextlib import contextmanager

import numpy as np

NAME_PATTERN = re.compile(r"[A-Za-z0-9_]+")
CONSTANT_SIZE = 4
_shared = None


# Returns the plan id stored on an object, or None.
def plan_id(obj):
    return obj.get("plynth_id") or None


# Returns every exported object: the building meshes then the collision meshes.
def exported_objects(ctx):
    return list(ctx.state["meshes"]) + list(ctx.state["collision"])


# Returns the Principled shader of a material, or None.
def principled(material):
    tree = material.node_tree
    if tree is None:
        return None
    for node in tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            return node
    return None


# Returns every node that feeds an input socket, following links backwards through any node.
def upstream_nodes(socket):
    found = []
    pending = [link.from_node for link in socket.links]
    while pending:
        node = pending.pop()
        if node in found:
            continue
        found.append(node)
        for entry in node.inputs:
            pending.extend(link.from_node for link in entry.links)
    return found


# Says what feeds the base color of a material. Returns (kind, detail): "image" with the image, "empty" for an
# image node without an image, "procedural" with the node's label, "flat" for a plain color value and "none"
# when there is no Principled shader.
def base_color_source(material):
    shader = principled(material)
    if shader is None:
        return "none", None
    nodes = upstream_nodes(shader.inputs["Base Color"])
    images = [n for n in nodes if n.type == "TEX_IMAGE"]
    for node in images:
        if node.image is not None:
            return "image", node.image
    if images:
        return "empty", None
    for node in nodes:
        if node.type.startswith("TEX_") or node.type == "GROUP":
            return "procedural", node.bl_label
    return "flat", None


# Returns the image nodes of a material that hold an image.
def image_nodes(material):
    tree = material.node_tree
    if tree is None:
        return []
    return [n for n in tree.nodes if n.type == "TEX_IMAGE" and n.image is not None]


# Reads the UVs of one map as float64 numbers of shape (loops, 2). Blender keeps UVs as float32, so they are read
# in that form, which is many times quicker, and widened after: the numbers are exactly the ones a float64 read gives.
def read_uvs(mesh, layer):
    uv = np.empty(len(mesh.loops) * 2, dtype=np.float32)
    layer.uv.foreach_get("vector", uv)
    return uv.astype(np.float64).reshape(-1, 2)


# Reads count whole numbers of one property of every item of a Blender collection as int64. Blender keeps them as
# 32 bit numbers, so they are read in that form and widened after, which gives the same numbers many times quicker.
def read_ints(collection, name, count):
    values = np.empty(count, dtype=np.int32)
    collection.foreach_get(name, values)
    return values.astype(np.int64)


# Reads the vertex positions of a mesh as float64 numbers of shape (vertices, 3), the same way as read_uvs.
def read_points(mesh):
    points = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
    mesh.vertices.foreach_get("co", points)
    return points.astype(np.float64).reshape(-1, 3)


# Keeps what the checks read from each mesh while the block runs, so the second check that asks for the same
# numbers gets them without reading the mesh again. Only used around the scene checks, which change no mesh.
@contextmanager
def sharing():
    global _shared
    _shared = {}
    try:
        yield
    finally:
        _shared = None


# Returns make() for a mesh, or the answer kept for the same mesh and kind while sharing() runs. Callers must not
# change the arrays they get.
def shared(mesh, kind, make):
    if _shared is None:
        return make()
    key = (mesh.as_pointer(), kind)
    if key not in _shared:
        _shared[key] = make()
    return _shared[key]


# Returns the polygon areas of a mesh as (uv areas, areas in square metres) arrays, or None without a UV map.
def polygon_areas(mesh):
    return shared(mesh, "polygon_areas", lambda: read_polygon_areas(mesh))


# Reads the polygon areas of a mesh for polygon_areas.
def read_polygon_areas(mesh):
    layer = mesh.uv_layers.active or (mesh.uv_layers[0] if len(mesh.uv_layers) else None)
    if layer is None or len(mesh.polygons) == 0:
        return None
    mesh.calc_loop_triangles()
    triangles = len(mesh.loop_triangles)
    if triangles == 0:
        return None
    tri_loops = read_ints(mesh.loop_triangles, "loops", triangles * 3)
    tri_polygon = read_ints(mesh.loop_triangles, "polygon_index", triangles)
    corners = read_uvs(mesh, layer)[tri_loops.reshape(-1, 3)]
    first = corners[:, 1] - corners[:, 0]
    second = corners[:, 2] - corners[:, 0]
    tri_area = np.abs(first[:, 0] * second[:, 1] - first[:, 1] * second[:, 0]) * 0.5
    uv_area = np.bincount(tri_polygon, weights=tri_area, minlength=len(mesh.polygons))
    area = np.empty(len(mesh.polygons), dtype=np.float64)
    mesh.polygons.foreach_get("area", area)
    return uv_area, area


# Returns the material index of every polygon of a mesh as an array.
def polygon_materials(mesh):
    return shared(mesh, "polygon_materials", lambda: read_polygon_materials(mesh))


# Reads the material index of every polygon of a mesh for polygon_materials.
def read_polygon_materials(mesh):
    if not len(mesh.polygons):
        return np.zeros(0, dtype=np.int64)
    return read_ints(mesh.polygons, "material_index", len(mesh.polygons))
