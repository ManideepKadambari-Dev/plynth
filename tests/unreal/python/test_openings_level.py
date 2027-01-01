import copy
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

import fake_engine_pieces  # noqa: E402
from plynth_unreal import jobfile  # noqa: E402
from plynth_unreal.checks import lighting, openings as openings_check  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import openings, starter_level  # noqa: E402

BUILDING = "Square"
CONTENT = "/Game/Plynth/Square"


# Returns a job file's content with the moving pieces file listed and the starter level switch as given.
def make_job(source, starter=None, data_files=("Square_openings.json",)):
    level = {"place_actors": True, "tag": "Plynth:Square"}
    if starter is not None:
        level["starter_level"] = starter
    return {"format": "plynth-unreal-job", "version": 4, "action": "send", "job_id": "link-0a0b0c0d", "plynth_version": "0.3.0",
            "building": BUILDING, "project_folder": "C:/Projects/Square", "content_path": CONTENT,
            "source_folder": source, "pack_materials": False, "send": {"shell": True, "openings": True, "props": True},
            "blueprint": {"name": "BP_Square", "route": "blueprint", "upgrade_old": True,
                          "classes": {"door": None, "window": None, "light": None}},
            "assembly_file": None, "world": {"spatially_loaded": True, "hlod_layer": None}, "library": None, "parts": None,
            "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                        "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "kit": None, "materials_file": None, "data_files": list(data_files), "level": level,
            "checks": None, "result_file": source + "/result.json"}


# Returns the openings file of a door and a window.
def make_sidecar():
    return {"format": "plynth-openings", "version": 2, "unit": "m", "file": "Square_Openings.fbx", "bundle": True, "pieces": [
        {"mesh": "SM_f1_o1_Leaf", "opening": "o1", "kind": "door", "part": "leaf", "hinge": [1.0, 2.0, 0.0],
         "axis": [0.0, 0.0, 1.0], "open_angle": -90.0, "size": [0.9, 0.04, 2.1], "triangles": 40},
        {"mesh": "SM_f1_o2_Sash", "opening": "o2", "kind": "window", "part": "sash", "hinge": [3.0, 0.5, 0.9],
         "axis": [0.0, 0.0, 1.0], "open_angle": 70.0, "size": [1.0, 0.006, 1.2], "triangles": 12}]}


class Fixture(unittest.TestCase):
    # Opens a fake editor, writes the openings file into a source folder and makes a context.
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = self.folder.name.replace("\\", "/")
        self.sidecar = make_sidecar()
        self.write_sidecar()
        engine = fake_engine_pieces.installed()
        self.world = engine.__enter__()
        self.addCleanup(engine.__exit__, None, None, None)

    # Writes the openings file.
    def write_sidecar(self):
        with open(self.source + "/Square_openings.json", "w", encoding="utf-8") as handle:
            json.dump(self.sidecar, handle)

    # Puts the meshes the plugin would have built into the Meshes folder.
    def build_meshes(self):
        names = openings.mesh_names(self.sidecar["pieces"])
        for name in names:
            self.world.assets[CONTENT + "/Meshes/" + name] = fake_engine_pieces.StaticMesh(name)

    # Makes a context for a job.
    def context(self, **kwargs):
        return Context(make_job(self.source, **kwargs), Result("link-0a0b0c0d"))

    # Runs the step that brings the pieces in and returns the context.
    def deliver(self, **kwargs):
        ctx = self.context(**kwargs)
        self.build_meshes()
        openings.import_pieces(ctx)
        return ctx


class OpeningsFileTests(Fixture):
    # A good openings file reads back with its pieces.
    def test_reads(self):
        data = openings.read_sidecar(self.source + "/Square_openings.json")
        self.assertEqual([p["mesh"] for p in data["pieces"]], ["SM_f1_o1_Leaf", "SM_f1_o2_Sash"])

    # Versions 1 and 2 are read. A version 1 file has no still copies, so those words are left out of its pieces and the
    # leaf keeps its glass; an unknown version is refused.
    def test_versions(self):
        self.sidecar["pieces"][0]["still"] = {"mesh": "SM_f1_o1_Leaf_Still"}
        self.sidecar["pieces"][1]["glass_only"] = True
        self.sidecar["rooms"] = ["r1", "r2"]
        for version, kept in ((3, True), (2, True), (1, False)):
            self.sidecar["version"] = version
            self.write_sidecar()
            data = openings.read_sidecar(self.source + "/Square_openings.json")
            self.assertEqual("still" in data["pieces"][0], kept)
            self.assertEqual("glass_only" in data["pieces"][1], kept)
            self.assertEqual(openings.mesh_names(data["pieces"]),
                             ["SM_f1_o1_Leaf", "SM_f1_o2_Sash"] + (["SM_f1_o1_Leaf_Still"] if kept else []))
            # Version 3 lists the rooms the windows' room index counts in; older files list none.
            self.assertEqual(data["rooms"], ["r1", "r2"] if version == 3 else [])
        for version in (0, 4, "2"):
            self.sidecar["version"] = version
            self.write_sidecar()
            with self.assertRaises(LinkError) as caught:
                openings.read_sidecar(self.source + "/Square_openings.json")
            self.assertEqual(caught.exception.code, "bad_job")
        self.sidecar["version"] = 3
        for rooms in ("r1", [1], [""]):
            self.sidecar["rooms"] = rooms
            self.write_sidecar()
            with self.assertRaises(LinkError):
                openings.read_sidecar(self.source + "/Square_openings.json")

    # A version 1 file imports without a still copy: its leaves stay whole.
    def test_version_one_imports_whole_leaves(self):
        self.sidecar["version"] = 1
        self.sidecar["pieces"][1]["glass_only"] = True
        self.write_sidecar()
        ctx = self.deliver()
        self.assertEqual(ctx.still_meshes, {})

    # A file with the wrong format, a bad hinge or a bad mesh name is refused with bad_job.
    def test_refuses_bad_files(self):
        broken = []
        wrong = copy.deepcopy(self.sidecar)
        wrong["format"] = "something"
        broken.append(wrong)
        hinge = copy.deepcopy(self.sidecar)
        hinge["pieces"][0]["hinge"] = [1.0, 2.0]
        broken.append(hinge)
        mesh = copy.deepcopy(self.sidecar)
        mesh["pieces"][1]["mesh"] = "../x"
        broken.append(mesh)
        only = copy.deepcopy(self.sidecar)
        only["pieces"][1]["glass_only"] = "yes"
        broken.append(only)
        both = copy.deepcopy(self.sidecar)
        both["pieces"][1].update(glass_only=True, still={"mesh": "SM_f1_o2_Sash_Still"})
        broken.append(both)
        for data in broken:
            self.sidecar = data
            self.write_sidecar()
            with self.assertRaises(LinkError) as caught:
                openings.read_sidecar(self.source + "/Square_openings.json")
            self.assertEqual(caught.exception.code, "bad_job")

    # The job file may carry the starter level switch, and a non boolean one is refused.
    def test_job_level_switch(self):
        jobfile.validate(make_job(self.source, starter=True))
        jobfile.validate(make_job(self.source))
        with self.assertRaises(LinkError):
            jobfile.validate(make_job(self.source, starter="yes"))

    # Without the openings file in the job's data files nothing runs.
    def test_not_listed(self):
        ctx = self.context(data_files=())
        self.assertFalse(openings.sidecar_name(ctx))


class BundlePiecesTests(Fixture):
    # The file says the plugin built the pieces: they sit in Meshes.
    def test_bundle_pieces_are_taken_from_meshes(self):
        ctx = self.deliver()
        self.assertEqual([p["path"] for p in ctx.pieces],
                         [CONTENT + "/Meshes/SM_f1_o1_Leaf", CONTENT + "/Meshes/SM_f1_o2_Sash"])
        self.assertEqual(ctx.still_meshes, {})

    # A piece the plugin did not build stops the send with import_failed.
    def test_a_missing_bundle_piece_is_refused(self):
        with self.assertRaises(LinkError) as caught:
            openings.import_pieces(self.context())
        self.assertEqual(caught.exception.code, "import_failed")

    # A file that does not name bundle meshes is refused: Plynth no longer sends FBX files.
    def test_a_file_without_bundle_meshes_is_refused(self):
        del self.sidecar["bundle"]
        self.write_sidecar()
        with self.assertRaises(LinkError) as caught:
            openings.import_pieces(self.context())
        self.assertEqual(caught.exception.code, "import_failed")


class ImportTests(Fixture):
    # A sash of glass alone has no still copy, and its leaf maps to no still mesh.
    def test_glass_only_sash(self):
        self.sidecar["pieces"][1]["glass_only"] = True
        self.write_sidecar()
        ctx = self.deliver()
        self.assertEqual(ctx.still_meshes, {CONTENT + "/Meshes/SM_f1_o2_Sash": None})
        self.assertEqual([p["still_path"] for p in ctx.pieces], [None, None])


class PieceTests(Fixture):
    # A door leaf simulates physics with the physics actor profile, a window sash does not, and the hinge is locked to
    # one turn about the vertical axis by the piece's angle, joined to the leaf.
    def test_leaf_and_hinge(self):
        leaf = fake_engine_pieces.MeshComponent("Leaf")
        hinge = fake_engine_pieces.ConstraintComponent("Hinge")
        openings.set_up_leaf(leaf)
        openings.set_simulating(leaf, True)
        openings.set_up_hinge(hinge, 90.0)
        self.assertTrue(leaf.get_editor_property("body_instance").get_editor_property("simulate_physics"))
        self.assertIn(("set_collision_profile_name", "PhysicsActor"), leaf.calls)
        calls = {name: args for name, args in hinge.calls}
        self.assertEqual(calls["set_angular_twist_limit"][1], 90.0)
        self.assertEqual(sorted(calls), ["set_angular_swing1_limit", "set_angular_swing2_limit",
                                         "set_angular_twist_limit", "set_linear_x_limit", "set_linear_y_limit",
                                         "set_linear_z_limit"])
        self.assertEqual(hinge.get_editor_property("component_name2").get_editor_property("component_name"), "Leaf")
        sash = fake_engine_pieces.MeshComponent("Leaf")
        openings.set_up_leaf(sash)
        openings.set_simulating(sash, False)
        self.assertFalse(sash.get_editor_property("body_instance").get_editor_property("simulate_physics"))
        self.assertEqual(openings.actor_label(self.deliver().pieces[0]), "Door_o1_Leaf")

    # The check fails for a piece with no collision.
    def test_check_collision(self):
        ctx = self.deliver()
        self.world.assets[ctx.pieces[0]["path"]].collision = 0
        self.assertEqual(openings_check.run(ctx)[0], "fail")


class StarterLevelTests(Fixture):
    # A job without the switch makes no level.
    def test_off(self):
        ctx = self.context()
        self.assertFalse(starter_level.wanted(ctx))
        self.assertEqual(lighting.run(ctx)[0], "pass")

    # The starter level is made once with the sky, the sun, the fog, the exposure, a reflection capture, a ground
    # under the house and a player start in front of the door, tagged, in outliner folders, and saved.
    def test_made(self):
        ctx = self.context(starter=True)
        self.world.assets[CONTENT + "/Meshes/SM_Square"] = fake_engine_pieces.StaticMesh("SM_Square")
        self.world.assets[CONTENT + "/Meshes/SM_Square"].size = (4000.0, 800.0, 300.0)
        self.world.assets["/Engine/BasicShapes/Cube"] = fake_engine_pieces.Asset("Cube")
        self.world.assets["/Engine/BasicShapes/BasicShapeMaterial"] = fake_engine_pieces.Asset("BasicShapeMaterial")
        ctx.pieces = [{"kind": "door", "hinge": [20.0, -0.5, 0.0]}, {"kind": "door", "hinge": [30.0, 3.0, 3.0]},
                      {"kind": "window", "hinge": [2.0, -9.0, 1.0]}]
        starter_level.run(ctx)
        path = CONTENT + "/Levels/L_Square"
        self.assertEqual(self.world.level, path)
        self.assertEqual(self.world.levels_saved, [path])
        self.assertEqual(ctx.result.asset_action(path), "created")
        labels = [a.get_actor_label() for a in self.world.actors]
        self.assertEqual(labels, ["Sky atmosphere", "Sky light", "Sun", "Height fog", "Exposure and reflections",
                                  "Reflection capture", "Ground", "Player start"])
        by_label = {a.get_actor_label(): a for a in self.world.actors}
        sun = by_label["Sun"].get_editor_property("light_component")
        self.assertTrue(sun.get_editor_property("atmosphere_sun_light"))
        sky = by_label["Sky light"].get_editor_property("light_component")
        self.assertTrue(sky.get_editor_property("real_time_capture"))
        settings = by_label["Exposure and reflections"].get_editor_property("settings")
        self.assertTrue(settings.get_editor_property("override_auto_exposure_max_brightness"))
        self.assertEqual(settings.get_editor_property("auto_exposure_max_brightness"), 8.0)
        self.assertTrue(by_label["Exposure and reflections"].get_editor_property("unbound"))
        capture = by_label["Reflection capture"]
        self.assertEqual(capture.location.x, 2000.0)
        self.assertEqual(capture.get_editor_property("capture_component").get_editor_property("influence_radius"),
                         3000.0)
        ground = by_label["Ground"]
        self.assertEqual(ground.location.x, 2000.0)
        self.assertLess(ground.location.z, -2.0)
        self.assertGreater(ground.scale.x * 100.0, 4000.0)
        start = by_label["Player start"]
        self.assertEqual(start.location.y, 50.0 - 350.0)
        self.assertEqual(start.location.x, 2000.0)
        self.assertAlmostEqual(start.rotation.yaw, 90.0)
        self.assertEqual(by_label["Sun"].tags, ["Plynth:Square:Starter"])
        self.assertEqual(by_label["Ground"].folder, "Plynth/Square/Scene")
        self.assertEqual(lighting.run(ctx)[0], "pass")

    # Without doors or engine shapes the level still gets its player start, and the missing ground is a warning.
    def test_made_without_doors_or_shapes(self):
        ctx = self.context(starter=True)
        self.world.assets[CONTENT + "/Meshes/SM_Square"] = fake_engine_pieces.StaticMesh("SM_Square")
        starter_level.run(ctx)
        labels = [a.get_actor_label() for a in self.world.actors]
        self.assertIn("Player start", labels)
        self.assertNotIn("Ground", labels)
        self.assertTrue(any("no ground" in w for w in self.world.warnings))
        start = next(a for a in self.world.actors if a.get_actor_label() == "Player start")
        self.assertLess(start.location.y, 0.0)

    # A level that is already there is never touched.
    def test_existing_level_is_left(self):
        ctx = self.context(starter=True)
        self.world.assets[CONTENT + "/Levels/L_Square"] = fake_engine_pieces.Asset("L_Square")
        self.world.level = "/Game/Mine"
        mine = fake_engine_pieces.Actor("x", fake_engine_pieces.Vector(), fake_engine_pieces.Rotator())
        self.world.actors.append(mine)
        starter_level.run(ctx)
        self.assertEqual(self.world.level, "/Game/Mine")
        self.assertEqual(self.world.actors, [mine])
        self.assertEqual(self.world.levels_saved, [])

    # The open level is not left while it has unsaved changes.
    def test_unsaved_level_is_left(self):
        ctx = self.context(starter=True)
        self.world.dirty_maps = ["/Game/Mine"]
        starter_level.run(ctx)
        self.assertEqual(self.world.level, "/Game/Untitled")
        self.assertTrue(any("not saved" in w for w in self.world.warnings))
        self.assertEqual(lighting.run(ctx)[0], "warning")

    # The building in the open level is closed before the send loads anything, and the new level opens as before.
    def test_open_level_is_left_first(self):
        ctx = self.context(starter=True)
        starter_level.leave(ctx)
        self.assertEqual(self.world.level, "/Temp/Untitled_1")
        self.world.dirty_maps = ["/Temp/Untitled_1"]
        starter_level.run(ctx)
        starter_level.put_back(ctx)
        self.assertEqual(self.world.level, starter_level.level_path(ctx))

    # The level a send made is saved with the building in it, so the next send can close it. One that was there is not.
    def test_only_a_made_level_is_saved(self):
        ctx = self.context(starter=True)
        starter_level.run(ctx)
        starter_level.save_made(ctx)
        self.assertEqual(self.world.levels_saved, [starter_level.level_path(ctx)] * 2)
        again = self.context(starter=True)
        starter_level.run(again)
        starter_level.save_made(again)
        self.assertEqual(len(self.world.levels_saved), 2)

    # The building's own level is saved after another send when it was open with nothing unsaved, and never otherwise.
    def test_own_level_is_saved_after_another_send_only_when_it_was_clean(self):
        first = self.context(starter=True)
        starter_level.run(first)
        own = starter_level.level_path(first)
        self.world.levels_saved.clear()
        for dirty, opened, saved in (([], own, [own]), (["/Temp/Untitled_1"], own, [own]), ([own], own, []),
                                     (["/Game/Mine"], own, []), ([], "/Game/Mine", [])):
            self.world.levels_saved.clear()
            self.world.level = opened
            self.world.dirty_maps = dirty
            again = self.context(starter=True)
            starter_level.leave(again)
            self.assertEqual(self.world.level, opened)
            starter_level.run(again)
            starter_level.save_made(again)
            self.assertEqual(self.world.levels_saved, saved, (dirty, opened))

    # A send that stops before the new level is made opens the level it left again.
    def test_left_level_comes_back(self):
        ctx = self.context(starter=True)
        starter_level.leave(ctx)
        starter_level.put_back(ctx)
        self.assertEqual(self.world.level, "/Game/Untitled")

    # A level with unsaved changes stays open, and so does one that will not be left later: the building has its level.
    def test_open_level_is_kept(self):
        ctx = self.context(starter=True)
        self.world.dirty_maps = ["/Game/Mine"]
        starter_level.leave(ctx)
        self.assertEqual(self.world.level, "/Game/Untitled")
        self.world.dirty_maps = []
        starter_level.run(ctx)
        self.world.level = "/Game/Mine"
        starter_level.leave(ctx)
        self.assertEqual(self.world.level, "/Game/Mine")

    # An engine that cannot make the level leaves the job going, with a warning.
    def test_cannot_make(self):
        ctx = self.context(starter=True)
        self.world.new_level_works = False
        starter_level.run(ctx)
        self.assertEqual(self.world.actors, [])
        self.assertEqual(lighting.run(ctx)[0], "warning")

    # The pieces are imported before the slots, and their Blueprints are made after the plan and before the
    # building's Blueprint, which comes after the starter level.
    def test_order(self):
        from plynth_unreal import steps
        from plynth_unreal.registry import STEPS, discover
        discover(steps)
        order = {entry.name: entry.order for entry in STEPS.ordered()}
        self.assertLess(order["openings"], order["slots"])
        self.assertLess(order["assembly"], order["piece_blueprints"])
        self.assertLess(order["piece_blueprints"], order["blueprint"])
        self.assertLess(order["starter_level"], order["blueprint"])
        self.assertLess(order["blueprint"], order["cleanup"])


if __name__ == "__main__":
    unittest.main()
