"""Issue 212: a material the engine cannot compile shows the engine's grey checker. The master's default textures
must match the samplers that read them, the master check must compile each feature with its own surface model, and
the texture binding check must name an instance that does not compile."""
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Material, Store, Texture, document, engine, material, temp_folder  # noqa: E402
from plynth_unreal import parameters, texture_settings, ue  # noqa: E402
from plynth_unreal.checks import ceilings  # noqa: E402
from plynth_unreal.checks import master as master_check  # noqa: E402
from plynth_unreal.checks import material_textures  # noqa: E402
from plynth_unreal.steps import instances  # noqa: E402
from plynth_unreal.steps import master as master_step  # noqa: E402

MASTER = "/Game/Plynth/Library/Master"
TEXTURES = "/Game/Plynth/Library/Textures"


class Stats:
    # The engine's material statistics with a number of pixel shader instructions.
    def __init__(self, count):
        self.count = count

    def get_editor_property(self, name):
        return self.count


class DefaultTextureTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Makes every default texture the way the master step does, with the channel given for a role when one is.
    def make_defaults(self, channels=None):
        for role, name, _, channel, srgb, _ in master_step.default_plan():
            texture = self.store.add(Texture(MASTER + "/" + name))
            master_step.apply_default_settings(texture, role, (channels or {}).get(role, channel), srgb)

    # Every default texture gets the compression and colour space of each sampler that reads it.
    def test_every_default_matches_its_samplers(self):
        self.make_defaults()
        ctx = fake_engine.context(self.folder)
        self.assertEqual(master_check.default_texture_problems(ctx), [])

    # The subsurface radius sampler reads linear colour, so its default must not be sRGB (the checker of issue 212).
    def test_the_linear_colour_default_is_not_srgb(self):
        self.assertEqual(parameters.DEFAULT_TEXTURES["color_linear"][2], "subsurface_radius")
        self.assertFalse(texture_settings.is_srgb(parameters.DEFAULT_TEXTURES["color_linear"][2]))

    # A default made with the settings of a colour map, as before the fix, is named with the sampler it breaks.
    def test_an_srgb_linear_default_is_named(self):
        self.make_defaults({"color_linear": "base_color"})
        ctx = fake_engine.context(self.folder)
        problems = master_check.default_texture_problems(ctx)
        self.assertEqual(len(problems), 1)
        self.assertIn("SubsurfaceRadiusMap", problems[0])
        self.assertIn("checker", problems[0])

    # A missing default texture is named too.
    def test_a_missing_default_is_named(self):
        ctx = fake_engine.context(self.folder)
        problems = master_check.default_texture_problems(ctx)
        self.assertTrue(any("T_Plynth_Default_ColorLinear" in problem for problem in problems))

    # Every texture parameter of the master is covered, the base channels and the features.
    def test_every_texture_parameter_is_covered(self):
        expected = set(name for name, kind in parameters.expected_parameters().items() if kind == "texture")
        self.assertEqual(set(master_check.sampler_defaults()), expected)


class FeatureLookTests(unittest.TestCase):
    # The compile test shows each surface model feature with its own model and glass as translucent, so a part of
    # the graph only that model reads is compiled too.
    def test_models_and_blends(self):
        looks = master_check.FEATURE_LOOKS
        self.assertEqual(looks["subsurface"]["model"], "subsurface")
        self.assertEqual(looks["sheen"]["model"], "sheen")
        self.assertEqual(looks["clear_coat"]["model"], "clear_coat")
        self.assertEqual(looks["transmission"]["blend"], "translucent")
        for name in looks:
            self.assertIn(name, parameters.FEATURES)


class CompileCheckTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))
        self.store.add(Texture(TEXTURES + "/T_Boucle_BaseColor", srgb=True,
                               compression_settings=ue.enum_value("TextureCompressionSettings", "TC_DEFAULT")))

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the instance step for a fabric with a colour map and returns the context.
    def send(self):
        entry = material("Boucle", textures={"base_color": "Textures/T_Boucle_BaseColor.png"})
        ctx = fake_engine.context(self.folder, document([entry], []))
        ctx.texture_folder = TEXTURES
        ctx.texture_assets = {"Textures/T_Boucle_BaseColor.png": "T_Boucle_BaseColor"}
        ctx.parents = {"master": self.master}
        instances.run(ctx)
        return ctx

    # Runs the texture binding check with the engine saying how many instructions each material compiles to.
    def check(self, ctx, count):
        library = sys.modules["unreal"].MaterialEditingLibrary
        with mock.patch.object(library, "get_statistics", lambda instance: Stats(count), create=True):
            return material_textures.run(ctx)

    # An instance that compiles passes.
    def test_a_compiling_instance_passes(self):
        status, message = self.check(self.send(), 120)
        self.assertEqual(status, "pass", message)

    # An instance that does not compile, which the engine draws with its checker material, fails by name.
    def test_an_instance_that_does_not_compile_fails(self):
        status, message = self.check(self.send(), 0)
        self.assertEqual(status, "fail")
        self.assertRegex(message, r"MI_Boucle_[0-9a-f]{8} does not compile")
        self.assertIn("checker", message)


class Point:
    # A vector of the engine.
    def __init__(self, x, y, z):
        self.x, self.y, self.z = x, y, z


class CeilingTests(unittest.TestCase):
    # A triangle as Unreal stores it: its edge cross product points to its back, so a ceiling drawn from below has
    # a cross product pointing up and a normal pointing down.
    DOWN = ((0.0, 0.0, 1.0), (0.0, 0.0, -1.0))

    # Room ceilings are found by their slot names, the building's own and the parts'.
    def test_slot_names(self):
        for name in ("Ceiling_r3aszkjhe", "Living_Ceiling", "ceiling", "RoofSoffit_f1_00", "SlabSoffit_f1",
                     "Soffit_f8r2bb73x_cn8kx00x4r_Canopy"):
            self.assertTrue(ceilings.CEILING_SLOT.search(name), name)
        for name in ("CeilingLight", "Floor_r3aszkjhe", "Exterior_Wall", "Fascia_f1_00", "SoffitLight"):
            self.assertFalse(ceilings.CEILING_SLOT.search(name), name)

    # Kit ceiling pieces are found by their mesh name, other kit pieces are not.
    def test_kit_ceiling_names(self):
        self.assertTrue(ceilings.KIT_CEILING.search("SM_Kit_Ceiling_50x2x9_0919aa72ca7b"))
        self.assertFalse(ceilings.KIT_CEILING.search("SM_Kit_Floor_50x2x9_f80b906daef8"))

    # A distance field setting the engine does not read back counts as unknown, not as two sided.
    def test_unread_distance_field_is_unknown(self):
        class Settings:
            def get_editor_property(self, name):
                raise AttributeError(name)

        class Tools:
            def get_lod_build_settings(self, mesh, level):
                return Settings()

        original = ceilings.ue.mesh_tools
        ceilings.ue.mesh_tools = lambda: Tools()
        try:
            self.assertIsNone(ceilings.two_sided_field(object()))
        finally:
            ceilings.ue.mesh_tools = original

    # A ceiling that faces down into its room has no faults.
    def test_a_ceiling_facing_down_passes(self):
        self.assertEqual(ceilings.faults([self.DOWN] * 4), (0, 0))

    # A ceiling whose normals point up is counted, as is one drawn from the side its normals turn away from.
    def test_a_ceiling_facing_up_is_found(self):
        up = ((0.0, 0.0, -1.0), (0.0, 0.0, 1.0))
        backwards = ((0.0, 0.0, -1.0), (0.0, 0.0, -1.0))
        self.assertEqual(ceilings.faults([self.DOWN, up, up]), (2, 0))
        self.assertEqual(ceilings.faults([backwards, self.DOWN]), (0, 1))

    # The triangles of a section are read with the first corner's normal.
    def test_section_triangles(self):
        point = Point
        vertices = [point(0, 0, 0), point(0, 1, 0), point(1, 0, 0)]
        normals = [point(0, 0, -1)] * 3
        pairs = ceilings.section_triangles(vertices, [0, 1, 2], normals)
        self.assertEqual(pairs, [((0, 0, -1), (0, 0, -1))])


if __name__ == "__main__":
    unittest.main()
