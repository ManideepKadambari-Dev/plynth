"""Tests of the export reuse rules (issue 241) in plain Python: python -I test_export_reuse_rules.py"""
import os
import shutil
import sys
import tempfile
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
BLENDER = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, BLENDER)

bpy = types.ModuleType("bpy")
bpy.app = types.SimpleNamespace(version_string="4.5.0")
bpy.path = types.SimpleNamespace(abspath=lambda path: path)
sys.modules["bpy"] = bpy

from plynth.exporting import reuse_rules, textures  # noqa: E402

HASH_A = "a" * 40
HASH_B = "b" * 40


class Context:
    # Holds a job's params and state as the worker's context does.
    def __init__(self, params):
        self.params = params
        self.state = {}


class ReuseRulesTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp(prefix="plynth-reuse-")
        self.addCleanup(shutil.rmtree, self.folder, True)
        os.makedirs(os.path.join(self.folder, "old", "Textures"))
        os.makedirs(os.path.join(self.folder, "new", "Textures"))

    def path(self, *parts):
        return os.path.join(self.folder, *parts)

    def write(self, path, data):
        with open(path, "wb") as handle:
            handle.write(data)

    def record(self):
        return {"folder": self.path("old"), "files": {"Square.fbx": HASH_A}, "textures": {"T_Wall_BaseColor.png": HASH_B}}

    # A missing record is fine; a wrong one is named.
    def test_problem_names_a_wrong_record(self):
        self.assertIsNone(reuse_rules.problem(None))
        self.assertIsNone(reuse_rules.problem(self.record()))
        self.assertIn("not an object", reuse_rules.problem("x"))
        self.assertIn("no folder", reuse_rules.problem({"files": {}, "textures": {}}))
        self.assertIn("no files list", reuse_rules.problem({"folder": "x", "textures": {}}))
        self.assertIn("textures entry", reuse_rules.problem({"folder": "x", "files": {}, "textures": {"a.png": "short"}}))

    # A file is found only under its name with the hash the record lists.
    def test_old_path_needs_the_name_and_the_hash(self):
        record = self.record()
        self.assertEqual(reuse_rules.old_path(record, "Textures", "files", "Square.fbx", HASH_A), self.path("old", "Square.fbx"))
        self.assertEqual(reuse_rules.old_path(record, "Textures", "textures", "T_Wall_BaseColor.png", HASH_B),
                         self.path("old", "Textures", "T_Wall_BaseColor.png"))
        self.assertIsNone(reuse_rules.old_path(record, "Textures", "files", "Square.fbx", HASH_B))
        self.assertIsNone(reuse_rules.old_path(record, "Textures", "files", "Other.fbx", HASH_A))
        self.assertIsNone(reuse_rules.old_path(record, "Textures", "files", "Square.fbx", None))
        self.assertIsNone(reuse_rules.old_path(None, "Textures", "files", "Square.fbx", HASH_A))
        for name in ("..", "a/b.fbx", ""):
            tricky = {"folder": self.path("old"), "files": {name: HASH_A}, "textures": {}}
            self.assertIsNone(reuse_rules.old_path(tricky, "Textures", "files", name, HASH_A), name)

    # The old file is copied byte for byte and no temporary file is left.
    def test_copy_old_copies_the_bytes(self):
        data = bytes(range(256)) * 40
        self.write(self.path("old", "Square.fbx"), data)
        target = self.path("new", "Square.fbx")
        self.assertTrue(reuse_rules.copy_old(self.record(), "Textures", "files", "Square.fbx", HASH_A, target))
        with open(target, "rb") as handle:
            self.assertEqual(handle.read(), data)
        self.assertEqual(sorted(os.listdir(self.path("new"))), ["Square.fbx", "Textures"])

    # A missing old file, another hash and the same path are all misses, and nothing is written.
    def test_copy_old_misses_leave_nothing(self):
        target = self.path("new", "Square.fbx")
        self.assertFalse(reuse_rules.copy_old(self.record(), "Textures", "files", "Square.fbx", HASH_A, target))
        self.write(self.path("old", "Square.fbx"), b"OLD")
        self.assertFalse(reuse_rules.copy_old(self.record(), "Textures", "files", "Square.fbx", HASH_B, target))
        same = self.path("old", "Square.fbx")
        self.assertFalse(reuse_rules.copy_old(self.record(), "Textures", "files", "Square.fbx", HASH_A, same))
        with open(same, "rb") as handle:
            self.assertEqual(handle.read(), b"OLD")
        self.assertFalse(os.path.exists(target))
        self.assertEqual(sorted(os.listdir(self.path("new"))), ["Textures"])

    # A picture is copied from the textures folder of the old export.
    def test_copy_old_takes_a_picture_from_the_textures_folder(self):
        self.write(self.path("old", "Textures", "T_Wall_BaseColor.png"), b"PNG")
        target = self.path("new", "Textures", "T_Wall_BaseColor.png")
        self.assertTrue(reuse_rules.copy_old(self.record(), "Textures", "textures", "T_Wall_BaseColor.png", HASH_B, target))
        with open(target, "rb") as handle:
            self.assertEqual(handle.read(), b"PNG")

    # The digest depends on every part, its order and its label.
    def test_digest_tells_inputs_apart(self):
        def made(*parts):
            digest = reuse_rules.Digest("x")
            digest.text(*parts)
            return digest.hex()

        self.assertEqual(made("a", "b"), made("a", "b"))
        self.assertEqual(len(made("a")), 40)
        self.assertNotEqual(made("a", "b"), made("b", "a"))
        self.assertNotEqual(made("ab", "c"), made("a", "bc"))
        self.assertNotEqual(reuse_rules.Digest("x").hex(), reuse_rules.Digest("y").hex())

    # The hash of the package code does not change within a process and is 40 hex digits.
    def test_code_hash_is_stable(self):
        self.assertEqual(reuse_rules.code_hash(), reuse_rules.code_hash())
        self.assertEqual(len(reuse_rules.code_hash()), 40)


class TextureReuseTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp(prefix="plynth-reuse-textures-")
        self.addCleanup(shutil.rmtree, self.folder, True)
        os.makedirs(os.path.join(self.folder, "old", "Textures"))
        os.makedirs(os.path.join(self.folder, "new", "Textures"))
        self.source = os.path.join(self.folder, "wall.png")
        with open(self.source, "wb") as handle:
            handle.write(b"SOURCE-BYTES")

    def entry(self):
        return {"source": self.source, "name": "T_Wall_BaseColor.png", "convert": False, "images": [], "users": [],
                "uses": [], "small": False}

    def target(self):
        return os.path.join(self.folder, "new", "Textures", "T_Wall_BaseColor.png")

    # The same source, size and form give the same hash; changing one of them or the source's bytes changes it.
    def test_source_hash_follows_every_input(self):
        base = textures.source_hash(self.entry(), (64, 64), (64, 64), self.target())
        self.assertEqual(len(base), 40)
        self.assertEqual(base, textures.source_hash(self.entry(), (64, 64), (64, 64), self.target()))
        self.assertNotEqual(base, textures.source_hash(self.entry(), (32, 32), (64, 64), self.target()))
        converted = self.entry()
        converted["convert"] = True
        self.assertNotEqual(base, textures.source_hash(converted, (64, 64), (64, 64), self.target()))
        lighter = self.entry()
        lighter["lighter"] = ["smaller", 3]
        self.assertNotEqual(base, textures.source_hash(lighter, (64, 64), (64, 64), self.target()))
        with open(self.source, "wb") as handle:
            handle.write(b"SOURCE-BYTES-CHANGED")
        self.assertNotEqual(base, textures.source_hash(self.entry(), (64, 64), (64, 64), self.target()))

    # A source file that is gone has no hash, so the picture is made as usual.
    def test_source_hash_of_a_missing_file_is_none(self):
        entry = self.entry()
        entry["source"] = os.path.join(self.folder, "gone.png")
        self.assertIsNone(textures.source_hash(entry, (64, 64), (64, 64), self.target()))

    # A plain copy whose hash the record lists is copied from the old export and flagged; otherwise it is made.
    def test_start_entry_copies_a_listed_picture(self):
        size = (64, 64)
        wanted = textures.source_hash(self.entry(), size, size, self.target())
        with open(os.path.join(self.folder, "old", "Textures", "T_Wall_BaseColor.png"), "wb") as handle:
            handle.write(b"SOURCE-BYTES")
        record = {"folder": os.path.join(self.folder, "old"), "files": {}, "textures": {"T_Wall_BaseColor.png": wanted}}
        ctx = Context({"textures_folder": "Textures", "reuse": record})
        entry = self.entry()
        job, work = textures.start_entry(entry, os.path.join(self.folder, "new", "Textures"), size, size, ctx)
        self.assertIsNone(work)
        self.assertTrue(entry["reused"])
        self.assertEqual(entry["source_hash"], wanted)
        with open(self.target(), "rb") as handle:
            self.assertEqual(handle.read(), b"SOURCE-BYTES")

        os.remove(self.target())
        record["textures"]["T_Wall_BaseColor.png"] = HASH_B
        entry = self.entry()
        textures.start_entry(entry, os.path.join(self.folder, "new", "Textures"), size, size, ctx)
        self.assertFalse(entry["reused"])
        self.assertEqual(entry["source_hash"], wanted)
        with open(self.target(), "rb") as handle:
            self.assertEqual(handle.read(), b"SOURCE-BYTES")


if __name__ == "__main__":
    unittest.main()
