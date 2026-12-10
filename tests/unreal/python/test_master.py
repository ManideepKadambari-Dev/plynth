import os
import sys
import types
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

from plynth_unreal import master as master_graph  # noqa: E402
from plynth_unreal import parameters, virtual_textures  # noqa: E402
from plynth_unreal.checks import master as master_check  # noqa: E402
from plynth_unreal.steps import master as master_step  # noqa: E402

if not hasattr(virtual_textures, "key"):
    virtual_textures.key = lambda: "vt0"
if not hasattr(virtual_textures, "sampler"):
    virtual_textures.sampler = lambda channel, virtual=True: None

KINDS = {
    "switch": ("MaterialExpressionStaticSwitchParameter",),
    "texture": ("MaterialExpressionTextureSampleParameter2D", "MaterialExpressionTextureObjectParameter"),
    "scalar": ("MaterialExpressionScalarParameter",),
    "vector": ("MaterialExpressionVectorParameter",),
}


# Builds the master graph with the stand-in engine and returns the problems and the recorder.
def build(mode=master_graph.MODE_OVERRIDE, functions_exist=True, refuse=()):
    recorder = fake_unreal.RECORDER
    recorder.made, recorder.links, recorder.outputs = [], [], {}
    recorder.functions_exist = functions_exist
    recorder.refuse = set(refuse)
    defaults = dict((role, object()) for role in parameters.ALL_DEFAULT_ROLES)
    problems = master_graph.build_graph(fake_unreal.Expression(), defaults, mode)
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
        everything = [p.name for p in parameters.SETTINGS.params + parameters.VARIATION.params]
        everything += [feature.switch for feature in parameters.FEATURES.values()]
        for feature in parameters.FEATURES.values():
            everything += [p.name for p in feature.params]
        self.assertEqual(len(everything), len(set(everything)))
        for name in parameters.expected_parameters():
            self.assertTrue(name.isidentifier(), name)

    # Each feature has its own switch, off by default, and the parameters of the plan's table.
    def test_features_have_their_parameters(self):
        wanted = {
            "UseHeight": {"HeightMap", "HeightScale", "ParallaxSteps", "HeightMidlevel"},
            "UseDisplacement": {"DisplacementMagnitude", "DisplacementCenter"},
            "UseEmissive": {"UseEmissiveMap", "EmissiveMap", "EmissiveColor", "EmissiveStrength"},
            "UseDetailNormal": {"DetailNormalMap", "DetailTiling", "DetailNormalStrength"},
            "UseMacroVariation": {"MacroVariationMap", "MacroScale", "MacroStrength", "MacroInWorld", "MacroWorldSize"},
            "UsePackedORM": {"ORMMap"},
            "UseTransmission": {"UseTransmissionMap", "TransmissionMap", "Transmission", "RefractionIOR"},
            "UseSubsurface": {"SubsurfaceColor", "SubsurfaceOpacity", "UseSubsurfaceMap", "SubsurfaceMap",
                              "SubsurfaceRadiusMap", "SubsurfaceScale"},
            "UseSheen": {"UseSheenMap", "SheenMap", "SheenTintMap", "SheenRoughnessMap", "Sheen", "SheenTint",
                         "SheenRoughness"},
            "UseClearCoat": {"ClearCoat", "ClearCoatRoughness", "UseClearCoatMap", "ClearCoatMap",
                             "ClearCoatRoughnessMap", "UseClearCoatNormal", "ClearCoatNormalMap"},
            "UseSpecular": {"UseSpecularMap", "SpecularMap", "Specular"},
            "UseWeathering": {"DirtColor", "DirtStrength", "StreakColor", "StreakStrength", "WearColor", "WearStrength"},
            "UseShapeWear": set(),
            "UseInteriorMapping": {"InteriorAtlas", "InteriorGrid", "InteriorRoomSize", "InteriorLight",
                                   "InteriorReflection"},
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

    # The one master has every parameter of every blend.
    def test_one_master(self):
        names = parameters.expected_parameters()
        self.assertEqual(parameters.MASTER_NAME, "M_Plynth_Master")
        for name in ("OpacityMap", "UseTransmission", "UseSubsurface", "UseWeathering", "UseSheen"):
            self.assertIn(name, names)

    # Every extra channel of the file has a map parameter in the master, except the one that is reported.
    def test_extra_channels_have_parameters(self):
        names = parameters.expected_parameters()
        for channel, (switch, parameter) in parameters.EXTRA_MAPS.items():
            self.assertEqual(names[parameter], "texture", channel)
            if switch is not None:
                self.assertEqual(names[switch], "switch", channel)
        self.assertEqual(parameters.UNMAPPED_CHANNELS, ("specular_tint",))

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

    # The master is rebuilt when the graph version or the virtual texture setting changes.
    def test_master_key(self):
        from plynth_unreal.context import value_hash
        first = master_graph.master_key(value_hash, master_graph.MODE_OVERRIDE)
        self.assertNotEqual(first, master_graph.master_key(value_hash, master_graph.MODE_EXPRESSION))
        saved = virtual_textures.key
        virtual_textures.key = lambda: "vt1"
        try:
            self.assertNotEqual(first, master_graph.master_key(value_hash, master_graph.MODE_OVERRIDE))
        finally:
            virtual_textures.key = saved

    # Weathering is for the opaque and masked blends, not glass.
    def test_weathering_blends(self):
        self.assertEqual(parameters.WEATHERING_BLENDS, ("opaque", "masked"))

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
        roles = [entry[0] for entry in master_step.default_plan()]
        self.assertIn("detail_normal", roles)
        self.assertEqual(len(roles), len(set(roles)))


class GraphTest(unittest.TestCase):
    # Every expected parameter is made by nodes of the right kind, and no other parameter exists. A value or
    # texture parameter is one node; a switch is one node for each place it picks, all with the same name.
    def test_one_node_per_parameter(self):
        for mode in (master_graph.MODE_OVERRIDE, master_graph.MODE_EXPRESSION):
            problems, recorder = build(mode)
            self.assertEqual(problems, [], mode)
            found = named(recorder)
            expected = parameters.expected_parameters()
            self.assertEqual(sorted(found), sorted(expected), mode)
            for name, kind in expected.items():
                if kind != "switch":
                    self.assertEqual(len(found[name]), 1, "%s in %s" % (name, mode))
                for node in found[name]:
                    self.assertIn(type(node).__name__, KINDS[kind], name)

    # Every static switch node has both of its inputs connected.
    def test_switches_are_wired(self):
        _, recorder = build()
        for name, nodes in named(recorder).items():
            for node in nodes:
                if type(node).__name__ != "MaterialExpressionStaticSwitchParameter":
                    continue
                inputs = [link[3] for link in recorder.links if link[2] is node]
                self.assertIn("True", inputs, name)
                self.assertIn("False", inputs, name)

    # No input of any node is fed by two different sources. The engine keeps only the last link, so a second one
    # would take the input away from the first (a shared UsePackedORM switch made every surface metallic and glass
    # opaque).
    def test_no_input_is_fed_twice(self):
        for mode in (master_graph.MODE_OVERRIDE, master_graph.MODE_EXPRESSION):
            _, recorder = build(mode)
            seen = {}
            for source, output, target, target_input in recorder.links:
                key = (id(target), target_input)
                name = target.properties.get("parameter_name", type(target).__name__)
                if key in seen:
                    self.assertEqual(seen[key], (id(source), output), "%s input %r in %s" % (name, target_input, mode))
                seen[key] = (id(source), output)

    # Each parameter feeds something, so none is made and left unused.
    def test_parameters_are_used(self):
        _, recorder = build()
        feeding = set(id(link[0]) for link in recorder.links) | set(id(n) for n in recorder.outputs.values())
        for name, nodes in named(recorder).items():
            self.assertIn(id(nodes[0]), feeding, name)

    # The master feeds every output its features need.
    def test_outputs(self):
        _, recorder = build()
        for prop in ("MP_EMISSIVE_COLOR", "MP_OPACITY_MASK", "MP_OPACITY", "MP_REFRACTION", "MP_SPECULAR",
                     "MP_SUBSURFACE_COLOR", "MP_CUSTOM_DATA_0", "MP_CUSTOM_DATA_1", "MP_DISPLACEMENT"):
            self.assertIn("MaterialProperty." + prop, recorder.outputs)
        self.assertNotIn("MaterialProperty.MP_SHADING_MODEL", recorder.outputs)

    # In the expression mode the master picks the shading model itself, from its switches.
    def test_expression_mode_feeds_the_shading_model(self):
        problems, recorder = build(master_graph.MODE_EXPRESSION)
        self.assertEqual(problems, [])
        self.assertIn("MaterialProperty.MP_SHADING_MODEL", recorder.outputs)

    # A missing parallax function is reported, and the master still has every parameter.
    def test_missing_parallax_function(self):
        problems, recorder = build(functions_exist=False)
        self.assertEqual(problems, ["height"])
        self.assertEqual(sorted(named(recorder)), sorted(parameters.expected_parameters()))

    # A parallax function whose inputs do not match is reported the same way.
    def test_unmatched_parallax_inputs(self):
        problems, _ = build(refuse=[parameters.POM_FUNCTION["steps"]])
        self.assertEqual(problems, ["height"])


class Overrides:
    # A property set that keeps what it is given, as the engine's struct does.
    def __init__(self, keeps):
        self.keeps = keeps
        self.values = {}

    def set_editor_property(self, name, value):
        if self.keeps:
            self.values[name] = value

    def get_editor_property(self, name):
        return self.values[name]


class Scratch:
    # A scratch material instance with property overrides.
    def __init__(self, keeps):
        self.overrides = Overrides(keeps)

    def get_editor_property(self, name):
        return self.overrides

    def set_editor_property(self, name, value):
        pass


class OverrideTest(unittest.TestCase):
    # Runs the probe with a scratch object the test supplies.
    def probe(self, make):
        unreal = sys.modules["unreal"]
        unreal.new_object = make
        try:
            with mock.patch.object(master_graph.ue, "warn"):
                return master_graph.override_available()
        finally:
            del unreal.new_object

    # The probe says yes when the shading model reads back after it is set.
    def test_override_available_when_it_reads_back(self):
        self.assertTrue(self.probe(lambda cls: Scratch(True)))

    # The probe says no when the value does not stay, or the engine cannot make the scratch object.
    def test_override_unavailable(self):
        self.assertFalse(self.probe(lambda cls: Scratch(False)))

        def fail(cls):
            raise RuntimeError("no")
        self.assertFalse(self.probe(fail))


class CheckTest(unittest.TestCase):
    # Missing parameters are named, and a kind the engine cannot list is not held against the master.
    def test_missing_parameters(self):
        found = {"switch": set(), "texture": set(), "scalar": None, "vector": set()}
        missing = master_check.missing_parameters(found)
        self.assertIn("UseHeight", missing)
        self.assertNotIn("HeightScale", missing)
        expected = parameters.expected_parameters()
        full = dict((kind, set(n for n, k in expected.items() if k == kind)) for kind in KINDS)
        self.assertEqual(master_check.missing_parameters(full), [])

    # Every switch the check turns on is a parameter of the master.
    def test_switches_for_the_check(self):
        for switch in parameters.feature_switches().values():
            self.assertIn(switch, parameters.expected_parameters())


if __name__ == "__main__":
    unittest.main()
