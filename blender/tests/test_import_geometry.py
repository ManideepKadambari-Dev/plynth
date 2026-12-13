"""Imports of .blend models: instances made real, parts left out, render settings, packed images, shaders and
empty slots (issues 190, 191 and 194). Every source file is made by the test itself."""
import os
import types
import unittest

import bmesh
import bpy
import numpy as np

from cleanup_helpers import CleanupTest
from plynth import scene
from plynth.materials.sources import blend as blend_source

BOX_TRIANGLES = 12


# Starts an empty session to make a source file in.
def empty_session():
    bpy.ops.wm.read_factory_settings(use_empty=True)


# Adds a box mesh object of the given size standing on the floor at a place, in a collection (the scene's when
# none is given), and returns it.
def add_box(name, size, place=(0.0, 0.0, 0.0), collection=None):
    mesh = bpy.data.meshes.new(name)
    holder = bmesh.new()
    bmesh.ops.create_cube(holder, size=1.0)
    for vertex in holder.verts:
        vertex.co.x *= size[0]
        vertex.co.y *= size[1]
        vertex.co.z = (vertex.co.z + 0.5) * size[2]
    holder.to_mesh(mesh)
    holder.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = place
    (collection or bpy.context.scene.collection).objects.link(obj)
    return obj


# Adds a flat square of the given size, used as a particle emitter, and returns it.
def add_plane(name, size):
    mesh = bpy.data.meshes.new(name)
    half = size / 2.0
    mesh.from_pydata([(-half, -half, 0.0), (half, -half, 0.0), (half, half, 0.0), (-half, half, 0.0)], [],
                     [(0, 1, 2, 3)])
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Adds a collection to the scene and returns it; an excluded one is left out of the view layer.
def scene_collection(name, exclude=False):
    collection = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(collection)
    if exclude:
        bpy.context.view_layer.layer_collection.children[name].exclude = True
    return collection


# Adds a hair particle system to an object and returns its settings.
def add_hair(obj, name, count, render_type):
    obj.modifiers.new(name, "PARTICLE_SYSTEM")
    obj.particle_systems[-1].name = name
    settings = obj.particle_systems[-1].settings
    settings.name = name
    settings.type = "HAIR"
    settings.count = count
    settings.hair_length = 0.2
    settings.render_type = render_type
    return settings


class ImportGeometryTest(CleanupTest):
    # Saves the session as a source .blend file and returns its path.
    def save_source(self, name):
        path = self.path("in", name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)
        empty_session()
        return path

    # Cleans a source .blend file and returns the result, which must be ok.
    def clean(self, path):
        result = self.cleanup(path, "blend")
        self.assertTrue(result["ok"], result["error"])
        return result

    # Returns the messages of the warnings with a code.
    def messages(self, result, code):
        return [w["message"] for w in result["warnings"] if w["code"] == code]


class InstanceTests(ImportGeometryTest):
    # A dining set whose four chairs are instances of a collection outside the scene keeps the table and every
    # chair at its place.
    def test_collection_instances(self):
        empty_session()
        add_box("Table", (1.6, 0.9, 0.75))
        chair_source = bpy.data.collections.new("Chair")
        add_box("Chair", (0.45, 0.45, 0.9), collection=chair_source)
        for index, x in enumerate((-1.2, -0.4, 0.4, 1.2)):
            empty = bpy.data.objects.new("Chair.%d" % index, None)
            empty.instance_type = "COLLECTION"
            empty.instance_collection = chair_source
            empty.location = (x, 1.0, 0.0)
            bpy.context.scene.collection.objects.link(empty)
        result = self.clean(self.save_source("dining.blend"))
        output = result["output"]
        self.assertEqual(output["objects"], 5)
        self.assertEqual(output["triangles"], 5 * BOX_TRIANGLES)
        self.assertAlmostEqual(output["size"]["width"], 2.85, places=4)
        self.assertAlmostEqual(output["size"]["depth"], 1.0 + 0.45 / 2 + 0.9 / 2, places=4)
        self.assertAlmostEqual(output["size"]["height"], 0.9, places=4)
        self.assertEqual(self.messages(result, "geometry_not_kept"), [])
        self.assert_result_valid(result)

    # Leaves scattered by hair particles that show an object are made real, as many as a render shows, although
    # the viewport shows only half of them. The leaf itself sits in an excluded collection and stays out.
    def test_particle_instances(self):
        empty_session()
        sources = scene_collection("Sources", exclude=True)
        leaf = add_box("Leaf", (0.2, 0.1, 0.01), collection=sources)
        branch = add_plane("Branch", 2.0)
        settings = add_hair(branch, "Leaves", 10, "OBJECT")
        settings.instance_object = leaf
        settings.display_percentage = 50
        result = self.clean(self.save_source("leaves.blend"))
        output = result["output"]
        self.assertEqual(output["objects"], 11)
        self.assertEqual(output["triangles"], 2 + 10 * BOX_TRIANGLES)
        self.assert_result_valid(result)

    # Rocks placed by geometry nodes on three points of a line are made real; the host with no surface of its
    # own goes.
    def test_geometry_node_instances(self):
        empty_session()
        sources = scene_collection("Sources", exclude=True)
        rock = add_box("Rock", (0.5, 0.5, 0.5), collection=sources)
        group = bpy.data.node_groups.new("Scatter", "GeometryNodeTree")
        group.interface.new_socket("Geometry", in_out="INPUT", socket_type="NodeSocketGeometry")
        group.interface.new_socket("Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
        exit_node = group.nodes.new("NodeGroupOutput")
        line = group.nodes.new("GeometryNodeMeshLine")
        line.inputs["Count"].default_value = 3
        info = group.nodes.new("GeometryNodeObjectInfo")
        info.inputs["Object"].default_value = rock
        place = group.nodes.new("GeometryNodeInstanceOnPoints")
        group.links.new(line.outputs["Mesh"], place.inputs["Points"])
        group.links.new(info.outputs["Geometry"], place.inputs["Instance"])
        group.links.new(place.outputs["Instances"], exit_node.inputs[0])
        host = bpy.data.objects.new("Rocks", bpy.data.meshes.new("Rocks"))
        bpy.context.scene.collection.objects.link(host)
        host.modifiers.new("Scatter", "NODES").node_group = group
        add_box("Ground", (3.0, 3.0, 0.1), place=(0.0, 0.0, -0.1))
        result = self.clean(self.save_source("rocks.blend"))
        output = result["output"]
        self.assertEqual(output["objects"], 4)
        self.assertEqual(output["triangles"], 4 * BOX_TRIANGLES)
        self.assertAlmostEqual(output["size"]["height"], 2.5 + 0.1, places=4)
        self.assert_result_valid(result)

    # Hair drawn as strands cannot become a mesh and is named in geometry_not_kept; the rest imports.
    def test_hair_strands_named(self):
        empty_session()
        add_box("Head", (0.3, 0.3, 0.3))
        scalp = add_plane("Scalp", 0.3)
        add_hair(scalp, "Fur", 20, "PATH")
        result = self.clean(self.save_source("fur.blend"))
        messages = self.messages(result, "geometry_not_kept")
        self.assertEqual(len(messages), 1)
        self.assertIn("hair strands of Scalp (Fur)", messages[0])
        self.assert_result_valid(result)


class EngineHelperTests(ImportGeometryTest):
    # A file made for a game engine holds lower levels of detail on top of the model and a collision block around
    # it. Only the finest level is kept, and the warning names what was left out.
    def test_lods_and_collision_left_out(self):
        empty_session()
        add_box("Crate_LOD0", (1.0, 1.0, 1.0))
        add_box("Crate_LOD1", (1.0, 1.0, 1.0))
        add_box("Crate_LOD2", (1.0, 1.0, 1.0))
        add_box("UCX_Crate_01", (1.4, 1.4, 1.4))
        add_box("Lid", (1.0, 1.0, 0.1), place=(0.0, 0.0, 1.0))
        result = self.clean(self.save_source("crate.blend"))
        output = result["output"]
        self.assertEqual(output["objects"], 2)
        self.assertEqual(output["triangles"], 2 * BOX_TRIANGLES)
        self.assertAlmostEqual(output["size"]["width"], 1.0, places=4)
        self.assertAlmostEqual(output["size"]["height"], 1.1, places=4)
        messages = self.messages(result, "removed_objects")
        self.assertEqual(len(messages), 1)
        for name in ("Crate_LOD1", "Crate_LOD2", "UCX_Crate_01", "2 lower levels of detail", "1 collision shape"):
            self.assertIn(name, messages[0])

    # A model with one level of detail in its name, and a file of collision shapes alone, lose nothing.
    def test_single_level_and_shapes_alone_kept(self):
        empty_session()
        add_box("Crate_LOD1", (1.0, 1.0, 1.0))
        result = self.clean(self.save_source("one.blend"))
        self.assertEqual(result["output"]["objects"], 1)
        self.assertEqual(self.messages(result, "removed_objects"), [])
        empty_session()
        add_box("UCX_Crate_01", (1.0, 1.0, 1.0))
        result = self.clean(self.save_source("shape.blend"))
        self.assertEqual(result["output"]["objects"], 1)
        self.assertEqual(self.messages(result, "removed_objects"), [])


class LeftOutTests(ImportGeometryTest):
    # An excluded HighPoly collection, the objects of a second scene and an object in no scene stay out.
    def test_excluded_other_scene_and_orphan(self):
        empty_session()
        low = scene_collection("LowPoly")
        add_box("Body", (1.0, 1.0, 1.0), collection=low)
        add_box("Lid", (1.0, 1.0, 0.1), place=(0.0, 0.0, 1.0), collection=low)
        high = scene_collection("HighPoly", exclude=True)
        add_box("BodyHigh", (3.0, 3.0, 3.0), collection=high)
        spare = bpy.data.objects.new("Spare", add_box("SpareMesh", (5.0, 5.0, 5.0)).data)
        bpy.context.scene.collection.objects.unlink(bpy.data.objects["SpareMesh"])
        spare.use_fake_user = True
        turntable = bpy.data.scenes.new("Turntable")
        turntable.collection.objects.link(add_box("Stage", (10.0, 10.0, 0.1), collection=bpy.data.collections.new("S")))
        result = self.clean(self.save_source("box.blend"))
        output = result["output"]
        self.assertEqual(output["objects"], 2)
        self.assertEqual(output["triangles"], 2 * BOX_TRIANGLES)
        self.assertAlmostEqual(output["size"]["width"], 1.0, places=4)
        self.assertAlmostEqual(output["size"]["height"], 1.1, places=4)
        objects = self.open_asset()
        self.assertEqual(len(objects), 2)
        self.assertEqual(sorted(o.name for o in bpy.data.objects), ["chair_01", "chair_02"])

    # An object whose parent sits in an excluded collection keeps the place the parent gives it.
    def test_parent_left_out_keeps_place(self):
        empty_session()
        rig = scene_collection("Rig", exclude=True)
        holder = bpy.data.objects.new("Holder", None)
        holder.location = (5.0, 0.0, 0.0)
        rig.objects.link(holder)
        add_box("Base", (1.0, 1.0, 1.0))
        moved = add_box("Moved", (1.0, 1.0, 1.0))
        moved.parent = holder
        result = self.clean(self.save_source("rig.blend"))
        self.assertEqual(result["output"]["objects"], 2)
        self.assertAlmostEqual(result["output"]["size"]["width"], 6.0, places=4)

    # Modifiers are applied as a render shows them: subdivision at its render levels, a modifier off in the
    # viewport but on for renders is used, and one on in the viewport but off for renders is not.
    def test_render_settings(self):
        empty_session()
        smooth = add_box("Smooth", (1.0, 1.0, 1.0))
        subdivision = smooth.modifiers.new("Subdivision", "SUBSURF")
        subdivision.levels = 0
        subdivision.render_levels = 2
        doubled = add_box("Doubled", (1.0, 1.0, 1.0), place=(3.0, 0.0, 0.0))
        render_only = doubled.modifiers.new("Array", "ARRAY")
        render_only.count = 2
        render_only.show_viewport = False
        render_only.show_render = True
        single = add_box("Single", (1.0, 1.0, 1.0), place=(6.0, 0.0, 0.0))
        viewport_only = single.modifiers.new("Array", "ARRAY")
        viewport_only.count = 2
        viewport_only.show_viewport = True
        viewport_only.show_render = False
        result = self.clean(self.save_source("modifiers.blend"))
        self.assertEqual(result["output"]["triangles"], 6 * 16 * 2 + 2 * BOX_TRIANGLES + BOX_TRIANGLES)

    # Render settings are put back after a bake, and the bake of an export keeps the viewport settings.
    def test_render_settings_put_back(self):
        empty_session()
        smooth = add_box("Smooth", (1.0, 1.0, 1.0))
        subdivision = smooth.modifiers.new("Subdivision", "SUBSURF")
        subdivision.levels = 0
        subdivision.render_levels = 2
        with scene.render_settings([smooth]):
            self.assertEqual(subdivision.levels, 2)
        self.assertEqual(subdivision.levels, 0)
        scene.bake_modifiers([smooth])
        self.assertEqual(len(smooth.data.polygons), 6)


class MaterialSourceTests(ImportGeometryTest):
    # Writes a 4 by 4 picture in a format and returns the packed image.
    def packed_image(self, name, file_format, ending, float_buffer=False):
        path = self.path("in", name + ending)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        image = bpy.data.images.new(name, 4, 4, float_buffer=float_buffer)
        pixels = np.full((4, 4, 4), 0.25, dtype=np.float32)
        image.pixels.foreach_set(pixels.ravel())
        image.filepath_raw = path
        image.file_format = file_format
        image.save()
        bpy.data.images.remove(image)
        packed = bpy.data.images.load(path, check_existing=False)
        packed.pack()
        return packed

    # Packed TGA and EXR pictures are written byte for byte with their own ending, named by their content.
    def test_packed_images_keep_format(self):
        empty_session()
        ctx = types.SimpleNamespace(work_folder=self.path("work"), state={})
        for name, file_format, ending in (("bark", "TARGA", ".tga"), ("height", "OPEN_EXR", ".exr")):
            image = self.packed_image(name, file_format, ending, float_buffer=ending == ".exr")
            data = bytes(image.packed_file.data)
            path = blend_source.image_file(ctx, image, self.path("in"))
            self.assertTrue(path.endswith(ending), path)
            self.assertTrue(os.path.basename(path).startswith(name + "_"), path)
            with open(path, "rb") as handle:
                self.assertEqual(handle.read(), data)

    # Metallic, translucent, subsurface, sheen and toon shaders are read as a Principled BSDF.
    def test_more_shaders_read(self):
        empty_session()
        cases = {
            "ShaderNodeBsdfMetallic": {"Metallic": 1.0},
            "ShaderNodeBsdfTranslucent": {"Roughness": 1.0, "Metallic": 0.0},
            "ShaderNodeSubsurfaceScattering": {"Subsurface Weight": 1.0},
            "ShaderNodeBsdfSheen": {"Sheen Weight": 1.0},
            "ShaderNodeBsdfToon": {"Roughness": 1.0},
        }
        for kind, values in cases.items():
            material = bpy.data.materials.new(kind)
            material.use_nodes = True
            tree = material.node_tree
            for node in [n for n in tree.nodes if n.bl_idname == "ShaderNodeBsdfPrincipled"]:
                tree.nodes.remove(node)
            shader = tree.nodes.new(kind)
            color = "Base Color" if "Base Color" in shader.inputs else "Color"
            shader.inputs[color].default_value = (0.6, 0.3, 0.1, 1.0)
            output = next(n for n in tree.nodes if n.bl_idname == "ShaderNodeOutputMaterial")
            tree.links.new(shader.outputs[0], output.inputs["Surface"])
            principled = blend_source.readable_principled(tree)
            self.assertIsNotNone(principled, kind)
            for name, value in values.items():
                self.assertAlmostEqual(principled.inputs[name].default_value, value, places=5, msg=kind)
            tinted = "Sheen Tint" if kind == "ShaderNodeBsdfSheen" else "Base Color"
            self.assertAlmostEqual(principled.inputs[tinted].default_value[0], 0.6, places=5, msg=kind)


class EmptySlotTests(ImportGeometryTest):
    # Faces on an empty slot get Default, and the parts list names every slot in slot order.
    def test_empty_slot_gets_default(self):
        empty_session()
        box = add_box("Crate", (1.0, 1.0, 1.0))
        wood = bpy.data.materials.new("Wood")
        box.data.materials.append(wood)
        box.data.materials.append(None)
        for polygon in box.data.polygons:
            polygon.material_index = 1 if polygon.index % 2 else 0
        result = self.clean(self.save_source("crate.blend"))
        parts = result["output"]["parts"]
        self.assertEqual(len(parts), 1)
        self.assertEqual(parts[0]["materials"], ["Wood", "Default"])
        self.assertIn("Default", result["output"]["materials"])
        objects = self.open_asset()
        self.assertEqual([slot.material.name for slot in objects[0].material_slots], ["Wood", "Default"])


if __name__ == "__main__":
    unittest.main()
