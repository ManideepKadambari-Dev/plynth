"""Tests of what a model's own files say about its source (title, author, license, address), in plain Python, with
no Blender: python -I blender/tests/plain/run_plain_tests.py test_source_info.py"""
import importlib.util
import json
import os
import struct
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FILE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "importers", "source_info.py"))
SPEC = importlib.util.spec_from_file_location("source_info", FILE)
rules = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rules)

# The asset block of a glTF as a model site writes it. The names are made up.
GLTF = {
    "asset": {
        "extras": {
            "author": "Tessa Maker (https://models.example/tessa)",
            "license": "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)",
            "source": "https://models.example/3d-models/old-crate-0123abcd",
            "title": "Old Crate",
        },
        "generator": "Example exporter 1.0",
        "version": "2.0",
    },
    "scene": 0,
}

LICENSE_TXT = """Model Information:
* title:\tOld Crate
* source:\thttps://models.example/3d-models/old-crate-0123abcd
* author:\tTessa Maker (https://models.example/tessa)

Model License:
* license type:\tCC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)
* requirements:\tAuthor must be credited. Commercial use is allowed.

If you use this 3D model in your project be sure to copy paste this credit wherever you share it:
This work is based on "Old Crate" (https://models.example/3d-models/old-crate-0123abcd) by Tessa Maker
(https://models.example/tessa) licensed under CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)
"""


# Writes a GLB file holding only the JSON document.
def write_glb(path, document):
    text = json.dumps(document).encode("utf-8")
    text += b" " * ((4 - len(text) % 4) % 4)
    body = struct.pack("<II", len(text), 0x4E4F534A) + text
    with open(path, "wb") as handle:
        handle.write(b"glTF" + struct.pack("<II", 2, 12 + len(body)) + body)


class GltfTests(unittest.TestCase):
    # The extras a model site writes give the title, author, license with its address, and the source.
    def test_extras(self):
        found = rules.from_gltf(GLTF)
        self.assertEqual(found, {
            "title": "Old Crate",
            "author": "Tessa Maker (https://models.example/tessa)",
            "license_text": "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)",
            "license_url": "http://creativecommons.org/licenses/by/4.0/",
            "source_url": "https://models.example/3d-models/old-crate-0123abcd",
        })

    # A copyright alone is kept, and a generator alone says nothing.
    def test_copyright_and_nothing(self):
        self.assertEqual(rules.from_gltf({"asset": {"version": "2.0", "copyright": "2024 Tessa Maker"}}),
                         {"copyright": "2024 Tessa Maker"})
        self.assertIsNone(rules.from_gltf({"asset": {"version": "2.0", "generator": "Some tool"}}))
        self.assertIsNone(rules.from_gltf({"asset": {"extras": "text"}}))
        self.assertIsNone(rules.from_gltf({"asset": {"extras": {"author": 7, "license": None}}}))
        self.assertIsNone(rules.from_gltf({}))
        self.assertIsNone(rules.from_gltf(None))
        self.assertIsNone(rules.from_gltf([1, 2]))

    # Control characters go, one line stays one line, and a long text is cut to its limit.
    def test_values_are_cleaned(self):
        found = rules.from_gltf({"asset": {"copyright": "A\tB\r\nC\x00D", "extras": {"title": "x" * 900}}})
        self.assertEqual(found["copyright"], "A B C D")
        self.assertEqual(len(found["title"]), rules.LIMITS["title"])

    # A .gltf and a .glb are both read from disk, and a broken file gives nothing.
    def test_files(self):
        with tempfile.TemporaryDirectory() as folder:
            text = os.path.join(folder, "scene.gltf")
            with open(text, "w", encoding="utf-8") as handle:
                json.dump(GLTF, handle)
            binary = os.path.join(folder, "scene.glb")
            write_glb(binary, GLTF)
            broken = os.path.join(folder, "broken.glb")
            with open(broken, "wb") as handle:
                handle.write(b"glTF\x02\x00\x00\x00")
            for path in (text, binary):
                found = rules.collect(path, "gltf", [])
                self.assertEqual(found["title"], "Old Crate", path)
                self.assertEqual(found["file"], os.path.basename(path))
            self.assertIsNone(rules.collect(broken, "gltf", []))
            self.assertIsNone(rules.collect(os.path.join(folder, "missing.glb"), "gltf", []))


class LicenseFileTests(unittest.TestCase):
    # A license.txt with "Model Information" and "Model License" lines gives every field, with the requirements
    # under the license type.
    def test_keyed_license(self):
        found = rules.from_license_text(LICENSE_TXT)
        self.assertEqual(found["title"], "Old Crate")
        self.assertEqual(found["author"], "Tessa Maker (https://models.example/tessa)")
        self.assertEqual(found["source_url"], "https://models.example/3d-models/old-crate-0123abcd")
        self.assertEqual(found["license_text"], "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)\n"
                                                "Author must be credited. Commercial use is allowed.")
        self.assertEqual(found["license_url"], "http://creativecommons.org/licenses/by/4.0/")

    # A license file without such lines is kept as it is, cut to the limit, with the first address in it.
    def test_plain_license(self):
        text = "Free to use in any project.\n\nSee https://example.org/terms.\n" + "More words. " * 400
        found = rules.from_license_text(text)
        self.assertTrue(found["license_text"].startswith("Free to use in any project.\nSee https://example.org/terms."))
        self.assertEqual(len(found["license_text"]), rules.LIMITS["license_text"])
        self.assertEqual(found["license_url"], "https://example.org/terms")
        self.assertNotIn("author", found)
        self.assertIsNone(rules.from_license_text("  \n "))
        self.assertIsNone(rules.from_license_text(None))

    # A readme counts only for its license, author or source lines. Its other text is not kept.
    def test_readme(self):
        found = rules.from_readme("My crate\n\nAuthor: Tessa Maker\nLicense: CC0\nPolygons: 1200\n")
        self.assertEqual(found, {"author": "Tessa Maker", "license_text": "CC0"})
        self.assertIsNone(rules.from_readme("Unzip and drag the file into your scene.\nVersion: 2\n"))
        self.assertIsNone(rules.from_readme("Download: https://example.org/get\n"))

    # License files are found by name in any letter case, the ones nearest the top first, and not deep down.
    def test_pick_files(self):
        names = ["scene.gltf", "textures/wood.png", "docs/LICENSE.txt", "License.txt", "README.md", "a/b/c/license.txt",
                 "__MACOSX/license.txt", "licenses.txt"]
        licenses, readmes = rules.pick_files(names)
        self.assertEqual(licenses, ["License.txt", "docs/LICENSE.txt"])
        self.assertEqual(readmes, ["README.md"])


class UsdTests(unittest.TestCase):
    # A layer's custom data gives the fields, and its documentation only when it speaks of rights.
    def test_layer(self):
        found = rules.from_usd("", "", {"copyright": "2024 Tessa Maker", "license": "CC0-1.0", "author": "Tessa"})
        self.assertEqual(found, {"author": "Tessa", "license_text": "CC0-1.0", "copyright": "2024 Tessa Maker"})
        self.assertEqual(rules.from_usd("Copyright 2023 A Studio", "", {}), {"copyright": "Copyright 2023 A Studio"})
        self.assertIsNone(rules.from_usd("A chair, exported on Monday", "made by a tool", {"upAxis": "Y"}))
        self.assertIsNone(rules.from_usd(None, None, None))


class CollectTests(unittest.TestCase):
    # The model's own words win, the license file fills what is missing, and file names the one that gave the license.
    def test_merge_order(self):
        with tempfile.TemporaryDirectory() as folder:
            model = os.path.join(folder, "scene.gltf")
            with open(model, "w", encoding="utf-8") as handle:
                json.dump({"asset": {"version": "2.0", "extras": {"title": "Crate from the file"}}}, handle)
            with open(os.path.join(folder, "license.txt"), "w", encoding="utf-8") as handle:
                handle.write(LICENSE_TXT)
            found = rules.collect(model, "gltf", [folder])
            self.assertEqual(found["title"], "Crate from the file")
            self.assertEqual(found["author"], "Tessa Maker (https://models.example/tessa)")
            self.assertEqual(found["file"], "license.txt")
            # A lone model file is given no folder, so the license beside it is not read.
            self.assertEqual(rules.collect(model, "gltf", []), {"title": "Crate from the file", "file": "scene.gltf"})

    # An FBX says nothing itself, so only the folder's files count, and a folder without any gives nothing.
    def test_other_formats(self):
        with tempfile.TemporaryDirectory() as folder:
            model = os.path.join(folder, "crate.fbx")
            open(model, "wb").close()
            self.assertIsNone(rules.collect(model, "fbx", [folder]))
            with open(os.path.join(folder, "README.txt"), "w", encoding="utf-8") as handle:
                handle.write("Author: Tessa Maker\nLicence: Royalty free\n")
            self.assertEqual(rules.collect(model, "fbx", [folder]),
                             {"author": "Tessa Maker", "license_text": "Royalty free", "file": "README.txt"})

    # A USD file is read through the reader it is given, and a reader that fails gives nothing.
    def test_usd_reader(self):
        found = rules.collect("chair.usda", "usd", [], lambda path: ("", "", {"license": "CC0"}))
        self.assertEqual(found, {"license_text": "CC0", "file": "chair.usda"})

        def broken(path):
            raise RuntimeError("no stage")
        self.assertIsNone(rules.collect("chair.usda", "usd", [], broken))
        self.assertIsNone(rules.collect("chair.usda", "usd", []))


if __name__ == "__main__":
    unittest.main()
