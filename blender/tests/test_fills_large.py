import unittest

import bpy

import helpers  # noqa: F401
from opening_helpers import rectangle, round_arch
from plynth.building import opening_fills
from plynth.exporting import kit_pieces
from plynth.fills import glazing
from plynth.registry import OPENING_FILLS
from test_fills_facade import TOP, FacadeFillTest, islands, opening, points_of

TOLERANCE = 1e-5
DOOR_FILLS = {
    "garage_door": ["Frame", "Door", "Glass", "Handle"],
    "roller_shutter": ["Frame", "Door", "Handle"],
    "bifold_door": ["Frame", "Door", "Glass", "Handle"],
    "double_door": ["Frame", "Door", "Glass", "Handle"],
}


class RegistryTests(FacadeFillTest):
    # Every large fill is registered by the id core gives and is never the own fill of a type.
    def test_registered(self):
        for fill in list(DOOR_FILLS) + ["shop_front"]:
            entry = OPENING_FILLS.get(fill)
            self.assertIsNotNone(entry, fill)
            self.assertEqual(tuple(entry.types), ())
            self.assertIn(fill, opening_fills.FRAME_DEPTHS)
            self.assertIn(fill, kit_pieces.FILL_SLOTS)
        self.assertIs(opening_fills.entry_for("door"), OPENING_FILLS.get("door"))

    # The build step fits a large fill that an opening names.
    def test_build_step(self):
        for fill, kind in [("garage_door", "door"), ("roller_shutter", "door"), ("bifold_door", "door"),
                           ("double_door", "door"), ("shop_front", "window")]:
            with self.subTest(fill=fill):
                self.setUp()
                found = opening(kind, fill, 3.0, 2.4)
                floor = {"id": "f1", "elevation": 0.0, "openings": [found]}
                self.assertTrue(opening_fills.build_fill(self.ctx, floor, found))
                self.assertEqual(self.ctx.state["counts"]["fills"], 1)

    # The frame depth stays inside a thin wall for the door fills.
    def test_frame_depth(self):
        found = opening("door", "garage_door", 3.0, 2.4, thickness=0.05)
        self.assertAlmostEqual(opening_fills.frame_depth(found), 0.06)
        found = opening("door", "roller_shutter", 3.0, 2.4)
        self.assertAlmostEqual(opening_fills.frame_depth(found), 0.14)


class DoorFillTests(FacadeFillTest):
    # Each large door is one closed object with the slots it uses, no collision, and stays inside the wall.
    def test_default(self):
        for fill, slots in DOOR_FILLS.items():
            with self.subTest(fill=fill):
                self.setUp()
                obj = self.make(fill, [opening("door", fill, 3.0, 2.4)])
                self.assert_solid(obj, slots)
                self.assertEqual(obj.name, "f1_o1_Door")
                self.assert_no_collision(obj)
                ys = [v.co.y for v in obj.data.vertices]
                self.assertLessEqual(max(abs(y) for y in ys), 0.07 + TOLERANCE)
                xs = [v.co.x for v in obj.data.vertices]
                self.assertLessEqual(max(xs) - min(xs), 3.0 + TOLERANCE)

    # Sizes from a narrow personal door to a wide loading bay stay closed.
    def test_sizes(self):
        for fill in DOOR_FILLS:
            for width, height in ((0.9, 2.1), (2.4, 2.1), (5.0, 3.0), (8.0, 4.5)):
                with self.subTest(fill=fill, width=width):
                    self.setUp()
                    obj = self.make(fill, [opening("door", fill, width, height)])
                    self.assertTrue(meshes_manifold(obj))

    # A door in a thin wall keeps its frame inside the wall.
    def test_thin_wall(self):
        for fill in DOOR_FILLS:
            with self.subTest(fill=fill):
                self.setUp()
                obj = self.make(fill, [opening("door", fill, 2.4, 2.1, thickness=0.08)])
                self.assertTrue(meshes_manifold(obj))
                ys = [v.co.y for v in obj.data.vertices]
                self.assertLessEqual(max(abs(y) for y in ys), 0.045 + TOLERANCE)

    # An arched opening gets a frame band and panels, still closed.
    def test_arch(self):
        arch = round_arch(2.6, 3.0)
        for fill in DOOR_FILLS:
            with self.subTest(fill=fill):
                self.setUp()
                obj = self.make(fill, [opening("door", fill, 2.6, 3.0, outline=arch, shape="round_arch")])
                self.assertTrue(meshes_manifold(obj))
                self.assertGreater(len(obj.data.polygons), 0)

    # Each door is the same every time it is built.
    def test_repeatable(self):
        for fill in DOOR_FILLS:
            with self.subTest(fill=fill):
                self.setUp()
                first = self.make(fill, [opening("door", fill, 3.0, 2.4)])
                counts = (len(first.data.vertices), len(first.data.polygons))
                self.setUp()
                second = self.make(fill, [opening("door", fill, 3.0, 2.4)])
                self.assertEqual(counts, (len(second.data.vertices), len(second.data.polygons)))


class SectionalTests(FacadeFillTest):
    # The panels are about half a metre high; the top one is glass when the door is wide.
    def test_sections(self):
        obj = self.make("garage_door", [opening("door", "garage_door", 3.0, 2.4)])
        self.assertEqual(len(islands(obj, "Glass")), 1)
        door = islands(obj, "Door")
        self.assertGreaterEqual(len(door), 5)
        narrow = self.make_again("garage_door", opening("door", "garage_door", 1.4, 2.4))
        self.assertEqual(len(islands(narrow, "Glass")), 0)

    # Builds again on a clean scene.
    def make_again(self, fill, found):
        self.setUp()
        return self.make(fill, [found])


class RollerTests(FacadeFillTest):
    # Slats are thin and stacked from the bottom bar to the head box, none touching the next.
    def test_slats(self):
        obj = self.make("roller_shutter", [opening("door", "roller_shutter", 3.0, 2.4)])
        found = islands(obj, "Door")
        self.assertGreater(len(found), 30)
        for group in found:
            zs = [p[2] for p in points_of([group])]
            self.assertLessEqual(max(zs) - min(zs), 0.08 + TOLERANCE)
        self.assertEqual(len(islands(obj, "Glass")), 0)


class BifoldTests(FacadeFillTest):
    # The panels are an even number and none is wider than 0.9 metres.
    def test_panels(self):
        for width, panels in ((1.6, 2), (3.0, 4), (5.0, 6)):
            with self.subTest(width=width):
                self.setUp()
                obj = self.make("bifold_door", [opening("door", "bifold_door", width, 2.1)])
                found = islands(obj, "Glass")
                self.assertEqual(len(found), panels)
                for group in found:
                    xs = [p[0] for p in points_of([group])]
                    self.assertLessEqual(max(xs) - min(xs), 0.9 + TOLERANCE)


class DoubleDoorTests(FacadeFillTest):
    # Two leaves, each with a glass pane, meeting in the middle.
    def test_leaves(self):
        obj = self.make("double_door", [opening("door", "double_door", 1.8, 2.1)])
        found = islands(obj, "Glass")
        self.assertEqual(len(found), 2)
        centres = sorted(sum(p[0] for p in points_of([group])) / len(points_of([group])) for group in found)
        middle = TOP["centre"][0]
        self.assertLess(centres[0], middle)
        self.assertGreater(centres[1], middle)
        self.assertAlmostEqual(centres[0] + centres[1], 2 * middle, places=4)


class ShopFrontTests(FacadeFillTest):
    # A shop front has a riser, mullions at the spacing and glass between them.
    def test_default(self):
        obj = self.make("shop_front", [opening("window", "shop_front", 5.0, 2.8)])
        self.assert_solid(obj, ["Frame", "Glass"])
        self.assertEqual(obj.name, "f1_o1_Window")
        self.assert_no_collision(obj)
        panes = glazing.part_count(5.0 - 0.12, 1.5)
        self.assertEqual(len(islands(obj, "Glass")), panes * 2)

    # A low window has no riser or transom: one band of panes.
    def test_low(self):
        obj = self.make("shop_front", [opening("window", "shop_front", 3.0, 1.2, sill=0.9)])
        self.assert_solid(obj, ["Frame", "Glass"])
        self.assertEqual(len(islands(obj, "Glass")), glazing.part_count(3.0 - 0.12, 1.5))

    # An arched shop front and a tiny one stay closed.
    def test_edges(self):
        arch = round_arch(2.6, 2.4)
        cases = [opening("window", "shop_front", 2.6, 2.4, outline=arch, shape="round_arch"),
                 opening("window", "shop_front", 0.4, 0.4, sill=1.0)]
        for case in cases:
            with self.subTest(width=case["width"]):
                self.setUp()
                obj = self.make("shop_front", [case])
                self.assertTrue(meshes_manifold(obj))
                self.assertTrue(islands(obj, "Glass"))


# Says whether the object is closed everywhere.
def meshes_manifold(obj):
    from plynth import meshes
    return meshes.is_manifold(obj) and meshes.volume(obj) > 0.0


if __name__ == "__main__":
    unittest.main()
