import os
import unittest

import bpy
import numpy as np

import blend_helpers as bh
import helpers  # noqa: F401
from plynth.materials.bakers import eevee_render
from test_materials_blend import BlendMaterialTest


# Returns a context that carries only the job params, as the bakers read them.
def context(**params):
    return type("Ctx", (), {"params": params})()


# Writes a flat png of a given side, quick to make at 4096 px, in the path.
def write_flat(path, side, value=90):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bh.write_png(path, np.full((side, side, 3), value, dtype=np.uint8))


# A material whose base color is an image of the file put through a hue and saturation node, so only a render
# can make its map.
def graded_image_material(name, path):
    material, principled = bh.new_material(name)
    tree = material.node_tree
    image = bh.image_node(tree, path, "sRGB")
    grade = bh.node(tree, "ShaderNodeHueSaturation")
    grade.inputs["Saturation"].default_value = 0.5
    tree.links.new(image.outputs["Color"], grade.inputs["Color"])
    tree.links.new(grade.outputs["Color"], principled.inputs["Base Color"])
    return material


class BakeSizeRuleTests(BlendMaterialTest):
    # A material that reads no image gets the procedural size.
    def test_procedural_size(self):
        material = bh.noise_material("rule_noise")
        self.addCleanup(bpy.data.materials.remove, material)
        self.assertEqual(eevee_render.bake_size(context(), material), eevee_render.PROCEDURAL_SIZE)
        self.assertEqual(eevee_render.bake_size(context(bake_size=0), material), 2048)

    # A size in the job wins over the source.
    def test_explicit_size_wins(self):
        path = self.path("src", "big.png")
        write_flat(path, 512)
        material = graded_image_material("rule_explicit", path)
        self.addCleanup(bpy.data.materials.remove, material)
        self.assertEqual(eevee_render.bake_size(context(bake_size=256), material), 256)
        self.assertEqual(eevee_render.bake_size(context(bake_size=4096), material), 4096)

    # The size follows the largest image, is rounded up to a power of two and stops at the largest size.
    def test_follows_the_largest_image(self):
        material, principled = bh.new_material("rule_images")
        self.addCleanup(bpy.data.materials.remove, material)
        tree = material.node_tree
        for side in (300, 3000):
            image = bpy.data.images.new("rule_%d" % side, side, side)
            self.addCleanup(bpy.data.images.remove, image)
            bh.node(tree, "ShaderNodeTexImage", image=image)
        self.assertEqual(eevee_render.largest_image(material), 3000)
        self.assertEqual(eevee_render.bake_size(context(), material), 4096)
        huge = bpy.data.images.new("rule_huge", 9000, 100)
        self.addCleanup(bpy.data.images.remove, huge)
        bh.node(tree, "ShaderNodeTexImage", image=huge)
        self.assertEqual(eevee_render.bake_size(context(), material), eevee_render.MAX_SIZE)

    # An image inside a node group counts.
    def test_image_in_a_group(self):
        material, _ = bh.new_material("rule_group")
        self.addCleanup(bpy.data.materials.remove, material)
        group = bpy.data.node_groups.new("rule_group_tree", "ShaderNodeTree")
        self.addCleanup(bpy.data.node_groups.remove, group)
        image = bpy.data.images.new("rule_inner", 700, 700)
        self.addCleanup(bpy.data.images.remove, image)
        bh.node(group, "ShaderNodeTexImage", image=image)
        holder = bh.node(material.node_tree, "ShaderNodeGroup")
        holder.node_tree = group
        self.assertEqual(eevee_render.bake_size(context(), material), 1024)


class BakeSizeJobTests(BlendMaterialTest):
    # A 4096 px image behind a node stays 4096 px when no size is given, and the info records it.
    def test_4k_source_stays_4k(self):
        source = self.path("src", "wall4k.png")
        write_flat(source, 4096)
        path = self.make_blend("wall4k", graded_image_material("wall4k", source))
        result = self.clean_blend(path, size=0)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertEqual(result["output"]["maps"]["base_color"]["from"], "baked")
        self.assertEqual(result["output"]["texture_size"], {"width": 4096, "height": 4096})
        self.assertEqual(self.made(result, "base_color").shape[:2], (4096, 4096))

    # A procedural material gets 2048 px when no size is given.
    def test_procedural_gets_2k(self):
        path = self.make_blend("clouds", bh.noise_material("clouds"))
        result = self.clean_blend(path, size=0)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["texture_size"], {"width": 2048, "height": 2048})

    # A size in the job is used even when the source is larger.
    def test_explicit_size_is_used(self):
        source = self.path("src", "wall1k.png")
        write_flat(source, 1024)
        path = self.make_blend("wall1k", graded_image_material("wall1k", source))
        result = self.clean_blend(path, size=512)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["texture_size"], {"width": 512, "height": 512})

    # A job without bake_size follows the source too.
    def test_missing_size_follows_the_source(self):
        source = self.path("src", "wall2k.png")
        write_flat(source, 1024)
        path = self.make_blend("wall2k", graded_image_material("wall2k", source))
        params = self.clean_params(path, kind="blend")
        del params["bake_size"]
        params["tile_size"] = {"width": 1.0, "height": 1.0}
        params["source"]["material"] = None
        self.out_folder = params["output_folder"]
        result = self.run_task("cleanup_material", params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["texture_size"], {"width": 1024, "height": 1024})


if __name__ == "__main__":
    unittest.main()
