import copy
import json
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import test_blueprint as base  # noqa: E402
import fake_engine  # noqa: E402
import test_interior_layers as inter  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal import jobfile, ue  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal.checks import packed as packed_check  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import blueprint as step  # noqa: E402
from plynth_unreal.steps import packed_level as packed  # noqa: E402
from plynth_unreal.steps import upgrade  # noqa: E402

CONTENT = base.CONTENT
LEVEL = CONTENT + "/LV_Square_Packed"
BLUEPRINT = CONTENT + "/BPP_Square"


class FakeEngine:
    # Stands in for the editor calls of the step: makes the level and the Blueprint as plain entries.
    def __init__(self, editor, route=True):
        self.editor = editor
        self.has_route = route
        self.levels = []
        self.blueprints = []

    def route(self):
        if not self.has_route:
            raise packed.PackedUnavailable("This Unreal Engine version offers no Python route to make a Packed Level Actor, "
                                           "so the packed level was not made. The building itself was sent as always.")
        return "route"

    def make_level(self, ctx, path, items):
        self.levels.append((path, [entry["name"] for entry in items]))
        self.editor.assets[path] = "level"

    def make_blueprint(self, ctx, route, level, path):
        self.blueprints.append((route, level, path))
        made = self.editor.assets.get(path) or base.Blueprint(path.rsplit("/", 1)[-1])
        self.editor.assets[path] = made
        return made


class MathTests(unittest.TestCase):
    # A child one metre ahead of a parent turned a quarter turn stands one metre to the side.
    def test_compose_turns_the_child(self):
        parent = bp.transform((100, 0, 0), (0, 90, 0), (1, 1, 1))
        child = bp.transform((100, 0, 0), (0, 0, 0), (1, 1, 1))
        found = packed.compose(parent, child)
        self.assertAlmostEqual(found["location"][0], 100.0, places=4)
        self.assertAlmostEqual(found["location"][1], 100.0, places=4)
        self.assertAlmostEqual(found["rotation"][1], 90.0, places=4)

    def test_compose_scales_and_keeps_height(self):
        found = packed.compose(bp.transform((0, 0, 50), (0, 0, 0), (2, 2, 2)), bp.transform((10, 0, 5), (0, 30, 0), (1, 1, 1)))
        self.assertEqual([round(v, 4) for v in found["location"]], [20.0, 0.0, 60.0])
        self.assertAlmostEqual(found["rotation"][1], 30.0, places=4)
        self.assertEqual(found["scale"], [2, 2, 2])

    def test_rotation_round_trip(self):
        for rotation in ((0, 0, 0), (10, 20, 30), (-40, 170, -20), (0, -90, 0)):
            back = packed.rotation_of(packed.quaternion(rotation))
            for a, b in zip(back, rotation):
                self.assertAlmostEqual(a, b, places=4)


# Returns the assembly of the Blueprint tests without its light, which needs the light switch class.
def assembly():
    doc = base.make_assembly()
    doc["components"] = [item for item in doc["components"] if item["kind"] != "light"]
    return doc


class PackedTests(unittest.TestCase):
    # Opens the fake editor of the Blueprint tests with placed copies that have a place.
    def setUp(self):
        for patch in (mock.patch.object(base, "Actor", inter.Placed), mock.patch.object(base.Editor, "spawn", inter.spawn)):
            patch.start()
            self.addCleanup(patch.stop)
        base.StepTests.setUp(self)
        ue.actors().destroy_actor.side_effect = self.editor.actors.remove
        self.engine = FakeEngine(self.editor)
        self.tags = {}
        for patch in (mock.patch.object(packed, "ENGINE", self.engine),
                      mock.patch.object(packed.starter_level, "building_bounds", lambda ctx: None),
                      mock.patch.object(ue, "set_tag", lambda asset, tag, value: self.tags.__setitem__((id(asset), tag), value)),
                      mock.patch.object(ue, "get_tag", lambda asset, tag: self.tags.get((id(asset), tag), "")),
                      mock.patch.object(ue, "warn", lambda message: None),
                      mock.patch.object(ue, "log", lambda message: None)):
            patch.start()
            self.addCleanup(patch.stop)

    def context(self, job):
        return base.Context(job, Result("link-0a0b0c0d"))

    def blueprint(self):
        return self.editor.assets[CONTENT + "/BP_Square"]

    def job(self, on=True, openings="always", place=True):
        with open(self.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
            json.dump(assembly(), handle)
        job = copy.deepcopy(base.older(self.source))
        job["assembly_file"] = "Square_assembly.json"
        job["openings"] = openings
        job["level"]["place_actors"] = place
        if on:
            job["packed_level"] = True
        self.editor.assets[gc.class_path("door")] = base.Blueprint("BP_PlynthDoor")
        job["kit"] = {"content_path": "/Game/Plynth/Kit"}
        job["blueprint"] = {"name": "BP_Square", "route": "blueprint", "classes": {"door": None, "window": None, "light": None}}
        for path in (CONTENT + "/Meshes/SM_Square_Shell_f1", CONTENT + "/Openings/SM_Square_Leaf_o3",
                     "/Game/Plynth/Kit/Wall/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6_c2"):
            self.editor.assets.setdefault(path, "mesh " + path)
        return job

    def run_send(self, job):
        ctx = self.context(job)
        step.gather(ctx)
        if ctx.piece_specs:
            step.make_pieces(ctx)
        step.run(ctx)
        packed.run(ctx)
        return ctx

    def packed_copies(self):
        return [a for a in self.editor.actors if a.label == "Square_Packed"]

    # The pieces are the still meshes only: the shell, and one entry for each kit instance, no door, light, spline or marker.
    def test_pieces_are_still_meshes_only(self):
        ctx = self.context(self.job())
        step.gather(ctx)
        names = [entry["name"] for entry in packed.pieces(ctx)]
        self.assertEqual(names, ["Shell_f1", "Kit_Wall_0_0000", "Kit_Wall_0_0001"])
        moved = packed.pieces(ctx)[1]["transform"]
        self.assertEqual([round(v, 3) for v in moved["location"]], [100.0, -200.0, 0.0])

    def test_makes_the_level_the_blueprint_and_one_copy_beside(self):
        ctx = self.run_send(self.job())
        self.assertEqual(self.engine.levels, [(LEVEL, ["Shell_f1", "Kit_Wall_0_0000", "Kit_Wall_0_0001"])])
        self.assertEqual(self.engine.blueprints, [("route", LEVEL, BLUEPRINT)])
        self.assertEqual(ctx.result.packed, {"blueprint": BLUEPRINT, "level": LEVEL})
        self.assertEqual(ctx.result.to_json()["packed"], {"blueprint": BLUEPRINT, "level": LEVEL})
        self.assertEqual(ctx.result.asset_action(BLUEPRINT), "created")
        self.assertEqual(ctx.result.asset_action(LEVEL), "created")
        self.assertIn(BLUEPRINT, ctx.expected)
        self.assertIn(LEVEL, ctx.expected)
        copies = self.packed_copies()
        self.assertEqual(len(copies), 1)
        self.assertIn(packed.PACKED_TAG, copies[0].tags)
        self.assertNotIn("Plynth:Square", copies[0].tags)
        self.assertNotIn(copies[0], upgrade.old_actors(ctx, None))
        self.assertEqual(len([a for a in self.editor.actors if a.label == "Square"]), 1)
        self.assertEqual(packed_check.run(ctx)[0], "pass")

    def test_a_second_send_keeps_the_copy(self):
        self.run_send(self.job())
        ctx = self.run_send(self.job())
        self.assertEqual(len(self.packed_copies()), 1)
        self.assertEqual(ctx.result.packed["blueprint"], BLUEPRINT)
        self.assertEqual(len(self.engine.levels), 1)
        self.assertEqual(ctx.result.asset_action(BLUEPRINT), "unchanged")

    def test_a_changed_mesh_makes_the_level_again(self):
        self.run_send(self.job())
        ctx = self.context(self.job())
        step.gather(ctx)
        ctx.result.asset(CONTENT + "/Meshes/SM_Square_Shell_f1", "static_mesh", "updated")
        step.run(ctx)
        packed.run(ctx)
        self.assertEqual(len(self.engine.levels), 2)
        self.assertEqual(ctx.result.asset_action(BLUEPRINT), "updated")

    def test_not_asked_makes_nothing(self):
        ctx = self.run_send(self.job(on=False))
        self.assertEqual(self.engine.levels, [])
        self.assertIsNone(ctx.result.packed)
        self.assertNotIn("packed", ctx.result.to_json())
        self.assertEqual(packed_check.run(ctx)[0], "pass")

    def test_turning_it_off_takes_the_copies_out(self):
        self.run_send(self.job())
        self.assertEqual(len(self.packed_copies()), 1)
        ctx = self.run_send(self.job(on=False))
        self.assertEqual(self.packed_copies(), [])
        self.assertIn(("Square_Packed", BLUEPRINT, "removed"),
                      [(a["label"], a["asset"], a["action"]) for a in ctx.result.actors])

    def test_no_route_fails_the_step_not_the_send(self):
        self.engine.has_route = False
        ctx = self.run_send(self.job())
        self.assertIsNone(ctx.result.packed)
        self.assertEqual(self.engine.levels, [])
        self.assertTrue(any("no Python route" in note for note in ctx.result.notes))
        status, message = packed_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("no Python route", message)
        self.assertEqual(self.packed_copies(), [])
        self.assertIsNotNone(self.blueprint())

    # The real engine route: a Blueprint of the engine's class holding the still meshes as packed components, with the
    # level as its World Asset.
    def test_the_blueprint_of_the_engine_class_holds_packed_components(self):
        ctx = self.context(self.job())
        step.gather(ctx)
        step.run(ctx)
        self.editor.assets[LEVEL] = "level"
        specs = packed.packed_specs(ctx)
        self.assertEqual([item["name"] for item in specs], ["Shell_f1", "Kit_Wall_0"])
        for item in specs:
            self.assertIn(packed.PACKED_COMPONENT_TAG, item["values"]["tags"])
        self.assertNotIn(packed.PACKED_COMPONENT_TAG, ctx.components[0]["values"].get("tags", []))
        made = packed.Engine().make_blueprint(ctx, packed.Engine().route(), LEVEL, BLUEPRINT)
        self.assertIs(self.editor.assets[BLUEPRINT], made)
        names = [h.name for h in made.handles]
        self.assertIn("Shell_f1", names)
        self.assertIn("Kit_Wall_0", names)
        self.assertNotIn("Door_o3", names)

    # A second send that makes the level again, with the packed copy placed and the level there from the first send,
    # opens that level and swaps its pieces instead of asking the engine for a new level where one is.
    def test_a_second_send_fills_the_level_that_is_there(self):
        made = {}
        level_actors = []
        loaded = mock.Mock(get_outermost=lambda: "package")

        class Piece:
            def __init__(self, level):
                self.level = level

            def get_level(self):
                return self.level

            def set_actor_scale3d(self, scale):
                pass

            def set_actor_label(self, label):
                pass

            def get_editor_property(self, name):
                return mock.Mock()

        def create(kind, path, add):
            if path in made:
                return None
            made[path] = True
            return mock.Mock(get_loaded_level=lambda: loaded)

        def add(world, path, kind):
            return mock.Mock(get_loaded_level=lambda: loaded) if path in made else None

        def spawn(cls, location, rotation):
            piece = Piece(loaded)
            level_actors.append(piece)
            return piece

        self.run_send(self.job())
        self.assertEqual(len(self.packed_copies()), 1)
        utils = mock.Mock(create_new_streaming_level=mock.Mock(side_effect=create),
                          add_level_to_world=mock.Mock(side_effect=add))
        actors = mock.Mock(get_all_level_actors=lambda: list(level_actors), spawn_actor_from_class=spawn,
                           destroy_actor=level_actors.remove)
        entries = [{"name": "Shell_f1", "item": {"values": {}},
                    "transform": {"location": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1]}}]
        with mock.patch.object(unreal, "EditorLevelUtils", utils, create=True), \
                mock.patch.object(unreal, "LevelStreamingAlwaysLoaded", "always", create=True), \
                mock.patch.object(unreal, "StaticMeshActor", Piece, create=True), \
                mock.patch.object(unreal, "EditorLoadingAndSavingUtils", mock.Mock(), create=True), \
                mock.patch.object(unreal, "Vector", lambda *v: v, create=True), \
                mock.patch.object(unreal, "Rotator", lambda *v: v, create=True), \
                mock.patch.object(ue, "actors", lambda: actors), \
                mock.patch.object(ue, "exists", lambda path: path in made), \
                mock.patch.object(ue, "editor_world", lambda: "world"), \
                mock.patch.object(ue, "make_folder", lambda path: None), \
                mock.patch.object(packed.components, "write_mesh", lambda *a: None), \
                mock.patch.object(packed.components, "write_draw", lambda *a: None), \
                mock.patch.object(packed.components, "write_looks", lambda *a: None):
            engine = packed.Engine()
            engine.make_level(None, LEVEL, entries)
            first = list(level_actors)
            engine.make_level(None, LEVEL, entries + [dict(entries[0], name="Kit_Wall_0_0000")])
        self.assertEqual(utils.create_new_streaming_level.call_count, 1)
        self.assertEqual(utils.add_level_to_world.call_count, 1)
        self.assertEqual(len(level_actors), 2)
        self.assertFalse(any(piece in level_actors for piece in first))

    def test_a_missing_engine_class_is_said_plainly(self):
        with mock.patch.object(unreal, "PackedLevelActor", None, create=True):
            with self.assertRaises(packed.PackedUnavailable) as raised:
                packed.find_class()
        self.assertIn("no PackedLevelActor class", str(raised.exception))

    def test_a_missing_blueprint_fails_the_check(self):
        ctx = self.run_send(self.job())
        del self.editor.assets[BLUEPRINT]
        status, message = packed_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("BPP_Square is missing", message)

    def test_a_level_without_placing_makes_no_copy(self):
        ctx = self.run_send(self.job(place=False))
        self.assertEqual(self.packed_copies(), [])
        self.assertEqual(ctx.result.packed["level"], LEVEL)


class JobKeyTests(unittest.TestCase):
    def test_key_is_optional_and_must_be_boolean(self):
        self.assertIn("packed_level", jobfile.OPTIONAL_KEYS)
        for value, ok in ((True, True), (False, True), ("yes", False), (1, False)):
            with fake_engine.temp_folder() as folder:
                try:
                    jobfile.validate(fake_engine.job(folder, packed_level=value))
                    self.assertTrue(ok, value)
                except LinkError as error:
                    self.assertFalse(ok, value)
                    self.assertIn("packed_level", error.message)
        with fake_engine.temp_folder() as folder:
            jobfile.validate(fake_engine.job(folder))


if __name__ == "__main__":
    unittest.main()
