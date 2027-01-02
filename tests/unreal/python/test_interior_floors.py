import copy
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import test_blueprint as base  # noqa: E402
import test_interior_layers as layers  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import interior_floors, live, ue  # noqa: E402
from plynth_unreal.checks import interior as interior_check  # noqa: E402
from plynth_unreal.steps import data_layers, upgrade, world  # noqa: E402
from plynth_unreal.steps import interior_blueprint as interior  # noqa: E402

CONTENT = base.CONTENT
INTERIOR = CONTENT + "/BP_Square_Interior"
FLOOR = interior_floors.FLOOR_TAG


# Returns the assembly of a building whose inside is told apart by floor: a shell and a chair on f1 and a shell on f2.
# The inside door runs through both, as a stair does.
def floors_assembly():
    doc = copy.deepcopy(layers.inside_assembly())
    for item in doc["components"]:
        if item["name"] == "Shell_f1_Inside":
            item["tags"] = [FLOOR + "f1"]
        if item["name"] == "Part_chair_0":
            item["tags"] = item["tags"] + [FLOOR + "f1"]
    doc["meshes"].append({"id": "shell_in2", "role": "shell", "asset": "SM_Square_f2_Inside", "folder": "Meshes/Shell"})
    doc["components"].append({"name": "Shell_f2_Inside", "kind": "mesh", "mesh": "shell_in2", "group": "shell_inside",
                              "tags": [FLOOR + "f2"]})
    return doc


class FloorSendTests(unittest.TestCase):
    # Opens the fake editor of the interior tests, where each Blueprint Plynth made carries the building's tag.
    def setUp(self):
        layers.InteriorTests.setUp(self)
        patch = mock.patch.object(ue, "get_tag", lambda asset, tag: (
            "Square" if tag == ue.TAG_BUILDING and not asset.get_name().endswith("_Mine") else ""))
        patch.start()
        self.addCleanup(patch.stop)

    context = layers.InteriorTests.context
    send = layers.InteriorTests.send
    blueprint = layers.InteriorTests.blueprint
    houses = layers.InteriorTests.houses

    # Returns a job of an assembly with its meshes in the project.
    def job(self, assembly=None, place=True):
        self.editor.assets.setdefault(CONTENT + "/Meshes/SM_Square_f2_Inside", "mesh SM_Square_f2_Inside")
        return layers.InteriorTests.job(self, assembly or floors_assembly(), place)

    # Returns the labels of the placed inside copies.
    def labels(self):
        return sorted(a.label for a in self.editor.actors if "_Interior" in a.label)

    def parts_of(self, path):
        return [h.name for h in self.editor.assets[path].handles][2:]

    # Each floor gets a Blueprint and a copy of its own, and what runs through the floors stays in the shared one.
    def test_one_blueprint_for_each_floor(self):
        ctx = self.send(self.job())
        self.assertEqual(self.parts_of(INTERIOR), ["Door_in"])
        self.assertEqual(self.parts_of(INTERIOR + "_f1"), ["Shell_f1_Inside", "Part_chair_0"])
        self.assertEqual(self.parts_of(INTERIOR + "_f2"), ["Shell_f2_Inside"])
        self.assertEqual(self.labels(), ["Square_Interior", "Square_Interior_f1", "Square_Interior_f2"])
        floor = [a for a in self.editor.actors if a.label == "Square_Interior_f2"][0]
        self.assertEqual(floor.tags, ["Plynth", "Plynth:Square:Interior", "Plynth.Interior", FLOOR + "f2"])
        self.assertEqual(ctx.result.to_json()["interior"], {"blueprint": INTERIOR, "data_layer": None})
        self.assertEqual(interior_check.run(ctx)[0], "pass", interior_check.run(ctx))
        self.assertEqual(sorted(item["name"] for item in ctx.interior_components),
                         ["Door_in", "Part_chair_0", "Shell_f1_Inside", "Shell_f2_Inside"])
        again = self.send(self.job())
        for part in ("", "_f1", "_f2"):
            self.assertEqual(again.result.asset_action(INTERIOR + part), "unchanged")
        self.assertEqual(len(self.labels()), 3)
        self.assertEqual(set(a["action"] for a in again.result.actors), {"kept"})

    # Every copy of the building takes its floors along.
    def test_moved_building_and_second_copy(self):
        self.send(self.job())
        self.houses()[0].location = layers.Spot(1200.0, -300.0, 50.0)
        extra = self.editor.spawn(self.houses()[0].get_class(), layers.Spot(5000.0, 0.0, 0.0), layers.Spot())
        extra.label = "Tower"
        ctx = self.send(self.job())
        places = dict((a.label, a.location.x) for a in self.editor.actors if "_Interior" in a.label)
        self.assertEqual(places, {"Square_Interior": 1200.0, "Square_Interior_f1": 1200.0, "Square_Interior_f2": 1200.0,
                                  "Tower_Interior": 5000.0, "Tower_Interior_f1": 5000.0, "Tower_Interior_f2": 5000.0})
        self.assertEqual(interior_check.run(ctx)[0], "pass", interior_check.run(ctx))

    # A floor that is gone, and every floor once the choice is off, leaves the level and its Blueprint to the cleanup.
    def test_floor_gone_and_choice_off(self):
        self.send(self.job())
        doc = floors_assembly()
        doc["components"] = [c for c in doc["components"] if c["name"] != "Shell_f2_Inside"]
        ctx = self.send(self.job(doc))
        self.assertEqual(self.labels(), ["Square_Interior", "Square_Interior_f1"])
        self.assertIsNone(ctx.result.asset_action(INTERIOR + "_f2"))
        whole = self.send(self.job(layers.inside_assembly()))
        self.assertEqual(self.labels(), ["Square_Interior"])
        self.assertIsNone(whole.result.asset_action(INTERIOR + "_f1"))
        self.assertIn("Shell_f1_Inside", self.parts_of(INTERIOR))
        self.assertEqual(whole.result.interior["data_layer"], data_layers.LAYER_PATH)

    # Copies an earlier send put on the data layer, which starts unloaded in the game, come off it.
    def test_off_the_data_layer(self):
        self.send(self.job(layers.inside_assembly()))
        shared = [a for a in self.editor.actors if a.label == "Square_Interior"][0]
        self.assertEqual(shared.layers, {"DL_Plynth_Interiors"})

        def take_off(actors, instance):
            for actor in actors:
                actor.layers.discard(instance.asset.name)
            return True
        self.tool.remove_actors_from_data_layer = take_off
        ctx = self.send(self.job())
        self.assertEqual(shared.layers, set())
        self.assertIsNone(ctx.result.interior["data_layer"])
        self.assertTrue(all(not a.layers for a in self.editor.actors))

    # An engine that does not take them off gets a note that says what to do.
    def test_data_layer_not_taken_off(self):
        self.send(self.job(layers.inside_assembly()))
        ctx = self.send(self.job())
        self.assertTrue(any("by hand" in note for note in ctx.result.notes))

    # A new floor takes the World Partition grid the user gave the other floors, and the shared part never does.
    def test_new_floor_takes_the_grid(self):
        doc = floors_assembly()
        doc["components"] = [c for c in doc["components"] if c["name"] != "Shell_f2_Inside"]
        self.send(self.job(doc))
        grids = {}

        def get(actor, name, fallback=None):
            return grids.get(actor.label, "None") if name == "runtime_grid" else fallback

        def put(actor, name, value):
            grids[actor.label] = value
            return True
        grids["Square_Interior_f1"] = "Floors"
        with mock.patch.object(ue, "try_get", get), mock.patch.object(ue, "try_set", put):
            ctx = self.context(self.job())
            ctx.interior_parts = [("", [1]), ("f1", [1]), ("f2", [1])]
            self.editor.assets[INTERIOR + "_f2"] = self.editor.assets[INTERIOR + "_f1"].__class__("BP_Square_Interior_f2")
            interior.place(ctx)
        self.assertEqual(grids, {"Square_Interior_f1": "Floors", "Square_Interior_f2": "Floors"})

    # The floors always stream with the grid, while the shared part follows the building's own setting.
    def test_floors_always_stream(self):
        ctx = self.send(self.job())
        ctx.job["world"] = {"spatially_loaded": False, "hlod_layer": None}
        ctx.touched = lambda asset, path: None
        seen = {}

        def set_world(path, loaded, layer):
            seen[path.rsplit("/", 1)[-1]] = loaded
            return False
        with mock.patch.object(world, "set_world", set_world):
            world.apply(ctx)
        self.assertEqual(seen, {"BP_Square": False, "BP_Square_Interior": False, "BP_Square_Interior_f1": True,
                                "BP_Square_Interior_f2": True})

    # The upgrade and the remove know the floors' Blueprints, and a user's Blueprint beside them is none.
    def test_made_parts(self):
        ctx = self.send(self.job())
        own = base.Blueprint("BP_Square_Interior_Mine")
        self.editor.assets[INTERIOR + "_Mine"] = own
        holder = base.Blueprint("BP_Square_Interior_f1_Openings")
        self.editor.assets[INTERIOR + "_f1_Openings"] = holder
        self.assertEqual(interior.made_parts(ctx), ["", "f1", "f2"])
        self.assertIn(INTERIOR + "_f2", upgrade.building_blueprint_paths(ctx))


class LimitTests(unittest.TestCase):
    LOOKS = {"far_glass": 60.0, "fake_interiors": False}
    REACH = {"/Game/SM_T_f1_Walls_Inside": 20.0, "/Game/SM_T_Glass": 20.0, "/Game/SM_T_Glass_2": 18.0}

    def reach(self, item):
        return self.REACH.get(item["values"].get("mesh"), 0.0) if item["kind"] == "mesh" else 0.0

    # Returns a floor of a tower: its inside walls, a chair, an inside door, its outside glass and its outside walls.
    def specs(self, glass_tag=FLOOR + "f1"):
        tag = FLOOR + "f1"
        return [bp.spec("Walls", "mesh", "shell_inside", mesh="/Game/SM_T_f1_Walls_Inside", tags=[tag]),
                bp.spec("Chairs", "instanced", "props", mesh="/Game/Chair", tags=["Plynth.Library", tag], instances=[]),
                bp.spec("Cup", "mesh", "props", mesh="/Game/Cup", tags=["Plynth.Library", tag], max_draw_cm=1500.0),
                bp.spec("Door", "child", "openings", tags=["Plynth.Inside", tag]),
                bp.spec("Stair", "mesh", "shell_inside", mesh="/Game/Stair"),
                bp.spec("Glass", "mesh", "shell_outside", mesh="/Game/SM_T_Glass_2", tags=[glass_tag] if glass_tag else []),
                bp.spec("Outside", "mesh", "shell_outside", mesh="/Game/SM_T_f1_Walls")]

    def limited(self, specs, to_edge=False, **looks):
        out, found = interior_floors.limited(specs, dict(self.LOOKS, **looks), self.reach, bp.is_inside, to_edge)
        return dict((item["name"], item["values"]) for item in out), found

    # The rooms stop only once the floor's windows are closed from every place, and nothing else gets a limit.
    def test_limit(self):
        values, found = self.limited(self.specs())
        self.assertEqual(found, {"f1": 60.0 + 18.0 + 40.0 + 5.0})
        self.assertEqual(values["Walls"]["max_draw_cm"], 12300.0)
        self.assertEqual(values["Chairs"]["max_draw_cm"], 12300.0)
        self.assertEqual(values["Cup"]["max_draw_cm"], 1500.0)
        self.assertEqual(values["Door"]["leaf_max_draw_cm"], 12300.0)
        for name in ("Stair", "Glass", "Outside"):
            self.assertNotIn("max_draw_cm", values[name])

    # An engine that measures to the near edge of a mesh gets the same place for it.
    def test_to_edge(self):
        values, _ = self.limited(self.specs(), to_edge=True)
        self.assertEqual(values["Walls"]["max_draw_cm"], 10300.0)
        self.assertEqual(values["Chairs"]["max_draw_cm"], 12300.0)

    # Glass over several floors closes later, so each floor behind it stays longer.
    def test_glass_over_several_floors(self):
        _, found = self.limited(self.specs(glass_tag=None))
        self.assertEqual(found, {"f1": 60.0 + 36.0 + 40.0 + 5.0})

    # Without far glass the windows never close, so nothing may stop; fake interiors close them at any distance.
    def test_clear_windows_have_no_limit(self):
        values, found = self.limited(self.specs(), far_glass=None)
        self.assertEqual(found, {})
        self.assertNotIn("max_draw_cm", values["Walls"])
        self.assertEqual(self.limited(self.specs(), far_glass=None, fake_interiors=True)[1], {"f1": 123.0})

    # A mesh whose size is not known gives no limit, since the floor could stop too soon.
    def test_unknown_size(self):
        specs = self.specs()
        specs[5]["values"]["mesh"] = "/Game/SM_T_Glass_9"
        self.assertEqual(self.limited(specs)[1], {})

    # A building that was not sent by floor comes back as it is.
    def test_not_by_floor(self):
        specs = [item for item in self.specs() if not interior_floors.part_of(item)]
        self.assertIs(interior_floors.limited(specs, self.LOOKS, self.reach, bp.is_inside)[0], specs)

    # The shared part comes first, and an inside that is not by floor is one part.
    def test_split(self):
        one, two = bp.spec("A", "marker", "props", tags=[FLOOR + "f2"]), bp.spec("B", "marker", "props")
        self.assertEqual(interior_floors.split([one, two]), [("", [two]), ("f2", [one])])
        self.assertEqual(interior_floors.split([two]), [("", [two])])
        self.assertEqual(interior_floors.split([]), [])


class LiveTests(unittest.TestCase):
    # A live change of a building whose rooms are Blueprints of their own says why it waits.
    def test_split_building_says_why_it_waits(self):
        class Ctx:
            content_path = CONTENT
            job = {"job_id": "link-1"}
            interior_components = [1]
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "base.json")
            with mock.patch.object(live, "base_file", lambda content: path), \
                    mock.patch.object(live, "changes_file", lambda content: path + ".changes"):
                live.remember(Ctx(), CONTENT + "/BP_Square", "abc")
                with open(path, encoding="utf-8") as handle:
                    self.assertTrue(json.load(handle)["split"])
                for _ in range(2):
                    with self.assertRaises(live.NeedsBuild) as caught:
                        live.base_of(CONTENT)
                    self.assertIn("next build and sync", str(caught.exception))


if __name__ == "__main__":
    unittest.main()
