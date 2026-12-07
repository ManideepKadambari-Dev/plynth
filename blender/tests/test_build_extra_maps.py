import os
import tempfile
import unittest

import bpy

from plynth import shading
from plynth.building import materials as build_materials
from plynth.exporting import CHANNEL_WORDS, textures


class ExtraMapsInTheBuildAndExport(unittest.TestCase):
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.folder = tempfile.mkdtemp(prefix="plynth_extra_")

    def maps(self, *extra):
        out = {}
        for channel in ("base_color", "normal", "roughness", "metallic") + extra:
            path = os.path.join(self.folder, channel + ".png").replace("\\", "/")
            shading.write_constant_png(path, (128, 128, 255) if "normal" in channel else (100, 100, 100))
            out[channel] = path
        return out

    def test_a_material_without_extra_maps_adds_nothing_to_its_entry(self):
        entry = {"name": "m"}
        build_materials.add_extra_values(entry, self.maps(), {"emission_strength": 3.0})
        self.assertEqual(entry, {"name": "m"})

    def test_extra_maps_add_the_numbers_and_the_emission_glow(self):
        entry = {"name": "m"}
        build_materials.add_extra_values(entry, self.maps("emission", "coat"), {"emission_strength": 3.0})
        self.assertEqual(entry["surface_values"], {"emission_strength": 3.0})
        self.assertEqual(entry["emission"], {"colour": [1.0, 1.0, 1.0], "strength": 3.0})
        other = {"name": "n"}
        build_materials.add_extra_values(other, self.maps("coat"), None)
        self.assertNotIn("emission", other)
        self.assertNotIn("surface_values", other)

    def test_every_extra_channel_is_named_and_copied_at_full_size(self):
        for channel in shading.EXTRA_CHANNELS:
            with self.subTest(channel=channel):
                material = bpy.data.materials.new("m_" + channel)
                shading.apply_maps(material, self.maps(channel))
                plan, missing = textures.plan_textures({"Lamp_Shade": {"material": material, "entry": {"asset": "lamp"}}}, "T_")
                self.assertEqual(missing, [])
                names = {entry["name"] for entry in plan}
                word = CHANNEL_WORDS[channel]
                self.assertIn("T_Lamp_Shade_%s.png" % word, names)
                self.assertFalse(any(entry["convert"] for entry in plan))


if __name__ == "__main__":
    unittest.main()
