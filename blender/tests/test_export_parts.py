import math
import types
import unittest

import bpy
from mathutils import Matrix

import helpers
import shape_helpers as sh
from plynth.exporting import parts

ONE_GROUP = [{"id": "building", "file": "Square.fbx", "kinds": [], "ids": []}]


# Returns the rows of a placement's 16 numbers as a matrix.
def matrix_of(flat):
    return Matrix([flat[0:4], flat[4:8], flat[8:12], flat[12:16]])


class PartsStepTests(helpers.TempFolderTest):
    # Runs the step with parts_apart on or off and returns its context.
    def run_step(self, apart=True):
        words = {"parts_apart": True, "parts_file": "Square_parts.json"} if apart else {}
        params = {"groups": ONE_GROUP, "shaping": sh.shaping(**words), "texture_budget": dict(sh.TEXTURE_BUDGET),
                  "output_folder": self.folder, "write": True, "force": False}
        ctx = types.SimpleNamespace(params=params, state={})
        parts.run(ctx)
        return ctx

    # Makes a scene with one chair, one door asset, one dressing chair and a column part asset.
    def make(self):
        sh.start_scene()
        sh.add_asset("chair")
        sh.add_asset("door_a")
        sh.add_asset("post")
        sh.place("chair_i1", "chair", "item", "i1", (1.0, 2.0, 0.0))
        sh.place("door_o1", "door_a", "door", "o1", (0.0, 1.0, 0.0), math.radians(90))
        sh.place("chair_d1", "chair", "dressing", "r1", (2.0, 2.0, 0.0))
        sh.place("column_p1", "post", "column", "p1", (-1.0, -1.0, 0.0))
        bpy.context.view_layer.update()

    # Every placement is taken out also when its asset is used once, and each is a slot of the asset's mesh.
    def test_every_library_placement_is_a_slot(self):
        self.make()
        ctx = self.run_step()
        records = ctx.state["part_records"]
        self.assertEqual(sum(len(r["placements"]) for r in records), 4)
        self.assertEqual({r["kind"] for r in records}, {"item", "door", "dressing", "part"})
        for record in records:
            self.assertEqual(record["library"]["asset"], record["asset"])
            self.assertEqual(record["library"]["variant"], "")
        self.assertEqual([o for o in bpy.data.objects if o.type == "EMPTY"], [])

    # The performance report gets, for each asset mesh, its slots, triangles, pictures and the floor of every
    # placement.
    def test_performance_facts_of_each_asset_mesh(self):
        self.make()
        ctx = self.run_step()
        facts = ctx.state["part_performance"]
        self.assertEqual(sum(len(f["floors"]) for f in facts), 4)
        self.assertEqual({f["mesh"] for f in facts}, {r["mesh"] for r in ctx.state["part_records"]})
        for fact in facts:
            self.assertGreater(fact["triangles"], 0)
            self.assertGreaterEqual(fact["slots"], 1)
            self.assertIsInstance(fact["textures"], list)
            self.assertIsInstance(fact["textures_unknown"], bool)

    # Without the switch nothing is taken out.
    def test_off_leaves_the_scene(self):
        self.make()
        ctx = self.run_step(apart=False)
        self.assertEqual(ctx.state["part_records"], [])
        self.assertEqual(len([o for o in bpy.data.objects if o.type == "EMPTY"]), 4)

    # A placement that turns the asset inside out keeps its matrix and the one shared mesh.
    def test_mirrored_placement_keeps_its_matrix(self):
        sh.start_scene()
        sh.add_asset("chair")
        sh.place("chair_i1", "chair", "item", "i1", (1.0, 1.0, 0.0), 0.0, (-1.0, 1.0, 1.0))
        sh.place("chair_i2", "chair", "item", "i2", (2.0, 1.0, 0.0))
        bpy.context.view_layer.update()
        records = self.run_step().state["part_records"]
        self.assertEqual(len(records), 1)
        self.assertFalse(records[0]["mirrored"])
        self.assertEqual(records[0]["mesh"], "Chair")
        signs = sorted(matrix_of(p["matrix"]).determinant() < 0.0 for p in records[0]["placements"])
        self.assertEqual(signs, [False, True])

    # A real copy with its own look becomes a slot of its own library entry, named by its variant, and a stair
    # asset copy and a part asset copy are slots too.
    def test_copies_with_a_look_are_variant_slots(self):
        sh.start_scene()
        sh.add_asset("chair")
        for name, kind, plan_id in (("chair_i1", "item", "i1"), ("chair_s1", "stair", "s1")):
            sh.place(name, "chair", kind, plan_id)
        bpy.context.view_layer.update()
        copy = bpy.data.objects.new("chair_i9", bpy.data.objects["chair_seat"].data.copy())
        bpy.context.scene.collection.objects.link(copy)
        copy["plynth_asset"] = "chair"
        copy["plynth_kind"] = "item"
        copy["plynth_id"] = "i9"
        copy["plynth_variant_hidden"] = '["chair_leg"]'
        copy["plynth_variant_materials"] = '[["Fabric", "oak_planks"]]'
        records = self.run_step().state["part_records"]
        variants = {r["library"]["variant"] for r in records}
        self.assertEqual(len(variants), 2)
        self.assertIn("", variants)
        named = [r for r in records if r["library"]["variant"]][0]
        self.assertEqual(named["mesh"], "Chair_" + named["library"]["variant"])
        self.assertIsNone(bpy.data.objects.get("chair_i9"))

    # The shell objects stay where they are.
    def test_shell_stays(self):
        self.make()
        self.run_step()
        self.assertIsNotNone(bpy.data.objects.get("f1_Slab"))


if __name__ == "__main__":
    unittest.main()
