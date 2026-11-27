import os
import unittest

import bpy

import helpers  # noqa: F401
from generator_helpers import SAMPLES
from plynth import generating, meshes
from schema_check import load_schema, validate

PATH = os.path.join(SAMPLES, "louvers.py")
SLACK = 0.01
TOLERANCE = 1e-6


# Returns the values of every parameter of the declaration, the height set to 3 metres, with changes.
def values(declaration, **changes):
    found = {p["id"]: p["default"] for p in declaration["params"]}
    found["height"] = 3.0
    found.update(changes)
    return found


class LouversTests(unittest.TestCase):
    # Reads the sample generator and starts from an empty scene.
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.loaded = generating.load_generator(PATH, "louvers")
        self.collection = bpy.data.collections.new("Generated")
        bpy.context.scene.collection.children.link(self.collection)

    # Runs the generator with these values and returns its one object and the declared size.
    def run_with(self, **changes):
        params = values(self.loaded.declaration, **changes)
        size = {"width": params["width"], "depth": params["depth"], "height": params["height"]}
        item = {"id": "i1", "params": params, "size": size, "slots": {"material": "Louvers_Material"}}
        gen = generating.Gen(None, self.loaded, item, self.collection)
        made = self.loaded.generate(gen)
        self.assertEqual(len(made), 1)
        return made[0], size

    # Checks that the object is closed, faces outward, uses its one slot and stays inside the declared size.
    def assert_fits(self, obj, size):
        self.assertTrue(meshes.is_manifold(obj))
        self.assertGreater(meshes.volume(obj), 0.0)
        self.assertEqual([m.name for m in obj.data.materials], ["Louvers_Material"])
        xs = [v.co.x for v in obj.data.vertices]
        ys = [v.co.y for v in obj.data.vertices]
        zs = [v.co.z for v in obj.data.vertices]
        self.assertLessEqual(max(abs(x) for x in xs), size["width"] / 2.0 + SLACK)
        self.assertLessEqual(max(abs(y) for y in ys), size["depth"] / 2.0 + SLACK)
        self.assertGreaterEqual(min(zs), -TOLERANCE)
        self.assertLessEqual(max(zs), size["height"] + SLACK)

    # The declaration matches the generator schema, needs no add-on and has one material parameter.
    def test_declaration(self):
        declaration = generating.read_declaration(PATH)
        self.assertEqual(validate(declaration, load_schema("generator")), [])
        self.assertEqual(declaration["addons"], [])
        self.assertEqual([p["id"] for p in declaration["params"] if p["type"] == "material"], ["material"])
        self.assertEqual([c["id"] for c in declaration["params"][2]["choices"]], ["vertical", "horizontal"])

    # The defaults give closed upright fins between two rails inside the size.
    def test_defaults(self):
        obj, size = self.run_with()
        self.assert_fits(obj, size)

    # Fins come at the spacing: 2 metres at 0.15 gives 14 upright fins, then the two rails.
    def test_fin_count(self):
        obj, size = self.run_with(rails=False)
        self.assertEqual(len(obj.data.polygons), 14 * 6)
        obj, size = self.run_with(rails=True)
        self.assertEqual(len(obj.data.polygons), 16 * 6)
        obj, size = self.run_with(direction="horizontal", rails=False, height=1.0, spacing=0.25)
        self.assertEqual(len(obj.data.polygons), 4 * 6)

    # Every angle, direction and the edge values stay closed and inside the size.
    def test_edges(self):
        cases = [dict(angle=-80.0), dict(angle=45.0), dict(angle=80.0, thickness=0.1, depth=0.02),
                 dict(direction="horizontal"), dict(direction="horizontal", angle=60.0, rails=False),
                 dict(width=0.2, height=0.2, spacing=2.0), dict(width=20.0, spacing=0.03),
                 dict(width=20.0, height=12.0, direction="horizontal", spacing=0.03, depth=0.6)]
        for case in cases:
            with self.subTest(case=case):
                obj, size = self.run_with(**case)
                self.assert_fits(obj, size)


if __name__ == "__main__":
    unittest.main()
