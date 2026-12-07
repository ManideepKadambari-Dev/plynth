import os
import unittest

import helpers
from plynth import cache
from plynth.building import collision
from plynth.jobs import Context, Job
from test_collision_hulls import cylinder_points, noisy_points, sphere_points


# Returns the vertex and face lists of a mesh as plain numbers, for comparing two builds.
def describe(mesh):
    return ([tuple(v.co) for v in mesh.vertices], [tuple(p.vertices) for p in mesh.polygons])


class BuildCacheTests(helpers.TempFolderTest):
    # Returns a context whose job asks for a cache in this test's folder, or for none.
    def make_context(self, use_cache=True):
        params = {}
        if use_cache:
            params["cache"] = {"folder": self.path("cache"), "version": 1}
        return Context(Job("build", "test-1", self.path("result.json"), params))

    def tearDown(self):
        collision.active_job = None
        super().tearDown()

    def test_store_and_lookup_round_trip(self):
        ctx = self.make_context()
        parts = ["a", 1, {"k": [1, 2]}]
        self.assertIsNone(cache.lookup(ctx, "kind", parts))
        cache.store(ctx, "kind", parts, {"value": [1.5, 2.5]})
        self.assertEqual(cache.lookup(ctx, "kind", parts), {"value": [1.5, 2.5]})
        self.assertEqual(ctx.state["reused_results"], 1)
        self.assertIsNone(cache.lookup(ctx, "kind", parts + [0]))
        self.assertIsNone(cache.lookup(ctx, "other", parts))

    def test_no_cache_param_stores_nothing(self):
        ctx = self.make_context(use_cache=False)
        cache.store(ctx, "kind", ["a"], {"value": 1})
        self.assertIsNone(cache.lookup(ctx, "kind", ["a"]))
        self.assertFalse(os.path.exists(self.path("cache")))
        self.assertNotIn("reused_results", ctx.state)

    def test_a_broken_entry_is_a_miss(self):
        ctx = self.make_context()
        cache.store(ctx, "kind", ["a"], {"value": 1})
        path = cache.entry_path(self.path("cache"), "kind", ["a"])
        with open(path, "w", encoding="utf-8") as handle:
            handle.write("{broken")
        self.assertIsNone(cache.lookup(ctx, "kind", ["a"]))

    def test_a_changed_file_gives_another_key(self):
        target = self.path("source.txt")
        with open(target, "w", encoding="utf-8") as handle:
            handle.write("one")
        before = cache.file_part(target)
        with open(target, "w", encoding="utf-8") as handle:
            handle.write("longer text")
        self.assertNotEqual(before, cache.file_part(target))
        self.assertEqual(cache.file_part(self.path("missing.txt"))[2], "missing")

    def test_cached_hulls_equal_fresh_ones(self):
        for label, points in (("sphere", sphere_points()), ("cylinder", cylinder_points()), ("noisy", noisy_points())):
            ctx = self.make_context()
            collision.active_job = None
            fresh = collision.hull_points_mesh(label + "_fresh", points)
            collision.active_job = ctx
            first = collision.hull_points_mesh(label + "_first", points)
            self.assertNotIn("reused_results", ctx.state)
            second = collision.hull_points_mesh(label + "_second", points)
            self.assertEqual(ctx.state["reused_results"], 1, label)
            self.assertEqual(describe(first), describe(fresh), label)
            self.assertEqual(describe(second), describe(fresh), label)
            self.assertEqual(len(second.edges), len(fresh.edges), label)

    def test_a_flat_point_set_has_no_hull_with_or_without_the_cache(self):
        flat = [(x * 0.1, y * 0.1, 0.0) for x in range(5) for y in range(5)]
        ctx = self.make_context()
        collision.active_job = ctx
        self.assertIsNone(collision.hull_points_mesh("flat_a", flat))
        self.assertIsNone(collision.hull_points_mesh("flat_b", flat))
        self.assertEqual(ctx.state["reused_results"], 1)

    def test_a_magenta_check_is_kept_by_the_content_of_the_file(self):
        from plynth import shading
        from plynth.quality import materials as quality_materials
        ctx = self.make_context()
        pink = self.path("pink.png")
        shading.write_constant_png(pink, (255, 0, 255))
        self.assertTrue(quality_materials.is_magenta_file(ctx, pink))
        self.assertNotIn("reused_results", ctx.state)
        copy = self.path("copy.png")
        with open(pink, "rb") as source, open(copy, "wb") as target:
            target.write(source.read())
        self.assertTrue(quality_materials.is_magenta_file(ctx, copy))
        self.assertEqual(ctx.state["reused_results"], 1)
        green = self.path("green.png")
        shading.write_constant_png(green, (0, 255, 0))
        self.assertFalse(quality_materials.is_magenta_file(ctx, green))
        self.assertEqual(ctx.state["reused_results"], 1)
        plain = self.make_context(use_cache=False)
        self.assertTrue(quality_materials.is_magenta_file(plain, pink))
        self.assertFalse(quality_materials.is_magenta_file(plain, green))


if __name__ == "__main__":
    unittest.main()
