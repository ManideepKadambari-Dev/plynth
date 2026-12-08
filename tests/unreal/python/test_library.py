import json
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Texture, document, engine, material, temp_folder  # noqa: E402
from plynth_unreal import importing, library_manifest, texture_settings, ue  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import library_textures  # noqa: E402

TEXTURES = "/Game/Plynth/Library/Textures"
HASH_A = "0123456789abcdef"
HASH_B = "fedcba9876543210"


def manifest(textures):
    return {"format": "plynth-library-manifest", "version": 1, "assets": [], "materials": [], "textures": textures}


def listed(path, content, role="base_color"):
    return {"hash": content, "file": path.replace("\\", "/"), "role": role, "colour_space": "srgb", "bits": 8,
            "width": 4, "height": 4}


class LibraryTests(unittest.TestCase):
    # Starts a pretend project and a folder with two building textures that hold the same image.
    def setUp(self):
        self.store = fake_engine.Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        os.makedirs(self.folder + "/Textures")
        self.files = {}
        for name in ("T_Oak_BaseColor.png", "T_Pine_BaseColor.png"):
            path = self.folder + "/Textures/" + name
            with open(path, "wb") as handle:
                handle.write(b"image")
            self.files[name] = path
        self.imports = []
        self.applied = []

        def fake_import(filename, folder, name):
            self.imports.append(name)
            return self.store.add(Texture(folder + "/" + name))

        def fake_batch(folder, files):
            self.calls.append(len(files))
            return [fake_import(filename, folder, name) for filename, name in files]

        self.calls = []
        patches = [mock.patch.object(importing, "import_texture", fake_import),
                   mock.patch.object(importing, "import_textures", fake_batch),
                   mock.patch.object(texture_settings, "apply", lambda asset, role: self.applied.append(role), create=True)]
        for patch in patches:
            patch.start()
        self.patches = patches

    def tearDown(self):
        for patch in reversed(self.patches):
            patch.stop()
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the library textures step for a document with the manifest in the source folder.
    def send(self, textures):
        doc = document([material("Oak", textures={"base_color": "Textures/T_Oak_BaseColor.png"}),
                        material("Pine", textures={"base_color": "Textures/T_Pine_BaseColor.png"})], [])
        with open(self.folder + "/House_library.json", "w", encoding="utf-8") as handle:
            json.dump(manifest(textures), handle)
        ctx = fake_engine.context(self.folder, doc, library={"content_path": "/Game/Plynth/Library",
                                                             "manifest_file": "House_library.json"})
        library_textures.run(ctx)
        return ctx

    def both_same(self):
        return [listed(self.files["T_Oak_BaseColor.png"], HASH_A), listed(self.files["T_Pine_BaseColor.png"], HASH_A)]

    def test_two_files_with_one_content_become_one_texture(self):
        ctx = self.send(self.both_same())
        self.assertEqual(len(self.imports), 1)
        self.assertEqual(ctx.texture_list[0]["asset"], ctx.texture_list[1]["asset"])
        self.assertTrue(ctx.texture_list[0]["asset"].endswith("_" + HASH_A[:6]))
        self.assertEqual(ctx.texture_folder, TEXTURES)

    def test_every_new_texture_goes_to_the_engine_in_one_call(self):
        ctx = self.send([listed(self.files["T_Oak_BaseColor.png"], HASH_A), listed(self.files["T_Pine_BaseColor.png"], HASH_B)])
        self.assertEqual(self.calls, [2])
        self.assertEqual(len(self.imports), 2)
        self.assertEqual([entry["action"] for entry in ctx.result.assets], ["created", "created"])

    def test_the_result_keeps_the_order_the_textures_were_met(self):
        self.send([listed(self.files["T_Oak_BaseColor.png"], HASH_A)] * 1
                  + [listed(self.files["T_Pine_BaseColor.png"], HASH_A)])
        ctx = self.send([listed(self.files["T_Oak_BaseColor.png"], HASH_A), listed(self.files["T_Pine_BaseColor.png"], HASH_B)])
        self.assertEqual([entry["action"] for entry in ctx.result.assets], ["unchanged", "created"])
        self.assertTrue(ctx.result.assets[1]["path"].endswith("_" + HASH_B[:6]))

    def test_a_texture_is_named_from_its_first_name_and_hash(self):
        self.assertEqual(library_manifest.texture_name("Textures/T_OakPlanks_BaseColor.png", HASH_A), "T_OakPlanks_BaseColor_012345")

    def test_a_second_send_imports_nothing(self):
        self.send(self.both_same())
        self.imports.clear()
        ctx = self.send(self.both_same())
        self.assertEqual(self.imports, [])
        self.assertEqual(set(entry["action"] for entry in ctx.result.assets), {"unchanged"})

    def test_new_content_is_imported_over_a_new_name_and_the_old_texture_stays(self):
        self.send(self.both_same())
        old = list(self.store.assets)
        self.send([listed(self.files["T_Oak_BaseColor.png"], HASH_B), listed(self.files["T_Pine_BaseColor.png"], HASH_A)])
        self.assertEqual(len(self.imports), 2)
        for path in old:
            self.assertIn(path, self.store.assets)

    def test_the_texture_carries_the_library_and_source_tags(self):
        self.send(self.both_same())
        asset = next(iter(self.store.assets.values()))
        self.assertEqual(asset.tags["PlynthLibrary"], "texture:" + HASH_A)
        self.assertIn(HASH_A, asset.tags[ue.TAG_SOURCE])

    def test_the_settings_follow_the_role(self):
        self.send(self.both_same())
        self.assertEqual(self.applied, ["base_color"])

    def test_a_missing_file_is_refused(self):
        os.remove(self.files["T_Oak_BaseColor.png"])
        with self.assertRaises(LinkError):
            self.send(self.both_same())

    def test_the_manifest_names_no_engine(self):
        text = json.dumps(manifest(self.both_same())).lower()
        self.assertNotIn("unreal", text)

    def test_a_manifest_with_a_bad_hash_is_refused(self):
        with self.assertRaises(LinkError):
            library_manifest.validate(manifest([listed("a.png", "xyz")]))

    def test_the_hash_of_a_file_the_manifest_lacks_is_the_sha256_start(self):
        path = self.files["T_Oak_BaseColor.png"]
        value = library_manifest.texture_hash({}, path)
        import hashlib
        self.assertEqual(value, hashlib.sha256(b"image").hexdigest()[:16])


if __name__ == "__main__":
    unittest.main()
