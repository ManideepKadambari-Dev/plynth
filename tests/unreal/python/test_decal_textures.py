import copy
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from plynth_unreal import materials_file, texture_settings, virtual_textures  # noqa: E402


class Texture:
    # Holds editor properties like an engine texture, with a size.
    def __init__(self, size=2048, **props):
        self.props = {"source_format": "", "lod_bias": 0, "max_texture_size": 0}
        self.props.update(props)
        self.size = size

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value

    def get_editor_property(self, name):
        return self.props[name]

    def blueprint_get_size_x(self):
        return self.size

    def blueprint_get_size_y(self):
        return self.size


def entry(key, files):
    return {"key": key, "textures": files}


class DecalListTests(unittest.TestCase):
    # A texture only decal materials use is a decal texture; one a wall material also uses is not.
    def test_decal_flag_in_the_list(self):
        doc = {"materials": [
            entry("DecalWallCrack", {"base_color": "Textures/Crack_BaseColor.png", "opacity": "Textures/Crack_Opacity.png"}),
            entry("DecalShared", {"base_color": "Textures/Shared.png"}),
            entry("Plaster", {"base_color": "Textures/Shared.png", "normal": "Textures/Plaster_Normal.png"}),
        ]}
        listed = dict((item["file"], item["decal"]) for item in materials_file.texture_list(doc))
        self.assertEqual(listed, {"Textures/Crack_BaseColor.png": True, "Textures/Crack_Opacity.png": True,
                                  "Textures/Shared.png": False, "Textures/Plaster_Normal.png": False})

    def test_decal_key(self):
        self.assertTrue(materials_file.is_decal_key("DecalOilStain"))
        self.assertTrue(materials_file.is_decal_key("decal_soot"))
        self.assertFalse(materials_file.is_decal_key("Decorative"))


class DecalSettingsTests(unittest.TestCase):
    # A decal picture is put back to no bias and no size limit, with mipmaps from the group and streaming on.
    def test_apply_decal(self):
        texture = Texture(lod_bias=2, max_texture_size=512, never_stream=True)
        with mock.patch.object(texture_settings.ue, "enum_value", lambda name, value: "%s.%s" % (name, value)):
            texture_settings.apply_decal(texture)
        self.assertEqual(texture.props["lod_bias"], 0)
        self.assertEqual(texture.props["max_texture_size"], 0)
        self.assertIs(texture.props["never_stream"], False)
        self.assertEqual(texture.props["lod_group"], "TextureGroup.TEXTUREGROUP_WORLD")
        self.assertEqual(texture.props["mip_gen_settings"], "TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP")
        self.assertEqual(texture.size, 2048)

    # A decal normal map keeps the normal map group the channel gave it.
    def test_decal_normal_keeps_its_group(self):
        texture = Texture(lod_group="TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP")
        with mock.patch.object(texture_settings.ue, "enum_value", lambda name, value: "%s.%s" % (name, value)):
            texture_settings.apply_decal(texture, "normal")
        self.assertEqual(texture.props["lod_group"], "TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP")

    def test_problems(self):
        self.assertEqual(texture_settings.decal_problem(Texture(2048)), "")
        self.assertEqual(texture_settings.decal_problem(Texture(4096)), "")
        self.assertIn("LOD bias", texture_settings.decal_problem(Texture(2048, lod_bias=1)))
        self.assertIn("size limit", texture_settings.decal_problem(Texture(2048, max_texture_size=1024)))
        self.assertIn("only 1024", texture_settings.decal_problem(Texture(1024)))


if __name__ == "__main__":
    unittest.main()
