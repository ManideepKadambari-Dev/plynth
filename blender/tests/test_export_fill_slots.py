import os
import types
import unittest

import bmesh
import bpy
import numpy as np

from export_helpers import ExportTest
from plynth import registry, shading, surfaces
from plynth.exporting import Step, fill_slots, part_slots


# Makes a mesh object of a cube with the given slots, every face on slot 0, linked into the scene.
def cube_object(name, kind, slots):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for material in slots:
        mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    obj["plynth_kind"] = kind
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Puts the given faces of a mesh on a slot number.
def put_faces(mesh, faces, slot):
    for index in faces:
        mesh.polygons[index].material_index = slot


# Returns the slot number of every face of a mesh.
def slots_of(mesh):
    indexes = np.zeros(len(mesh.polygons), dtype=np.int32)
    mesh.polygons.foreach_get("material_index", indexes)
    return indexes.tolist()


class FillSlotStepTests(unittest.TestCase):
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.folder = os.path.join(bpy.app.tempdir, "fill_slot_tests")
        os.makedirs(self.folder, exist_ok=True)

    # Returns a stand in for an export context with the meshes, the materials and a plain profile.
    def context(self, meshes, materials=None, write=False):
        params = {"write": write, "output_folder": self.folder, "textures_folder": "Textures", "shaping": {}}
        state = {"meshes": list(meshes), "materials": materials or {}, "texture_plan": [], "textures": [],
                 "texture_files": [], "texture_missing": [], "profile": types.SimpleNamespace(texture_prefix="")}
        return types.SimpleNamespace(state=state, params=params)

    # Returns a material with the neutral look of a surface and its entry in the export's materials.
    def neutral(self, name, surface):
        material = bpy.data.materials.new(name)
        shading.apply_maps(material, shading.write_neutral_maps(self.folder, surface, surfaces.LOOKS[surface]))
        return material, {"material": material, "original": name, "entry": {"name": name, "surface": surface}}

    # An empty slot of a door takes the neutral Door material the export already has, and no new one is made.
    def test_existing_neutral_used(self):
        door, info = self.neutral("Door", "Door")
        frame = bpy.data.materials.new("Frame_paint")
        obj = cube_object("Door_o1", "door", [frame, None])
        put_faces(obj.data, [0, 1], 1)
        ctx = self.context([obj], {"Door": info, "Frame_paint": {"material": frame, "original": "Frame_paint",
                                                                "entry": None}})
        fill_slots.run(ctx)
        self.assertEqual([m.name for m in obj.data.materials], ["Frame_paint", "Door"])
        self.assertEqual(sorted(ctx.state["materials"]), ["Door", "Frame_paint"])
        self.assertEqual(ctx.state["filled_slots"], [{"object": "Door_o1", "slots": ["Door"], "faces": 2}])
        self.assertEqual(ctx.state["texture_plan"], [])

    # With no neutral material for the surface, a new one is made, listed with its surface, and its textures are
    # planned and written under names of their own.
    def test_new_neutral_made(self):
        obj = cube_object("railing_14a_i1", "item", [None])
        ctx = self.context([obj], write=True)
        fill_slots.run(ctx)
        material = obj.data.materials[0]
        self.assertEqual(material.name, "Neutral_Generated")
        entry = ctx.state["materials"]["Neutral_Generated"]["entry"]
        self.assertEqual(entry["surface"], "Generated")
        names = [entry["name"] for entry in ctx.state["texture_plan"]]
        self.assertTrue(names)
        self.assertTrue(all(name.startswith("Neutral_Generated") for name in names), names)
        for name in names:
            self.assertTrue(os.path.isfile(os.path.join(self.folder, "Textures", name)), name)
        self.assertEqual(sorted(ctx.state["textures"]), sorted(names))

    # A face whose slot number is past the last slot moves to the last slot, which is how Blender shows it, and no
    # slot is added.
    def test_slot_number_past_the_end(self):
        wall = bpy.data.materials.new("Living_Wall")
        top = bpy.data.materials.new("Wall_Top")
        obj = cube_object("f1_Walls", "wall", [wall, top])
        put_faces(obj.data, [3], 5)
        ctx = self.context([obj])
        fill_slots.run(ctx)
        self.assertEqual([m.name for m in obj.data.materials], ["Living_Wall", "Wall_Top"])
        self.assertEqual(slots_of(obj.data)[3], 1)
        self.assertEqual(ctx.state["filled_slots"], [{"object": "f1_Walls", "slots": [], "faces": 1}])

    # A mesh with faces and no slot at all gets one with the neutral look of its surface.
    def test_mesh_without_slots(self):
        _, info = self.neutral("Hall_Ceiling", "Ceiling")
        obj = cube_object("f1_r1_Ceiling", "ceiling", [])
        ctx = self.context([obj], {"Hall_Ceiling": info})
        fill_slots.run(ctx)
        self.assertEqual([m.name for m in obj.data.materials], ["Hall_Ceiling"])

    # A mesh with every slot filled is left as it was.
    def test_nothing_needed(self):
        paint = bpy.data.materials.new("Paint")
        obj = cube_object("f1_Slab", "slab", [paint])
        ctx = self.context([obj])
        fill_slots.run(ctx)
        self.assertEqual(ctx.state["filled_slots"], [])

    # The surface of an empty slot comes from the words of the object's kind.
    def test_surface_for(self):
        cases = {"door": "Door", "window": "Frame", "ceiling": "Ceiling", "floor": "Floor", "roof": "Roof",
                 "stair": "Stair", "railing": "Frame", "wall": "Wall_Inside", "item": "Generated"}
        for kind, surface in cases.items():
            obj = cube_object("probe_%s" % kind, kind, [])
            self.assertEqual(fill_slots.surface_for(obj), surface, kind)

    # Part slots read a face whose slot number is past the last slot as the last slot, so writing the slots again
    # never makes an empty one.
    def test_part_slots_past_the_end(self):
        wall = bpy.data.materials.new("Living_Wall")
        obj = cube_object("f1_Walls", "wall", [wall])
        put_faces(obj.data, [0, 1], 3)
        entries = [{"name": "Wall_w1_Left", "object": "f1_Walls", "match": {"wall": "w1", "side": "left"}}]
        part_slots.split_object(obj, entries, {})
        self.assertNotIn(None, list(obj.data.materials))
        self.assertTrue(all(0 <= index < len(obj.data.materials) for index in slots_of(obj.data)))


class FillSlotExportTests(ExportTest):
    # Registers an export step that runs just before fill_slots and changes the scene, removed when the test ends.
    def inject(self, fault):
        registry.EXPORT_STEPS._entries.pop("fault_slots", None)
        registry.EXPORT_STEPS.register("fault_slots", Step(fill_slots.ORDER - 0.5, "Making a fault", fault))
        self.addCleanup(registry.EXPORT_STEPS._entries.pop, "fault_slots", None)

    # An empty slot that faces of the walls use gets the neutral Wall_Inside look with its own textures, and the
    # materials check names the slot and the walls instead of reporting faces on an empty slot. The neutral look
    # is a warning of the materials check with the fix; the export is forced as before to write the files and list
    # the textures.
    def test_empty_slot_filled(self):
        emptied = []

        def fault(ctx):
            for obj in ctx.state["meshes"]:
                if obj.name.endswith("Walls"):
                    obj.data.materials[0] = None
                    emptied.append(obj.name)

        self.inject(fault)
        result = self.export(clean=True, force=True)
        self.assertTrue(result["ok"], result["error"])
        self.assertTrue(result["output"]["written"])
        self.assertEqual(len(emptied), 1)
        checks = {c["id"]: c for c in result["output"]["checks"]}
        materials = checks["materials"]
        self.assertEqual(materials["status"], "warning")
        self.assertFalse(any("empty material slot" in f["message"] for f in materials["findings"]))
        neutral = [f for f in materials["findings"] if f["object"] == "Neutral_Wall_Inside"]
        self.assertEqual(len(neutral), 1, materials["findings"])
        self.assertIn(emptied[0], neutral[0]["message"])
        self.assertIn("Pick a material for Neutral_Wall_Inside", neutral[0]["message"])
        self.assertIn(emptied[0], materials["message"])
        self.assertTrue(any(name.startswith("Neutral_Wall_Inside") for name in result["output"]["textures"]),
                        result["output"]["textures"])


if __name__ == "__main__":
    unittest.main()
