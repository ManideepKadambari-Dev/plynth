"""The collision shapes a model file brings (UCX_ meshes and the like) are kept as the asset's own collision and
used by the build, the export of repeated assets and the library export. Every source file is made by the test."""
import copy
import math
import os
import types
import unittest

import bmesh
import bpy
from mathutils import Matrix

import helpers
import shape_helpers as sh
import test_import_geometry as geometry
from build_helpers import BuildTest, load_params
from export_helpers import read_names
from plynth import scene
from plynth.building import collision as build_collision
from plynth.exporting import groups as groups_module
from plynth.exporting import instances
from schema_check import load_schema, validate

BUDGET = {"max_size": None, "small_item_max_size": None, "small_item_size": 0.5}


# Adds an L shaped block, which is closed but not convex, and returns it.
def add_corner_block(name):
    mesh = bpy.data.meshes.new(name)
    holder = bmesh.new()
    outline = [(0, 0), (1, 0), (1, 0.4), (0.4, 0.4), (0.4, 1), (0, 1)]
    low = [holder.verts.new((x, y, 0.0)) for x, y in outline]
    high = [holder.verts.new((x, y, 1.0)) for x, y in outline]
    holder.faces.new(list(reversed(low)))
    holder.faces.new(high)
    for index in range(len(outline)):
        other = (index + 1) % len(outline)
        holder.faces.new([low[index], low[other], high[other], high[index]])
    holder.to_mesh(mesh)
    holder.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Makes a crate one metre each way standing two metres off the origin, with two collision boxes that stack to
# its shape: the lower half, and a smaller box on top.
def add_crate_with_shapes():
    geometry.add_box("Crate", (1.0, 1.0, 1.0), place=(2.0, 0.0, 0.0))
    geometry.add_box("UCX_Crate_01", (1.0, 1.0, 0.5), place=(2.0, 0.0, 0.0))
    geometry.add_box("UCX_Crate_02", (0.5, 0.5, 0.5), place=(2.0, 0.0, 0.5))


# Returns the kept collision objects of the open asset file by name, and checks they are in no scene.
def kept_hulls(test, asset_id):
    holder = bpy.data.collections.get(asset_id + "_collision")
    test.assertIsNotNone(holder)
    test.assertNotIn(holder.name, [c.name for c in bpy.context.scene.collection.children_recursive])
    found = sorted(holder.objects, key=lambda o: o.name)
    for obj in found:
        test.assertTrue(obj.hide_render)
        test.assertNotIn(obj.name, [o.name for o in scene.scene_objects()])
    return found


# Returns the lowest and highest corner of an object's points, rounded: as its mesh holds them, or moved by a
# matrix.
def box_of(obj, matrix=None):
    matrix = matrix if matrix is not None else Matrix.Identity(4)
    points = [matrix @ v.co for v in obj.data.vertices]
    return (tuple(round(min(p[axis] for p in points), 3) for axis in range(3)),
            tuple(round(max(p[axis] for p in points), 3) for axis in range(3)))


class OwnCollisionCleanupTests(geometry.ImportGeometryTest):
    # Convex collision shapes are kept beside the model in a collection of their own, moved with the model, and
    # the model is measured and counted without them.
    def test_convex_shapes_kept(self):
        geometry.empty_session()
        add_crate_with_shapes()
        result = self.clean(self.save_source("crate.blend"))
        self.assertEqual(validate(result, load_schema("blender-result")), [])
        output = result["output"]
        self.assertEqual(output["collision_hulls"], 2)
        self.assertEqual(output["objects"], 1)
        self.assertEqual(output["triangles"], geometry.BOX_TRIANGLES)
        self.assertAlmostEqual(output["size"]["width"], 1.0, places=4)
        self.assertAlmostEqual(output["size"]["height"], 1.0, places=4)
        messages = self.messages(result, "removed_objects")
        self.assertEqual(messages, ["Kept 2 collision shapes (UCX_Crate_01, UCX_Crate_02) as the asset's own "
                                    "collision, used in place of the one Plynth makes."])
        self.assertEqual(len(self.open_asset()), 1)
        hulls = kept_hulls(self, "chair")
        self.assertEqual([o.name for o in hulls], ["chair_collision_01", "chair_collision_02"])
        self.assertEqual(box_of(hulls[0]), ((-0.5, -0.5, 0.0), (0.5, 0.5, 0.5)))
        self.assertEqual(box_of(hulls[1]), ((-0.25, -0.25, 0.5), (0.25, 0.25, 1.0)))
        for hull in hulls:
            self.assertTrue(build_collision.quality_collision.is_closed(hull.data))
            self.assertTrue(build_collision.quality_collision.is_convex(hull.data))

    # The scale and turn the user asks for move the kept shapes with the model.
    def test_shapes_follow_scale_and_turn(self):
        geometry.empty_session()
        add_crate_with_shapes()
        result = self.cleanup(self.save_source("crate.blend"), "blend", scale=2.0, rotate_z=90)
        self.assertTrue(result["ok"], result["error"])
        self.open_asset()
        hulls = kept_hulls(self, "chair")
        self.assertEqual(box_of(hulls[0]), ((-1.0, -1.0, 0.0), (1.0, 1.0, 1.0)))
        self.assertEqual(box_of(hulls[1]), ((-0.5, -0.5, 1.0), (0.5, 0.5, 2.0)))

    # A box, a sphere and a capsule shape are kept as the hull of their mesh, whatever their faces are.
    def test_box_shape_kept(self):
        geometry.empty_session()
        geometry.add_box("Crate", (1.0, 1.0, 1.0))
        add_corner_block("UBX_Crate")
        result = self.clean(self.save_source("box.blend"))
        self.assertEqual(result["output"]["collision_hulls"], 1)

    # A shape drawn as convex that is not is left out with the other shapes, and Plynth makes the collision.
    def test_dented_shape_left_out(self):
        geometry.empty_session()
        add_crate_with_shapes()
        add_corner_block("UCX_Crate_03")
        result = self.clean(self.save_source("dented.blend"))
        self.assertNotIn("collision_hulls", result["output"])
        messages = self.messages(result, "removed_objects")
        self.assertEqual(len(messages), 1)
        self.assertIn("Left out 3 collision shapes", messages[0])
        self.assertIn("Plynth makes its own", messages[0])
        self.assertNotIn("Kept", messages[0])
        self.open_asset()
        self.assertIsNone(bpy.data.collections.get("chair_collision"))

    # An asset cleaned again from its own asset.blend keeps the collision it had.
    def test_cleaned_again_keeps_shapes(self):
        geometry.empty_session()
        add_crate_with_shapes()
        self.clean(self.save_source("crate.blend"))
        geometry.empty_session()
        again = self.cleanup(self.path("item", "asset.blend"), "blend", output_folder=self.path("item2"))
        self.assertTrue(again["ok"], again["error"])
        self.assertEqual(again["output"]["collision_hulls"], 2)
        self.assertEqual(again["output"]["objects"], 1)
        self.assertEqual(self.messages(again, "removed_objects"), [])
        bpy.ops.wm.open_mainfile(filepath=self.path("item2", "asset.blend"))
        hulls = kept_hulls(self, "chair")
        self.assertEqual(box_of(hulls[0]), ((-0.5, -0.5, 0.0), (0.5, 0.5, 0.5)))


class OwnCollisionBuildTests(BuildTest, geometry.ImportGeometryTest):
    # Cleans the crate with its two shapes as the asset "crate" and returns the build params with it placed.
    def crate_params(self, items):
        geometry.empty_session()
        add_crate_with_shapes()
        result = self.cleanup(self.save_source("crate.blend"), "blend", asset_id="crate")
        self.assertTrue(result["ok"], result["error"])
        geometry.empty_session()
        params = copy.deepcopy(load_params("square_room"))
        params["settings"]["bevel_width"] = 0.0
        params["assets"] = [{"id": "crate", "blend_file": self.path("item", "asset.blend"), "collection": "crate",
                             "materials": []}]
        for item_id, x, y, turn, hidden in items:
            entry = {"id": item_id, "asset": "crate", "location": [x, -y, 0.0], "rotation_z": -math.radians(turn),
                     "size": {"width": 1.0, "depth": 1.0, "height": 1.0}, "wall": None}
            if hidden:
                entry["hidden_parts"] = hidden
            params["floors"][0]["items"].append(entry)
        return params

    # A placed asset gets its own shapes as its collision, one object for each, where the item stands and turned
    # with it, and they are counted. Nothing of them shows as part of the model.
    def test_item_uses_its_own_shapes(self):
        result = self.build(self.crate_params([("i1", 1.5, 2.0, 90.0, None), ("i2", 3.0, 1.0, 0.0, None)]))
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertEqual(result["output"]["problems"], [])
        self.assertEqual(result["output"]["counts"]["collision"], 4)
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        hulls = sorted((o for o in bpy.data.objects if o.get("plynth_kind") == "collision"), key=lambda o: o.name)
        self.assertEqual([o.name for o in hulls], ["crate_i1_Collision_00", "crate_i1_Collision_01",
                                                   "crate_i2_Collision_00", "crate_i2_Collision_01"])
        for hull in hulls:
            self.assertTrue(hull.get(build_collision.OWN_HULL))
            self.assertTrue(hull.hide_render)
            self.assertEqual(hull["plynth_collision_for"], hull.name[:8])
        self.assertEqual(hulls[0].data.name, hulls[2].data.name)
        self.assertEqual(box_of(hulls[2], hulls[2].matrix_world), ((2.5, -1.5, 0.0), (3.5, -0.5, 0.5)))
        self.assertEqual(box_of(hulls[3], hulls[3].matrix_world), ((2.75, -1.25, 0.5), (3.25, -0.75, 1.0)))
        self.assertEqual(box_of(hulls[1], hulls[1].matrix_world), ((1.25, -2.25, 0.5), (1.75, -1.75, 1.0)))
        self.assertIsNone(bpy.data.collections.get("crate_collision"))
        self.assertEqual([o.name for o in bpy.data.collections["crate"].all_objects], ["crate"])

    # An asset without shapes of its own keeps the one hull Plynth makes.
    def test_asset_without_shapes_keeps_one_hull(self):
        geometry.empty_session()
        geometry.add_box("Crate", (1.0, 1.0, 1.0))
        result = self.cleanup(self.save_source("plain.blend"), "blend", asset_id="crate")
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("collision_hulls", result["output"])
        geometry.empty_session()
        params = copy.deepcopy(load_params("square_room"))
        params["assets"] = [{"id": "crate", "blend_file": self.path("item", "asset.blend"), "collection": "crate",
                             "materials": []}]
        params["floors"][0]["items"].append({"id": "i1", "asset": "crate", "location": [2.0, -2.0, 0.0],
                                             "rotation_z": 0.0, "size": {"width": 1.0, "depth": 1.0, "height": 1.0},
                                             "wall": None})
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["counts"]["collision"], 1)
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        hulls = [o for o in bpy.data.objects if o.get("plynth_kind") == "collision"]
        self.assertEqual([o.name for o in hulls], ["crate_i1_Collision_00"])
        self.assertFalse(hulls[0].get(build_collision.OWN_HULL))


class OwnCollisionInstanceTests(helpers.TempFolderTest):
    # Gives a placed chair two collision objects the way the build does for an asset with its own shapes: boxes in
    # the asset's own space, placed where the chair is.
    def add_own(self, empty, meshes):
        for number, mesh in enumerate(meshes):
            obj = bpy.data.objects.new("%s_Collision_%02d" % (empty.name, number), mesh)
            obj["plynth_kind"] = "collision"
            obj["plynth_id"] = empty["plynth_id"]
            obj["plynth_collision_for"] = empty.name
            obj[build_collision.OWN_HULL] = 1
            obj.matrix_world = empty.matrix_world.copy()
            bpy.context.scene.collection.objects.link(obj)

    # Makes the two shapes of the chair asset: its seat and its leg as boxes.
    def shapes(self):
        made = []
        for name, centre, half in (("own_a", (0.1, 0.3, 0.45), (0.3, 0.3, 0.05)),
                                   ("own_b", (0.1, 0.3, 0.2), (0.05, 0.05, 0.2))):
            obj = sh.add_box(name, centre, half, collections=[])
            made.append(obj.data)
            bpy.data.objects.remove(obj)
        return made

    # Runs the instances step.
    def run_step(self):
        params = {"groups": [{"id": "building", "file": "Square.fbx", "kinds": [], "ids": []}],
                  "shaping": sh.shaping(instances=True), "texture_budget": dict(sh.TEXTURE_BUDGET)}
        ctx = types.SimpleNamespace(params=params, state={})
        instances.run(ctx)
        return ctx

    # A repeated asset with its own shapes keeps them on its one mesh, and a mirrored copy gets them mirrored and
    # still facing out.
    def test_repeated_asset_keeps_its_shapes(self):
        sh.start_scene()
        sh.add_asset("chair")
        placed = [sh.place("chair_i1", "chair", "item", "i1", (1.0, 2.0, 0.0), 0.0),
                  sh.place("chair_i2", "chair", "item", "i2", (3.0, 1.0, 0.0), math.radians(90)),
                  sh.place("chair_i3", "chair", "item", "i3", (-2.0, 0.5, 0.0), 0.0, (-1.0, 1.0, 1.0))]
        bpy.context.view_layer.update()
        meshes = self.shapes()
        for empty in placed:
            self.add_own(empty, meshes)
        self.run_step()
        hulls = sorted((o for o in bpy.data.objects if o.get("plynth_kind") == "collision"), key=lambda o: o.name)
        self.assertEqual([o.name for o in hulls], ["Chair_Collision_00", "Chair_Collision_01",
                                                   "Chair_Mirrored_Collision_00", "Chair_Mirrored_Collision_01"])
        for hull in hulls:
            self.assertTrue(hull.get(groups_module.INSTANCE_HULL))
            self.assertTrue(groups_module.is_standalone(hull))
            self.assertTrue(build_collision.quality_collision.is_closed(hull.data))
            volume = bmesh.new()
            volume.from_mesh(hull.data)
            self.assertGreater(volume.calc_volume(signed=True), 0.0)
            volume.free()
        self.assertEqual(hulls[0]["plynth_collision_for"], "Chair")
        self.assertEqual(hulls[2]["plynth_collision_for"], "Chair_Mirrored")
        self.assertEqual(box_of(hulls[0]), ((-0.2, 0.0, 0.4), (0.4, 0.6, 0.5)))
        self.assertEqual(box_of(hulls[2]), ((-0.4, 0.0, 0.4), (0.2, 0.6, 0.5)))
        self.assertEqual(box_of(hulls[1]), ((0.05, 0.25, 0.0), (0.15, 0.35, 0.4)))


class OwnCollisionLibraryTests(helpers.TempFolderTest):
    # Makes asset.blend with a collection of two cubes and, with shapes, a collection of two collision boxes in
    # no scene, as a cleanup leaves it. Returns the params of its library export.
    def asset_params(self, shapes=True, hidden=()):
        from blend_helpers import plain_material, write_noise_png
        bpy.ops.wm.read_factory_settings(use_empty=True)
        collection = bpy.data.collections.new("chair_oak")
        bpy.context.scene.collection.children.link(collection)
        for name, x in (("Seat", 0.0), ("Leg", 1.0)):
            obj = sh.add_box(name, (x, 0.0, 0.2), (0.15, 0.15, 0.15), collections=[collection])
            obj.data.materials.append(plain_material("Fabric"))
        if shapes:
            holder = bpy.data.collections.new("chair_oak_collision")
            holder.use_fake_user = True
            sh.add_box("chair_oak_collision_01", (0.0, 0.0, 0.2), (0.15, 0.15, 0.15), collections=[holder])
            sh.add_box("chair_oak_collision_02", (1.0, 0.0, 0.2), (0.15, 0.15, 0.15), collections=[holder])
        path = self.path("lib", "asset.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        picture = self.path("lib", "fabric.png")
        write_noise_png(picture, 16, 1)
        maps = {"base_color": picture, "normal": None, "roughness": None, "metallic": None, "opacity": None,
                "occlusion": None}
        return {"profile": "unreal", "output_folder": self.path("out"), "kind": "asset", "id": "chair_oak",
                "blend_file": path, "collection": "chair_oak", "materials": [{"name": "Fabric", "maps": maps}],
                "variant": {"hidden_parts": list(hidden), "materials": {}},
                "mesh_name": "SM_ChairOak", "texture_prefix": "T_", "texture_budget": BUDGET, "pack_orm": False}

    # Returns the collision mesh names of the written file.
    def hull_names(self, params):
        result = self.run_task("export_library", params)
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        return [n for n in read_names(self.path("out", "SM_ChairOak.fbx")) if n.startswith("UCX_")]

    # The library file holds the asset's own shapes as its collision, one UCX mesh for each.
    def test_library_file_holds_the_assets_shapes(self):
        self.assertEqual(self.hull_names(self.asset_params()), ["UCX_SM_ChairOak_01", "UCX_SM_ChairOak_02"])
        bpy.context.view_layer.update()
        hulls = sorted((o for o in bpy.data.objects if o.name.startswith("UCX_")), key=lambda o: o.name)
        low, high = box_of(hulls[1], hulls[1].matrix_world)
        self.assertAlmostEqual(high[0] - low[0], 0.3, places=2)
        self.assertAlmostEqual((high[0] + low[0]) / 2.0, 1.0, places=2)

    # An asset without shapes, and a variant that hides a part, get the one hull Plynth makes.
    def test_one_hull_without_shapes_or_with_hidden_parts(self):
        self.assertEqual(self.hull_names(self.asset_params(shapes=False)), ["UCX_SM_ChairOak_01"])
        self.assertEqual(self.hull_names(self.asset_params(hidden=["Leg"])), ["UCX_SM_ChairOak_01"])


if __name__ == "__main__":
    unittest.main()
