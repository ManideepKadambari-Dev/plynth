import copy
import os
import unittest

import bpy
from mathutils import Matrix, Vector

import test_build_assets
import test_build_parts
from build_helpers import BuildTest
from schema_check import SCHEMA_FOLDER, load_schema, validate

DECK = "f1_dk1_Deck"
POST_SIZE = (0.05, 0.05, 0.9)
PANEL_SIZE = (0.8, 0.03, 0.8)
SCHEMA_FILE = os.path.join(SCHEMA_FOLDER, "blender-job-railing-assets.schema.json")


# Returns the text of a Wavefront file holding one box of the given size, its pivot at the middle of the bottom, written Y up as OBJ files are.
def box_obj(name, size):
    x, y, z = size[0] / 2, size[1] / 2, size[2]
    corners = [(-x, -y, 0), (x, -y, 0), (x, y, 0), (-x, y, 0), (-x, -y, z), (x, -y, z), (x, y, z), (-x, y, z)]
    faces = [(1, 4, 3, 2), (5, 6, 7, 8), (1, 2, 6, 5), (2, 3, 7, 6), (3, 4, 8, 7), (4, 1, 5, 8)]
    lines = ["o %s" % name] + ["v %g %g %g" % (c[0], c[2], -c[1]) for c in corners] + ["f %d %d %d %d" % f for f in faces]
    return "\n".join(lines) + "\n"


# A deck slab four metres by two, its top half a metre up, with collision.
def deck_part():
    outline = [[6.0, -3.0], [10.0, -3.0], [10.0, -1.0], [6.0, -1.0]]
    made = test_build_parts.part(DECK, "test_deck", "dk1")
    made["prisms"] = [test_build_parts.prism(outline, 0.0, 0.5, "Box_Top", "Box_Side")]
    made["collision"] = [{"outline": outline, "bottom": 0.0, "top": 0.5}]
    return made


# Five posts every 0.95 metres along the front edge, a panel between each pair, the post stretched to 1.1 times
# its height and the panel to 0.9 wide, as the entries of a job.
def railing_entries():
    entries = []
    for index in range(5):
        entries.append({"railing": "rl1", "role": "post", "object": "f1_rl1_Post_%02d" % (index + 1),
                        "asset": "baluster", "location": [6.1 + index * 0.95, -1.1, 0.5], "rotation_z": 0.0,
                        "scale": [1.0, 1.0, 1.1]})
    for index in range(4):
        entries.append({"railing": "rl1", "role": "panel", "object": "f1_rl1_Panel_%02d" % (index + 1),
                        "asset": "panel", "location": [6.575 + index * 0.95, -1.1, 0.5], "rotation_z": 0.0,
                        "scale": [0.9 / 0.8, 1.0, 1.0]})
    return entries


# Builds the square room with a deck outside it and catalog posts and panels along the deck's front edge.
class RailingAssetTests(BuildTest):
    make_asset = test_build_assets.AssetBuildTests.make_asset
    run_build = test_build_assets.AssetBuildTests.run_build

    # Writes one box model and cleans it into an asset, returning its job entry.
    def box_asset(self, asset_id, size):
        folder = self.path("models", asset_id)
        os.makedirs(folder, exist_ok=True)
        source = os.path.join(folder, asset_id + ".obj")
        with open(source, "w") as handle:
            handle.write(box_obj(asset_id, size))
        blend = self.make_asset(asset_id, source)
        return {"id": asset_id, "blend_file": blend, "collection": asset_id, "materials": []}

    # The job: the room, the deck and the railing entries.
    def params(self, assets=None, entries=None):
        params = copy.deepcopy(test_build_parts.parts_params())
        params["assets"] = assets if assets is not None else [self.box_asset("baluster", POST_SIZE),
                                                              self.box_asset("panel", PANEL_SIZE)]
        floor = params["floors"][0]
        floor["parts"] = [deck_part()]
        floor["strip_lights"] = []
        floor["railing_assets"] = entries if entries is not None else railing_entries()
        return params

    # Every entry becomes one instance empty of its asset, named, tagged for the railing and placed by the job.
    def test_posts_and_panels_placed(self):
        params = self.params()
        result = self.run_build(params)
        self.assertEqual(result["output"]["problems"], [])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        bpy.context.view_layer.update()
        for entry in params["floors"][0]["railing_assets"]:
            empty = bpy.data.objects[entry["object"]]
            self.assertEqual(empty.instance_type, "COLLECTION")
            self.assertEqual(empty.instance_collection.name, entry["asset"])
            self.assertEqual(empty["plynth_kind"], "railing")
            self.assertEqual(empty["plynth_id"], entry["railing"])
            self.assertEqual(empty["plynth_asset"], entry["asset"])
            self.assertEqual(empty["plynth_role"], entry["role"])
            wanted = Matrix.LocRotScale(Vector(entry["location"]), Matrix.Rotation(entry["rotation_z"], 3, "Z"),
                                        Vector(entry["scale"]))
            for row in range(4):
                for column in range(4):
                    self.assertAlmostEqual(empty.matrix_world[row][column], wanted[row][column], delta=1e-6)
        posts = [o for o in bpy.data.objects if o.name.startswith("f1_rl1_Post_")]
        panels = [o for o in bpy.data.objects if o.name.startswith("f1_rl1_Panel_")]
        self.assertEqual((len(posts), len(panels)), (5, 4))
        scene_collections = [c.name for c in bpy.context.scene.collection.children_recursive]
        self.assertNotIn("baluster", scene_collections)

    # A post is the asset's height stretched by the job's scale and stands on the deck, and a panel stretched along
    # its run is as wide as the gap between two posts.
    def test_scaled_size_in_the_world(self):
        self.run_build(self.params())
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        bpy.context.view_layer.update()

        def corners(name):
            empty = bpy.data.objects[name]
            return [empty.matrix_world @ Vector(c) for o in empty.instance_collection.all_objects
                    if o.type == "MESH" for c in o.bound_box]

        post = corners("f1_rl1_Post_01")
        self.assertAlmostEqual(min(c.z for c in post), 0.5, delta=1e-4)
        self.assertAlmostEqual(max(c.z for c in post), 0.5 + 0.9 * 1.1, delta=1e-4)
        panel = corners("f1_rl1_Panel_01")
        self.assertAlmostEqual(max(c.x for c in panel) - min(c.x for c in panel), 0.9, delta=1e-4)

    # An asset whose file is missing gives one asset_load_failed for the railing, and the other entries still place.
    def test_missing_panel_asset(self):
        assets = [self.box_asset("baluster", POST_SIZE),
                  {"id": "panel", "blend_file": self.path("nowhere", "asset.blend"), "collection": "panel",
                   "materials": []}]
        result = self.run_build(self.params(assets))
        problems = result["output"]["problems"]
        self.assertEqual([(p["code"], p["severity"], p["object"], p["floor"], p["step"]) for p in problems],
                         [("asset_load_failed", "error", "rl1", "f1", "assets")])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        self.assertEqual(len([o for o in bpy.data.objects if o.name.startswith("f1_rl1_Post_")]), 5)
        self.assertEqual(len([o for o in bpy.data.objects if o.name.startswith("f1_rl1_Panel_")]), 0)
        self.assertTrue(os.path.isfile(self.path("build", "building.fbx")))

    # A floor with no railing_assets builds without problems.
    def test_none(self):
        result = self.run_build(self.params(entries=[]))
        self.assertEqual(result["output"]["problems"], [])

    # The job with railing assets builds a plain FBX.
    def test_fbx(self):
        result = self.run_build(self.params())
        self.assertEqual(result["output"]["problems"], [])
        self.assertGreater(os.path.getsize(self.path("build", "building.fbx")), 0)

    # The entries match the contract schema, once core has committed it.
    @unittest.skipUnless(os.path.isfile(SCHEMA_FILE), "the railing assets schema is not in this branch yet")
    def test_entries_match_schema(self):
        self.assertEqual(validate(railing_entries(), load_schema("blender-job-railing-assets")), [])


if __name__ == "__main__":
    unittest.main()
