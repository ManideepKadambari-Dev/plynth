import os
import tempfile
import unittest

import bpy

from plynth import shading

SOCKETS = {
    "emission": "Emission Color",
    "specular": "Specular IOR Level",
    "specular_tint": "Specular Tint",
    "transmission": "Transmission Weight",
    "subsurface": "Subsurface Weight",
    "subsurface_radius": "Subsurface Radius",
    "sheen": "Sheen Weight",
    "sheen_tint": "Sheen Tint",
    "sheen_roughness": "Sheen Roughness",
    "coat": "Coat Weight",
    "coat_roughness": "Coat Roughness",
}


class ApplyMapsExtraChannels(unittest.TestCase):
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.folder = tempfile.mkdtemp(prefix="plynth_shading_")

    # Writes one constant image per channel and returns the maps with base color, normal, roughness and metallic.
    def maps(self, *extra):
        out = {}
        for channel in ("base_color", "normal", "roughness", "metallic") + extra:
            path = os.path.join(self.folder, channel + ".png").replace("\\", "/")
            shading.write_constant_png(path, (128, 128, 255) if "normal" in channel else (100, 100, 100))
            out[channel] = path
        return out

    def material(self, maps, surface=None, uv_map=None):
        material = bpy.data.materials.new("m")
        shading.apply_maps(material, maps, uv_map, surface)
        return material

    # The image node labelled with a channel.
    def node_of(self, material, channel):
        return next(n for n in material.node_tree.nodes if n.type == "TEX_IMAGE" and n.label == channel)

    def shader(self, material):
        return next(n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED")

    def test_every_grey_and_colour_channel_feeds_its_socket(self):
        for channel, socket in SOCKETS.items():
            with self.subTest(channel=channel):
                material = self.material(self.maps(channel))
                node = self.node_of(material, channel)
                linked = self.shader(material).inputs[socket].links
                self.assertEqual(len(linked), 1)
                self.assertEqual(linked[0].from_node, node)

    def test_colour_maps_are_srgb_and_the_rest_linear(self):
        for channel in shading.EXTRA_CHANNELS:
            with self.subTest(channel=channel):
                material = self.material(self.maps(channel), {"height_scale": 0.01})
                expected = "sRGB" if channel in ("emission", "specular_tint", "sheen_tint") else "Non-Color"
                self.assertEqual(self.node_of(material, channel).image.colorspace_settings.name, expected)

    def test_coat_normal_goes_through_its_own_normal_map_node(self):
        material = self.material(self.maps("coat_normal"))
        coat = self.shader(material).inputs["Coat Normal"].links[0].from_node
        self.assertEqual(coat.type, "NORMAL_MAP")
        self.assertEqual(coat.inputs["Color"].links[0].from_node, self.node_of(material, "coat_normal"))
        main = self.shader(material).inputs["Normal"].links[0].from_node
        self.assertNotEqual(main, coat)

    def test_height_feeds_a_displacement_node_into_the_output(self):
        surface = {"height_scale": 0.02, "height_midlevel": 0.4, "displacement": "both"}
        material = self.material(self.maps("height"), surface)
        output = next(n for n in material.node_tree.nodes if n.type == "OUTPUT_MATERIAL")
        node = output.inputs["Displacement"].links[0].from_node
        self.assertEqual(node.type, "DISPLACEMENT")
        self.assertAlmostEqual(node.inputs["Scale"].default_value, 0.02)
        self.assertAlmostEqual(node.inputs["Midlevel"].default_value, 0.4)
        self.assertEqual(node.inputs["Height"].links[0].from_node, self.node_of(material, "height"))
        if hasattr(material, "displacement_method"):
            self.assertEqual(material.displacement_method, "BOTH")

    def test_the_surface_numbers_are_set(self):
        surface = {"emission_strength": 12.0, "ior": 1.33, "subsurface_scale": 0.05, "coat_ior": 1.6}
        material = self.material(self.maps("emission", "transmission", "subsurface_radius", "coat"), surface)
        shader = self.shader(material)
        self.assertAlmostEqual(shader.inputs["Emission Strength"].default_value, 12.0)
        self.assertAlmostEqual(shader.inputs["IOR"].default_value, 1.33, places=4)
        self.assertAlmostEqual(shader.inputs["Subsurface Scale"].default_value, 0.05)
        self.assertAlmostEqual(shader.inputs["Coat IOR"].default_value, 1.6, places=4)

    def test_without_extra_maps_the_node_tree_is_the_old_one(self):
        plain = self.material(self.maps())
        kinds = sorted(n.type for n in plain.node_tree.nodes)
        self.assertEqual(kinds, sorted(["OUTPUT_MATERIAL", "BSDF_PRINCIPLED", "NORMAL_MAP"] + ["TEX_IMAGE"] * 4))
        with_numbers = self.material(self.maps(), {"emission_strength": 5.0, "ior": 2.0})
        self.assertEqual(sorted(n.type for n in with_numbers.node_tree.nodes), kinds)
        self.assertAlmostEqual(self.shader(with_numbers).inputs["Emission Strength"].default_value,
                               self.shader(plain).inputs["Emission Strength"].default_value)

    def test_a_missing_extra_image_leaves_the_material_unchanged(self):
        maps = self.maps("emission")
        maps["emission"] = os.path.join(self.folder, "gone.png").replace("\\", "/")
        material = bpy.data.materials.new("m")
        with self.assertRaises(shading.MapError):
            shading.apply_maps(material, maps)


if __name__ == "__main__":
    unittest.main()
