import bmesh
import bpy

SHAPING = {"remove_hidden_faces": False, "instances": False, "split_by_floor": False, "translucent_apart": False,
           "max_mesh_slots": 0, "pack_orm": False, "instances_file": None, "floors": [], "translucent_slots": []}
TEXTURE_BUDGET = {"max_size": 2048, "small_item_max_size": 1024, "small_item_size": 0.5}
FLOORS = [{"id": "f1", "bottom": 0.0, "top": 3.0}, {"id": "f2", "bottom": 3.0, "top": 6.0}]


# Returns a shaping dictionary of the export job: the defaults with the given words changed.
def shaping(**words):
    found = dict(SHAPING)
    found["floors"] = []
    found["translucent_slots"] = []
    found.update(words)
    return found


# Makes a plain material with the name, or returns the one that has it.
def material(name):
    found = bpy.data.materials.get(name)
    if found is None:
        found = bpy.data.materials.new(name)
        found.use_nodes = True
    return found


# Makes a box mesh object with the name around a centre, with the materials on its faces in turn.
def add_box(name, centre, half, materials=(), collections=None):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=2.0)
    for vert in bm.verts:
        vert.co.x = vert.co.x * half[0] + centre[0]
        vert.co.y = vert.co.y * half[1] + centre[1]
        vert.co.z = vert.co.z * half[2] + centre[2]
    mesh = bpy.data.meshes.new(name)
    for mat in materials:
        mesh.materials.append(material(mat))
    if materials:
        for number, face in enumerate(bm.faces):
            face.material_index = number % len(materials)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    for collection in collections if collections is not None else [bpy.context.scene.collection]:
        collection.objects.link(obj)
    return obj


# Makes an asset collection of two boxes (a seat and a leg) that is not part of the scene, and returns it. Its
# size is 0.6 by 0.6 by 0.5 m, not small. With size small it is a cup of 0.08 m.
def add_asset(name, small=False):
    collection = bpy.data.collections.new(name)
    scale = 0.1 if small else 1.0
    add_box(name + "_seat", (0.1 * scale, 0.3 * scale, 0.45 * scale), (0.3 * scale, 0.3 * scale, 0.05 * scale),
            ["Fabric"], [collection])
    add_box(name + "_leg", (0.1 * scale, 0.3 * scale, 0.2 * scale), (0.05 * scale, 0.05 * scale, 0.2 * scale),
            ["Wood"], [collection])
    return collection


# Places an asset: an empty that instances the collection, with the properties the build gives it.
def place(name, asset, kind, plan_id, location=(0.0, 0.0, 0.0), rotation=0.0, scale=(1.0, 1.0, 1.0)):
    empty = bpy.data.objects.new(name, None)
    empty.instance_type = "COLLECTION"
    empty.instance_collection = bpy.data.collections[asset]
    empty.location = location
    empty.rotation_euler = (0.0, 0.0, rotation)
    empty.scale = scale
    empty["plynth_id"] = plan_id
    empty["plynth_kind"] = kind
    empty["plynth_asset"] = asset
    bpy.context.scene.collection.objects.link(empty)
    return empty


# Makes the world collision box of a placed item, the way the build does: kind collision, pointing at the empty.
def add_collision(empty):
    obj = add_box(empty.name + "_Collision_00", (0.0, 0.0, 0.25), (0.3, 0.3, 0.25))
    obj["plynth_kind"] = "collision"
    obj["plynth_id"] = empty["plynth_id"]
    obj["plynth_collision_for"] = empty.name
    return obj


# Starts an empty file with a slab (the building) and returns the slab.
def start_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    slab = add_box("f1_Slab", (0.0, 0.0, -0.1), (3.0, 3.0, 0.1), ["Wall_a"])
    slab["plynth_kind"] = "slab"
    slab["plynth_id"] = ""
    return slab
