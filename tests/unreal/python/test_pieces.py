import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from plynth_unreal import assembly, components, jobfile, mesh_settings, project_settings  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal.steps import opening_holders  # noqa: E402
from plynth_unreal.checks import pieces  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from test_draw_cost import Mesh, Tools, enum_text  # noqa: E402

LIBRARY = "/Game/Plynth/Library/Assets/%s/SM_%s"


class Template(fake_engine.Obj):
    # A mesh component template with the switches of a 5.8 static mesh component and its collision.
    def __init__(self, name="Part", **props):
        values = {"treat_as_background_for_occlusion": False, "use_as_occluder": True,
                  "affect_distance_field_lighting": True}
        values.update(props)
        super().__init__(**values)
        self.name = name
        self.collision = "CollisionEnabled.QUERY_AND_PHYSICS"

    def get_name(self):
        return self.name

    def set_collision_enabled(self, value):
        self.collision = value

    def get_collision_enabled(self):
        return self.collision


class OldTemplate(fake_engine.Obj):
    # A mesh component template of an engine without these switches.
    def get_name(self):
        return "Old"


class Case(unittest.TestCase):
    def setUp(self):
        self.tools = Tools()
        self.store = fake_engine.Store()
        self.patches = [mock.patch.object(mesh_settings.ue, "mesh_tools", lambda: self.tools),
                        mock.patch.object(mesh_settings.ue, "enum_value", enum_text),
                        mock.patch.object(mesh_settings.ue, "engine_version", lambda: "5.8.0")]
        for patch in self.patches:
            patch.start()
        self.engine = fake_engine.engine(self.store)
        self.engine.__enter__()

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        for patch in reversed(self.patches):
            patch.stop()

    # Returns a context with a wall paint and a clear glass, that knows the library assets of the parts file.
    def context(self, **changes):
        doc = fake_engine.document([fake_engine.material("Paint"), fake_engine.material("Glass", blend="translucent")],
                                   [("Wall", "Paint"), ("Glass", "Glass")])
        ctx = fake_engine.context("x", doc, **changes)
        ctx.static_mobility = True
        ctx.parts_doc = {"meshes": [{"library": {"asset": name, "variant": ""}, "kind": kind}
                                    for name, kind in (("bead", "item"), ("vase", "item"), ("sofa", "item"),
                                                       ("knob", "door"))]}
        return ctx

    # Adds a mesh of a size in centimetres to the store.
    def mesh(self, path, size, slots=("Wall",), nanite=False):
        found = Mesh(path, slots=slots, size=size, nanite=nanite)
        self.store.add(found)
        return found

    # Returns a library prop spec with a mesh of a cube of the side given in centimetres.
    def prop(self, asset, side, nanite=False):
        path = LIBRARY % (asset, asset)
        self.mesh(path, (side, side, side), nanite=nanite)
        return bp.spec("Lib_" + asset, "instanced", "props", mesh=path, materials=[], slots=[],
                       tags=["Plynth.Library", "Library.Asset:" + asset], instances=[bp.transform()])

    # Returns the shell's glass and its walls.
    def shell(self):
        self.mesh("/Game/Plynth/House/Meshes/SM_House_Glass", (800.0, 10.0, 300.0), slots=("Glass",))
        self.mesh("/Game/Plynth/House/Meshes/SM_House", (800.0, 600.0, 300.0), nanite=True)
        glass = bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/Plynth/House/Meshes/SM_House_Glass", tags=[],
                        materials=["Glass"], slots=["Glass"])
        wall = bp.spec("Shell_0", "mesh", "shell", mesh="/Game/Plynth/House/Meshes/SM_House", tags=[],
                       materials=["Paint"], slots=["Wall"])
        return glass, wall


class PlanTests(Case):
    # Glass and walls keep every setting: the 0.5.5 occlusion marks did not stop Unreal's queries (issue 278).
    def test_glass_and_wall(self):
        glass, wall = self.shell()
        assembly.add_draw_settings(self.context(), [glass, wall])
        for item in (glass, wall):
            for key in pieces.KEYS + ["skip_occlusion", "occluder"]:
                self.assertNotIn(key, item["values"])

    # A 0.1 m prop stays out of Lumen's distance fields and has no collision, and keeps its occlusion test.
    def test_tiny_prop(self):
        bead = self.prop("bead", 10.0)
        assembly.add_draw_settings(self.context(), [bead])
        values = bead["values"]
        self.assertNotIn("skip_occlusion", values)
        self.assertNotIn("occluder", values)
        self.assertIs(values["distance_field"], False)
        self.assertIs(values["collision"], False)

    # A 0.4 m prop stays out of the distance fields but keeps collision, with Nanite or without.
    def test_small_prop(self):
        vase = self.prop("vase", 40.0)
        drawn = self.prop("vase", 40.0, nanite=True)
        for item in (vase, drawn):
            assembly.add_draw_settings(self.context(), [item])
            self.assertIs(item["values"]["distance_field"], False)
            self.assertNotIn("collision", item["values"])
            self.assertNotIn("skip_occlusion", item["values"])

    # A 2 m prop keeps everything, and a door handle keeps its occlusion and collision.
    def test_big_prop_and_door_piece(self):
        sofa = self.prop("sofa", 200.0)
        knob = self.prop("knob", 10.0)
        assembly.add_draw_settings(self.context(), [sofa, knob])
        for key in pieces.KEYS:
            self.assertNotIn(key, sofa["values"])
            self.assertNotIn(key, knob["values"])

    # With the link's switch off, small props keep the distance fields and collision.
    def test_switch_off(self):
        bead = self.prop("bead", 10.0)
        assembly.add_draw_settings(self.context(cheap_small_props=False), [bead])
        self.assertNotIn("distance_field", bead["values"])
        self.assertNotIn("collision", bead["values"])

    # The job key is optional and only true or false.
    def test_job_key(self):
        with fake_engine.temp_folder() as folder:
            jobfile.validate(fake_engine.job(folder, cheap_small_props=False))
            with self.assertRaises(LinkError) as caught:
                jobfile.validate(fake_engine.job(folder, cheap_small_props="off"))
        self.assertIn("cheap_small_props", caught.exception.message)

    # The merge parts key (0.5.6) is optional and only true or false.
    def test_merge_parts_key(self):
        with fake_engine.temp_folder() as folder:
            jobfile.validate(fake_engine.job(folder, merge_parts=False))
            with self.assertRaises(LinkError) as caught:
                jobfile.validate(fake_engine.job(folder, merge_parts="off"))
        self.assertIn("merge_parts", caught.exception.message)

    # The merged small parts of a floor (0.5.6) are no prop, so they keep their shadow, distance fields and collision
    # and draw static like the rest of the building, whatever the size of the pieces inside.
    def test_merged_parts_keep_everything(self):
        path = "/Game/Plynth/House/Meshes/Parts/SM_House_Merged_f1"
        self.mesh(path, (1200.0, 900.0, 280.0), slots=("Wall",), nanite=True)
        merged = bp.spec("Part_0a1b2c_0", "mesh", "props", mesh=path, materials=["Paint"], slots=["Wall"],
                         tags=[bp.PART_TAG, "Part.Kind:merged", "Plynth.Outside"])
        ctx = self.context()
        self.assertFalse(assembly.is_prop(ctx, merged))
        assembly.add_draw_settings(ctx, [merged])
        values = merged["values"]
        self.assertEqual(values["mobility"], "static")
        for key in pieces.KEYS + ["cast_shadow", "emissive_light_source"]:
            self.assertNotIn(key, values)

    # The size counts the component's scale: a 0.1 m bead shown at five times is a 0.5 m prop.
    def test_scale_counts(self):
        bead = self.prop("bead", 10.0)
        bead["values"]["instances"] = [bp.transform(scale=(5.0, 5.0, 5.0))]
        assembly.add_draw_settings(self.context(), [bead])
        self.assertIs(bead["values"]["distance_field"], False)
        self.assertNotIn("collision", bead["values"])


class StillLeafTests(Case):
    # A window sash with glass and a door leaf shown as still leaves near the player keep every setting.
    def test_still_leaves(self):
        ctx = self.context()
        ctx.groups = set(bp.SEND_GROUPS)
        self.store.add(fake_engine.Asset(gc.class_path("openings")))
        self.mesh("/Game/Plynth/House/Openings/SM_Sash", (90.0, 5.0, 120.0), slots=("Wall", "Glass"))
        self.mesh("/Game/Plynth/House/Openings/SM_Leaf", (90.0, 5.0, 210.0))
        specs = [bp.spec(name, "child", "openings", transform=bp.transform(), tags=[], actor_class=gc.class_path(kind),
                         data=gc.opening_data(mesh, 90.0, name, []))
                 for name, kind, mesh in (("Window_o1", "window", "/Game/Plynth/House/Openings/SM_Sash"),
                                          ("Door_o2", "door", "/Game/Plynth/House/Openings/SM_Leaf"))]
        with mock.patch.object(opening_holders, "make_holder", lambda *args: None):
            out = opening_holders.convert(ctx, specs, "BP_House")
        named = dict((item["name"], item["values"]) for item in out)
        for name in ("Static_Window_o1", "Static_Door_o2"):
            for key in pieces.KEYS + ["skip_occlusion", "occluder"]:
                self.assertNotIn(key, named[name])


class WriteTests(unittest.TestCase):
    def setUp(self):
        self.warnings = []
        self.patches = [mock.patch.object(components.ue, "enum_value", enum_text),
                        mock.patch.object(components.ue, "warn", self.warnings.append)]
        for patch in self.patches:
            patch.start()

    def tearDown(self):
        for patch in reversed(self.patches):
            patch.stop()

    # The template takes every switch the plan sets, and goes back to the engine's defaults when the plan drops them.
    def test_switches_and_back(self):
        template = Template()
        components.write_draw(template, {"distance_field": False, "collision": False})
        self.assertIs(template.props["affect_distance_field_lighting"], False)
        self.assertEqual(template.collision, "CollisionEnabled.NO_COLLISION")
        components.write_draw(template, {})
        self.assertIs(template.props["affect_distance_field_lighting"], True)
        self.assertEqual(template.collision, "CollisionEnabled.QUERY_AND_PHYSICS")
        self.assertEqual(self.warnings, [])

    # A glass or small piece template a 0.5.5 send marked goes back to the engine's occlusion defaults, without a
    # warning, and an engine without those switches is left alone.
    def test_old_occlusion_marks_go_back(self):
        template = Template(treat_as_background_for_occlusion=True, use_as_occluder=False)
        components.write_draw(template, {"mobility": "static"})
        self.assertIs(template.props["treat_as_background_for_occlusion"], False)
        self.assertIs(template.props["use_as_occluder"], True)
        old = OldTemplate()
        components.write_draw(old, {})
        self.assertNotIn("treat_as_background_for_occlusion", old.props)
        self.assertEqual(self.warnings, [])

    # A component the plan sets nothing on is left as it is.
    def test_wall_left_alone(self):
        template = Template()
        components.write_draw(template, {"mobility": "static"})
        self.assertIs(template.props["treat_as_background_for_occlusion"], False)
        self.assertEqual(template.collision, "CollisionEnabled.QUERY_AND_PHYSICS")
        self.assertEqual(self.warnings, [])

    # An engine without a switch gets a warning that names it, and nothing breaks.
    def test_missing_switch_warns(self):
        components.write_draw(OldTemplate(), {"distance_field": False, "collision": False})
        text = " ".join(self.warnings)
        self.assertIn("affect_distance_field_lighting", text)
        self.assertIn("set_collision_enabled", text)


class CheckCase(Case):
    # Plans the shell and three props, and gives the Blueprint templates that hold what write_draw wrote.
    def planned(self, template_class=Template):
        ctx = self.context()
        glass, wall = self.shell()
        specs = [glass, wall, self.prop("bead", 10.0, nanite=True), self.prop("vase", 40.0, nanite=True),
                 self.prop("sofa", 200.0, nanite=True)]
        assembly.add_draw_settings(ctx, specs)
        ctx.components = specs
        ctx.groups = set(bp.SEND_GROUPS)
        found = {}
        with mock.patch.object(components.ue, "enum_value", enum_text):
            for item in specs:
                found[item["name"]] = template_class() if template_class is OldTemplate else Template(item["name"])
                components.write_draw(found[item["name"]], item["values"])
        return ctx, found

    # Runs the check with the Blueprint's templates given.
    def run_check(self, ctx, found):
        with mock.patch.object(pieces.blueprint, "built", lambda ctx: found), \
                mock.patch.object(components.ue, "enum_value", enum_text):
            return pieces.run(ctx)


class CheckTests(CheckCase):
    # The check counts the props out of the distance fields and the props without collision.
    def test_the_check_counts(self):
        ctx, found = self.planned()
        status, message = self.run_check(ctx, found)
        self.assertEqual(status, "pass")
        self.assertNotIn("occlusion", message)
        self.assertIn("2 props stay out of Lumen's distance fields", message)
        self.assertIn("1 tiny props have no collision", message)

    # A component that lost its setting is named.
    def test_the_check_names_a_component_that_differs(self):
        ctx, found = self.planned()
        found["Lib_bead"].props["affect_distance_field_lighting"] = True
        status, message = self.run_check(ctx, found)
        self.assertEqual(status, "warning")
        self.assertIn("Lib_bead do not hold the planned settings", message)

    # An engine without the settings gets a warning that names them.
    def test_the_check_warns_on_a_missing_setting(self):
        ctx, found = self.planned(OldTemplate)
        status, message = self.run_check(ctx, found)
        self.assertEqual(status, "warning")
        self.assertIn("affect_distance_field_lighting", message)
        self.assertIn("set_collision_enabled", message)

    # A send with nothing to skip passes with a plain sentence.
    def test_nothing_to_skip(self):
        ctx = self.context()
        ctx.components = []
        ctx.groups = set(bp.SEND_GROUPS)
        status, message = self.run_check(ctx, {})
        self.assertEqual(status, "pass")
        self.assertIn("No small prop", message)


class GlassGuardTests(CheckCase):
    # Adds a component of a mesh with a frame and a glass slot, with Nanite on or off, under a folder of the send.
    def mixed(self, ctx, folder="/Game/Plynth/House/Meshes", nanite=False):
        path = folder + "/SM_House_Window"
        self.mesh(path, (100.0, 10.0, 100.0), slots=("Wall", "Glass"), nanite=nanite)
        item = bp.spec("Part_abc123_0", "mesh", "props", mesh=path, tags=[], materials=["Paint", "Glass"],
                       slots=["Wall", "Glass"])
        ctx.components = list(ctx.components) + [item]
        return item

    # A piece that kept its glass draws without Nanite while it shows an opaque frame: the check fails and names it.
    def test_glass_left_in_a_piece_fails(self):
        ctx, found = self.planned()
        self.mixed(ctx)
        status, message = self.run_check(ctx, found)
        self.assertEqual(status, "fail")
        self.assertIn("Part_abc123_0", message)
        self.assertIn("draw without Nanite although they show opaque surfaces", message)

    # The building's glass mesh draws without Nanite and shows no opaque slot, so it passes, and a Nanite piece passes.
    def test_glass_mesh_and_nanite_piece_pass(self):
        ctx, found = self.planned()
        self.mixed(ctx, nanite=True)
        found["Part_abc123_0"] = Template("Part_abc123_0")
        self.assertEqual(pieces.glass_in_pieces(ctx), [])

    # A still leaf that shows a whole sash with its glass is no exception: it should show the sash's still copy.
    def test_still_leaf_with_glass_fails(self):
        ctx, found = self.planned()
        self.mixed(ctx, folder=ctx.openings_folder)
        self.assertEqual(pieces.glass_in_pieces(ctx), ["Part_abc123_0"])

    # With Nanite off for the whole send nothing is asked.
    def test_nanite_off_asks_nothing(self):
        ctx, found = self.planned()
        self.mixed(ctx)
        ctx.quality = dict(mesh_settings.quality(ctx), nanite=False)
        self.assertEqual(pieces.glass_in_pieces(ctx), [])


class OcclusionNoteTests(Case):
    # Plans the shell, a Nanite prop and the given number of window sashes without Nanite with the project's
    # r.HZBOcclusion given, and gives the send's notes.
    def notes(self, hzb, sashes=0):
        ctx = self.context()
        glass, wall = self.shell()
        specs = [glass, wall, self.prop("sofa", 200.0, nanite=True)]
        for number in range(sashes):
            path = "%s/SM_House_Sash_%d" % (ctx.openings_folder, number)
            self.mesh(path, (100.0, 10.0, 100.0), slots=("Wall", "Glass"))
            specs.append(bp.spec("Sash_%d" % number, "mesh", "openings", mesh=path, tags=[], materials=[], slots=[]))
        assembly.add_draw_settings(ctx, specs)
        with mock.patch.object(project_settings, "hzb_occlusion", lambda: hzb):
            assembly.note_occlusion(ctx, specs)
        return [note for note in ctx.result.notes if "occlusion" in note]

    # With hardware queries and many components without Nanite the send says how many and names the setting.
    def test_hardware_queries_are_noted(self):
        found = self.notes(0, sashes=assembly.OCCLUSION_NOTE_MIN)
        self.assertEqual(len(found), 1)
        count = assembly.OCCLUSION_NOTE_MIN + 1
        self.assertIn("%d of the building's %d mesh components draw without Nanite" % (count, count + 2), found[0])
        self.assertIn("r.HZBOcclusion=1 under [SystemSettings] in Config/DefaultEngine.ini", found[0])

    # A building whose only components without Nanite are its glass and a few swinging sashes gets no note.
    def test_few_queries_need_no_note(self):
        self.assertEqual(self.notes(0), [])
        self.assertEqual(self.notes(0, sashes=assembly.OCCLUSION_NOTE_MIN - 1), [])

    # A project that already tests in one pass gets no note.
    def test_hzb_occlusion_needs_no_note(self):
        self.assertEqual(self.notes(1, sashes=assembly.OCCLUSION_NOTE_MIN), [])
        self.assertEqual(self.notes(2, sashes=assembly.OCCLUSION_NOTE_MIN), [])

    # The project's ini says the setting in the renderer settings or in [SystemSettings], which wins; without it the
    # editor's own value counts, else the engine's default 0.
    def test_reading_the_setting(self):
        renderer = "[/Script/Engine.RendererSettings]\nr.HZBOcclusion=1\n"
        system = "[SystemSettings]\nr.HZBOcclusion=0\n"
        self.assertEqual(project_settings.hzb_occlusion_in(renderer), 1)
        self.assertEqual(project_settings.hzb_occlusion_in(renderer + system), 0)
        self.assertIsNone(project_settings.hzb_occlusion_in("[SystemSettings]\nr.Other=1\n"))
        self.assertIsNone(project_settings.hzb_occlusion_in(None))
        with mock.patch.object(project_settings, "engine_ini", lambda: renderer):
            self.assertEqual(project_settings.hzb_occlusion(), 1)
        library = type("SystemLibrary", (), {"get_console_variable_int_value": staticmethod(lambda name: 2)})
        with mock.patch.object(project_settings, "engine_ini", lambda: None), \
                mock.patch.object(project_settings.unreal, "SystemLibrary", library, create=True):
            self.assertEqual(project_settings.hzb_occlusion(), 2)
        with mock.patch.object(project_settings, "engine_ini", lambda: None), \
                mock.patch.object(project_settings.unreal, "SystemLibrary", object(), create=True):
            self.assertEqual(project_settings.hzb_occlusion(), 0)


if __name__ == "__main__":
    unittest.main()
