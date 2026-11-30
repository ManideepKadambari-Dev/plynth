import importlib.util
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

# These tests run in plain Python: Blender's modules are replaced by stand-ins that record what is asked of them.
# Inside Blender the real modules are there, so they are left alone and the tests are skipped.
IN_BLENDER = importlib.util.find_spec("bpy") is not None
for name in ("bpy", "bmesh", "mathutils", "mathutils.geometry", "mathutils.bvhtree", "bpy_extras"):
    if not IN_BLENDER:
        sys.modules.setdefault(name, mock.MagicMock())

from plynth.building import opening_assets, opening_fills  # noqa: E402
from plynth.fills import common  # noqa: E402

OUTLINE = [[-0.45, 0.0], [0.45, 0.0], [0.45, 2.1], [-0.45, 2.1]]
INNER = [[-0.4, 0.0], [0.4, 0.0], [0.4, 2.05], [-0.4, 2.05]]
FLOOR = {"id": "f1", "elevation": 0.0}


# Makes an opening as the job gives it, on a wall along X whose right side looks down the plan.
def make_opening(**changes):
    opening = {"id": "o1", "type": "door", "centre": [2.0, 0.0], "tangent": [1.0, 0.0], "right": [0.0, -1.0],
               "sill": 0.0, "thickness": 0.2, "outline": OUTLINE, "inner_outline": INNER,
               "slots": {"frame": "Frame_White"}}
    opening.update(changes)
    return opening


class Context:
    # Holds the parts of the build the steps read and write.
    def __init__(self, floors, loaded=None, **params):
        self.params = dict(floors=floors, **params)
        self.state = {"asset_collections": loaded or {}, "collections": {"f1": mock.MagicMock()}}


class Empty(dict):
    # Stands in for an empty object: attributes to set and custom properties to store.
    def __init__(self, name):
        super().__init__()
        self.name = name


# Returns the placement of an asset as the job gives it, at x along the wall.
def asset_at(asset_id, x):
    return {"id": asset_id, "location": [x, 0.0, 0.0], "rotation_z": 0.0, "scale": [1.0, 1.0, 1.0]}


@unittest.skipIf(IN_BLENDER, "needs the stand-in Blender modules")
class OpeningFitTests(unittest.TestCase):
    # An opening with no depth is built where it is; one with a depth moves its middle along right.
    def test_depth_moves_the_middle_across_the_wall(self):
        opening = make_opening()
        self.assertIs(opening_fills.at_depth(opening), opening)
        moved = opening_fills.at_depth(dict(opening, depth=0.06))
        self.assertAlmostEqual(moved["centre"][0], 2.0)
        self.assertAlmostEqual(moved["centre"][1], -0.06)
        self.assertEqual(opening["centre"], [2.0, 0.0])
        place = common.placer({"elevation": 0.5}, moved)
        self.assertEqual(place(0.1, 0.2, 0.0), (2.1, -0.06, 0.7))
        self.assertAlmostEqual(place(0.0, 0.0, 0.01)[1], -0.07)

    # The frame of a door stands a little proud of its wall, the others have their fill's frame depth.
    def test_frame_depths(self):
        self.assertAlmostEqual(opening_fills.frame_depth(make_opening()), 0.21)
        self.assertAlmostEqual(opening_fills.frame_depth(make_opening(type="window")), 0.07)
        self.assertAlmostEqual(opening_fills.frame_depth(make_opening(type="window", fill="glass_wall")), 0.09)
        self.assertAlmostEqual(opening_fills.frame_depth(make_opening(fill="sliding_door", thickness=0.1)), 0.11)

    # The frame is the band round the inner outline in the frame slot, built at the depth, and it is counted.
    def test_frame_is_built_at_depth_in_the_frame_slot(self):
        ctx = Context([])
        opening = make_opening(depth=-0.05)
        calls = {}

        def prism(bm, ring, holes, w0, w1, place, slot):
            calls.update(w0=w0, w1=w1, slot=slot, at=place(0.0, 0.0, 0.0))

        with mock.patch.object(opening_fills.meshes, "add_prism_uv", prism), \
                mock.patch.object(opening_fills.common, "finish") as finish:
            made = opening_fills.build_frame(ctx, FLOOR, opening)
        self.assertTrue(made)
        self.assertAlmostEqual(calls["w0"], -0.105)
        self.assertAlmostEqual(calls["w1"], 0.105)
        self.assertEqual(calls["slot"], 0)
        self.assertEqual(calls["at"], (2.0, 0.05, 0.0))
        self.assertEqual(finish.call_args[0][4:], ("Frame", "door", ["Frame_White"]))
        self.assertEqual(ctx.state["counts"]["frames"], 1)

    # A window frame gets the window kind, and an opening with no inner outline gives a warning and no frame.
    def test_frame_of_a_window_and_of_a_tiny_opening(self):
        ctx = Context([])
        with mock.patch.object(opening_fills.meshes, "add_prism_uv"), \
                mock.patch.object(opening_fills.common, "finish") as finish:
            opening_fills.build_frame(ctx, FLOOR, make_opening(type="window"))
        self.assertEqual(finish.call_args[0][5], "window")
        self.assertFalse(opening_fills.build_frame(ctx, FLOOR, make_opening(inner_outline=[])))
        self.assertEqual([p["code"] for p in ctx.state["problems"]], ["fill_failed"])

    # Every copy of a repeat fit is placed like the first, one empty each, named in order.
    def test_repeats_are_placed_like_the_asset(self):
        made = []

        def new(name, data):
            empty = Empty(name)
            made.append(empty)
            return empty

        collection = object()
        window = dict(make_opening(type="window", asset=asset_at("win_a", 1.0)),
                      asset_repeats=[asset_at("win_a", 2.0), asset_at("win_a", 3.0)])
        ctx = Context([{"id": "f1", "openings": [window]}], {"win_a": collection})
        with mock.patch.object(opening_assets.bpy.data.objects, "new", new):
            opening_assets.run(ctx)
        self.assertEqual([e.name for e in made], ["win_a_o1", "win_a_o1_2", "win_a_o1_3"])
        self.assertEqual([e.location[0] for e in made], [1.0, 2.0, 3.0])
        self.assertTrue(all(e.instance_collection is collection for e in made))
        self.assertEqual(ctx.state["opening_assets"], {"o1": "win_a_o1"})
        self.assertEqual(ctx.state["opening_asset_repeats"], {"o1": ["win_a_o1_2", "win_a_o1_3"]})
        self.assertEqual(ctx.state["counts"]["opening_assets"], 3)

    # The frame is built round an asset that loaded, only when the opening asks for it.
    def test_the_frame_follows_plynth_frame(self):
        with_frame = make_opening(id="o1", asset=asset_at("door_a", 1.0), plynth_frame=True)
        without = make_opening(id="o2", asset=asset_at("door_a", 3.0))
        ctx = Context([{"id": "f1", "openings": [with_frame, without]}], {"door_a": object()})
        with mock.patch.object(opening_assets.bpy.data.objects, "new", lambda n, d: mock.MagicMock()), \
                mock.patch.object(opening_assets.opening_fills, "build_frame") as frame:
            opening_assets.run(ctx)
        self.assertEqual([c[0][2]["id"] for c in frame.call_args_list], ["o1"])

    # An asset that did not load warns, gets no frame and no repeats, and the built fill is used instead.
    def test_a_missing_asset_gets_the_built_fill_and_no_extras(self):
        window = dict(make_opening(type="window", asset=asset_at("win_gone", 1.0), plynth_frame=True),
                      asset_repeats=[asset_at("win_gone", 2.0)])
        ctx = Context([{"id": "f1", "openings": [window]}], {})
        with mock.patch.object(opening_assets.bpy.data.objects, "new") as new, \
                mock.patch.object(opening_assets.opening_fills, "build_frame") as frame, \
                mock.patch.object(opening_assets, "fill_after_all") as fill:
            opening_assets.run(ctx)
        new.assert_not_called()
        frame.assert_not_called()
        fill.assert_called_once()
        self.assertEqual([p["code"] for p in ctx.state["problems"]], ["fill_asset_failed"])

    # A copy of a repeat that cannot be placed warns and the others still go in.
    def test_a_bad_repeat_copy_warns(self):
        window = dict(make_opening(type="window", asset=asset_at("win_a", 1.0)),
                      asset_repeats=[asset_at("win_b", 2.0), asset_at("win_a", 3.0)])
        ctx = Context([{"id": "f1", "openings": [window]}], {"win_a": object()})
        with mock.patch.object(opening_assets.bpy.data.objects, "new", lambda n, d: mock.MagicMock()):
            opening_assets.run(ctx)
        self.assertEqual([p["code"] for p in ctx.state["problems"]], ["fill_asset_failed"])
        self.assertEqual(ctx.state["counts"]["opening_assets"], 2)


if __name__ == "__main__":
    unittest.main()
