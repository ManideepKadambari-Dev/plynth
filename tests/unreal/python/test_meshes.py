import os
import sys
import types
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Obj, StaticMesh, Store, document, engine, material, temp_folder, write_json  # noqa: E402
from plynth_unreal import importing, mesh_settings, placements_file, ue  # noqa: E402
from plynth_unreal.checks import collision, nanite  # noqa: E402
from plynth_unreal.steps import meshes  # noqa: E402

MESHES = "/Game/Plynth/House/Meshes"
SLOTS = {"SM_House_f1": ["Wall_w1"], "SM_House_f1_Glass": ["Window_w1_Glass"], "SM_House_f2": ["Wall_w2"],
         "SM_ChairOak": ["Chair_Wood"], "SM_DoorOak": ["Door_Wood"]}


# Returns the placements file text of the given (mesh, kind) pairs, one placement each.
def placements_doc(pairs):
    identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    return {"format": "plynth-export-instances", "version": 1, "building": "House",
            "file": "House_Instances.fbx", "frame": {"units": "metres", "up": "z"},
            "meshes": [{"mesh": name, "asset": "x", "kind": kind, "mirrored": False, "slots": 1, "triangles": 10,
                        "placements": [{"id": None, "group": "walls", "matrix": identity}]} for name, kind in pairs]}


class MeshTests(unittest.TestCase):
    # Starts a pretend project, a source folder with the mesh files and a stand-in for the FBX import.
    def setUp(self):
        self.store = Store()
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.imports = []
        self.version = "5.8.0"
        patches = [mock.patch.object(importing, "import_fbx", self.fake_import),
                   mock.patch.object(ue, "engine_version", lambda: self.version)]
        for patch in patches:
            patch.start()
        self.patches = patches

    def tearDown(self):
        for patch in reversed(self.patches):
            patch.stop()
        self.engine.__exit__(None, None, None)
        self.manager.__exit__(None, None, None)

    # Stands in for the importer: makes one mesh for each expected name.
    def fake_import(self, filename, folder, name, expected):
        self.imports.append((os.path.basename(filename), name, list(expected)))
        for item in expected:
            mesh = StaticMesh(folder + "/" + item, SLOTS.get(item, ["Wall_w1"]))
            mesh.props["nanite_settings"] = Obj(enabled=False)
            mesh.props["body_setup"] = Obj(collision_trace_flag="default")
            self.store.add(mesh)
        return "engine default"

    # Makes the files of a job with the given meshes and returns its context.
    def context(self, assets, doc=None, instances=None, pairs=()):
        for entry in assets:
            with open(self.folder + "/" + entry["file"], "wb") as handle:
                handle.write(b"fbx")
        changes = {"meshes": assets, "instances": instances}
        if instances is not None:
            with open(self.folder + "/" + instances["file"], "wb") as handle:
                handle.write(b"fbx")
            write_json(self.folder, instances["placements_file"], placements_doc(pairs))
        return fake_engine.context(self.folder, doc, **changes)

    # Returns the mesh entry of a job for a file and its (name, translucent) pairs.
    def entry(self, file, pairs, group="walls", actor="House"):
        return {"group": group, "file": file, "actor": actor,
                "assets": [{"asset": name, "translucent": glass} for name, glass in pairs]}

    def mesh(self, name):
        return self.store.assets[MESHES + "/" + name]

    def test_a_file_with_several_meshes_is_imported_once_with_every_name(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", True),
                                                     ("SM_House_f2", False)])])
        meshes.run(ctx)
        self.assertEqual(self.imports, [("House.fbx", None, ["SM_House_f1", "SM_House_f1_Glass", "SM_House_f2"])])
        self.assertEqual(len(ctx.result.assets), 3)
        self.assertEqual(set(ctx.mesh_assets), {"SM_House_f1", "SM_House_f1_Glass", "SM_House_f2"})

    def test_a_file_with_one_mesh_is_imported_as_that_mesh(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])])
        meshes.run(ctx)
        self.assertEqual(self.imports, [("House.fbx", "SM_House_f1", ["SM_House_f1"])])

    def test_nanite_is_off_only_for_the_translucent_mesh(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", True)])])
        meshes.run(ctx)
        self.assertTrue(mesh_settings.nanite_enabled(self.mesh("SM_House_f1")))
        self.assertFalse(mesh_settings.nanite_enabled(self.mesh("SM_House_f1_Glass")))

    def test_a_mesh_with_a_translucent_material_in_a_slot_has_no_nanite_even_unflagged(self):
        doc = document([material("Wall"), material("Glass", blend="translucent")],
                       [("Wall_w1", "Wall"), ("Window_w1_Glass", "Glass")])
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", False)])], doc)
        meshes.run(ctx)
        self.assertTrue(mesh_settings.nanite_enabled(self.mesh("SM_House_f1")))
        self.assertFalse(mesh_settings.nanite_enabled(self.mesh("SM_House_f1_Glass")))

    def test_a_masked_slot_keeps_nanite_off_before_engine_5_1_only(self):
        doc = document([material("Fence", blend="masked")], [("Wall_w1", "Fence")])
        for version, expected in (("5.0.3", False), ("5.1.0", True), ("5.8.0", True), ("5.9.0", True), ("5.10.0", True)):
            self.version = version
            self.store.assets.clear()
            ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])], doc)
            meshes.run(ctx)
            self.assertEqual(mesh_settings.nanite_enabled(self.mesh("SM_House_f1")), expected, version)

    def test_the_engine_version_is_read_the_same_on_unreal_5_8_and_5_9(self):
        self.patches[1].stop()
        self.patches.pop(1)
        for full, short, numbers in (("5.8.4-45893201+++UE5+Release-5.8", "5.8.4", (5, 8)),
                                     ("5.9.0-46012345+++UE5+Release-5.9", "5.9.0", (5, 9)),
                                     ("5.10.1-1+++UE5+Release-5.10", "5.10.1", (5, 10))):
            library = types.SimpleNamespace(get_engine_version=lambda full=full: full)
            with mock.patch.object(ue.unreal, "SystemLibrary", library, create=True):
                self.assertEqual(ue.engine_version(), short)
                self.assertEqual(mesh_settings.engine_numbers(), numbers)

    def test_every_mesh_uses_simple_collision_as_complex(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", True)])])
        meshes.run(ctx)
        for name in ("SM_House_f1", "SM_House_f1_Glass"):
            self.assertTrue(mesh_settings.simple_as_complex(self.mesh(name)))

    def test_nothing_is_imported_again_when_the_file_is_the_same_but_a_changed_setting_is_put_right(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f2", False)])])
        meshes.run(ctx)
        self.mesh("SM_House_f2").props["nanite_settings"].props["enabled"] = False
        again = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f2", False)])])
        meshes.run(again)
        self.assertEqual(len(self.imports), 1)
        self.assertEqual(again.result.asset_action(MESHES + "/SM_House_f1"), "unchanged")
        self.assertEqual(again.result.asset_action(MESHES + "/SM_House_f2"), "updated")
        self.assertTrue(mesh_settings.nanite_enabled(self.mesh("SM_House_f2")))

    # The building glass in a file of its own (issue 285): when only the glass changed, as when an item moved, only the
    # glass file is imported again and the send report counts the meshes imported and skipped.
    def test_only_the_changed_file_is_imported_again(self):
        entries = [self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f2", False)]),
                   self.entry("House_Glass.fbx", [("SM_House_Glass", True)], actor="House_Glass")]
        first = self.context(entries)
        meshes.run(first)
        self.assertIn("Meshes of the building: 3 imported, 0 skipped as unchanged.", first.result.notes)
        again = self.context(entries)
        again.job["changed"] = {"everything": False, "meshes": {"SM_House_f1": False, "SM_House_f2": False,
                                                                "SM_House_Glass": True},
                                "materials": {}, "textures": {}}
        with open(self.folder + "/House_Glass.fbx", "wb") as handle:
            handle.write(b"fbx moved")
        meshes.run(again)
        self.assertEqual([item[0] for item in self.imports], ["House.fbx", "House_Glass.fbx", "House_Glass.fbx"])
        self.assertEqual(again.result.asset_action(MESHES + "/SM_House_f1"), "unchanged")
        self.assertEqual(again.result.asset_action(MESHES + "/SM_House_Glass"), "updated")
        self.assertIn("Meshes of the building: 1 imported, 2 skipped as unchanged.", again.result.notes)

    def test_one_mesh_missing_imports_the_whole_file_again(self):
        entry = self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f2", False)])
        meshes.run(self.context([entry]))
        del self.store.assets[MESHES + "/SM_House_f2"]
        meshes.run(self.context([entry]))
        self.assertEqual(len(self.imports), 2)

    def test_the_instances_file_is_imported_with_the_meshes_of_the_placements_file(self):
        instances = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])], instances=instances,
                           pairs=[("SM_ChairOak", "item"), ("SM_DoorOak", "door")])
        meshes.run(ctx)
        self.assertEqual(self.imports[1], ("House_Instances.fbx", None, ["SM_ChairOak", "SM_DoorOak"]))
        self.assertEqual(ctx.instance_meshes, {"SM_ChairOak": "item", "SM_DoorOak": "door"})
        self.assertIn(MESHES + "/SM_ChairOak", ctx.job_mesh_paths())
        self.assertFalse(mesh_settings.nanite_enabled(self.mesh("SM_ChairOak")),
                         "without a materials file a repeated mesh's glass slots are not known")

    # The job flags no repeated mesh as translucent, so a repeated mesh gets Nanite only when the materials file gives
    # every slot's blend and none is translucent.
    def test_a_repeated_mesh_gets_nanite_only_when_its_blends_are_known(self):
        instances = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        doc = document([material("Wall"), material("Glass", blend="translucent")],
                       [("Wall_w1", "Wall"), ("Chair_Wood", "Wall"), ("Window_w1_Glass", "Glass")])
        SLOTS["SM_LampGlass"] = ["Wall_w1", "Window_w1_Glass"]
        self.addCleanup(SLOTS.pop, "SM_LampGlass")
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])], doc, instances=instances,
                           pairs=[("SM_ChairOak", "item"), ("SM_LampGlass", "item")])
        meshes.run(ctx)
        self.assertTrue(mesh_settings.nanite_enabled(self.mesh("SM_ChairOak")))
        self.assertFalse(mesh_settings.nanite_enabled(self.mesh("SM_LampGlass")))

    def test_a_missing_placements_file_stops_the_import(self):
        instances = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])], instances=instances)
        os.remove(self.folder + "/House_instances.json")
        with self.assertRaises(Exception) as caught:
            meshes.run(ctx)
        self.assertEqual(caught.exception.code, "import_failed")

    def test_the_nanite_check_passes_and_names_a_mesh_with_nanite_off(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", True)])])
        meshes.run(ctx)
        self.assertEqual(nanite.run(ctx)[0], "pass")
        self.mesh("SM_House_f1").props["nanite_settings"].props["enabled"] = False
        status, message = nanite.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("SM_House_f1 has Nanite off", message)

    def test_the_nanite_check_fails_a_mesh_with_more_slots_than_nanite_takes(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])])
        meshes.run(ctx)
        crowded = StaticMesh(MESHES + "/SM_House_f1", ["S%d" % number for number in range(65)])
        crowded.props["nanite_settings"] = Obj(enabled=True)
        self.store.add(crowded)
        status, message = nanite.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("65 slots", message)

    def test_the_collision_check_wants_simple_as_complex_and_lets_doors_have_no_collision(self):
        instances = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])], instances=instances,
                           pairs=[("SM_ChairOak", "item"), ("SM_DoorOak", "door")])
        meshes.run(ctx)
        counts = {MESHES + "/SM_House_f1": 1, MESHES + "/SM_ChairOak": 1, MESHES + "/SM_DoorOak": 0}
        with mock.patch.object(ue, "collision_count", lambda mesh: counts[mesh.path]):
            self.assertEqual(collision.run(ctx)[0], "pass")
            self.mesh("SM_ChairOak").props["body_setup"].props["collision_trace_flag"] = "default"
            status, message = collision.run(ctx)
            self.assertEqual(status, "fail")
            self.assertIn("SM_ChairOak", message)
            counts[MESHES + "/SM_ChairOak"] = 0
            self.assertIn("no collision", collision.run(ctx)[1])

    def test_a_target_without_nanite_turns_it_off_for_every_mesh_and_the_check_agrees(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", True)])])
        ctx.quality = {"target": "mobile", "nanite": False, "lod_count": 3, "collision": "simple", "extras": []}
        meshes.run(ctx)
        self.assertFalse(mesh_settings.nanite_enabled(self.mesh("SM_House_f1")))
        self.assertFalse(mesh_settings.nanite_enabled(self.mesh("SM_House_f1_Glass")))
        status, message = nanite.run(ctx)
        self.assertEqual(status, "pass")
        self.assertIn("off", message)
        self.mesh("SM_House_f1").props["nanite_settings"].props["enabled"] = True
        self.assertEqual(nanite.run(ctx)[0], "fail")

    def test_detailed_collision_lets_traces_hit_the_mesh_and_the_check_agrees(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])])
        ctx.quality = {"target": "pc_high", "nanite": True, "lod_count": 3, "collision": "detailed", "extras": []}
        meshes.run(ctx)
        self.assertFalse(mesh_settings.simple_as_complex(self.mesh("SM_House_f1")))
        self.assertTrue(mesh_settings.trace_flag_right(ctx, self.mesh("SM_House_f1")))
        with mock.patch.object(ue, "collision_count", lambda mesh: 1):
            status, message = collision.run(ctx)
            self.assertEqual(status, "pass")
            self.assertIn("own triangles", message)
            mesh_settings.set_simple_as_complex(self.mesh("SM_House_f1"))
            self.assertEqual(collision.run(ctx)[0], "fail")

    def test_a_job_without_quality_keeps_the_full_targets_switches(self):
        ctx = self.context([self.entry("House.fbx", [("SM_House_f1", False)])])
        self.assertEqual(ctx.quality["target"], "full")
        self.assertTrue(ctx.quality["nanite"])
        self.assertEqual(ctx.quality["collision"], "simple")

    def test_the_placements_file_with_a_wrong_matrix_is_refused(self):
        document_ = placements_doc([("SM_ChairOak", "item")])
        document_["meshes"][0]["placements"][0]["matrix"] = [1, 2, 3]
        with self.assertRaises(Exception) as caught:
            placements_file.validate(document_)
        self.assertIn("16 numbers", caught.exception.message)


if __name__ == "__main__":
    unittest.main()
