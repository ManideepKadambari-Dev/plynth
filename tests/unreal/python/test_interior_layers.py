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
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import ue  # noqa: E402
from plynth_unreal.checks import interior as interior_check  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import blueprint as step  # noqa: E402
from plynth_unreal.steps import data_layers, interior_blueprint as interior  # noqa: E402

CONTENT = base.CONTENT
INTERIOR = CONTENT + "/BP_Square_Interior"


class Spot:
    # A place with the numbers the engine's vector and rotator hold.
    def __init__(self, x=0.0, y=0.0, z=0.0, roll=0.0, pitch=0.0, yaw=0.0):
        self.x, self.y, self.z = x, y, z
        self.roll, self.pitch, self.yaw = roll, pitch, yaw


class Placed(base.Actor):
    # A placed copy that has a place, a size and a path name.
    count = 0

    def __init__(self, actor_class):
        super().__init__(actor_class)
        Placed.count += 1
        self.number = Placed.count
        self.location = Spot()
        self.rotation = Spot()
        self.scale = Spot(1.0, 1.0, 1.0)
        self.layers = set()

    def get_path_name(self):
        return "/Temp/Level.Level:Actor_%d" % self.number

    def get_actor_location(self):
        return self.location

    def get_actor_rotation(self):
        return self.rotation

    def get_actor_scale3d(self):
        return self.scale

    def set_actor_location(self, location, sweep, teleport):
        self.location = location

    def set_actor_rotation(self, rotation, teleport):
        self.rotation = rotation

    def set_actor_scale3d(self, scale):
        self.scale = scale

    def get_folder_path(self):
        return self.folder


class LayerAsset:
    # The data layer asset the fake engine makes: an editor data layer, as the engine's own default is.
    def __init__(self, name):
        self.name = name
        self.tags = {}
        self.props = {"data_layer_type": "DataLayerType.EDITOR"}

    def get_name(self):
        return self.name

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


class LayerInstance:
    # The level's instance of a data layer asset.
    def __init__(self, asset):
        self.asset = asset


class Params:
    # The settings a data layer instance is made with.
    def __init__(self):
        self.values = {}

    def set_editor_property(self, name, value, notify=None):
        self.values[name] = value


class LayerTool:
    # The data layer part of the fake editor.
    def __init__(self):
        self.instances = {}
        self.adds = []
        self.refuse = False

    def get_data_layer_instance(self, asset):
        return self.instances.get(asset.name)

    def create_data_layer_instance(self, params):
        asset = params.values["data_layer_asset"]
        self.instances[asset.name] = LayerInstance(asset)
        return self.instances[asset.name]

    def add_actors_to_data_layer(self, actors, instance):
        self.adds.append(len(actors))
        if self.refuse:
            return False
        for actor in actors:
            actor.layers.add(instance.asset.name)
        return True

    def get_actors_from_data_layer(self, instance):
        return [actor for actor in self.editor.actors if instance.asset.name in getattr(actor, "layers", ())]


class Partition:
    # Stands in for the library that tells whether the level is a World Partition level.
    on = True

    @staticmethod
    def get_data_layer_manager(world):
        return object() if Partition.on else None


# Returns an assembly of a building with its inside apart: an outside and an inside shell, an outside door, an inside door.
def inside_assembly():
    doc = copy.deepcopy(base.make_split_assembly())
    doc["meshes"].append({"id": "leaf_in", "role": "opening", "asset": "SM_Square_Leaf_in", "folder": "Meshes/Openings"})
    doc["meshes"].append({"id": "part_chair", "role": "part", "asset": "SM_Square_Chair", "folder": "Meshes/Parts"})
    doc["components"].append({"name": "Part_chair_0", "kind": "mesh", "mesh": "part_chair", "group": "props",
                              "tags": ["Plynth.Part", "Part.Kind:item"]})
    doc["components"].append({"name": "Door_in", "kind": "door", "opening": "o2", "leaf_mesh": "leaf_in", "hinge": [1, 2, 0],
                              "open_angle": 90, "group": "openings", "tags": ["Plynth.Door", "Plynth.Inside"],
                              "transform": {"location": [1, 2, 0]}})
    return doc


class InteriorTests(unittest.TestCase):
    # Opens the fake editor of the Blueprint tests with copies that have a place, and the data layer calls.
    def setUp(self):
        patch = mock.patch.object(base, "Actor", Placed)
        patch.start()
        self.addCleanup(patch.stop)
        patch = mock.patch.object(base.Editor, "spawn", spawn)
        patch.start()
        self.addCleanup(patch.stop)
        base.StepTests.setUp(self)
        self.tool = LayerTool()
        self.tool.editor = self.editor
        Partition.on = True
        ue.actors().destroy_actor.side_effect = self.editor.actors.remove
        original = ue.actors
        self.layer_assets = self.editor.assets

        class Tools:
            # Makes a data layer asset for the data layer class and a Blueprint for any other.
            def create_asset(inner, name, folder, cls, factory):
                made = LayerAsset(name) if cls is unreal.DataLayerAsset else base.Blueprint(name)
                self.editor.assets[folder + "/" + name] = made
                return made

        patches = [
            mock.patch.object(unreal, "DataLayerAsset", LayerAsset, create=True),
            mock.patch.object(unreal, "DataLayerType", fake_unreal.EnumStandIn("DataLayerType"), create=True),
            mock.patch.object(unreal, "DataLayerFactory", mock.Mock, create=True),
            mock.patch.object(unreal, "DataLayerCreationParameters", Params, create=True),
            mock.patch.object(unreal, "DataLayerEditorSubsystem", LayerTool, create=True),
            mock.patch.object(unreal, "UnrealEditorSubsystem", mock.Mock, create=True),
            mock.patch.object(unreal, "WorldPartitionBlueprintLibrary", Partition, create=True),
            mock.patch.object(unreal, "get_editor_subsystem",
                              lambda cls: self.tool if cls is LayerTool else mock.Mock(), create=True),
            mock.patch.object(unreal, "AssetToolsHelpers",
                              type("Helpers", (), {"get_asset_tools": staticmethod(lambda: Tools())}), create=True),
            mock.patch.object(ue, "save_folder", lambda path: None),
            mock.patch.object(ue, "warn", lambda message: None),
        ]
        for item in patches:
            item.start()
            self.addCleanup(item.stop)
        del original

    def context(self, job):
        return base.Context(job, Result("link-0a0b0c0d"))

    def job(self, assembly=None, place=True):
        with open(self.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
            json.dump(assembly or inside_assembly(), handle)
        job = copy.deepcopy(base.older(self.source))
        job["assembly_file"] = "Square_assembly.json"
        job["level"]["place_actors"] = place
        job["openings"] = "always"
        for name in ("SM_Square_f1", "SM_Square_f1_Inside", "SM_Square_Exterior", "SM_Square_Column", "SM_Square_Chair",
                     "SM_Square_Leaf_in"):
            self.editor.assets.setdefault(CONTENT + "/Meshes/" + name, "mesh " + name)
            self.editor.assets.setdefault(CONTENT + "/Openings/" + name, "mesh " + name)
        return job

    # Runs the steps of a send the way the link runs them, in the order they are registered.
    def send(self, job):
        ctx = self.context(job)
        step.gather(ctx)
        if ctx.piece_specs:
            step.make_pieces(ctx)
        step.run(ctx)
        interior.run(ctx)
        if interior.split(ctx) and job["level"]["place_actors"]:
            interior.place(ctx)
        if interior.split(ctx):
            data_layers.run(ctx)
        return ctx

    def houses(self):
        return [a for a in self.editor.actors if a.label == "Square"]

    def insides(self):
        found = self.editor.assets.get(INTERIOR)
        return [a for a in self.editor.actors if found is not None and a.get_class().blueprint is found]

    # The inside half of the shell and the inside door leave the building's Blueprint for BP_Square_Interior, which gets
    # its actor tags, a claim and the result's interior entry. The building keeps the outside.
    def test_split(self):
        ctx = self.send(self.job())
        main = [h.name for h in self.blueprint().handles]
        inner = [h.name for h in self.editor.assets[INTERIOR].handles]
        self.assertNotIn("Shell_f1_Inside", main)
        self.assertNotIn("Door_in", main)
        self.assertIn("Shell_f1", main)
        self.assertEqual(inner[2:], ["Shell_f1_Inside", "Part_chair_0", "Door_in"])
        self.assertNotIn("Part_chair_0", main)
        self.assertIn("Part_aaaaaa_0", main)
        self.assertEqual(self.editor.assets[INTERIOR].default_tags, ["Plynth", "Plynth:Square:Interior", "Plynth.Interior"])
        self.assertEqual(ctx.result.asset_action(INTERIOR), "created")
        self.assertEqual(ctx.result.interior["blueprint"], INTERIOR)
        self.assertEqual(ctx.result.to_json()["interior"], {"blueprint": INTERIOR, "data_layer": data_layers.LAYER_PATH})
        self.assertEqual(interior_check.run(ctx)[0], "pass", interior_check.run(ctx))
        self.assertEqual(base.blueprint_check.run(ctx)[0], "pass")
        again = self.send(self.job())
        self.assertEqual(again.result.asset_action(INTERIOR), "unchanged")

    def blueprint(self):
        return self.editor.assets[CONTENT + "/BP_Square"]

    # A building without an inside set apart gets no inside Blueprint and no result entry.
    def test_no_split_without_inside(self):
        doc = inside_assembly()
        doc["components"] = [c for c in doc["components"] if c["group"] != "shell_inside"]
        ctx = self.send(self.job(doc))
        self.assertNotIn(INTERIOR, self.editor.assets)
        self.assertEqual(self.insides(), [])
        self.assertIsNone(ctx.result.interior)
        self.assertNotIn("interior", ctx.result.to_json())
        self.assertEqual(interior_check.run(ctx)[0], "pass")

    # Every building copy gets one interior copy at its place, named after it, with the interior tags, not attached,
    # and a second send keeps them.
    def test_pairing(self):
        ctx = self.send(self.job())
        self.assertEqual(len(self.houses()), 1)
        found = self.insides()
        self.assertEqual([a.label for a in found], ["Square_Interior"])
        self.assertEqual(found[0].tags, ["Plynth", "Plynth:Square:Interior", "Plynth.Interior"])
        self.assertIsNone(getattr(found[0], "parent", None))
        self.assertEqual(found[0].folder, "Plynth")
        spawned = [a["action"] for a in ctx.result.actors if a["asset"] == INTERIOR]
        self.assertEqual(spawned, ["spawned"])
        again = self.send(self.job())
        self.assertEqual(len(self.insides()), 1)
        self.assertEqual([a["action"] for a in again.result.actors if a["asset"] == INTERIOR], ["kept"])

    # A second copy of the building gets its own interior copy.
    def test_second_copy(self):
        self.send(self.job())
        extra = self.editor.spawn(self.editor.actors[0].get_class(), Spot(500.0, 0.0, 0.0), Spot())
        extra.label = "Square2"
        ctx = self.send(self.job())
        self.assertEqual(sorted(a.label for a in self.insides()), ["Square2_Interior", "Square_Interior"])
        self.assertEqual(sorted(a["action"] for a in ctx.result.actors if a["asset"] == INTERIOR), ["kept", "spawned"])
        moved = [a for a in self.insides() if a.label == "Square2_Interior"][0]
        self.assertEqual(moved.location.x, 500.0)

    # A building copy the user moved, turned or scaled takes its interior copy along; the building's copy never moves.
    def test_moved_building(self):
        self.send(self.job())
        house = self.houses()[0]
        house.location = Spot(1200.0, -300.0, 50.0)
        house.rotation = Spot(yaw=90.0)
        house.scale = Spot(2.0, 2.0, 2.0)
        ctx = self.send(self.job())
        inside = self.insides()[0]
        self.assertEqual((inside.location.x, inside.location.y, inside.location.z), (1200.0, -300.0, 50.0))
        self.assertEqual(inside.rotation.yaw, 90.0)
        self.assertEqual(inside.scale.x, 2.0)
        self.assertEqual(house.location.x, 1200.0)
        self.assertEqual([a["action"] for a in ctx.result.actors if a["asset"] == INTERIOR], ["moved"])
        self.assertEqual(interior_check.run(ctx)[0], "pass")

    # An interior copy that someone moved away is brought back to its building copy by the next send, and a send with
    # nothing changed leaves both copies alone (the headless run once parked the interior copy by its tag).
    def test_interior_copy_moved_away_comes_back(self):
        self.send(self.job())
        inside = self.insides()[0]
        inside.location = Spot(0.0, 0.0, -100000.0)
        ctx = self.send(self.job())
        self.assertEqual(inside.location.z, 0.0)
        self.assertEqual([a["action"] for a in ctx.result.actors if a["asset"] == INTERIOR], ["moved"])
        quiet = self.send(self.job())
        self.assertEqual([a["action"] for a in quiet.result.actors], ["kept", "kept"])

    # A building copy the user renamed keeps its interior copy, which is found by its place and takes the new label.
    def test_renamed_building(self):
        self.send(self.job())
        self.houses()[0].label = "Town_Hall"
        self.send(self.job())
        self.assertEqual([a.label for a in self.insides()], ["Town_Hall_Interior"])

    # An interior copy whose building copy was deleted is taken out.
    def test_orphan_removed(self):
        self.send(self.job())
        extra = self.editor.spawn(self.editor.actors[0].get_class(), Spot(900.0, 0.0, 0.0), Spot())
        extra.label = "Square2"
        self.send(self.job())
        self.editor.actors.remove(extra)
        ctx = self.send(self.job())
        self.assertEqual([a.label for a in self.insides()], ["Square_Interior"])
        self.assertEqual(sorted(a["action"] for a in ctx.result.actors if a["asset"] == INTERIOR), ["kept", "removed"])

    # A send that no longer sets the inside apart takes the interior copies out, leaves the Blueprint unclaimed for the
    # cleanup and brings the inside back into the building's Blueprint.
    def test_back_to_one_blueprint(self):
        self.send(self.job())
        doc = inside_assembly()
        doc["components"] = [c for c in doc["components"] if c["group"] != "shell_inside"]
        ctx = self.send(self.job(doc))
        self.assertEqual(self.insides(), [])
        self.assertIsNone(ctx.result.asset_action(INTERIOR))
        self.assertIsNone(ctx.result.interior)
        self.assertIn("Door_in", [h.name for h in self.blueprint().handles])

    # A send that places no actors makes the Blueprint and leaves the level alone.
    def test_no_actors(self):
        ctx = self.send(self.job(place=False))
        self.assertEqual(self.editor.actors, [])
        self.assertIn(INTERIOR, self.editor.assets)
        self.assertEqual(self.tool.instances, {})
        self.assertIsNone(ctx.result.interior["data_layer"])

    # In a World Partition level the data layer asset is made once, the level gets its instance and every interior copy is
    # on it; a second send adds nothing.
    def test_data_layer(self):
        ctx = self.send(self.job())
        asset = self.editor.assets[data_layers.LAYER_PATH]
        self.assertEqual(ctx.result.asset_action(data_layers.LAYER_PATH), "created")
        self.assertIn(asset.name, self.tool.instances)
        self.assertEqual(self.tool.adds, [1])
        self.assertEqual(self.insides()[0].layers, {"DL_Plynth_Interiors"})
        self.assertEqual(ctx.result.interior["data_layer"], data_layers.LAYER_PATH)
        self.assertEqual(asset.props["data_layer_type"], "DataLayerType.RUNTIME")
        again = self.send(self.job())
        self.assertEqual(again.result.asset_action(data_layers.LAYER_PATH), "unchanged")
        self.assertEqual(self.tool.adds, [1])
        self.assertEqual(len(self.tool.instances), 1)

    # A data layer an earlier send made as an editor layer becomes a runtime one, and the check fails on an editor one.
    def test_editor_layer_becomes_runtime(self):
        self.send(self.job())
        asset = self.editor.assets[data_layers.LAYER_PATH]
        asset.props["data_layer_type"] = "DataLayerType.EDITOR"
        ctx = self.send(self.job())
        self.assertEqual(asset.props["data_layer_type"], "DataLayerType.RUNTIME")
        self.assertEqual(ctx.result.asset_action(data_layers.LAYER_PATH), "updated")
        self.assertEqual(interior_check.run(ctx)[0], "pass", interior_check.run(ctx))
        asset.props["data_layer_type"] = "DataLayerType.EDITOR"
        status, message = interior_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("not a runtime data layer", message)

    # A new interior copy joins the layer that is already there.
    def test_second_copy_joins_layer(self):
        self.send(self.job())
        extra = self.editor.spawn(self.editor.actors[0].get_class(), Spot(), Spot())
        extra.label = "Square2"
        self.send(self.job())
        self.assertEqual(self.tool.adds, [1, 1])
        self.assertTrue(all(a.layers for a in self.insides()))

    # Without World Partition the split still happens and the result's data layer is empty.
    def test_without_world_partition(self):
        Partition.on = False
        ctx = self.send(self.job())
        self.assertEqual(len(self.insides()), 1)
        self.assertIsNone(ctx.result.to_json()["interior"]["data_layer"])
        self.assertNotIn(data_layers.LAYER_PATH, self.editor.assets)
        self.assertEqual(interior_check.run(ctx)[0], "pass")

    # An engine without the data layer calls fails the send with a sentence that names what is missing.
    def test_missing_calls(self):
        with mock.patch.object(unreal, "DataLayerFactory", None, create=True):
            with self.assertRaises(LinkError) as caught:
                self.send(self.job())
        self.assertEqual(caught.exception.code, "level_failed")
        self.assertIn("DataLayerFactory", caught.exception.message)
        self.assertIn("by hand", caught.exception.message)

    # The check fails for a building copy without an interior copy and for an interior copy off the data layer.
    def test_check_finds_problems(self):
        ctx = self.send(self.job())
        extra = self.editor.spawn(self.editor.actors[0].get_class(), Spot(), Spot())
        extra.label = "Square2"
        status, message = interior_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("Square2 has no interior copy", message)
        ctx = self.send(self.job())
        self.insides()[0].layers.clear()
        status, message = interior_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("not on the data layer", message)

    # The check fails when the building's Blueprint still holds a component of the inside.
    def test_check_finds_inside_in_building(self):
        ctx = self.send(self.job())
        template = base.Template("StaticMeshComponent")
        template.props["component_tags"] = [bp.MADE_TAG]
        self.blueprint().handles.append(base.Handle("Shell_f1_Inside", template, self.blueprint().handles[1]))
        status, message = interior_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("still holds Shell_f1_Inside", message)


# Makes a placed copy of a class with the Blueprint's actor tags, at the place given.
def spawn(self, actor_class, location, rotation):
    actor = Placed(actor_class)
    actor.tags = list(actor_class.blueprint.default_tags)
    actor.location = location
    actor.rotation = rotation
    self.actors.append(actor)
    return actor


class SplitPlanTests(unittest.TestCase):
    # Only a building with a shell_inside component has an inside; its doors and anything tagged inside go with it.
    def test_split(self):
        out = bp.spec("Shell_f1", "mesh", "shell_outside", mesh="/Game/A", materials=[])
        inner = bp.spec("Shell_f1_Inside", "mesh", "shell_inside", mesh="/Game/B", materials=[])
        door = bp.spec("Door_in", "child", "openings", actor_class="/Game/X", tags=["Plynth.Inside"])
        front = bp.spec("Door_out", "child", "openings", actor_class="/Game/X", tags=["Plynth.Door"])
        main, inside = bp.split_interior([out, inner, door, front])
        self.assertEqual([i["name"] for i in main], ["Shell_f1", "Door_out"])
        self.assertEqual([i["name"] for i in inside], ["Shell_f1_Inside", "Door_in"])

    # Furniture and set dressing (a part or library asset the export did not tag Plynth.Outside) go inside; facade parts,
    # lights and a part with no kind tag stay with the building.
    def test_furniture_goes_inside(self):
        shell = bp.spec("Shell_f1_Inside", "mesh", "shell_inside", mesh="/Game/B", materials=[])
        chair = bp.spec("Part_c_0", "mesh", "props", mesh="/Game/C", materials=[], tags=["Plynth.Part", "Part.Kind:item"])
        lamp_asset = bp.spec("Lib_Lamp_0", "instanced", "props", mesh="/Game/L", materials=[], instances=[],
                             tags=["Plynth.Library", "Library.Asset:Lamp"])
        column = bp.spec("Part_col_0", "mesh", "props", mesh="/Game/K", materials=[],
                         tags=["Plynth.Part", "Part.Kind:column", "Plynth.Outside"])
        plain = bp.spec("Part_x_0", "mesh", "props", mesh="/Game/X", materials=[])
        light = bp.spec("Light_l1", "light", "props", light="point", lumens=1.0, color=[1, 1, 1], radius=1.0, shadows=True,
                        tags=["Plynth.Light"])
        main, inside = bp.split_interior([shell, chair, lamp_asset, column, plain, light])
        self.assertEqual([i["name"] for i in inside], ["Shell_f1_Inside", "Part_c_0", "Lib_Lamp_0"])
        self.assertEqual([i["name"] for i in main], ["Part_col_0", "Part_x_0", "Light_l1"])

    # Without an inside shell the furniture stays where it is.
    def test_furniture_stays_without_inside_shell(self):
        chair = bp.spec("Part_c_0", "mesh", "props", mesh="/Game/C", materials=[], tags=["Plynth.Part", "Part.Kind:item"])
        main, inside = bp.split_interior([chair])
        self.assertEqual((len(main), inside), (1, []))

    # A tag alone does not split a building whose inside was not set apart.
    def test_no_split_without_inside_shell(self):
        door = bp.spec("Door_in", "child", "openings", actor_class="/Game/X", tags=["Plynth.Inside"])
        main, inside = bp.split_interior([door])
        self.assertEqual(([i["name"] for i in main], inside), (["Door_in"], []))

    # The result file carries the interior entry only when the send made one, with a null layer outside World Partition.
    def test_result_json(self):
        result = Result("link-0a0b0c0d")
        self.assertNotIn("interior", result.to_json())
        result.interior = {"blueprint": INTERIOR, "data_layer": None}
        self.assertEqual(result.to_json()["interior"], {"blueprint": INTERIOR, "data_layer": None})

    # The layer path is the one the C++ side names.
    def test_layer_path_matches_core(self):
        header = os.path.join(HERE, "..", "..", "..", "core", "include", "plynth", "core", "UnrealLink.h")
        with open(header, encoding="utf-8") as handle:
            self.assertIn('kUnrealInteriorDataLayerPath = "%s"' % data_layers.LAYER_PATH, handle.read())


if __name__ == "__main__":
    unittest.main()
