import bmesh
import bpy
import numpy as np

SHAPING = {"remove_hidden_faces": True, "instances": False, "split_by_floor": False, "translucent_apart": False,
           "max_mesh_slots": 0, "pack_orm": False, "instances_file": None, "floors": [], "translucent_slots": []}
TEXTURE_BUDGET = {"max_size": 2048, "small_item_max_size": 1024, "small_item_size": 0.5}


# Starts an empty scene.
def empty_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


# Adds a box mesh object from its low and high corners, of the building kind given, and returns it.
def add_box(name, low, high, kind, asset=None, material=None):
    mesh = bpy.data.meshes.new(name)
    holder = bmesh.new()
    bmesh.ops.create_cube(holder, size=1.0)
    for vertex in holder.verts:
        for axis in range(3):
            vertex.co[axis] = low[axis] if vertex.co[axis] < 0 else high[axis]
    holder.to_mesh(mesh)
    holder.free()
    return add_object(name, mesh, kind, asset, material)


# Adds a mesh made of the given vertices and faces (lists of vertex numbers) and returns the object.
def add_polygons(name, vertices, faces, kind, asset=None, material=None):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    return add_object(name, mesh, kind, asset, material)


# Links a new object holding the mesh to the scene and gives it its kind, asset and material.
def add_object(name, mesh, kind, asset, material):
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    obj["plynth_kind"] = kind
    if asset:
        obj["plynth_asset"] = asset
    if material is not None:
        obj.data.materials.append(material)
    return obj


# Returns the vertices and faces of a wall 4 m wide and 3 m high, 0.2 m thick, with a window opening of 1 m by
# 1 m in it: one closed surface with the four reveal faces inside the opening.
def wall_with_opening():
    vertices = []
    for y in (-0.1, 0.1):
        vertices += [(0, y, 0), (4, y, 0), (4, y, 3), (0, y, 3), (1.5, y, 1), (2.5, y, 1), (2.5, y, 2), (1.5, y, 2)]
    front, back = 0, 8
    faces = []
    for a, b, c, d in ((0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
        faces.append([front + a, front + b, front + c, front + d])
        faces.append([back + a, back + d, back + c, back + b])
    for p, q in ((0, 1), (1, 2), (2, 3), (3, 0)):
        faces.append([back + p, back + q, front + q, front + p])
    for p, q in ((4, 5), (5, 6), (6, 7), (7, 4)):
        faces.append([front + p, front + q, back + q, back + p])
    return vertices, faces


# Writes a picture of one gray value (0 to 1 in every channel) with the given size, as data (no color change).
def write_gray(path, width, height, value=0.5):
    image = bpy.data.images.new("plynth_test_gray", width, height, alpha=False, float_buffer=False, is_data=True)
    try:
        pixels = np.full((height, width, 4), value, dtype=np.float32)
        pixels[:, :, 3] = 1.0
        image.pixels.foreach_set(pixels.ravel())
        image.filepath_raw = path
        image.file_format = "PNG"
        image.save()
    finally:
        bpy.data.images.remove(image)


# Reads a picture file as data and returns its size and its pixels as an array of height rows and width columns
# by four channels.
def read_picture(path):
    image = bpy.data.images.load(path, check_existing=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        width, height = int(image.size[0]), int(image.size[1])
        pixels = np.zeros(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(pixels)
        return (width, height), pixels.reshape(height, width, 4)
    finally:
        bpy.data.images.remove(image)
