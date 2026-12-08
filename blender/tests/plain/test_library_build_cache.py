"""Tests of the build cache shared by every project of a library (hulls and kept files), in plain Python with no
Blender: python -I test_library_build_cache.py"""
import importlib.util
import json
import os
import random
import struct
import tempfile
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
SPEC = importlib.util.spec_from_file_location("plynth_cache_alone", os.path.join(PLYNTH, "cache.py"))
cache = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cache)


class Context:
    # Holds a job's params and state as the worker's context does.
    def __init__(self, params):
        self.params = params
        self.state = {}


# Returns a hull the way the collision step keeps it: corners read from float32 mesh data and triangles.
def stored_hull(seed):
    rng = random.Random(seed)
    corners = [[struct.unpack("f", struct.pack("f", rng.uniform(-3.0, 3.0)))[0] for _ in range(3)] for _ in range(40)]
    faces = [[rng.randrange(40) for _ in range(3)] for _ in range(76)]
    return {"vertices": corners, "faces": faces}


# Returns the bit pattern of every number of a kept hull, so equal values with other bits would show.
def bits(stored):
    return [struct.pack("<d", c) for corner in stored["vertices"] for c in corner], stored["faces"]


class LibraryBuildCacheTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.library = os.path.join(self.folder.name, "Library", "cache", "build")

    def tearDown(self):
        self.folder.cleanup()

    # Returns a job context for a project with its own cache and, when shared, the library cache.
    def job(self, project, shared=True):
        params = {"cache": {"folder": os.path.join(self.folder.name, project, "cache"), "version": cache.VERSION}}
        if shared:
            params["cache"]["library_folder"] = self.library
        return Context(params)

    # A job without a cache object, with another version or with no library folder has no library cache.
    def test_library_folder_needs_a_cache(self):
        self.assertIsNone(cache.library_folder_of(Context({})))
        self.assertIsNone(cache.library_folder_of(Context({"cache": {"folder": "x", "version": 99,
                                                                      "library_folder": "y"}})))
        self.assertIsNone(cache.library_folder_of(self.job("a", shared=False)))
        self.assertEqual(cache.library_folder_of(self.job("a")), self.library)

    # A hull kept by one project comes back to another project bit for bit, is copied into that project's cache
    # and counts as reused; it is the same as the hull made without any cache.
    def test_hull_from_another_project_is_the_same(self):
        parts = [2, 40, "abc", [64], "5.2.0", "code"]
        made = stored_hull(7)
        first = self.job("first")
        self.assertIsNone(cache.shared_lookup(first, "hull", "hulls", parts))
        cache.shared_store(first, "hull", "hulls", parts, made)
        self.assertTrue(os.path.isfile(cache.entry_path(self.library, "hulls", parts)))

        second = self.job("second")
        found = cache.shared_lookup(second, "hull", "hulls", parts)
        self.assertEqual(bits(found), bits(made))
        self.assertEqual(second.state["reused_results"], 1)
        self.assertEqual(cache.read_entry(second.params["cache"]["folder"], "hull", parts), found)

        os.remove(cache.entry_path(self.library, "hulls", parts))
        again = self.job("second")
        self.assertEqual(bits(cache.shared_lookup(again, "hull", "hulls", parts)), bits(made))

    # The project cache is looked at first, so a project keeps its own result even when the library has another.
    def test_project_cache_comes_first(self):
        parts = ["p"]
        project = self.job("own")
        cache.store(project, "hull", parts, {"empty": True})
        cache.write_entry(self.library, "hulls", parts, stored_hull(1))
        self.assertEqual(cache.shared_lookup(project, "hull", "hulls", parts), {"empty": True})

    # A job with no library folder neither reads nor writes the library.
    def test_no_library_folder_leaves_the_library_alone(self):
        parts = ["q"]
        cache.write_entry(self.library, "hulls", parts, stored_hull(2))
        alone = self.job("alone", shared=False)
        self.assertIsNone(cache.shared_lookup(alone, "hull", "hulls", parts))
        cache.shared_store(alone, "hull", "hulls", ["r"], {"empty": True})
        self.assertFalse(os.path.exists(cache.entry_path(self.library, "hulls", ["r"])))

    # Kept files come back byte for byte, and a broken entry or a lost file is a miss.
    def test_kept_files(self):
        source = os.path.join(self.folder.name, "copy.png")
        data = bytes(random.Random(3).randrange(256) for _ in range(5000))
        with open(source, "wb") as handle:
            handle.write(data)
        parts = ["preview", 1]
        cache.keep_file(self.library, "previews", parts, source)
        target = os.path.join(self.folder.name, "back.png")
        self.assertTrue(cache.fetch_file(self.library, "previews", parts, target))
        with open(target, "rb") as handle:
            self.assertEqual(handle.read(), data)
        with open(cache.entry_path(self.library, "previews", parts), "w", encoding="utf-8") as handle:
            handle.write("{broken")
        self.assertFalse(cache.fetch_file(self.library, "previews", parts, target))
        cache.keep_file(self.library, "previews", parts, source)
        os.remove(cache.artifact_path(self.library, "previews", parts, source))
        self.assertFalse(cache.fetch_file(self.library, "previews", parts, target))

    # Many threads writing the same entry at once leave one whole entry and no temporary files.
    def test_writes_at_once(self):
        parts = ["same"]
        made = stored_hull(5)
        threads = [threading.Thread(target=cache.write_entry, args=(self.library, "hulls", parts, made))
                   for _ in range(16)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(bits(cache.read_entry(self.library, "hulls", parts)), bits(made))
        self.assertEqual([n for n in os.listdir(os.path.join(self.library, "hulls")) if n.endswith(".tmp")], [])

    # The code part follows the contents of the named files, not their change times.
    def test_code_part_follows_contents(self):
        first = cache.code_part("cache.py")
        self.assertEqual(first, cache.code_part("cache.py"))
        self.assertNotEqual(first, cache.code_part("cache.py", "imagehead.py"))
        self.assertEqual(len(first), 40)

    # The entry written for the library is plain JSON with the cache version.
    def test_entry_format(self):
        cache.write_entry(self.library, "hulls", ["v"], {"empty": True})
        with open(cache.entry_path(self.library, "hulls", ["v"]), "r", encoding="utf-8") as handle:
            self.assertEqual(json.load(handle), {"version": cache.VERSION, "data": {"empty": True}})


if __name__ == "__main__":
    unittest.main()
