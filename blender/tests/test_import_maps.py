import os
import unittest

import bpy

from blend_helpers import image_node, new_material, node, plain_material, write_noise_png
from cleanup_helpers import CleanupTest
from plynth.cleanup import material_maps as maps_step


# Adds one cube with the materials in its slots and returns it.
def add_cube(name, materials, x=0.0):
    bpy.ops.mesh.primitive_cube_add(size=0.5, location=(x, 0, 0.25))
    cube = bpy.context.active_object
    cube.name = name
    cube.data.name = name
    for material in materials:
        cube.data.materials.append(material)
    return cube


class ImportMapsTest(CleanupTest):
    # Saves the current scene as a .blend source and cleans it. Returns the result.
    def clean_scene(self, **overrides):
        source = self.path("in", "model.blend")
        os.makedirs(os.path.dirname(source), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=source, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return self.cleanup(source, "blend", **overrides)

    # Returns the material_maps entry of a material by name.
    def entry(self, result, name):
        return next(e for e in result["output"]["material_maps"] if e["name"] == name)

    # Cleans a scene of one cube with a material made by the function and returns the entry of that material.
    def one(self, name, make, **overrides):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        material, principled = new_material(name)
        make(material, principled)
        add_cube("cube", [material])
        result = self.clean_scene(**overrides)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return self.entry(result, name), result

    # Writes a noise image and returns its path.
    def picture(self, name, seed=3):
        path = self.path("in", name)
        write_noise_png(path, 16, seed)
        return path


class ChannelTests(ImportMapsTest):
    # An emission screen keeps its glow image and its strength.
    def test_emission(self):
        path = self.picture("glow.png")

        def make(material, principled):
            texture = image_node(material.node_tree, path, "sRGB")
            material.node_tree.links.new(texture.outputs["Color"], principled.inputs["Emission Color"])
            principled.inputs["Emission Strength"].default_value = 2.0
        entry, _ = self.one("Screen", make)
        self.assertNotEqual(entry["maps"]["emission"]["from"], "none")
        self.assertEqual(entry["surface"]["emission_strength"], 2.0)
        self.assertIn("emission", entry["preview_maps"])

    # Glass keeps its transmission and IOR.
    def test_transmission(self):
        def make(material, principled):
            principled.inputs["Transmission Weight"].default_value = 1.0
            principled.inputs["IOR"].default_value = 1.45
        entry, _ = self.one("Glass", make)
        self.assertEqual(entry["maps"]["transmission"]["from"], "value")
        self.assertAlmostEqual(entry["surface"]["ior"], 1.45, places=3)

    # Skin keeps its subsurface weight and radius with the scale.
    def test_subsurface(self):
        def make(material, principled):
            principled.inputs["Subsurface Weight"].default_value = 0.4
            principled.inputs["Subsurface Radius"].default_value = (1.0, 0.5, 0.25)
            principled.inputs["Subsurface Scale"].default_value = 0.1
        entry, _ = self.one("Skin", make)
        self.assertIn("subsurface", entry["maps"])
        self.assertIn("subsurface_radius", entry["maps"])
        self.assertAlmostEqual(entry["surface"]["subsurface_scale"], 0.1, places=3)

    # Velvet keeps its sheen.
    def test_sheen(self):
        def make(material, principled):
            principled.inputs["Sheen Weight"].default_value = 0.8
            principled.inputs["Sheen Tint"].default_value = (0.9, 0.2, 0.2, 1.0)
        entry, _ = self.one("Velvet", make)
        self.assertIn("sheen", entry["maps"])
        self.assertIn("sheen_tint", entry["maps"])

    # Car paint keeps its coat with the coat normal.
    def test_coat_with_normal(self):
        path = self.picture("coat_normal.png")

        def make(material, principled):
            principled.inputs["Coat Weight"].default_value = 1.0
            tree = material.node_tree
            texture = image_node(tree, path, "Non-Color")
            normal = node(tree, "ShaderNodeNormalMap")
            tree.links.new(texture.outputs["Color"], normal.inputs["Color"])
            tree.links.new(normal.outputs["Normal"], principled.inputs["Coat Normal"])
        entry, _ = self.one("Paint", make)
        self.assertIn("coat", entry["maps"])
        self.assertIn("coat_normal", entry["maps"])
        self.assertEqual(entry["surface"]["coat_ior"], 1.5)

    # A displaced surface keeps its height with method and scale.
    def test_height(self):
        path = self.picture("height.png")

        def make(material, principled):
            tree = material.node_tree
            texture = image_node(tree, path, "Non-Color")
            displacement = node(tree, "ShaderNodeDisplacement")
            displacement.inputs["Scale"].default_value = 0.02
            displacement.inputs["Midlevel"].default_value = 0.4
            tree.links.new(texture.outputs["Color"], displacement.inputs["Height"])
            output = next(n for n in tree.nodes if n.bl_idname == "ShaderNodeOutputMaterial")
            tree.links.new(displacement.outputs["Displacement"], output.inputs["Displacement"])
            material.displacement_method = "BOTH"
        entry, _ = self.one("Bumpy", make)
        self.assertIn("height", entry["maps"])
        self.assertAlmostEqual(entry["surface"]["height_scale"], 0.02, places=4)
        self.assertAlmostEqual(entry["surface"]["height_midlevel"], 0.4, places=4)
        self.assertEqual(entry["surface"]["displacement"], "both")

    # An anisotropic material is flagged not exact.
    def test_anisotropy_not_exact(self):
        def make(material, principled):
            principled.inputs["Anisotropic"].default_value = 0.6
        entry, result = self.one("Brushed", make)
        self.assertIn("anisotropy", entry["not_exact"])
        self.assertIn("material_not_exact", self.codes(result))

    # A material at the Principled defaults gets no extra map.
    def test_plain_has_no_extras(self):
        entry, _ = self.one("Plain", lambda material, principled: None)
        self.assertEqual(list(entry["maps"]), ["base_color", "normal", "roughness", "metallic", "opacity", "occlusion"])
        self.assertNotIn("surface", entry)


class MissingImageTests(ImportMapsTest):
    # Makes a material whose base color image does not exist.
    def broken(self, material, principled):
        missing = bpy.data.images.new("placeholder", 4, 4)
        missing.source = "FILE"
        missing.filepath = self.path("in", "gone", "9780143104919.jpg")
        texture = node(material.node_tree, "ShaderNodeTexImage", image=missing)
        material.node_tree.links.new(texture.outputs["Color"], principled.inputs["Base Color"])

    # A missing image stops the import and names it.
    def test_stops(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        material, principled = new_material("Book")
        self.broken(material, principled)
        add_cube("cube", [material])
        result = self.clean_scene()
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "images_missing")
        self.assertIn("9780143104919.jpg", result["error"]["details"]["images"])

    # The placeholder an OBJ material leaves (a 4 by 4 image switched to a file that is not there) stops it too.
    def test_obj_placeholder_stops(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        material, principled = new_material("Obj")
        image = bpy.data.images.new("wood.png", 4, 4)
        image.filepath = self.path("in", "gone", "wood.png")
        image.source = "FILE"
        texture = node(material.node_tree, "ShaderNodeTexImage", image=image)
        material.node_tree.links.new(texture.outputs["Color"], principled.inputs["Base Color"])
        add_cube("cube", [material])
        result = self.clean_scene()
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "images_missing")
        self.assertIn("wood.png", result["error"]["details"]["images"])

    # With neutral the import goes on, the base color is the neutral grey and the warning names the image.
    def test_neutral(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        material, principled = new_material("Book")
        self.broken(material, principled)
        add_cube("cube", [material])
        result = self.clean_scene(missing_images="neutral")
        self.assertTrue(result["ok"], result["error"])
        self.assertIn("image_missing", self.codes(result))
        self.assertTrue(any("9780143104919.jpg" in w["message"] for w in result["warnings"]))


class DefaultAndLookTests(ImportMapsTest):
    # A piece without a material gets Default, listed with maps like any material.
    def test_default(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        add_cube("bare", [])
        add_cube("paint", [plain_material("Paint")], 1.0)
        result = self.clean_scene()
        self.assertTrue(result["ok"], result["error"])
        self.assertIn("Default", result["output"]["materials"])
        entry = self.entry(result, "Default")
        self.assertEqual(entry["maps"]["roughness"]["detail"], "0.5")
        self.assertEqual(entry["maps"]["metallic"]["detail"], "0")

    # An unchanged material passes the look check and leaves no compare picture.
    def test_look_unchanged(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        add_cube("a", [plain_material("Paint")])
        result = self.clean_scene(thumbnail={"render": False, "size": 64, "background": [0.05, 0.06, 0.08]})
        self.assertTrue(result["ok"], result["error"])
        self.assertFalse(result["output"]["look"]["flagged"])
        self.assertFalse(os.path.exists(self.path("item", "compare.png")))

    # A material changed on purpose is flagged and gets a compare picture.
    def test_look_changed(self):
        original = maps_step.rebuild_material

        def spoil(output, material, maps, uv_map=None, surface=None):
            original(output, material, maps, uv_map, surface)
            shader = next(n for n in material.node_tree.nodes if n.bl_idname == "ShaderNodeBsdfPrincipled")
            for link in list(shader.inputs["Base Color"].links):
                material.node_tree.links.remove(link)
            shader.inputs["Base Color"].default_value = (0.0, 0.9, 0.0, 1.0)
        maps_step.rebuild_material = spoil
        try:
            bpy.ops.wm.read_factory_settings(use_empty=True)
            add_cube("a", [plain_material("Paint", color=(0.8, 0.1, 0.1, 1.0))])
            result = self.clean_scene()
        finally:
            maps_step.rebuild_material = original
        self.assertTrue(result["ok"], result["error"])
        self.assertTrue(result["output"]["look"]["flagged"])
        self.assertIn("look_changed", self.codes(result))
        self.assertTrue(os.path.isfile(self.path("item", "compare.png")))


if __name__ == "__main__":
    unittest.main()
