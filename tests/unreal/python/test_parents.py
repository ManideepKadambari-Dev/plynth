import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

from plynth_unreal import parameters  # noqa: E402
from plynth_unreal.checks import parents as parent_check  # noqa: E402
from plynth_unreal.steps import parents  # noqa: E402

KINDS = {
    "switch": ("MaterialExpressionStaticSwitchParameter",),
    "texture": ("MaterialExpressionTextureSampleParameter2D", "MaterialExpressionTextureObjectParameter"),
    "scalar": ("MaterialExpressionScalarParameter",),
    "vector": ("MaterialExpressionVectorParameter",),
}


# Builds one blend's graph with the stand-in engine and returns the problems and the recorder.
def build(blend, functions_exist=True, refuse=()):
    recorder = fake_unreal.RECORDER
    recorder.made, recorder.links, recorder.outputs = [], [], {}
    recorder.functions_exist = functions_exist
    recorder.refuse = set(refuse)
    defaults = dict((role, object()) for role in parameters.ALL_DEFAULT_ROLES)
    problems = parents.build_graph(fake_unreal.Expression(), blend, defaults)
    return problems, recorder


# Returns the made expressions that carry a parameter name, as name to list of expressions.
def named(recorder):
    found = {}
    for made in recorder.made:
        name = made.properties.get("parameter_name")
        if name is not None:
            found.setdefault(name, []).append(made)
    return found


class TablesTest(unittest.TestCase):
    # Every parameter name is used once across the settings and the features.
    def test_names_are_unique(self):
        everything = [p.name for p in parameters.SETTINGS.params]
        everything += [feature.switch for feature in parameters.FEATURES.values()]
        for feature in parameters.FEATURES.values():
            everything += [p.name for p in feature.params]
        self.assertEqual(len(everything), len(set(everything)))
        for blend in parameters.PARENTS:
            for name in parameters.expected_parameters(blend):
                self.assertTrue(name.isidentifier(), name)

    # Each feature has its own switch, off by default, and the parameters the plan names.
    def test_features_have_their_parameters(self):
        wanted = {
            "UseHeight": {"HeightMap", "HeightScale", "ParallaxSteps"},
            "UseEmissive": {"UseEmissiveMap", "EmissiveMap", "EmissiveColor", "EmissiveStrength"},
            "UseDetailNormal": {"DetailNormalMap", "DetailTiling", "DetailNormalStrength"},
            "UseMacroVariation": {"MacroVariationMap", "MacroScale", "MacroStrength", "MacroInWorld", "MacroWorldSize"},
            "UsePackedORM": {"ORMMap"},
            "UseSubsurface": {"SubsurfaceColor", "SubsurfaceOpacity"},
            "UseClearCoat": {"ClearCoat", "ClearCoatRoughness"},
            "UseRefraction": {"RefractionIOR"},
            "UseWeathering": {"DirtColor", "DirtStrength", "StreakColor", "StreakStrength", "WearColor", "WearStrength"},
        }
        found = dict((f.switch, set(p.name for p in f.params)) for f in parameters.FEATURES.values())
        self.assertEqual(found, wanted)
        self.assertEqual(parameters.default_of("RefractionIOR"), 1.5)
        for switch in wanted:
            self.assertIs(parameters.default_of(switch), False)

    # The settings of the plan are all there with neutral defaults.
    def test_settings(self):
        names = [p.name for p in parameters.SETTINGS.params]
        for name in ("UseWorldMapping", "WorldTileSize", "Tiling", "Offset", "Rotation", "Tint", "RoughnessScale",
                     "MetallicScale", "NormalStrength", "OcclusionStrength"):
            self.assertIn(name, names)
        self.assertEqual(parameters.default_of("Tiling")[:2], (1.0, 1.0))
        self.assertEqual(parameters.default_of("Tint")[:3], (1.0, 1.0, 1.0))
        self.assertIs(parameters.default_of("UseWorldMapping"), False)

    # The parent for a blend only has the features meant for it.
    def test_blend_features(self):
        self.assertIn("UseRefraction", parameters.expected_parameters("translucent"))
        self.assertNotIn("UseRefraction", parameters.expected_parameters("opaque"))
        self.assertNotIn("UseSubsurface", parameters.expected_parameters("translucent"))
        self.assertNotIn("OpacityMap", parameters.expected_parameters("opaque"))
        self.assertIn("OpacityMap", parameters.expected_parameters("masked"))

    # Every sampler role has a default texture.
    def test_default_roles(self):
        for role in parameters.roles_used():
            self.assertIn(role, parameters.ALL_DEFAULT_ROLES)

    # The noise is the same every time, fills its size and uses more than one grey.
    def test_noise(self):
        first = parameters.noise_values(64, 7)
        self.assertEqual(first, parameters.noise_values(64, 7))
        self.assertEqual(len(first), 64 * 64)
        self.assertTrue(0 <= min(first) and max(first) <= 255)
        self.assertGreater(len(set(first)), 20)
        self.assertNotEqual(first, parameters.noise_values(64, 8))

    # Parents made by the earlier versions are rebuilt.
    def test_graph_version(self):
        self.assertNotIn(parents.GRAPH_VERSION, ("parent-graph-1", "parent-graph-2"))

    # Weathering is for the opaque and masked parents, not glass.
    def test_weathering_blends(self):
        self.assertIn("UseWeathering", parameters.expected_parameters("opaque"))
        self.assertIn("UseWeathering", parameters.expected_parameters("masked"))
        self.assertNotIn("UseWeathering", parameters.expected_parameters("translucent"))

    # The detail normal is the same every time, repeats at its edges, points mostly up and has bumps.
    def test_detail_normal(self):
        size = parameters.DEFAULT_DETAIL_NORMAL["size"]
        first = parameters.detail_normal_values(size, 11, 2.0)
        self.assertEqual(first, parameters.detail_normal_values(size, 11, 2.0))
        self.assertEqual(len(first), size * size)
        self.assertTrue(all(0 <= part <= 255 for colour in first for part in colour))
        self.assertTrue(all(colour[2] > 128 for colour in first))
        self.assertGreater(len(set(first)), 20)
        flat = parameters.detail_normal_values(size, 11, 0.0)
        self.assertEqual(set(flat), {(128, 128, 255)})
        self.assertIn("detail_normal", parameters.ALL_DEFAULT_ROLES)
        roles = [entry[0] for entry in parents.default_plan()]
        self.assertIn("detail_normal", roles)
        self.assertEqual(len(roles), len(set(roles)))


class GraphTest(unittest.TestCase):
    # Every expected parameter is made by exactly one node of the right kind, and no other parameter exists.
    def test_one_node_per_parameter(self):
        for blend in parameters.PARENTS:
            problems, recorder = build(blend)
            self.assertEqual(problems, [], blend)
            found = named(recorder)
            expected = parameters.expected_parameters(blend)
            self.assertEqual(sorted(found), sorted(expected), blend)
            for name, kind in expected.items():
                self.assertEqual(len(found[name]), 1, "%s in %s" % (name, blend))
                self.assertIn(type(found[name][0]).__name__, KINDS[kind], name)

    # Every static switch has both of its inputs connected.
    def test_switches_are_wired(self):
        for blend in parameters.PARENTS:
            _, recorder = build(blend)
            for name, nodes in named(recorder).items():
                if type(nodes[0]).__name__ != "MaterialExpressionStaticSwitchParameter":
                    continue
                inputs = [link[3] for link in recorder.links if link[2] is nodes[0]]
                self.assertIn("True", inputs, "%s in %s" % (name, blend))
                self.assertIn("False", inputs, "%s in %s" % (name, blend))

    # Each parameter feeds something, so none is made and left unused.
    def test_parameters_are_used(self):
        for blend in parameters.PARENTS:
            _, recorder = build(blend)
            feeding = set(id(link[0]) for link in recorder.links) | set(id(n) for n in recorder.outputs.values())
            for name, nodes in named(recorder).items():
                self.assertIn(id(nodes[0]), feeding, "%s in %s" % (name, blend))

    # The outputs a blend feeds are the ones it has.
    def test_outputs(self):
        _, opaque = build("opaque")
        for prop in ("MP_EMISSIVE_COLOR", "MP_SHADING_MODEL", "MP_CUSTOM_DATA_0", "MP_SUBSURFACE_COLOR"):
            self.assertIn("MaterialProperty." + prop, opaque.outputs)
        self.assertNotIn("MaterialProperty.MP_OPACITY_MASK", opaque.outputs)
        _, masked = build("masked")
        self.assertIn("MaterialProperty.MP_OPACITY_MASK", masked.outputs)
        _, glass = build("translucent")
        self.assertIn("MaterialProperty.MP_REFRACTION", glass.outputs)
        self.assertIn("MaterialProperty.MP_OPACITY", glass.outputs)
        self.assertNotIn("MaterialProperty.MP_SHADING_MODEL", glass.outputs)

    # A missing parallax function is reported, and the parent still has every parameter.
    def test_missing_parallax_function(self):
        problems, recorder = build("opaque", functions_exist=False)
        self.assertEqual(problems, ["height"])
        self.assertEqual(sorted(named(recorder)), sorted(parameters.expected_parameters("opaque")))

    # A parallax function whose inputs do not match is reported the same way.
    def test_unmatched_parallax_inputs(self):
        problems, _ = build("masked", refuse=[parameters.POM_FUNCTION["steps"]])
        self.assertEqual(problems, ["height"])


class CheckTest(unittest.TestCase):
    # Missing parameters are named, and a kind the engine cannot list is not held against the parent.
    def test_missing_parameters(self):
        found = {"switch": set(), "texture": set(), "scalar": None, "vector": set()}
        missing = parent_check.missing_parameters("opaque", found)
        self.assertIn("UseHeight", missing)
        self.assertNotIn("HeightScale", missing)
        expected = parameters.expected_parameters("opaque")
        full = dict((kind, set(n for n, k in expected.items() if k == kind)) for kind in KINDS)
        self.assertEqual(parent_check.missing_parameters("opaque", full), [])

    # The problem tag turns back into feature names.
    def test_fallen_features(self):
        self.assertEqual(parent_check.fallen_features("height,x"), ["height", "x"])
        self.assertEqual(parent_check.fallen_features(""), [])

    # Every switch the check turns on is a parameter of its parent.
    def test_switches_for_the_check(self):
        for blend in parameters.PARENTS:
            for switch in parameters.feature_switches(blend).values():
                self.assertIn(switch, parameters.expected_parameters(blend))


if __name__ == "__main__":
    unittest.main()
