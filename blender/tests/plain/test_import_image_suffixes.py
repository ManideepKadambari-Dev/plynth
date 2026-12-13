"""The picture endings of texture sets: one list for core, the worker and the app, and the pictures Blender cannot
read, checked without Blender. Run: python -I blender/tests/plain/run_plain_tests.py test_import_image_suffixes.py
"""
import os
import re
import sys
import unittest
from unittest import mock

try:
    import numpy  # noqa: F401
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

ADDED = [name for name in ("bpy", "bpy_extras", "bpy_extras.image_utils", "mathutils") if name not in sys.modules]
for stand_in in ADDED:
    sys.modules[stand_in] = mock.MagicMock()
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", ".."))

from plynth import materials  # noqa: E402
from plynth.cleanup import collect_textures  # noqa: E402
from plynth.importers import blend_rules, gltf  # noqa: E402

for stand_in in ADDED:
    sys.modules.pop(stand_in, None)

REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))


# Returns the text of a repository file.
def read(*parts):
    with open(os.path.join(REPO, *parts), encoding="utf-8") as handle:
        return handle.read()


class SuffixTests(unittest.TestCase):
    # Returns the endings core lists for texture sets.
    @staticmethod
    def core_list():
        source = read("core", "src", "catalog", "MaterialImporterRegistry.cpp")
        found = re.search(r"kTextureImageSuffixes\s*=\s*\{([^}]*)\}", source)
        assert found, "core's list of picture endings was not found"
        return re.findall(r'"(\.[a-z0-9]+)"', found.group(1))

    # The worker reads the same endings as core and the app's dialog, and the other worker lists agree.
    def test_lists_equal_core(self):
        core = self.core_list()
        self.assertEqual(sorted(materials.IMAGE_SUFFIXES), sorted(core))
        self.assertEqual(len(set(core)), len(core))
        self.assertEqual(set(collect_textures.IMAGE_SUFFIXES), set(core))
        self.assertEqual(set(blend_rules.KNOWN_SUFFIXES), set(core))
        for ending in (".webp", ".hdr", ".dds"):
            self.assertIn(ending, core)

    # The catalog check and the file dialog use core's list instead of their own.
    def test_core_and_app_share_the_list(self):
        self.assertIn("textureImageSuffixes()", read("core", "src", "catalog", "MaterialCatalog.cpp"))
        screen = read("app", "src", "materials", "MaterialImportScreen.cpp")
        self.assertIn("textureImageSuffixes()", screen)
        self.assertNotIn("*.png *.jpg", screen)

    # A picture Blender cannot read is never on the list, and the note names the file and the format.
    def test_unreadable(self):
        for ending in materials.UNREADABLE_SUFFIXES:
            self.assertNotIn(ending, materials.IMAGE_SUFFIXES)
            self.assertNotIn(ending, self.core_list())
        note = materials.unreadable_note("rock_albedo.ktx2")
        self.assertIn("rock_albedo.ktx2", note)
        self.assertIn("KTX2", note)
        self.assertIn("PNG or EXR", note)
        self.assertIn("Basis Universal", materials.unreadable_note("x.basis"))
        self.assertIn("AVIF", materials.unreadable_note("x.avif"))


class GltfTextureTests(unittest.TestCase):
    # A document with one material per texture.
    @staticmethod
    def document(textures, images):
        return {"images": images, "textures": textures,
                "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": number}}}
                              for number in range(len(textures))]}

    # A texture whose only source is a KTX2 picture is named, one with a PNG beside it is not.
    def test_ktx2_textures(self):
        images = [{"uri": "rock.ktx2"}, {"uri": "rock.png"}, {"mimeType": "image/ktx2", "bufferView": 0}]
        only = {"extensions": {"KHR_texture_basisu": {"source": 0}}}
        both = {"source": 1, "extensions": {"KHR_texture_basisu": {"source": 0}}}
        plain = {"source": 1}
        embedded = {"source": 2}
        self.assertEqual(gltf.unreadable_textures(self.document([only], images)), [("rock.ktx2", "KTX2")])
        self.assertEqual(gltf.unreadable_textures(self.document([both, plain], images)), [])
        self.assertEqual(gltf.unreadable_textures(self.document([embedded], images)), [("image 2", "KTX2")])
        self.assertEqual(gltf.unreadable_textures(None), [])

    # A texture no material uses is no reason to stop.
    def test_unused_texture(self):
        document = {"images": [{"uri": "rock.ktx2"}], "textures": [{"source": 0}], "materials": [{}]}
        self.assertEqual(gltf.unreadable_textures(document), [])


if __name__ == "__main__":
    unittest.main()
