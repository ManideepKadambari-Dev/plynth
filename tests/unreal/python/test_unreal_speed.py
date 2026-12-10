"""Tests of the 0.5.0 send speed work with the stand-in engine: batch imports with their fallback, all slots in one
edit with the Nanite setting that waits for it, the kept master compile answer, the engine notes and the door and
window Blueprint. Each speed change is compared with what the 0.4.4 way of doing it leaves behind."""
import copy
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
import fake_engine_pieces  # noqa: E402
from fake_engine import (Material, MaterialInstanceConstant, Obj, StaticMesh, Store, Texture, context, engine,  # noqa: E402
                         temp_folder)
from plynth_unreal import check_cache, importing, library_manifest, mesh_settings, ue  # noqa: E402
from plynth_unreal.checks import master as master_check  # noqa: E402
from plynth_unreal.checks import openings as openings_check  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import library_instances, library_meshes, openings  # noqa: E402
from test_openings_level import CONTENT, Fixture as OpeningsFixture  # noqa: E402

UNREAL = fake_engine.UNREAL


class CountingMesh(StaticMesh):
    # A static mesh that counts the edits that make the engine build it again.
    def __init__(self, path, slot_names):
        super().__init__(path, slot_names)
        self.builds = 0
        self.refuse_list = False

    # Takes a whole slot list as one edit.
    def set_editor_property(self, name, value):
        if name == "static_materials":
            if self.refuse_list:
                raise RuntimeError("the slot list is protected")
            self.builds += 1
            value = [copy.copy(slot) for slot in value]
        super().set_editor_property(name, value)

    # Puts a material on one slot, one build each, as the engine's own call does.
    def set_material(self, index, material):
        self.builds += 1
        super().set_material(index, material)

    # Returns the slot list as copies, as the engine does.
    def get_editor_property(self, name):
        found = super().get_editor_property(name)
        if name == "static_materials":
            return [Obj(**dict(slot.props)) for slot in found]
        return found


# Puts each material on its slot one at a time, the way 0.4.4 did, and returns the materials on the slots.
def slots_the_old_way(mesh, keys, slots):
    for index, slot in enumerate(mesh.get_editor_property("static_materials")):
        current = ue.try_get(slot, "material_interface")
        if current is not None and not library_instances.own_or_default(current):
            continue
        for name in ue.try_get(slot, "material_slot_name", ""), ue.try_get(slot, "imported_material_slot_name", ""):
            key = slots.get(str(name or "").lower())
            if key is not None and key in keys:
                if current != keys[key]:
                    mesh.set_material(index, keys[key])
                break
    return [slot.props["material_interface"] for slot in mesh.props["static_materials"]]


class SlotsBase(unittest.TestCase):
    # A pretend project with the two library instances of a chair and its slot names.
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)
        self.applied = []
        patch = mock.patch.object(mesh_settings, "apply_changes", lambda mesh: self.applied.append(mesh))
        patch.start()
        self.addCleanup(patch.stop)
        self.keys = {"Seat": MaterialInstanceConstant("/Game/Plynth/Library/Assets/Chair/MI_Seat"),
                     "Leg": MaterialInstanceConstant("/Game/Plynth/Library/Assets/Chair/MI_Leg")}
        for instance in self.keys.values():
            instance.tags[library_manifest.TAG_LIBRARY] = "asset:chair"
        self.slots = {"seat": "Seat", "leg": "Leg"}

    # Returns a new chair mesh with three slots.
    def mesh(self):
        return CountingMesh("/Game/Plynth/Library/Assets/Chair/SM_Chair", ["Seat", "Leg", "Other"])


class SlotsInOneEditTests(SlotsBase):
    def test_every_slot_is_set_in_one_edit_with_the_result_of_the_old_way(self):
        old = self.mesh()
        expected = slots_the_old_way(old, self.keys, self.slots)
        new = self.mesh()
        library_instances.put_on_slots(None, new, self.keys, self.slots)
        self.assertEqual([slot.props["material_interface"] for slot in new.props["static_materials"]], expected)
        self.assertEqual(old.builds, 2)
        self.assertEqual(new.builds, 1)
        self.assertEqual([slot.props["material_slot_name"] for slot in new.props["static_materials"]],
                         ["Seat", "Leg", "Other"])

    def test_a_slot_with_the_users_material_is_left_alone(self):
        own = Material("/Game/MyStuff/M_Velvet")
        mesh = self.mesh()
        mesh.props["static_materials"][0].props["material_interface"] = own
        library_instances.put_on_slots(None, mesh, self.keys, self.slots)
        self.assertIs(mesh.props["static_materials"][0].props["material_interface"], own)
        self.assertIs(mesh.props["static_materials"][1].props["material_interface"], self.keys["Leg"])

    def test_nothing_to_change_builds_nothing_unless_a_setting_waits(self):
        mesh = self.mesh()
        library_instances.put_on_slots(None, mesh, self.keys, self.slots)
        library_instances.put_on_slots(None, mesh, self.keys, self.slots)
        self.assertEqual(mesh.builds, 1)
        self.assertEqual(self.applied, [])
        library_instances.put_on_slots(None, mesh, self.keys, self.slots, build=True)
        self.assertEqual(self.applied, [mesh])

    def test_an_engine_that_refuses_the_list_gets_one_slot_at_a_time(self):
        mesh = self.mesh()
        mesh.refuse_list = True
        library_instances.put_on_slots(None, mesh, self.keys, self.slots)
        self.assertEqual([slot.props["material_interface"] for slot in mesh.props["static_materials"]][:2],
                         [self.keys["Seat"], self.keys["Leg"]])
        self.assertEqual(mesh.builds, 2)
        self.assertTrue(any("at once" in warning for warning in self.store.warnings))

    def test_an_empty_slot_name_is_filled_as_the_engine_does(self):
        mesh = self.mesh()
        mesh.props["static_materials"][0].props["material_slot_name"] = "None"
        mesh.props["static_materials"][0].props["imported_material_slot_name"] = "Seat"
        library_instances.put_on_slots(None, mesh, self.keys, {"seat": "Seat"})
        self.assertEqual(mesh.props["static_materials"][0].props["material_slot_name"], "MI_Seat")


class WaitingNaniteTests(SlotsBase):
    # Runs library_instances for one library mesh whose Nanite setting waits, with the instances made beforehand.
    def run_step(self, mesh, nanite_changes):
        calls = []
        ctx = type("Ctx", (), {})()
        ctx.library = {"assets": [{"id": "chair", "variant": ""}]}
        ctx.library_docs = [{"item": ctx.library["assets"][0], "texture_assets": {},
                             "doc": {"materials": [{"key": "Seat"}, {"key": "Leg"}],
                                     "slots": [{"slot": "Seat", "material": "Seat"}, {"slot": "Leg", "material": "Leg"}]}}]
        ctx.library_assets_folder = "/Game/Plynth/Library/Assets"
        ctx.library_meshes = {("chair", "", "SM_Chair"): mesh.path}
        ctx.library_nanite = {mesh.path: True}
        self.store.add(mesh)
        with mock.patch.object(library_instances, "make_instance", lambda c, i, f, m, t: self.keys[m["key"]]),                 mock.patch.object(mesh_settings, "set_nanite",
                                  lambda m, on, apply=True: calls.append((on, apply)) or nanite_changes):
            library_instances.run(ctx)
        return calls

    def test_nanite_goes_in_with_the_slots_in_one_build(self):
        mesh = self.mesh()
        calls = self.run_step(mesh, True)
        self.assertEqual(calls, [(True, False)])
        self.assertEqual(mesh.builds, 1)
        self.assertEqual(self.applied, [])

    def test_nanite_alone_is_built_once(self):
        mesh = self.mesh()
        library_instances.put_on_slots(None, mesh, self.keys, self.slots)
        mesh.builds = 0
        self.run_step(mesh, True)
        self.assertEqual(mesh.builds, 0)
        self.assertEqual(self.applied, [mesh])


class FakeTask(Obj):
    # An import task that records what it was given.
    pass


class FakeTools:
    # Asset tools whose import call makes the meshes or textures each task asks for, as the engine would.
    def __init__(self, store, make, fail=False, skip=()):
        self.store = store
        self.make = make
        self.fail = fail
        self.skip = set(skip)
        self.calls = []

    def import_asset_tasks(self, tasks):
        self.calls.append(len(tasks))
        if self.fail:
            raise RuntimeError("the importer stopped")
        for task in tasks:
            made = []
            filename = task.props["filename"]
            if filename not in self.skip:
                for path in self.make(task):
                    made.append(path + "." + path.rsplit("/", 1)[-1])
            task.props["imported_object_paths"] = made


class BatchImportTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)
        self.singles = []
        names = {"AssetImportTask": FakeTask, "FbxImportUI": lambda: Obj(static_mesh_import_data=Obj())}
        saved = dict((name, UNREAL.__dict__.get(name)) for name in names)
        for name, value in names.items():
            setattr(UNREAL, name, value)
        self.addCleanup(lambda: [UNREAL.__dict__.pop(name, None) if value is None else setattr(UNREAL, name, value)
                                 for name, value in saved.items()])
        patches = [mock.patch.object(ue, "package_path", lambda path: path.split(".")[0]),
                   mock.patch.object(ue, "collision_count", lambda mesh: 1),
                   mock.patch.object(importing, "import_fbx", self.single_fbx),
                   mock.patch.object(importing, "import_texture", self.single_texture)]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def tools(self, tools):
        UNREAL.AssetToolsHelpers = type("Helpers", (), {"get_asset_tools": staticmethod(lambda: tools)})

    def single_fbx(self, filename, folder, name, expected, vertex_colours=False):
        self.singles.append(filename)
        for item in expected:
            self.store.add(StaticMesh(folder + "/" + item, ["Main"]))
        return "classic FBX"

    def single_texture(self, filename, folder, name):
        self.singles.append(filename)
        return self.store.add(Texture(folder + "/" + name))

    def make_meshes(self, task):
        folder = task.props["destination_path"]
        name = task.props["destination_name"] or "SM_" + os.path.basename(task.props["filename"]).split(".")[0]
        self.store.add(StaticMesh(folder + "/" + name, ["Main"]))
        return [folder + "/" + name]

    def items(self, count):
        return [{"filename": "C:/lib/a%d.fbx" % index, "folder": "/Game/Lib/A%d" % index, "name": "SM_A%d" % index,
                 "expected_names": ["SM_A%d" % index]} for index in range(count)]

    def test_every_file_goes_in_one_call(self):
        tools = FakeTools(self.store, self.make_meshes)
        self.tools(tools)
        labels = importing.import_fbx_many(self.items(3))
        self.assertEqual(tools.calls, [3])
        self.assertEqual(labels, ["engine default"] * 3)
        self.assertEqual(self.singles, [])
        for index in range(3):
            self.assertIn("/Game/Lib/A%d/SM_A%d" % (index, index), self.store.assets)

    def test_a_call_that_fails_falls_back_to_one_file_at_a_time_and_says_so(self):
        tools = FakeTools(self.store, self.make_meshes, fail=True)
        self.tools(tools)
        labels = importing.import_fbx_many(self.items(2))
        self.assertEqual(labels, ["classic FBX", "classic FBX"])
        self.assertEqual(self.singles, ["C:/lib/a0.fbx", "C:/lib/a1.fbx"])
        self.assertTrue(any("on its own" in warning for warning in self.store.warnings))

    def test_a_file_left_out_by_the_call_is_imported_on_its_own(self):
        tools = FakeTools(self.store, self.make_meshes, skip={"C:/lib/a1.fbx"})
        self.tools(tools)
        labels = importing.import_fbx_many(self.items(3))
        self.assertEqual(labels, ["engine default", "classic FBX", "engine default"])
        self.assertEqual(self.singles, ["C:/lib/a1.fbx"])

    def test_one_file_takes_the_single_import(self):
        tools = FakeTools(self.store, self.make_meshes)
        self.tools(tools)
        importing.import_fbx_many(self.items(1))
        self.assertEqual(tools.calls, [])
        self.assertEqual(self.singles, ["C:/lib/a0.fbx"])

    def test_large_sends_go_in_batches(self):
        tools = FakeTools(self.store, self.make_meshes)
        self.tools(tools)
        importing.import_fbx_many(self.items(importing.BATCH_FILES + 2))
        self.assertEqual(tools.calls, [importing.BATCH_FILES, 2])

    def test_textures_go_in_one_call_and_a_missing_one_on_its_own(self):
        def make(task):
            path = task.props["destination_path"] + "/" + task.props["destination_name"]
            self.store.add(Texture(path))
            return [path]

        tools = FakeTools(self.store, make, skip={"C:/t/b.png"})
        self.tools(tools)
        made = importing.import_textures("/Game/Lib/Textures", [("C:/t/a.png", "T_A"), ("C:/t/b.png", "T_B")])
        self.assertEqual([texture.path for texture in made], ["/Game/Lib/Textures/T_A", "/Game/Lib/Textures/T_B"])
        self.assertEqual(tools.calls, [2])
        self.assertEqual(self.singles, ["C:/t/b.png"])


class LibraryMeshNaniteTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        self.addCleanup(self.manager.__exit__, None, None, None)
        with open(self.folder + "/SM_Chair.fbx", "wb") as handle:
            handle.write(b"fbx")
        self.nanite = []
        self.batches = []
        patches = [mock.patch.object(mesh_settings, "set_nanite",
                                     lambda mesh, on, apply=True: self.nanite.append((mesh.path, on, apply)) or True),
                   mock.patch.object(mesh_settings, "wants_nanite", lambda ctx, mesh, flagged: True),
                   mock.patch.object(importing, "import_fbx_many", self.fake_many)]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def fake_many(self, items):
        self.batches.append([item["filename"] for item in items])
        for item in items:
            for name in item["expected_names"]:
                self.store.add(CountingMesh(item["folder"] + "/" + name, ["Main"]))
        return ["engine default"] * len(items)

    def context(self, pack):
        ctx = context(self.folder, pack_materials=pack, library={"content_path": "/Game/Plynth/Library",
                                                                  "manifest_file": "House_library.json"},
                      parts=None)
        ctx.library = {"assets": [{"id": "chair", "key": "k1", "variant": "", "folder": self.folder,
                                   "mesh_file": "SM_Chair.fbx",
                                   "meshes": [{"name": "SM_Chair", "translucent": False, "triangles": 12}],
                                   "materials_file": "Chair_materials.json"}], "materials": [], "textures": []}
        return ctx

    def test_with_pack_the_nanite_setting_waits_for_the_slots(self):
        ctx = self.context(True)
        library_meshes.run(ctx)
        self.assertEqual(self.batches, [[os.path.join(self.folder, "SM_Chair.fbx")]])
        self.assertEqual(self.nanite, [])
        path = "/Game/Plynth/Library/Assets/Chair/SM_Chair"
        self.assertEqual(ctx.library_nanite, {path: True})
        self.assertEqual(ctx.result.assets, [{"path": path, "kind": "static_mesh", "action": "created"}])

    def test_without_pack_nanite_is_set_at_once(self):
        ctx = self.context(False)
        library_meshes.run(ctx)
        self.assertEqual(self.nanite, [("/Game/Plynth/Library/Assets/Chair/SM_Chair", True, True)])

    def test_an_unchanged_asset_is_not_imported(self):
        library_meshes.run(self.context(True))
        self.batches.clear()
        ctx = self.context(True)
        library_meshes.run(ctx)
        self.assertEqual(self.batches, [[]])
        self.assertEqual(ctx.result.assets[0]["action"], "unchanged")


class MasterNotesTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        self.addCleanup(self.manager.__exit__, None, None, None)
        self.compiles = []
        patches = [mock.patch.object(master_check, "compile_problems", self.fake_compile),
                   mock.patch.object(master_check, "missing_parameters", lambda found: []),
                   mock.patch.object(master_check, "found_parameters", lambda material: {}),
                   mock.patch.object(master_check, "default_texture_problems", lambda ctx: []),
                   mock.patch.object(ue, "engine_version", lambda: "5.8.4"),
                   mock.patch.object(ue, "dirty_packages", lambda: set()),
                   mock.patch.object(ue, "package_state", lambda path, dirty: "100:1")]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)
        self.answer = []

    def fake_compile(self, ctx, material):
        self.compiles.append(material)
        return list(self.answer)

    def send(self, problems="displacement"):
        ctx = context(self.folder, project_folder=self.folder)
        material = self.store.add(Material(ctx.master_folder + "/" + master_check.MASTER_NAME))
        material.tags["PlynthMasterProblems"] = problems
        material.tags[ue.TAG_SOURCE] = "master-1"
        status, message = master_check.run(ctx)
        cache = check_cache.open_cache(ctx)
        cache.save()
        return ctx, status, message

    def test_an_engine_limit_is_a_note_and_the_master_passes(self):
        ctx, status, message = self.send()
        self.assertEqual(status, "pass")
        self.assertEqual(ctx.result.notes,
                         ["Unreal Engine 5.8.4 has no displacement output for the master material, so that look is "
                          "left out."])
        self.assertEqual(ctx.result.to_json()["notes"], ctx.result.notes)

    def test_a_note_is_said_once(self):
        result = Result("x")
        result.note("a")
        result.note("a")
        self.assertEqual(result.notes, ["a"])
        self.assertNotIn("notes", Result("y").to_json())

    def test_a_feature_that_could_not_be_built_still_fails(self):
        _, status, message = self.send("displacement,base_color")
        self.assertEqual(status, "fail")
        self.assertIn("could not build base_color", message)

    def test_the_switch_test_runs_once_for_the_same_saved_master(self):
        self.send()
        self.send()
        self.assertEqual(len(self.compiles), 1)

    def test_a_failed_switch_test_is_never_kept(self):
        self.answer = ["does not compile with UseDetail on"]
        _, status, _ = self.send()
        _, again, _ = self.send()
        self.assertEqual((status, again), ("fail", "fail"))
        self.assertEqual(len(self.compiles), 2)

    def test_a_master_with_unsaved_changes_is_tested_again(self):
        with mock.patch.object(ue, "package_state", lambda path, dirty: None):
            self.send()
            self.send()
        self.assertEqual(len(self.compiles), 2)


class BrokenBlueprintTests(OpeningsFixture):
    # Builds a Blueprint the way 0.4.4 left it on UE 5.8: both parts, the hinge joined to nothing.
    def half_made(self):
        path = CONTENT + "/Blueprints/BP_Square_HingedPiece"
        blueprint = fake_engine_pieces.Blueprint("BP_Square_HingedPiece")
        blueprint.components = [fake_engine_pieces.MeshComponent("Leaf"), fake_engine_pieces.ConstraintComponent("Hinge")]
        self.world.assets[path] = blueprint
        return path, blueprint

    def test_a_half_made_blueprint_is_made_again(self):
        path, old = self.half_made()
        ctx = self.deliver()
        self.assertEqual(ctx.piece_blueprint, path)
        made = self.world.assets[path]
        self.assertIsNot(made, old)
        hinge = made.components[1]
        self.assertEqual(hinge.get_editor_property("component_name2").get_editor_property("component_name"), "Leaf")
        self.assertEqual(ctx.result.asset_action(path), "created")
        self.assertNotIn(path + openings.MAKING_SUFFIX, self.world.assets)

    def test_the_check_fails_on_a_broken_blueprint(self):
        self.deliver()
        path, _ = self.half_made()
        ctx = self.deliver()
        self.world.assets[path] = fake_engine_pieces.Blueprint("BP_Square_HingedPiece")
        openings.place_pieces(ctx)
        status, message = openings_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("broken", message)

    def test_a_blueprint_that_fails_on_the_way_is_not_kept(self):
        self.world.blueprint_error = "no subobject subsystem"
        ctx = self.deliver()
        self.assertEqual([p for p in self.world.assets if "/Blueprints/" in p], [])
        self.assertIn("no subobject subsystem", ctx.blueprint_problem)

    def test_plain_pieces_become_blueprint_pieces_at_the_same_place(self):
        self.world.blueprint_error = "no subobject subsystem"
        first = self.deliver()
        openings.place_pieces(first)
        door = [a for a in self.world.actors if a.get_actor_label() == "Door_o1_Leaf"][0]
        door.location.x = 5.0
        self.world.blueprint_error = None
        again = self.deliver()
        openings.place_pieces(again)
        actors = {a.get_actor_label(): a for a in self.world.actors}
        self.assertEqual(sorted(actors), ["Door_o1_Leaf", "Window_o2_Sash"])
        self.assertIsInstance(actors["Door_o1_Leaf"].actor_class, fake_engine_pieces.BlueprintClass)
        self.assertEqual(actors["Door_o1_Leaf"].location.x, 5.0)
        self.assertEqual(openings_check.run(again)[0], "pass")

    def test_the_leaf_name_works_on_an_engine_that_takes_no_values_at_making(self):
        with self.assertRaises(TypeError):
            UNREAL.ConstrainComponentPropName(component_name="Leaf")
        self.assertEqual(openings.leaf_name().get_editor_property("component_name"), "Leaf")


if __name__ == "__main__":
    unittest.main()
