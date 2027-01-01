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

import fake_engine  # noqa: E402
import test_blueprint as base  # noqa: E402
import test_draw_cost as draw  # noqa: E402
import test_interior_layers as layers  # noqa: E402
from plynth_unreal import assembly, class_graphs, looks  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal import components, jobfile, link_bundle, ue  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal import openings_near as near  # noqa: E402
from plynth_unreal import parameters  # noqa: E402
from plynth_unreal.checks import near_openings as near_check  # noqa: E402
from plynth_unreal.checks import openings as openings_check  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import classes, meshes, opening_holders, packed_level  # noqa: E402

CONTENT = base.CONTENT
HOLDER = CONTENT + "/BP_Square_Openings"


class Kind(type):
    # An engine component class: a template is one of it when its class name says so.
    def __instancecheck__(cls, obj):
        return getattr(obj, "class_name", None) == cls.__name__


ChildActorComponent = Kind("ChildActorComponent", (), {})
InstancedStaticMeshComponent = Kind("InstancedStaticMeshComponent", (), {})
StaticMeshComponent = Kind("StaticMeshComponent", (), {})


# Returns a door or window leaf as the assembly plans it.
def leaf(name, mesh="/Game/M/SM_Leaf", x=100.0, actor_class=None, tags=None, angle=90.0):
    return bp.spec(name, "child", "openings", transform=bp.transform((x, -200.0, 0.0), (0.0, 90.0, 0.0)),
                   tags=list(tags or ["Plynth.Door"]), actor_class=actor_class or gc.class_path("door"),
                   data=gc.opening_data(mesh, angle, name.split("_")[1], tags or []))


# Returns an assembly of a shell, two doors with one leaf mesh and a window with another.
def near_assembly():
    return {"format": "plynth-export-assembly", "version": 1, "building": "Square",
            "meshes": [{"id": "shell_f1", "role": "shell", "asset": "SM_Square_Shell_f1", "folder": "Meshes/Shell"},
                       {"id": "leaf_door", "role": "opening", "asset": "SM_Square_Leaf_Door", "folder": "Openings"},
                       {"id": "leaf_win", "role": "opening", "asset": "SM_Square_Sash", "folder": "Openings"}],
            "components": [
                {"name": "Shell_f1", "kind": "mesh", "mesh": "shell_f1", "group": "shell"},
                {"name": "Door_o1", "kind": "door", "opening": "o1", "leaf_mesh": "leaf_door", "hinge": [1, 0, 0],
                 "open_angle": 90, "group": "openings", "tags": ["Plynth.Door", "Room:r1"]},
                {"name": "Door_o2", "kind": "door", "opening": "o2", "leaf_mesh": "leaf_door", "hinge": [3, 0, 0],
                 "open_angle": 90, "group": "openings", "tags": ["Plynth.Door", "Room:r2"]},
                {"name": "Window_o3", "kind": "window", "opening": "o3", "leaf_mesh": "leaf_win", "hinge": [0, 4, 1],
                 "open_angle": 45, "group": "openings", "tags": ["Plynth.Window"]}]}


class SettingsTests(unittest.TestCase):
    # A job without the keys makes doors and windows near the player within 30 m; the keys change that.
    def test_settings(self):
        self.assertEqual(near.settings({}), ("near", 30.0))
        self.assertEqual(near.settings({"openings": "always", "openings_radius": 12}), ("always", 12.0))
        self.assertEqual(near.holder_name("BP_House"), "BP_House_Openings")

    # The job file takes near or always and a radius above 0 up to 10000 metres, and refuses anything else.
    def test_job_keys(self):
        self.assertIsNone(job_problem(openings="near"))
        self.assertIsNone(job_problem(openings="always", openings_radius=5))
        for key, value in (("openings", "sometimes"), ("openings", True), ("openings_radius", 0),
                           ("openings_radius", -3), ("openings_radius", 20000), ("openings_radius", "far"),
                           ("openings_radius", False)):
            self.assertIn(key, job_problem(**{key: value}))


# Returns the message of the bad_job error a job with the changes raises, or None when it is valid.
def job_problem(**changes):
    with fake_engine.temp_folder() as folder:
        try:
            jobfile.validate(fake_engine.job(folder, **changes))
        except LinkError as error:
            return error.message
    return None


class SplitTests(unittest.TestCase):
    # Each leaf gets a still leaf of its own, a mesh component like the real leaf with the same mesh, place, draw
    # distance and HLOD choice; the real ones move to the holder unchanged but for a tag of their name; the building
    # gets the holder and the Openings component whose lists name each door's holder, still leaf and opening.
    def test_split(self):
        shell = bp.spec("Shell", "mesh", "shell", mesh="/Game/M/SM_Shell", materials=[])
        one = leaf("Door_o1", x=300.0)
        two = leaf("Door_o2", x=-400.0)
        three = leaf("Window_o3", mesh="/Game/M/SM_Sash", x=0.0, tags=["Plynth.Window"])
        three["values"]["leaf_max_draw_cm"] = 25000.0
        three["values"]["hlod"] = False
        out, holders = near.split([shell, one, two, three], 30.0, "/Game/P/BP_X_Openings")
        named = dict((item["name"], item) for item in out)
        self.assertEqual(sorted(named), ["Openings", "OpeningsHolder", "Shell", "Static_Door_o1", "Static_Door_o2",
                                         "Static_Window_o3"])
        door = named["Static_Door_o1"]
        self.assertEqual(door["kind"], "mesh")
        self.assertEqual(door["group"], "openings")
        self.assertEqual(door["values"]["mesh"], "/Game/M/SM_Leaf")
        self.assertEqual(door["values"]["materials"], [])
        self.assertEqual(door["values"]["mobility"], "movable")
        self.assertEqual(door["values"]["tags"], [near.STATIC_TAG, "Static_Door_o1"])
        self.assertEqual(door["values"]["transform"], one["values"]["transform"])
        self.assertEqual(named["Static_Door_o2"]["values"]["transform"], two["values"]["transform"])
        self.assertNotIn("max_draw_cm", door["values"])
        sash = named["Static_Window_o3"]["values"]
        self.assertEqual((sash["max_draw_cm"], sash["hlod"]), (25000.0, False))
        self.assertEqual([item["name"] for item in holders], ["Door_o1", "Door_o2", "Window_o3"])
        self.assertEqual(holders[0]["values"]["tags"], ["Plynth.Door", "Door_o1"])
        self.assertEqual(holders[0]["values"]["data"], one["values"]["data"])
        self.assertEqual(holders[0]["values"]["transform"], one["values"]["transform"])
        self.assertEqual(named["OpeningsHolder"]["kind"], "holder")
        self.assertEqual(named["OpeningsHolder"]["values"]["tags"], [near.HOLDER_TAG])
        data = named["Openings"]["values"]["data"]
        self.assertEqual(named["Openings"]["kind"], "openings")
        self.assertEqual(data["NearDistance"], 3447.21)
        self.assertEqual(data["FarDistance"], 3947.21)
        self.assertEqual(data["Interval"], near.INTERVAL_S)
        self.assertEqual(data["HolderClass"], "/Game/P/BP_X_Openings")
        self.assertEqual(data["Holders"], ["Door_o1", "Door_o2", "Window_o3"])
        self.assertEqual(data["Leaves"], ["Static_Door_o1", "Static_Door_o2", "Static_Window_o3"])
        self.assertEqual(data["Openings"], ["o1", "o2", "o3"])
        self.assertNotIn("Indexes", data)
        self.assertIs(near.component_of(out), named["Openings"])

    # A leaf whose glass went into the building's glass mesh shows its still copy without glass, and the building's glass
    # components, its far glass twin among them, get the tag the near openings component finds them by.
    def test_still_copy_and_glass_tag(self):
        glass = bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/M/SM_Square_Glass", materials=[])
        inside = bp.spec("Shell_Glass_Inside", "mesh", "shell_inside", mesh="/Game/M/SM_Square_Glass_Inside_2",
                         materials=[])
        walls = bp.spec("Shell_f1_Walls", "mesh", "shell", mesh="/Game/M/SM_Square_f1_Walls", materials=[])
        window = leaf("Window_o3", mesh="/Game/M/SM_Sash", x=0.0, tags=["Plynth.Window"])
        out, _ = near.split([glass, inside, walls, window], 30.0, "/Game/P/BP_X_Openings",
                            still_of={"/Game/M/SM_Sash": "/Game/M/SM_Sash_Still"})
        named = dict((item["name"], item) for item in out)
        self.assertEqual(named["Static_Window_o3"]["values"]["mesh"], "/Game/M/SM_Sash_Still")
        self.assertIn(near.LEAF_GLASS_TAG, named["Shell_Glass"]["values"]["tags"])
        self.assertIn(near.LEAF_GLASS_TAG, named["Shell_Glass_Inside"]["values"]["tags"])
        self.assertNotIn(near.LEAF_GLASS_TAG, named["Shell_f1_Walls"]["values"]["tags"])
        self.assertNotIn(near.LEAF_GLASS_TAG, glass["values"]["tags"])

    # A sash of glass alone has no still copy: its still leaf is the sash itself hidden for good, without shadow,
    # distance field or HLOD, kept for its collision, while a door beside it is an ordinary still leaf.
    def test_glass_only_leaf(self):
        door = leaf("Door_o1")
        window = leaf("Window_o3", mesh="/Game/M/SM_Sash", x=0.0, tags=["Plynth.Window"])
        still_of = {"/Game/M/SM_Sash": None}
        out, holders = near.split([door, window], 30.0, "/Game/P/BP_X_Openings", still_of=still_of)
        named = dict((item["name"], item) for item in out)
        sash = named["Static_Window_o3"]["values"]
        self.assertEqual(sash["mesh"], "/Game/M/SM_Sash")
        self.assertEqual((sash["hidden"], sash["cast_shadow"], sash["distance_field"], sash["hlod"]),
                         (True, False, False, False))
        self.assertNotIn("collision", sash)
        self.assertEqual(named["Static_Door_o1"]["values"]["mesh"], "/Game/M/SM_Leaf")
        self.assertNotIn("hidden", named["Static_Door_o1"]["values"])
        self.assertEqual([near.glass_only(item, still_of) for item in holders], [False, True])
        self.assertFalse(near.glass_only(window, None))
        self.assertFalse(near.glass_only(window, {"/Game/M/SM_Sash": "/Game/M/SM_Sash_Still"}))

    # Doors that are real everywhere carry their own glass, so the glass components hide the leaves' panes for good:
    # 1 at the leaf glass index of their custom data, after what they had.
    def test_hide_for_good(self):
        glass = bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/M/SM_Square_Glass", materials=[],
                        custom_data=[0.9, 1.0, 1.0, 0.1, 0.0, 0.2])
        walls = bp.spec("Shell_f1_Walls", "mesh", "shell", mesh="/Game/M/SM_Square_f1_Walls", materials=[])
        out = near.hide_leaf_glass([glass, walls])
        data = out[0]["values"]["custom_data"]
        self.assertEqual(len(data), parameters.LEAF_GLASS_INDEX + 1)
        self.assertEqual(data[:6], [0.9, 1.0, 1.0, 0.1, 0.0, 0.2])
        self.assertEqual(data[parameters.LEAF_GLASS_INDEX], 1.0)
        self.assertEqual(set(data[6:parameters.LEAF_GLASS_INDEX]), {0.0})
        self.assertNotIn("custom_data", out[1]["values"])

    # The reach is the farthest leaf from the building's origin, so the radius counts from every door.
    def test_reach(self):
        self.assertEqual(near.reach_cm([leaf("Door_o1", x=300.0), leaf("Door_o2", x=-400.0)]), 447.21)

    # A leaf can_swap refuses, a leaf without its own mesh and anything that is not a leaf stay as they are; with
    # nothing to swap the list comes back whole.
    def test_what_stays(self):
        mine = leaf("Door_o1", actor_class="/Game/Mine/BP_Door")
        bare = leaf("Door_o2")
        del bare["values"]["data"]["LeafMesh"]
        light = gc.user_light_spec(bp.spec("Lamp", "light", "props", light="point", lumens=10.0, color=[1, 1, 1],
                                           radius=100.0, shadows=False), "/Game/Mine/BP_Lamp")
        specs = [mine, bare, light]
        out, holders = near.split(specs, 30.0, "/Game/P/H", lambda item: False)
        self.assertEqual((out, holders), (specs, []))
        out, holders = near.split(specs, 30.0, "/Game/P/H")
        self.assertEqual([item["name"] for item in holders], ["Door_o1"])
        self.assertIn(bare, out)
        self.assertIn(light, out)

    # Inside leaves keep the inside tag on their still leaf.
    def test_inside_leaves(self):
        inside = leaf("Door_o1", tags=["Plynth.Door", bp.INSIDE_TAG])
        outside = leaf("Door_o2")
        out, _ = near.split([inside, outside], 30.0, "/Game/P/H")
        statics = [item for item in out if near.STATIC_TAG in item["values"].get("tags", [])]
        self.assertEqual([item["name"] for item in statics], ["Static_Door_o1", "Static_Door_o2"])
        self.assertIn(bp.INSIDE_TAG, statics[0]["values"]["tags"])
        self.assertNotIn(bp.INSIDE_TAG, statics[1]["values"]["tags"])

    # The class step makes the near openings component only in near mode and only for a building with a leaf to swap.
    def test_class_wanted(self):
        class Ctx:
            pass
        ctx = Ctx()
        ctx.components = [leaf("Door_o1")]
        ctx.job = {}
        self.assertEqual(classes.wanted(ctx), {"door", "openings"})
        ctx.job = {"openings": "always"}
        self.assertEqual(classes.wanted(ctx), {"door"})
        ctx.job = {}
        del ctx.components[0]["values"]["data"]["LeafMesh"]
        self.assertEqual(classes.wanted(ctx), {"door"})
        self.assertTrue(gc.uses_classes([bp.spec("Openings", "openings", "openings", data={})]))
        self.assertEqual(gc.class_path("openings"), "/Game/Plynth/Classes/BPC_PlynthNearOpenings")


class WriteTests(unittest.TestCase):
    # The Openings component takes its numbers, names and the holder class, and fails plainly when
    # the holder class cannot be loaded.
    def test_write_openings(self):
        template = base.Template("BPC_PlynthOpenings")
        loader = mock.Mock()
        loader.load_blueprint_class.side_effect = lambda path: "class " + path if path == "/Game/H" else None
        with mock.patch.object(unreal, "EditorAssetLibrary", loader, create=True):
            components.write_openings(template, {"NearDistance": 3400, "Holders": ["Door_o1"],
                                                 "HolderClass": "/Game/H"})
            self.assertEqual(template.props["NearDistance"], 3400.0)
            self.assertEqual(template.props["Holders"], ["Door_o1"])
            self.assertEqual(template.props["HolderClass"], "class /Game/H")
            with self.assertRaises(LinkError):
                components.write_openings(template, {"HolderClass": "/Game/Gone"})

    # Every mesh component keeps its shadow cached until it moves, and a small glowing piece is an emissive light
    # source when the plan says so.
    def test_write_draw(self):
        template = base.Template("StaticMeshComponent")
        with mock.patch.object(unreal, "ShadowCacheInvalidationBehavior",
                               fake_unreal.EnumStandIn("ShadowCacheInvalidationBehavior"), create=True), \
                mock.patch.object(unreal, "ComponentMobility", fake_unreal.EnumStandIn("ComponentMobility"),
                                  create=True):
            components.write_draw(template, {"emissive_light_source": True})
            self.assertEqual(template.props["shadow_cache_invalidation_behavior"],
                             "ShadowCacheInvalidationBehavior.RIGID")
            self.assertTrue(template.props["emissive_light_source"])
            plain = base.Template("StaticMeshComponent")
            components.write_draw(plain, {})
            self.assertNotIn("emissive_light_source", plain.props)


# Gives a test of the fake editor what the near openings need: components of Blueprint classes, the calls of the near
# openings class and the engine component classes a check tells apart.
def open_near(test):
    # Adds a component of an engine class or of a Blueprint class.
    def add(params):
        values = params.values
        made = values["new_class"]
        name = getattr(made, "__name__", None) or made.blueprint.name
        handle = base.Handle("New", base.Template(name), values["parent_handle"])
        values["blueprint_context"].handles.append(handle)
        return handle, ""
    unreal.get_engine_subsystem(None).add_new_subobject.side_effect = add
    info = mock.Mock()
    info.get_editor_property.side_effect = lambda name: "Check"
    functions = []
    for name in ("OpeningActor", "FindParts", "UpdateRooms", "SetRoomLights", "SetBuildingLights"):
        other = mock.Mock()
        other.get_editor_property.side_effect = lambda _, found=name: found
        functions.append(other)
    unreal.BlueprintEditorLibrary.list_functions.return_value = functions
    unreal.BlueprintEditorLibrary.list_events.return_value = [info]
    patches = [mock.patch.object(unreal, "ChildActorComponent", ChildActorComponent, create=True),
               mock.patch.object(unreal, "InstancedStaticMeshComponent", InstancedStaticMeshComponent, create=True),
               mock.patch.object(unreal, "StaticMeshComponent", StaticMeshComponent, create=True),
               mock.patch.object(ue, "warn", lambda message: None)]
    for patch in patches:
        patch.start()
        test.addCleanup(patch.stop)


# Writes the near assembly into a test's source folder and returns a job of it with the changes given.
def near_job(test, doc=None, **changes):
    with open(test.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
        json.dump(doc or near_assembly(), handle)
    job = copy.deepcopy(base.older(test.source))
    job["assembly_file"] = "Square_assembly.json"
    job.update(changes)
    return job


# Opens the fake editor of the Blueprint tests for a test, with Plynth's classes, the leaf meshes and the engine
# component classes the near openings use.
def open_square(test):
    base.StepTests.setUp(test)
    test.editor.assets[gc.class_path("door")] = base.Blueprint("BP_PlynthDoor")
    test.editor.assets[gc.class_path("window")] = base.Blueprint("BP_PlynthWindow")
    test.editor.assets[gc.class_path("openings")] = base.Blueprint("BPC_PlynthOpenings")
    for name in ("Meshes/SM_Square_Shell_f1", "Openings/SM_Square_Leaf_Door", "Openings/SM_Square_Sash"):
        test.editor.assets[CONTENT + "/" + name] = "mesh " + name
    open_near(test)


class NearStepTests(unittest.TestCase):
    setUp = open_square
    context = base.StepTests.context
    send = base.StepTests.send
    blueprint = base.StepTests.blueprint

    # Writes the assembly and returns a job of it with the changes given.
    def job(self, doc=None, **changes):
        return near_job(self, doc, **changes)

    # Says every building glass mesh of the test carries the leaf marks, as one a 0.6.0 export made does.
    def marked(self):
        patch = mock.patch.object(opening_holders, "has_leaf_marks", lambda path: True)
        patch.start()
        self.addCleanup(patch.stop)

    # A glass mesh an older export made has no leaf marks, so it is neither tagged nor given the leaf glass switch:
    # its second UV map is its lightmap map, which would fade its glass near the doors.
    def test_glass_without_leaf_marks_is_left_alone(self):
        doc = near_assembly()
        doc["meshes"].append({"id": "glass", "role": "shell", "asset": "SM_Square_Glass", "folder": "Meshes/Shell"})
        doc["components"].append({"name": "Shell_Glass", "kind": "mesh", "mesh": "glass", "group": "shell"})
        self.editor.assets[CONTENT + "/Meshes/SM_Square_Glass"] = "mesh glass"
        ctx = self.send(self.context(job=self.job(doc)))
        self.assertIn("Openings", self.parts())
        glass = [item for item in ctx.components if item["name"] == "Shell_Glass"][0]["values"]
        self.assertNotIn(near.LEAF_GLASS_TAG, glass["tags"])
        always = self.send(self.context(job=self.job(doc, openings="always")))
        glass = [item for item in always.components if item["name"] == "Shell_Glass"][0]["values"]
        self.assertNotIn("custom_data", glass)

    # The meshes step tags a building glass mesh with whether the bundle of the send marks the panes in it, whatever the
    # Plynth version says: a mesh with one UV map read as marked would fade by its own texture coordinates.
    def test_glass_mesh_marked_by_its_streams(self):
        tags = {}
        run = link_bundle.Run()
        ctx = type("Ctx", (), {"job": {"plynth_version": "0.7.0"}, "link_run": run,
                               "touched": lambda self, asset, path: None})()
        with mock.patch.object(ue, "set_tag", lambda asset, tag, value: tags.__setitem__(tag, value)), \
                mock.patch.object(ue, "get_tag", lambda asset, tag: tags.get(tag, "")):
            meshes.mark_leaf_glass(ctx, object(), CONTENT + "/Meshes/SM_Square_Glass")
            self.assertEqual(tags[near.LEAF_MARKS_TAG], "0")
            run.pane_marks.add("SM_Square_Glass")
            meshes.mark_leaf_glass(ctx, object(), CONTENT + "/Meshes/SM_Square_Glass")
            self.assertEqual(tags[near.LEAF_MARKS_TAG], "1")
            tags.clear()
            meshes.mark_leaf_glass(ctx, object(), CONTENT + "/Meshes/SM_Square_f1")
            self.assertEqual(tags, {})

    def parts(self, path=CONTENT + "/BP_Square"):
        return dict((h.name, h.template) for h in self.editor.assets[path].handles)

    # A first send shows each leaf as a still mesh component of the building, holds the real doors in
    # BP_Square_Openings and gives the building the holder and the Openings component; the checks pass and a second
    # send changes nothing.
    def test_first_send(self):
        ctx = self.send(self.context(job=self.job()))
        parts = self.parts()
        self.assertNotIn("Door_o1", parts)
        self.assertEqual(parts["Static_Door_o1"].class_name, "StaticMeshComponent")
        self.assertEqual(parts["Static_Door_o1"].props["static_mesh"], "mesh Openings/SM_Square_Leaf_Door")
        self.assertEqual(parts["Static_Door_o2"].props["static_mesh"], "mesh Openings/SM_Square_Leaf_Door")
        self.assertEqual(parts["Static_Door_o1"].props["override_materials"], [])
        self.assertEqual(parts["Static_Window_o3"].props["static_mesh"], "mesh Openings/SM_Square_Sash")
        self.assertEqual(parts["OpeningsHolder"].class_name, "ChildActorComponent")
        self.assertNotIn("child_actor_class", parts["OpeningsHolder"].props)
        switch = parts["Openings"]
        self.assertEqual(switch.class_name, "BPC_PlynthOpenings")
        self.assertEqual(switch.props["Holders"], ["Door_o1", "Door_o2", "Window_o3"])
        self.assertEqual(switch.props["Leaves"], ["Static_Door_o1", "Static_Door_o2", "Static_Window_o3"])
        self.assertIs(switch.props["HolderClass"].blueprint, self.editor.assets[HOLDER])
        held = self.parts(HOLDER)
        self.assertEqual(held["Door_o1"].class_name, "ChildActorComponent")
        self.assertIs(held["Door_o1"].props["child_actor_class"].blueprint, self.editor.assets[gc.class_path("door")])
        self.assertEqual(str(held["Door_o1"].props["child_actor_template"].props["Opening"]), "o1")
        self.assertIn("Door_o1", held["Door_o1"].props["component_tags"])
        self.assertEqual(ctx.result.asset_action(HOLDER), "created")
        self.assertEqual(near_check.run(ctx)[0], "pass", near_check.run(ctx))
        self.assertEqual(base.blueprint_check.run(ctx)[0], "pass", base.blueprint_check.run(ctx))
        self.assertIn("3 doors and windows", near_check.run(ctx)[1])
        self.assertTrue(any("become real actors within 30 m" in note for note in ctx.result.notes))
        count = len(self.compiled)
        again = self.send(self.context(job=self.job()))
        self.assertEqual(len(self.compiled), count)
        self.assertEqual(again.result.asset_action(HOLDER), "unchanged")

    # For a casement window, a sliding door in a turned wall and a fixed window, each still leaf stands exactly where
    # the real leaf would: at its child actor's place, since the leaf sits at its door's origin. The fixed window has
    # no leaf, so it gets neither. In the editor each opening draws once: the building holds no door or window actor,
    # only one component shows each leaf mesh, and with openings always no still leaf is left.
    def test_still_leaf_at_the_leaf(self):
        doc = near_assembly()
        doc["meshes"].append({"id": "leaf_slide", "role": "opening", "asset": "SM_Square_Slide", "folder": "Openings"})
        doc["components"] = [doc["components"][0], doc["components"][3], {
            "name": "Door_o4", "kind": "door", "opening": "o4", "leaf_mesh": "leaf_slide", "hinge": [2.5, 3.2, 0],
            "open_angle": 0, "group": "openings", "tags": ["Plynth.Door"],
            "transform": {"location": [2.5, 3.2, 0], "rotation_z_degrees": 90}}, {
            "name": "Window_o5", "kind": "window", "opening": "o5", "group": "openings", "tags": ["Plynth.Window"],
            "transform": {"location": [4, 0, 1]}}]
        self.editor.assets[CONTENT + "/Openings/SM_Square_Slide"] = "mesh Openings/SM_Square_Slide"
        self.send(self.context(job=self.job(doc)))
        parts = self.parts()
        held = self.parts(HOLDER)
        self.assertEqual(sorted(held), ["DefaultSceneRoot", "Door_o4", "Root", "Window_o3"])
        for name in ("Window_o3", "Door_o4"):
            real, still = held[name].props, parts["Static_" + name].props
            for key in ("relative_location", "relative_rotation", "relative_scale3d"):
                self.assertEqual(vars(still[key]), vars(real[key]), "%s %s" % (name, key))
            mesh = "SM_Square_Sash" if name == "Window_o3" else "SM_Square_Slide"
            self.assertEqual(still["static_mesh"], "mesh Openings/" + mesh)
        self.assertNotIn("Window_o5", parts)
        self.assertNotIn("Static_Window_o5", parts)
        self.assertEqual([n for n, t in parts.items() if t.class_name == "ChildActorComponent"], ["OpeningsHolder"])
        shown = [t.props.get("static_mesh") for t in parts.values() if "static_mesh" in t.props]
        self.assertEqual(len(shown), len(set(shown)))
        self.send(self.context(job=self.job(doc, openings="always")))
        self.assertFalse([n for n in self.parts() if n.startswith(near.STATIC_PREFIX)])

    # The check fails when a still leaf shows no mesh or the holder Blueprint is gone.
    def test_check_finds_breaks(self):
        ctx = self.send(self.context(job=self.job()))
        self.parts()["Static_Door_o2"].props["static_mesh"] = None
        result = near_check.run(ctx)
        self.assertEqual(result[0], "fail")
        self.assertIn("Static_Door_o2 shows no mesh", result[1])
        ctx = self.send(self.context(job=self.job()))
        del self.editor.assets[HOLDER]
        self.assertIn("BP_Square_Openings is missing", near_check.run(ctx)[1])

    # The still leaf of a sash of glass alone shows the sash's mesh hidden for good with its collision, so a shut window
    # far from the player still blocks, and is left out of the packed level; the check fails when it would draw or has
    # no collision.
    def test_glass_only_still_leaf_collides_unseen(self):
        ctx = self.context(job=self.job())
        sash = CONTENT + "/Openings/SM_Square_Sash"
        ctx.still_meshes = {sash: None}
        self.send(ctx)
        template = self.parts()["Static_Window_o3"]
        self.assertEqual(template.props["static_mesh"], "mesh Openings/SM_Square_Sash")
        self.assertIs(template.props["hidden_in_game"], True)
        self.assertIs(template.props["visible"], False)
        self.assertIs(template.props["cast_shadow"], False)
        self.assertNotIn("hidden_in_game", self.parts()["Static_Door_o1"].props)
        self.assertEqual(near_check.run(ctx)[0], "pass", near_check.run(ctx))
        self.assertNotIn("Static_Window_o3", [entry["name"] for entry in packed_level.pieces(ctx)])
        template.props["visible"] = True
        self.assertIn("Static_Window_o3 is drawn although its leaf is glass alone", near_check.run(ctx)[1])
        template.props["visible"] = False
        with mock.patch.object(ue, "enum_value", return_value="off"), \
                mock.patch.object(components, "collision_of", return_value="off"):
            self.assertIn("Static_Window_o3 has no collision", near_check.run(ctx)[1])

    # The radius of the job moves the distances; openings always puts the real doors back in the building and takes the
    # still ones, the holder and the Openings component away.
    def test_radius_and_always(self):
        self.send(self.context(job=self.job(openings_radius=12)))
        self.assertEqual(self.parts()["Openings"].props["NearDistance"], round(1200 + 412.31, 2))
        ctx = self.send(self.context(job=self.job(openings="always")))
        parts = self.parts()
        for name in ("Static_Door_o1", "Static_Window_o3", "OpeningsHolder", "Openings"):
            self.assertNotIn(name, parts)
        self.assertEqual(parts["Door_o1"].class_name, "ChildActorComponent")
        self.assertEqual(near_check.run(ctx)[0], "pass")
        self.assertIn("always", near_check.run(ctx)[1])
        self.assertEqual(openings_check.run(ctx)[0], "pass")

    # A user's door class whose leaf is tagged PlynthLeaf is swapped like Plynth's; one without the tag stays a real
    # actor in the building, with a note.
    def test_user_classes(self):
        tagged = base.Blueprint("BP_MyDoor")
        mesh = base.Template("StaticMeshComponent")
        mesh.props["component_tags"] = [gc.LEAF_TAG]
        tagged.handles.append(base.Handle("Panel", mesh, tagged.handles[0]))
        self.editor.assets["/Game/Mine/BP_MyDoor"] = tagged
        job = self.job()
        job["blueprint"] = {"name": "BP_Square", "route": "blueprint",
                            "classes": {"door": "/Game/Mine/BP_MyDoor", "window": None, "light": None}}
        self.send(self.context(job=job))
        self.assertIs(self.parts(HOLDER)["Door_o1"].props["child_actor_class"].blueprint, tagged)
        mesh.props["component_tags"] = []
        ctx = self.send(self.context(job=job))
        parts = self.parts()
        self.assertEqual(parts["Door_o1"].class_name, "ChildActorComponent")
        self.assertEqual(parts["Openings"].props["Holders"], ["Window_o3"])
        self.assertTrue(any("Door_o1 stays a real actor" in note for note in ctx.result.notes))

    # The outside only Blueprint has no building glass mesh, so its still leaves show the leaves' own meshes with their
    # glass, also for a sash of glass alone, while the full building shows the still copies without glass; both pass.
    def test_exterior_still_leaves_keep_their_glass(self):
        doc = near_assembly()
        doc["meshes"].append({"id": "exterior", "role": "exterior", "asset": "SM_Square_Exterior", "folder": "Meshes"})
        doc["components"].append({"name": "Shell_Exterior", "kind": "mesh", "mesh": "exterior", "group": "exterior"})
        self.editor.assets[CONTENT + "/Meshes/SM_Square_Exterior"] = "mesh exterior"
        still = CONTENT + "/Openings/SM_Square_Leaf_Door_Still"
        self.editor.assets[still] = "mesh still door"
        ctx = self.context(job=self.job(doc))
        ctx.still_meshes = {CONTENT + "/Openings/SM_Square_Leaf_Door": still, CONTENT + "/Openings/SM_Square_Sash": None}
        self.send(ctx)
        full = self.parts()
        self.assertEqual(full["Static_Door_o1"].props["static_mesh"], "mesh still door")
        self.assertIs(full["Static_Window_o3"].props["visible"], False)
        outside = self.parts(CONTENT + "/BP_Square_Exterior")
        self.assertEqual(outside["Static_Door_o1"].props["static_mesh"], "mesh Openings/SM_Square_Leaf_Door")
        self.assertEqual(outside["Static_Window_o3"].props["static_mesh"], "mesh Openings/SM_Square_Sash")
        self.assertNotIn("visible", outside["Static_Window_o3"].props)
        self.assertEqual(near_check.run(ctx)[0], "pass", near_check.run(ctx))

    # A user's door class without the PlynthLeaf tag whose panes the export put in the building's glass mesh would show
    # its panes twice beside swapped leaves, so every door and window stays a real actor and the glass hides every
    # leaf pane for good, with a note.
    def test_kept_leaf_with_panes_in_the_glass(self):
        self.editor.assets["/Game/Mine/BP_MyDoor"] = base.Blueprint("BP_MyDoor")
        doc = near_assembly()
        doc["meshes"].append({"id": "glass", "role": "shell", "asset": "SM_Square_Glass", "folder": "Meshes/Shell"})
        doc["components"].append({"name": "Shell_Glass", "kind": "mesh", "mesh": "glass", "group": "shell"})
        self.editor.assets[CONTENT + "/Meshes/SM_Square_Glass"] = "mesh glass"
        self.marked()
        job = self.job(doc)
        job["blueprint"] = {"name": "BP_Square", "route": "blueprint",
                            "classes": {"door": "/Game/Mine/BP_MyDoor", "window": None, "light": None}}
        ctx = self.context(job=job)
        ctx.still_meshes = {CONTENT + "/Openings/SM_Square_Leaf_Door": None, CONTENT + "/Openings/SM_Square_Sash": None}
        self.send(ctx)
        parts = self.parts()
        for name in ("Door_o1", "Door_o2", "Window_o3"):
            self.assertEqual(parts[name].class_name, "ChildActorComponent")
        self.assertNotIn("Openings", parts)
        self.assertEqual(ctx.components[[c["name"] for c in ctx.components].index("Shell_Glass")]["values"]["custom_data"][
            near.LEAF_GLASS_INDEX], 1.0)
        self.assertTrue(any("every door and window of BP_Square stays a real actor" in note for note in ctx.result.notes))
        self.assertEqual(near_check.run(ctx)[0], "pass", near_check.run(ctx))

    # A send without the openings leaves the doors as they are and makes no holder.
    def test_shell_send(self):
        self.send(self.context(job=self.job(send="shell")))
        self.assertNotIn(HOLDER, self.editor.assets)

    # A first send of the shell alone needs no leaf mesh: none is in the project yet, and the Blueprint gets the shell
    # without any door, still leaf or Openings component; the near openings check says the doors were left alone.
    def test_first_shell_send_without_leaf_meshes(self):
        for name in ("Openings/SM_Square_Leaf_Door", "Openings/SM_Square_Sash"):
            del self.editor.assets[CONTENT + "/" + name]
        ctx = self.send(self.context(job=self.job(send="shell")))
        parts = self.parts()
        self.assertIn("Shell_f1", parts)
        for name in ("Door_o1", "Static_Door_o1", "Openings", "OpeningsHolder"):
            self.assertNotIn(name, parts)
        self.assertEqual(near_check.run(ctx)[0], "pass")
        self.assertEqual(base.blueprint_check.run(ctx)[0], "pass", base.blueprint_check.run(ctx))

    # A shell send after a full send keeps every still leaf, the holder and the Openings component, never puts the real
    # doors back into the building, and keeps the glass tagged for the near openings.
    def test_shell_send_after_full_send(self):
        doc = near_assembly()
        doc["meshes"].append({"id": "glass", "role": "shell", "asset": "SM_Square_Glass", "folder": "Meshes/Shell"})
        doc["components"].append({"name": "Shell_Glass", "kind": "mesh", "mesh": "glass", "group": "shell"})
        self.editor.assets[CONTENT + "/Meshes/SM_Square_Glass"] = "mesh glass"
        self.marked()
        self.send(self.context(job=self.job(doc)))
        before = dict((name, list(template.props.get("component_tags") or [])) for name, template in self.parts().items())
        ctx = self.send(self.context(job=self.job(doc, send="shell")))
        parts = self.parts()
        for name in ("Static_Door_o1", "Static_Window_o3", "Openings", "OpeningsHolder"):
            self.assertIn(name, parts)
        self.assertNotIn("Door_o1", parts)
        self.assertIn(near.LEAF_GLASS_TAG, [str(tag) for tag in parts["Shell_Glass"].props["component_tags"]])
        self.assertEqual(ctx.blueprint_plan["add"], [])
        self.assertEqual(ctx.blueprint_plan["change"], [])
        self.assertEqual(ctx.blueprint_plan["remove"], [])
        self.assertEqual(before["Shell_Glass"], list(parts["Shell_Glass"].props["component_tags"]))


class NearInteriorTests(unittest.TestCase):
    # Opens the fake editor of the interior tests in near mode, with Plynth's classes there.
    def setUp(self):
        layers.InteriorTests.setUp(self)
        open_near(self)
        self.editor.assets[gc.class_path("door")] = base.Blueprint("BP_PlynthDoor")
        self.editor.assets[gc.class_path("openings")] = base.Blueprint("BPC_PlynthOpenings")

    context = layers.InteriorTests.context
    send = layers.InteriorTests.send

    def job(self):
        job = layers.InteriorTests.job(self)
        del job["openings"]
        return job

    # A door in an inside wall is a still leaf of the interior Blueprint, whose own holder Blueprint holds the real
    # door; the building's Blueprint has no doors to swap, and the interior and near checks pass.
    def test_inside_door(self):
        ctx = self.send(self.job())
        inner = dict((h.name, h.template) for h in self.editor.assets[layers.INTERIOR].handles)
        main = [h.name for h in self.editor.assets[CONTENT + "/BP_Square"].handles]
        self.assertNotIn("Door_in", inner)
        self.assertEqual(inner["Static_Door_in"].class_name, "StaticMeshComponent")
        self.assertIn(bp.INSIDE_TAG, inner["Static_Door_in"].props["component_tags"])
        self.assertEqual(inner["Openings"].props["Holders"], ["Door_in"])
        self.assertNotIn("Openings", main)
        held = [h.name for h in self.editor.assets[layers.INTERIOR + "_Openings"].handles]
        self.assertIn("Door_in", held)
        self.assertNotIn(CONTENT + "/BP_Square_Openings", self.editor.assets)
        self.assertEqual(layers.interior_check.run(ctx)[0], "pass", layers.interior_check.run(ctx))
        self.assertEqual(near_check.run(ctx)[0], "pass", near_check.run(ctx))


class DrawExtrasTests(draw.Case):
    # Returns a context whose materials file has a paint, a glass and a glowing bulb.
    def context(self, **changes):
        doc = fake_engine.document([fake_engine.material("Paint"), fake_engine.material("Glass", blend="translucent"),
                                    fake_engine.material("Bulb", settings={"emissive": {"colour": [1, 1, 1],
                                                                                        "strength": 5.0}})],
                                   [("Wall", "Paint"), ("Glass", "Glass"), ("Bulb", "Bulb")])
        ctx = fake_engine.context("x", doc, **changes)
        ctx.static_mobility = False
        return ctx

    # A small glowing piece such as a bulb lights its room as an emissive light source in Lumen; a big glowing sign
    # and a piece that does not glow do not.
    def test_emissive_light_source(self):
        self.mesh("/Game/M/SM_Bulb", slots=("Bulb",), size=(10.0, 10.0, 15.0))
        self.mesh("/Game/M/SM_Sign", slots=("Bulb",), size=(300.0, 10.0, 80.0))
        self.mesh("/Game/M/SM_Knob", slots=("Wall",), size=(5.0, 5.0, 5.0))
        bulb = bp.spec("Bulb", "mesh", "props", mesh="/Game/M/SM_Bulb", materials=[])
        named = bp.spec("Lamp", "mesh", "props", mesh="/Game/M/SM_Knob", materials=["Bulb"])
        sign = bp.spec("Sign", "mesh", "shell", mesh="/Game/M/SM_Sign", materials=[])
        knob = bp.spec("Knob", "mesh", "props", mesh="/Game/M/SM_Knob", materials=[])
        assembly.add_draw_settings(self.context(), [bulb, named, sign, knob])
        self.assertTrue(bulb["values"]["emissive_light_source"])
        self.assertTrue(named["values"]["emissive_light_source"])
        self.assertNotIn("emissive_light_source", sign["values"])
        self.assertNotIn("emissive_light_source", knob["values"])

    # With an HLOD layer but no far version, the inside of the building and the props stay out of the HLOD mesh and
    # the outside shell goes in; with a far version only it goes in, as before.
    def test_hlod_without_far_version(self):
        self.mesh("/Game/M/SM_Wall", size=(500.0, 20.0, 300.0))
        wall = bp.spec("Shell", "mesh", "shell", mesh="/Game/M/SM_Wall", materials=[])
        inner = bp.spec("Shell_Inside", "mesh", "shell_inside", mesh="/Game/M/SM_Wall", materials=[])
        chair = bp.spec("Chair", "mesh", "props", mesh="/Game/M/SM_Wall", materials=[],
                        tags=[bp.PART_TAG, "Part.Kind:item"])
        ctx = self.context(world={"spatially_loaded": True, "hlod_layer": "/Game/H"})
        assembly.add_draw_distances(ctx, [wall, inner, chair])
        self.assertNotIn("hlod", wall["values"])
        self.assertFalse(inner["values"]["hlod"])
        self.assertFalse(chair["values"]["hlod"])
        plain = bp.spec("Shell", "mesh", "shell", mesh="/Game/M/SM_Wall", materials=[])
        inside = bp.spec("Shell_Inside", "mesh", "shell_inside", mesh="/Game/M/SM_Wall", materials=[])
        assembly.add_draw_distances(self.context(), [plain, inside])
        self.assertNotIn("hlod", inside["values"])

    # Glass with a far opaque twin stays out of the HLOD mesh, which takes the twin.
    def test_glass_out_of_hlod(self):
        pane = bp.spec("Pane", "mesh", "shell", mesh="/Game/M/SM_Pane", materials=["Glass"])
        found = {"custom_data": None, "far_glass": 60.0, "fake_interiors": False, "copies": []}
        out, _ = looks.apply([pane], found, lambda item: [], lambda key: key == "Glass", lambda key: False)
        named = dict((item["name"], item) for item in out)
        self.assertFalse(named["Pane"]["values"]["hlod"])
        self.assertNotIn("hlod", named["Pane_Far"]["values"])
        self.assertEqual(named["Pane"]["values"]["max_distance"], 6000.0)


class Pin:
    # A pin of the recording graph: every link and value is taken.
    def __init__(self, node):
        self.node = node

    def is_valid(self):
        return True

    def try_create_connection(self, other):
        return True

    def set_pin_value(self, value):
        return True

    def get_owning_node(self):
        return self.node


class Node:
    # A node of the recording graph: it has every pin asked for.
    def __getattr__(self, name):
        if name.startswith("find_"):
            return lambda *args: Pin(self)
        raise AttributeError(name)

    def list_all_pins(self):
        return []


class Graph:
    # A graph editor that records the calls, the variables read with their class and the macros it is given.
    def __init__(self, record):
        self.record = record

    def add_call_function_node(self, path):
        self.record["calls"].add(path)
        return Node()

    def add_get_member_variable_node(self, name, class_path=""):
        self.record["reads"].add((name, class_path))
        return Node()

    def add_macro_node(self, path):
        self.record["macros"].add(path)
        return Node()

    def create_node_from_name(self, menu, where, pins):
        self.record["menus"].add(menu)
        return Node()

    def find_graph_entry_pin(self):
        return Pin(Node())

    def __getattr__(self, name):
        if name.startswith("add_"):
            return lambda *args: Node()
        raise AttributeError(name)


# The engine calls the near openings class uses, each checked against the Unreal 5.8 headers: a function with a
# UFUNCTION of that name on that class. The 5.9 headers still need the same check.
CALLS_IN_58 = {"/Script/Engine.ActorComponent.GetOwner", "/Script/Engine.Actor.GetComponentsByTag",
               "/Script/Engine.Actor.GetDistanceTo", "/Script/Engine.KismetSystemLibrary.IsValid",
               "/Script/Engine.KismetSystemLibrary.K2_SetTimer",
               "/Script/Engine.ChildActorComponent.SetChildActorClass",
               "/Script/Engine.SceneComponent.K2_SetWorldTransform",
               "/Script/Engine.SceneComponent.K2_GetComponentToWorld",
               "/Script/Engine.SceneComponent.SetVisibility",
               "/Script/Engine.PrimitiveComponent.SetCollisionEnabled",
               # 0.6.0, checked against the Unreal 5.9 headers: the leaf panes and the open leaf test.
               "/Script/Engine.PrimitiveComponent.SetCustomPrimitiveDataFloat",
               "/Script/Engine.SceneComponent.K2_GetComponentRotation",
               "/Script/Engine.KismetMathLibrary.NotEqual_RotatorRotator",
               # 0.6.0, checked against the Unreal 5.9 headers: every player's pawn and the sliding leaf test.
               "/Script/Engine.GameplayStatics.GetGameState", "/Script/Engine.PlayerState.GetPawn",
               "/Script/Engine.SceneComponent.K2_GetComponentLocation",
               "/Script/Engine.KismetMathLibrary.NotEqual_VectorVector"}


class NearGraphTests(unittest.TestCase):
    # The near openings class calls only functions Unreal 5.8 has, and reads the child actor of a child actor
    # component as its property, since 5.8 has no GetChildActor call for Blueprints.
    def test_calls_exist_in_58(self):
        record = {"calls": set(), "reads": set(), "macros": set(), "menus": set()}
        library = mock.Mock()
        library.list_member_variable_names.return_value = []
        library.add_event_override.return_value = Node()
        editor = mock.Mock()
        editor.get_graph_editor.side_effect = lambda graph: Graph(record)
        editor.create_and_edit_function_graph.side_effect = lambda blueprint, name: Graph(record)
        with mock.patch.object(unreal, "BlueprintEditorLibrary", library, create=True), \
                mock.patch.object(unreal, "BlueprintGraphEditor", editor, create=True):
            class_graphs.build_near(object())
        self.assertEqual(record["calls"] - CALLS_IN_58, set())
        self.assertNotIn("/Script/Engine.ChildActorComponent.GetChildActor", record["calls"])
        self.assertIn(("ChildActor", "/Script/Engine.ChildActorComponent"), record["reads"])
        self.assertEqual(record["macros"], {class_graphs.FOR_EACH})
        self.assertEqual(record["menus"], {class_graphs.ARRAY_GET, class_graphs.GREATER})
        for path in (class_graphs.SET_CUSTOM_DATA, class_graphs.COMPONENT_ROTATION, class_graphs.NOT_EQUAL_ROTATORS,
                     class_graphs.COMPONENT_LOCATION, class_graphs.NOT_EQUAL_VECTORS, class_graphs.GAME_STATE,
                     class_graphs.STATE_PAWN):
            self.assertIn(path, record["calls"])

    # Every player's pawn is measured from, through the game state's list of players, not only the first player's; a
    # leaf that slid open counts as open as well as one that turned.
    def test_every_player_and_sliding_leaves(self):
        record = {"calls": set(), "reads": set(), "macros": set(), "menus": set()}
        library = mock.Mock()
        library.list_member_variable_names.return_value = []
        library.add_event_override.return_value = Node()
        editor = mock.Mock()
        editor.get_graph_editor.side_effect = lambda graph: Graph(record)
        editor.create_and_edit_function_graph.side_effect = lambda blueprint, name: Graph(record)
        with mock.patch.object(unreal, "BlueprintEditorLibrary", library, create=True), \
                mock.patch.object(unreal, "BlueprintGraphEditor", editor, create=True):
            class_graphs.build_near(object())
        self.assertNotIn("/Script/Engine.GameplayStatics.GetPlayerPawn", record["calls"])
        self.assertIn((class_graphs.PLAYER_ARRAY, class_graphs.GAME_STATE_CLASS), record["reads"])
        names = [name for name, _kind, _edit in gc.NEAR_VARIABLES]
        self.assertIn("Someone", names)
        self.assertIn("Close", names)


class FallbackTests(unittest.TestCase):
    setUp = open_square
    context = base.StepTests.context
    send = base.StepTests.send
    blueprint = base.StepTests.blueprint
    job = NearStepTests.job

    # When the near openings class cannot be made, the class step notes it and goes on, the send keeps every door a
    # real actor as with openings always, and the check warns instead of failing.
    def test_class_failure_falls_back(self):
        del self.editor.assets[gc.class_path("openings")]
        ctx = base.Context(self.job(), Result("link-0a0b0c0d"))
        with mock.patch.object(classes, "make", side_effect=LinkError("level_failed", "The class BPC_PlynthOpenings "
                                                                       "could not be made: a call is missing")), \
                mock.patch.object(classes.ue, "make_folder", lambda path: None):
            ctx.components = [leaf("Door_o1")]
            self.assertIsNone(classes.make_or_note(ctx, "openings"))
        self.assertTrue(any("stay real actors everywhere" in note for note in ctx.result.notes))
        ctx = self.send(self.context(job=self.job()))
        parts = dict((h.name, h.template) for h in self.blueprint().handles)
        self.assertEqual(parts["Door_o1"].class_name, "ChildActorComponent")
        self.assertNotIn("Openings", parts)
        self.assertNotIn(HOLDER, self.editor.assets)
        self.assertEqual(near_check.run(ctx)[0], "warning")


class LeafTagTests(unittest.TestCase):
    # A door class made before 0.5.4 gets the PlynthLeaf tag on its leaf once, keeping its other tags.
    def test_tag_leaf(self):
        door = base.Blueprint("BP_PlynthDoor")
        leaf_template = base.Template("StaticMeshComponent")
        leaf_template.props["component_tags"] = ["Mine"]
        door.handles.append(base.Handle(gc.LEAF, leaf_template, door.handles[0]))
        subsystem = mock.Mock()
        subsystem.k2_gather_subobject_data_for_blueprint.side_effect = lambda made: list(made.handles)
        compiler = mock.Mock()
        with mock.patch.object(unreal, "get_engine_subsystem", lambda cls: subsystem, create=True), \
                mock.patch.object(unreal, "SubobjectDataBlueprintFunctionLibrary", base.Library, create=True), \
                mock.patch.object(unreal, "BlueprintEditorLibrary", compiler, create=True):
            self.assertTrue(classes.tag_leaf(door))
            self.assertEqual(leaf_template.props["component_tags"], ["Mine", gc.LEAF_TAG])
            self.assertFalse(classes.tag_leaf(door))
        self.assertEqual(compiler.compile_blueprint.call_count, 1)


if __name__ == "__main__":
    unittest.main()
