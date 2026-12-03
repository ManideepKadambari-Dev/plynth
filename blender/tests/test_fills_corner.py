import unittest

import bpy

import test_fills_facade as facade
from opening_helpers import rectangle
from plynth import meshes
from plynth.building import opening_fills

EAST = {"centre": (2.8, -0.8), "tangent": (0.0, -1.0), "right": (1.0, 0.0)}
TOLERANCE = 1e-4


# Returns the low and high corner of an object's vertices in world metres.
def world_bounds(obj):
    points = [obj.matrix_world @ v.co for v in obj.data.vertices]
    return (tuple(min(p[i] for p in points) for i in range(3)), tuple(max(p[i] for p in points) for i in range(3)))


# Returns a pair of window openings meeting at the corner (2.8, 0): a on the top wall by its end jamb, b on the
# wall that runs down from the corner by its start jamb, each 0.3 m from the corner.
def pair(post=None):
    a = facade.opening("window", "window", 1.0, 1.2, sill=0.9, oid="a", wall="w1")
    b = facade.opening("window", "window", 1.0, 1.2, sill=0.9, oid="b", wall="w2", place=EAST)
    for found, side, other, u in ((a, "end", "b", 0.8), (b, "start", "a", -0.8)):
        corner = {"opening": other, "point": "p1", "u": u}
        if post:
            corner["post"] = post
        found["corner"] = {"start": None, "end": None, side: corner}
    return [a, b]


class CornerWindowTests(facade.FacadeFillTest):
    # Fits both openings through the build step the way a build does, with the given part assets on the floor.
    def fit(self, openings, part_assets=None):
        floor = {"id": "f1", "elevation": 0.0, "openings": openings}
        if part_assets:
            floor["part_assets"] = part_assets
        for found in openings:
            self.assertTrue(opening_fills.build_fill(self.ctx, floor, found))
        return {name: bpy.data.objects.get("f1_%s_Corner" % name) for name in ("a", "b")}

    # An opening with no corner builds exactly one object, as before.
    def test_no_corner_unchanged(self):
        found = facade.opening("window", "window", 1.0, 1.2, sill=0.9)
        floor = {"id": "f1", "elevation": 0.0, "openings": [found]}
        self.assertTrue(opening_fills.build_fill(self.ctx, floor, found))
        self.assertEqual([o.name for o in bpy.data.objects], ["f1_o1_Window"])

    # Without a post each opening gets a corner light out to the slanted joint at the corner point, in the frame
    # and glass slots, as an object of the window kind that belongs to its opening.
    def test_light_without_post(self):
        made = self.fit(pair())
        for name, obj in made.items():
            self.assertIsNotNone(obj, name)
            self.assertEqual(obj["plynth_kind"], "window")
            self.assertEqual(obj["plynth_id"], name)
            self.assertEqual([m.name for m in obj.data.materials], ["Frame", "Glass"])
            self.assertTrue(meshes.is_manifold(obj))
            self.assertGreater(meshes.volume(obj), 0.0)
        low, high = world_bounds(made["a"])
        self.assertAlmostEqual(low[0], 2.5, delta=TOLERANCE)
        self.assertLess(high[0], 2.8 + 0.04)
        self.assertGreater(high[0], 2.8)
        self.assertAlmostEqual(low[2], 0.9, delta=TOLERANCE)
        self.assertAlmostEqual(high[2], 2.1, delta=TOLERANCE)
        low, high = world_bounds(made["b"])
        self.assertAlmostEqual(low[1], -0.3, delta=TOLERANCE)
        self.assertAlmostEqual(high[1], 0.0, delta=0.04)

    # With a post the lower id opening builds a square post on the corner point and both lights stop at its faces.
    def test_post(self):
        made = self.fit(pair(post=0.2))
        low, high = world_bounds(made["a"])
        self.assertAlmostEqual(high[0], 2.9, delta=TOLERANCE)
        self.assertAlmostEqual(low[1], -0.1, delta=TOLERANCE)
        self.assertAlmostEqual(high[1], 0.1, delta=TOLERANCE)
        self.assertAlmostEqual(low[2], 0.9, delta=TOLERANCE)
        self.assertAlmostEqual(high[2], 2.1, delta=TOLERANCE)
        self.assertTrue(meshes.is_manifold(made["a"]))
        low, high = world_bounds(made["b"])
        self.assertAlmostEqual(high[1], -0.1, delta=TOLERANCE)
        self.assertLess(high[0], 2.8 + 0.04)

    # A corner post asset on either opening leaves Plynth's post out, so the lights end at the post faces only.
    def test_post_asset_skips_post(self):
        for part in ("a", "b"):
            with self.subTest(part=part):
                self.setUp()
                assets = [{"part": part, "kind": "bay_window", "role": "corner_post", "object": "f1_%s_Post_01" % part,
                           "asset": "post", "location": [2.8, 0.0, 0.9], "rotation_z": 0.0, "scale": [1, 1, 1],
                           "materials": [], "hidden_parts": []}]
                made = self.fit(pair(post=0.2), assets)
                low, high = world_bounds(made["a"])
                self.assertLess(high[0], 2.8 + 0.04)
                self.assertLess(high[1], 0.04)
                self.assertAlmostEqual(high[0] - 2.8, 0.0, delta=0.05)

    # A glass wall with a post gets only the post, as its glass already runs to the corner.
    def test_glass_wall_gets_post_only(self):
        openings = pair(post=0.2)
        for found in openings:
            found["fill"] = "glass_wall"
        made = self.fit(openings)
        self.assertIsNone(made["b"])
        self.assertEqual([m.name for m in made["a"].data.materials], ["Frame"])
        low, high = world_bounds(made["a"])
        self.assertAlmostEqual(high[0] - low[0], 0.2, delta=TOLERANCE)


if __name__ == "__main__":
    unittest.main()
