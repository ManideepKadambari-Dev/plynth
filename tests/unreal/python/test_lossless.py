import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from plynth_unreal import mesh_settings, texture_settings, virtual_textures  # noqa: E402


class Texture:
    # Holds editor properties like an engine texture, with a size.
    def __init__(self, size=1024, source=""):
        self.props = {"source_format": source}
        self.size = size

    def set_editor_property(self, name, value):
        self.props[name] = value

    def get_editor_property(self, name):
        return self.props[name]

    def blueprint_get_size_x(self):
        return self.size

    def blueprint_get_size_y(self):
        return self.size


class RoleTests(unittest.TestCase):
    def setUp(self):
        self.patch = mock.patch.object(virtual_textures, "enabled", lambda: self.virtual)
        self.patch.start()
        self.virtual = False

    def tearDown(self):
        self.patch.stop()

    def test_every_channel_has_compression_and_a_sampler(self):
        for channel in texture_settings.COMPRESSION:
            self.assertIn(channel, texture_settings.SAMPLER)

    def test_colour_channels_are_srgb_and_data_channels_are_not(self):
        for channel in ("base_color", "emission", "specular_tint", "sheen_tint"):
            self.assertTrue(texture_settings.is_srgb(channel), channel)
        for channel in ("normal", "coat_normal", "roughness", "orm", "height", "subsurface_radius", "occlusion"):
            self.assertFalse(texture_settings.is_srgb(channel), channel)

    def test_normals_are_bc5_and_masks_are_masks(self):
        self.assertEqual(texture_settings.COMPRESSION["normal"], "TC_NORMALMAP")
        self.assertEqual(texture_settings.COMPRESSION["coat_normal"], "TC_NORMALMAP")
        for channel in ("roughness", "metallic", "orm", "specular", "coat", "sheen"):
            self.assertEqual(texture_settings.COMPRESSION[channel], "TC_MASKS")
        self.assertEqual(texture_settings.COMPRESSION["height"], "TC_GRAYSCALE")

    def test_a_16_bit_height_map_is_hdr(self):
        self.assertEqual(texture_settings.wanted_compression(Texture(source="TSF_RGBA16"), "height"), "TC_HDR")
        self.assertEqual(texture_settings.wanted_compression(Texture(source="TSF_G8"), "height"), "TC_GRAYSCALE")

    def test_no_virtual_streaming_while_the_master_uses_normal_samplers(self):
        big, small = Texture(4096), Texture(2048)
        self.virtual = True
        texture_settings.apply(big, "base_color")
        texture_settings.apply(small, "base_color")
        self.assertFalse(big.props["virtual_texture_streaming"])
        self.assertFalse(small.props["virtual_texture_streaming"])
        self.virtual = False
        texture_settings.apply(big, "base_color")
        self.assertFalse(big.props["virtual_texture_streaming"])

    def test_apply_never_sets_a_size_or_bias(self):
        texture = Texture(8192)
        texture_settings.apply(texture, "roughness")
        self.assertNotIn("max_texture_size", texture.props)
        self.assertNotIn("lod_bias", texture.props)

    def test_the_virtual_sampler_name(self):
        self.assertEqual(virtual_textures.key(), "vt0")
        self.virtual = True
        self.assertEqual(virtual_textures.key(), "vt1")


class NaniteTests(unittest.TestCase):
    def test_the_floor_is_two_thousand(self):
        self.assertEqual(mesh_settings.NANITE_TRIANGLE_FLOOR, 2000)

    def test_full_fallback(self):
        settings = Texture()
        settings.props.update({"fallback_relative_error": 0.0, "keep_percent_triangles": 1.0})
        self.assertTrue(mesh_settings.fallback_full(settings))
        settings.props["keep_percent_triangles"] = 0.5
        self.assertFalse(mesh_settings.fallback_full(settings))


if __name__ == "__main__":
    unittest.main()
