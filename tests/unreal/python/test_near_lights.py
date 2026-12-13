import math
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import fake_engine  # noqa: E402,F401
import test_blueprint as base  # noqa: E402
import test_near_openings as near_test  # noqa: E402
from plynth_unreal import class_graphs, components, lights_near, room_graph  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal.checks import near_lights as near_check  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import classes, packed_level  # noqa: E402

CONTENT = base.CONTENT


# Returns a light as the assembly plans it, in centimetres, fading out by max_draw centimetres.
def lamp(name, location=(300.0, 400.0, 0.0), radius=600.0, max_draw=4000.0, light="point"):
    values = {"light": light, "lumens": 800.0, "color": [1.0, 1.0, 1.0], "radius": radius, "shadows": True,
              "transform": bp.transform(location), "tags": ["Plynth.Light"]}
    if light == "spot":
        values.update(outer=40.0, inner=28.0)
    if max_draw:
        values.update(max_draw_cm=max_draw, fade_cm=max_draw * 0.25)
    return bp.spec(name, "light", "props", **values)


# Returns an assembly of a shell, a light in a room and a light outside, which fades out twice as far.
def lights_assembly():
    return {"format": "plynth-export-assembly", "version": 1, "building": "Square",
            "meshes": [{"id": "shell_f1", "role": "shell", "asset": "SM_Square_Shell_f1", "folder": "Meshes/Shell"}],
            "components": [
                {"name": "Shell_f1", "kind": "mesh", "mesh": "shell_f1", "group": "shell"},
                {"name": "Light_l1", "kind": "light", "light": "point", "intensity_lm": 800, "radius": 6,
                 "group": "props", "transform": {"location": [3, 4, 0]}, "tags": ["Plynth.Light", "Room:r1"]},
                {"name": "Light_l2", "kind": "light", "light": "spot", "intensity_lm": 400, "radius": 8,
                 "group": "props", "transform": {"location": [0, -6, 8]}, "tags": ["Plynth.Light", "Room:Outside"]}]}


class PlanTests(unittest.TestCase):
    # The component shows the lights while the camera is within the farthest distance any light could show from the
    # building's origin (its max draw distance, its place and its reach) plus the margin, and hides them a little
    # farther on.
    def test_distances(self):
        lights = [lamp("L1"), lamp("L2", location=(0.0, 0.0, 800.0), radius=800.0, max_draw=8000.0)]
        data = lights_near.data(lights)
        self.assertEqual(lights_near.light_reach_cm(lights[0]), 4000.0 + 500.0 + 600.0)
        self.assertEqual(data["NearDistance"], 8000.0 + 800.0 + 800.0 + lights_near.MARGIN_CM)
        self.assertEqual(data["FarDistance"], data["NearDistance"] + lights_near.HYSTERESIS_CM)
        self.assertEqual(data["Interval"], lights_near.INTERVAL_S)

    # A building gets the component only when every one of its Plynth lights fades out by a max draw distance; a
    # user's light class or a light that draws at any distance keeps them as they are. A second convert keeps one.
    def test_only_when_every_light_fades(self):
        shell = bp.spec("Shell", "mesh", "shell", mesh="/Game/M/SM_Shell")
        self.assertIsNone(lights_near.spec_for([shell]))
        self.assertIsNone(lights_near.spec_for([shell, lamp("L1"), lamp("L2", max_draw=0.0)]))
        found = lights_near.spec_for([shell, lamp("L1")])
        self.assertEqual((found["name"], found["kind"], found["group"]), ("NearLights", "near_lights", "props"))
        self.assertEqual(found["values"]["component_class"], "/Game/Plynth/Classes/BPC_PlynthNearLights")
        once = lights_near.convert([shell, lamp("L1")])
        self.assertEqual(lights_near.convert(once), once)
        self.assertEqual([item["kind"] for item in once], ["mesh", "light", "near_lights"])
        self.assertEqual(lights_near.convert(once, made=False), [shell, lamp("L1")])
        self.assertEqual(lights_near.convert([shell, lamp("L1", max_draw=0.0)] + once[2:]),
                         [shell, lamp("L1", max_draw=0.0)])
        user = gc.user_light_spec(lamp("L1"), "/Game/MyLights/BP_MyLamp")
        self.assertIsNone(lights_near.spec_for([shell, user]))

    # The lights show within NearDistance while hidden and hide beyond FarDistance while shown, so standing between
    # the two changes nothing; a max draw distance scale above 1 pushes both out, one below 1 leaves them.
    def test_shows(self):
        values = {"NearDistance": 1000.0, "FarDistance": 1500.0}
        self.assertTrue(lights_near.shows(values, 999.0, False))
        self.assertFalse(lights_near.shows(values, 1200.0, False))
        self.assertTrue(lights_near.shows(values, 1200.0, True))
        self.assertFalse(lights_near.shows(values, 1600.0, True))
        self.assertTrue(lights_near.shows(values, 1600.0, True, scale=2.0))
        self.assertFalse(lights_near.shows(values, 1200.0, False, scale=0.5))

    # No light can still show where the component hides them: for every light, its distance from the camera when the
    # camera is at NearDistance from the origin is beyond its max draw distance by the margin.
    def test_no_light_shows_where_hidden(self):
        lights = [lamp("L%d" % i, location=(100.0 * i, -50.0 * i, 30.0 * i), radius=200.0 + 40.0 * i,
                       max_draw=4000.0 + 1000.0 * (i % 2)) for i in range(6)]
        near = lights_near.data(lights)["NearDistance"]
        for item in lights:
            x, y, z = item["values"]["transform"]["location"]
            closest = near - math.sqrt(x * x + y * y + z * z) - item["values"]["radius"]
            self.assertGreaterEqual(closest - item["values"]["max_draw_cm"], lights_near.MARGIN_CM - 0.01)

    # The class step makes the near lights class for a building whose lights all fade out, and not otherwise.
    def test_class_wanted(self):
        class Ctx:
            job = {}
        ctx = Ctx()
        ctx.components = [lamp("L1")]
        self.assertIn("near_lights", classes.wanted(ctx))
        ctx.components = [lamp("L1", max_draw=0.0)]
        self.assertNotIn("near_lights", classes.wanted(ctx))
        ctx.components = []
        self.assertNotIn("near_lights", classes.wanted(ctx))
        self.assertTrue(gc.uses_classes([bp.spec("NearLights", "near_lights", "props", data={})]))

    # The lights never move into the inside Blueprint and the packed level never holds the component.
    def test_interior_and_packed(self):
        shell_in = bp.spec("Shell_In", "mesh", "shell_inside", mesh="/Game/M/SM_In")
        specs = lights_near.convert([shell_in, lamp("L1")])
        outside, inside = bp.split_interior(specs)
        self.assertEqual([item["kind"] for item in outside], ["light", "near_lights"])
        self.assertEqual(inside, [shell_in])

        class Ctx:
            components = specs
        self.assertEqual([entry["name"] for entry in packed_level.pieces(Ctx())], ["Shell_In"])

    # The component's values go on its template as numbers; one it lacks fails the send with a plain sentence.
    def test_write(self):
        template = base.Template("BPC_PlynthNearLights")
        components.write_near_lights(template, {"NearDistance": 9000, "FarDistance": 9500.0, "Interval": 0.5})
        self.assertEqual(template.props["NearDistance"], 9000.0)

        class Strict:
            def set_editor_property(self, name, value):
                raise AttributeError(name)
        with self.assertRaises(LinkError):
            components.write_near_lights(Strict(), {"NearDistance": 1.0})


# The engine calls the near lights class uses, each checked against the Unreal 5.9 headers: a function with a UFUNCTION
# of that name on that class.
CALLS_IN_59 = {"/Script/Engine.ActorComponent.GetOwner", "/Script/Engine.Actor.GetComponentsByTag",
               "/Script/Engine.KismetSystemLibrary.IsValid", "/Script/Engine.KismetSystemLibrary.K2_SetTimer",
               "/Script/Engine.SceneComponent.SetHiddenInGame", "/Script/Engine.GameplayStatics.GetPlayerCameraManager",
               "/Script/Engine.PlayerCameraManager.GetCameraLocation", "/Script/Engine.Actor.K2_GetActorLocation",
               "/Script/Engine.KismetMathLibrary.Vector_Distance",
               "/Script/Engine.KismetSystemLibrary.GetConsoleVariableFloatValue",
               # 0.6.0, the room switch: the light tests, the glass components' custom data, the far version's
               # instance data and the visibility SetRoomLights and SetBuildingLights give the lights.
               "/Script/Engine.ActorComponent.ComponentHasTag",
               "/Script/Engine.PrimitiveComponent.SetCustomPrimitiveDataFloat",
               "/Script/Engine.InstancedStaticMeshComponent.SetCustomDataValue",
               "/Script/Engine.SceneComponent.SetVisibility"}
# The light properties the room switch reads, each BlueprintReadOnly in the Unreal 5.9 headers.
READS_IN_59 = {("bVisible", "/Script/Engine.SceneComponent"), ("Intensity", "/Script/Engine.LightComponentBase")}


# A Blueprint as the graph builder sees it: only its path.
class Made:
    def get_path_name(self):
        return "/Game/Plynth/Classes/BPC_PlynthNearLights.BPC_PlynthNearLights"


class GraphTests(unittest.TestCase):
    # The near lights class calls only functions Unreal 5.9 has and hides its lights with SetHiddenInGame, never
    # SetIntensity, which the light switch owns; only the room switch's SetRoomLights and SetBuildingLights show and
    # hide lights with SetVisibility, as a game asks them to. Its own functions are called on its own class.
    def test_calls_exist_in_59(self):
        record = {"calls": set(), "reads": set(), "macros": set(), "menus": set()}
        graphs = {}
        library = mock.Mock()
        library.list_member_variable_names.return_value = []
        library.add_event_override.return_value = near_test.Node()
        editor = mock.Mock()
        editor.get_graph_editor.side_effect = lambda graph: near_test.Graph(record)

        def function(blueprint, name):
            graphs[name] = {"calls": set(), "reads": set(), "macros": set(), "menus": set()}
            return near_test.Graph(graphs[name])
        editor.create_and_edit_function_graph.side_effect = function
        with mock.patch.object(unreal, "BlueprintEditorLibrary", library, create=True), \
                mock.patch.object(unreal, "BlueprintGraphEditor", editor, create=True):
            class_graphs.build_near_lights(Made())
        own = Made().get_path_name() + "_C:UpdateRooms"
        find = Made().get_path_name() + "_C:FindParts"
        self.assertEqual(sorted(graphs), ["FindParts", "SetBuildingLights", "SetRoomLights", "UpdateRooms"])
        every = set(record["calls"]).union(*(found["calls"] for found in graphs.values()))
        self.assertEqual(every - CALLS_IN_59 - {own, find}, set())
        for name in ("UpdateRooms", "SetRoomLights", "SetBuildingLights"):
            self.assertIn(find, graphs[name]["calls"])
        self.assertIn(own, record["calls"])
        self.assertIn(class_graphs.SET_HIDDEN, record["calls"])
        self.assertNotIn(class_graphs.SET_VISIBILITY, record["calls"] | graphs["UpdateRooms"]["calls"])
        self.assertIn(class_graphs.SET_VISIBILITY, graphs["SetRoomLights"]["calls"])
        self.assertNotIn(class_graphs.SET_INTENSITY, every)
        self.assertEqual(graphs["UpdateRooms"]["reads"] & READS_IN_59, READS_IN_59)
        self.assertEqual(record["macros"], {class_graphs.FOR_EACH})
        self.assertEqual(record["menus"], {class_graphs.GREATER, class_graphs.MULTIPLY, room_graph.ADD[0],
                                           class_graphs.BOOL_OR})
        added = [call.args[1] for call in library.add_member_variable.call_args_list]
        self.assertEqual(added, [name for name, _, _ in gc.NEAR_LIGHTS_VARIABLES])


class StepTests(unittest.TestCase):
    context = base.StepTests.context
    send = base.StepTests.send

    # Opens the fake editor of the near openings tests with the light switch and near lights classes.
    def setUp(self):
        near_test.open_square(self)
        self.editor.assets[gc.class_path("switch")] = base.Blueprint("BPC_PlynthLightSwitch")
        self.editor.assets[gc.class_path("near_lights")] = base.Blueprint("BPC_PlynthNearLights")

    def job(self, **changes):
        return near_test.near_job(self, lights_assembly(), **changes)

    def parts(self):
        return dict((h.name, h.template) for h in self.editor.assets[CONTENT + "/BP_Square"].handles)

    # A send gives the building the near lights component under the actor's root, with distances that cover the
    # outside light, which fades out twice as far; the check passes and a second send changes nothing.
    def test_send(self):
        ctx = self.send(self.context(job=self.job()))
        parts = self.parts()
        found = parts["NearLights"]
        self.assertEqual(found.class_name, "BPC_PlynthNearLights")
        handle = [h for h in self.editor.assets[CONTENT + "/BP_Square"].handles if h.name == "NearLights"][0]
        self.assertEqual(handle.parent.name, "DefaultSceneRoot")
        outside = 8000.0 + 1000.0 + 800.0
        self.assertEqual(found.props["NearDistance"], outside + lights_near.MARGIN_CM)
        self.assertEqual(found.props["FarDistance"], outside + lights_near.MARGIN_CM + lights_near.HYSTERESIS_CM)
        self.assertEqual(parts["Light_l2"].props["max_draw_distance"], 8000.0)
        self.assertEqual(near_check.run(ctx), ("pass", near_check.run(ctx)[1]))
        self.assertIn("2 lights", near_check.run(ctx)[1])
        self.assertTrue(any("leave the scene in the game" in note for note in ctx.result.notes))
        self.assertEqual(base.blueprint_check.run(ctx)[0], "pass", base.blueprint_check.run(ctx))
        count = len(self.compiled)
        self.send(self.context(job=self.job()))
        self.assertEqual(len(self.compiled), count)

    # The check fails when a light could show beyond where the component hides it or draws at any distance, and when
    # the component holds shorter distances than planned.
    def test_check_finds_breaks(self):
        ctx = self.send(self.context(job=self.job()))
        parts = self.parts()
        parts["Light_l1"].props["max_draw_distance"] = 20000.0
        self.assertEqual(near_check.run(ctx)[0], "fail")
        self.assertIn("Light_l1 can show up to", near_check.run(ctx)[1])
        parts["Light_l1"].props["max_draw_distance"] = 0.0
        self.assertIn("draws at any distance", near_check.run(ctx)[1])
        parts["Light_l1"].props["max_draw_distance"] = 4000.0
        parts["NearLights"].props["NearDistance"] = 100.0
        self.assertIn("NearDistance", near_check.run(ctx)[1])

    # With the light distance 0 the lights draw at any distance, so the building gets no component and the check says
    # why; a component of an earlier send is taken out.
    def test_light_distance_off(self):
        self.send(self.context(job=self.job()))
        ctx = self.send(self.context(job=self.job(light_distance=0.0)))
        self.assertNotIn("NearLights", self.parts())
        self.assertEqual(near_check.run(ctx)[0], "pass")
        self.assertIn("draw at any distance", near_check.run(ctx)[1])

    # A send of the shell alone leaves the lights and the component as they are.
    def test_shell_send(self):
        self.send(self.context(job=self.job()))
        ctx = self.send(self.context(job=self.job(send="shell")))
        self.assertIn("NearLights", self.parts())
        self.assertEqual(near_check.run(ctx)[0], "pass")

    # When the class cannot be made, the class step notes it and goes on, the lights stay in the scene at every
    # distance and the check warns instead of failing.
    def test_class_failure_falls_back(self):
        del self.editor.assets[gc.class_path("near_lights")]
        ctx = base.Context(self.job(), Result("link-0a0b0c0d"))
        with mock.patch.object(classes, "make", side_effect=LinkError("level_failed", "The class BPC_PlynthNearLights "
                                                                       "could not be made: a call is missing")), \
                mock.patch.object(classes.ue, "make_folder", lambda path: None):
            self.assertIsNone(classes.make_or_note(ctx, "near_lights"))
        self.assertTrue(any("stay in the scene at every distance" in note for note in ctx.result.notes))
        ctx = self.send(self.context(job=self.job()))
        self.assertNotIn("NearLights", self.parts())
        self.assertEqual(near_check.run(ctx)[0], "warning")


if __name__ == "__main__":
    unittest.main()
