import os
import unittest

import bmesh
import bpy

from build_helpers import BuildTest
from opening_helpers import SETTINGS, TOP_WALL, job, rectangle, square_floor, straight_opening

DEPTH = 0.05


# Returns an asset placement: the pivot at x along the top wall and at the given depth (metres along right,
# which is minus Y on that wall), the scale a fit gave it.
def placement(asset_id, x, depth, scale, sill=0.0):
    return {"id": asset_id, "location": [x, -depth, sill], "rotation_z": 0.0, "scale": list(scale)}


# Makes one opening of the top wall at x with an asset and the fitting fields of the job.
def opening_at(oid, kind, x, width, height, sill, asset, depth=0.0, **extra):
    top = dict(TOP_WALL, centre=(x, 0.0))
    opening = straight_opening(oid, "w1", kind, "rectangle", rectangle(width, height), width, height, sill, **top)
    opening["asset"] = asset
    if depth:
        opening["depth"] = depth
    opening.update(extra)
    return opening


# Returns the job of a wall with four openings, one for each fit: a door with the leaf only fit and Plynth's frame
# at the outside depth, a window stretched at the inside depth, a window with its proportions kept and a window
# repeated twice.
def fit_job(door_file, window_file):
    door = opening_at("o1", "door", 0.7, 0.9, 2.1, 0.0, placement("door_a", 0.7, -DEPTH, (0.8, 1.0, 2.05)),
                      depth=-DEPTH, plynth_frame=True)
    stretch = opening_at("o2", "window", 1.6, 0.7, 1.2, 0.9, placement("window_a", 1.6, DEPTH, (0.7, 1.0, 1.2), 0.9),
                         depth=DEPTH)
    keep = opening_at("o3", "window", 2.5, 0.8, 1.2, 0.9, placement("window_a", 2.5, 0.0, (0.8, 0.8, 0.8), 0.9))
    repeat = opening_at("o4", "window", 3.45, 0.9, 1.2, 0.9, placement("window_a", 3.225, 0.0, (0.45, 1.0, 1.2), 0.9),
                        asset_repeats=[placement("window_a", 3.675, 0.0, (0.45, 1.0, 1.2), 0.9)])
    data = job([square_floor([door, stretch, keep, repeat])], dict(SETTINGS, bevel_width=0.0))
    data["params"]["assets"] = [
        {"id": "door_a", "blend_file": door_file, "collection": "door_a", "materials": []},
        {"id": "window_a", "blend_file": window_file, "collection": "window_a", "materials": []}]
    return data["params"]


class OpeningFitTests(BuildTest):
    # Writes a blend file holding one collection with a box of the given size and returns its path.
    def make_asset(self, name, size):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bm = bmesh.new()
        bmesh.ops.create_cube(bm, size=1.0)
        bmesh.ops.scale(bm, vec=size, verts=bm.verts)
        bmesh.ops.translate(bm, vec=(0.0, 0.0, size[2] / 2.0), verts=bm.verts)
        mesh = bpy.data.meshes.new(name)
        bm.to_mesh(mesh)
        bm.free()
        collection = bpy.data.collections.new(name)
        collection.objects.link(bpy.data.objects.new(name, mesh))
        path = self.path("library", name + ".blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.data.libraries.write(path, {collection})
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return path.replace("\\", "/")

    # Builds the job and returns the result.
    def build_fit_job(self):
        door = self.make_asset("door_a", (1.0, 0.05, 1.0))
        window = self.make_asset("window_a", (1.0, 0.05, 1.0))
        result = self.build(fit_job(door, window))
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result

    # Every fit places its asset, a repeat places each copy, and Plynth's frame is built for the door only (checked by its object).
    def test_each_fit_places_its_assets(self):
        result = self.build_fit_job()
        self.assertEqual(result["output"]["problems"], [])
        counts = result["output"]["counts"]
        self.assertEqual(counts["opening_assets"], 5)
        self.assertEqual(counts["fills"], 0)
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        names = {obj.name: obj for obj in bpy.data.objects}
        for name in ("door_a_o1", "window_a_o2", "window_a_o3", "window_a_o4", "window_a_o4_2"):
            self.assertIn(name, names)
        self.assertAlmostEqual(names["window_a_o4"].location.x, 3.225, places=5)
        self.assertAlmostEqual(names["window_a_o4_2"].location.x, 3.675, places=5)
        self.assertAlmostEqual(names["door_a_o1"].location.y, DEPTH, places=5)
        self.assertAlmostEqual(names["window_a_o2"].location.y, -DEPTH, places=5)

    # Plynth's frame sits at the door's outside depth, centred on the pivot of the asset across the wall.
    def test_the_frame_is_at_the_depth(self):
        self.build_fit_job()
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        self.assertIn("f1_o1_Frame", bpy.data.objects.keys(), sorted(bpy.data.objects.keys()))
        frame = bpy.data.objects["f1_o1_Frame"]
        self.assertEqual(frame["plynth_id"], "o1")
        ys = [(frame.matrix_world @ v.co).y for v in frame.data.vertices]
        self.assertAlmostEqual((min(ys) + max(ys)) / 2.0, DEPTH, places=4)
        self.assertGreater(max(ys) - min(ys), 0.1)


if __name__ == "__main__":
    unittest.main()
