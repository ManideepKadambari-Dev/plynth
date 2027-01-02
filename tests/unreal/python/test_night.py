import hashlib
import math
import os
import sys
import types
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import instance_plan, looks, night, parameters, shader_budget  # noqa: E402
from plynth_unreal import master as master_graph  # noqa: E402
from plynth_unreal.checks import night as night_check  # noqa: E402

# The material code texts of 0.5.4, by their SHA-1, so the day look of the rooms and the variation cannot change.
CODE_0_5_4 = {"INTERIOR_CODE": "aa11dd0c2542ed7228b3e76e853eca59f1bdcad2",
              "VARIATION_CODE": "bc4198196ce53c3e48fd7be88d08c702ebbb4318"}

# Stands for MPC_Plynth in the graph.
COLLECTION = object()


# A scalar parameter of a collection, as the engine's struct reads.
def scalar(name, value):
    made = unreal.CollectionScalarParameter()
    made.set_editor_property("parameter_name", name)
    made.set_editor_property("default_value", value)
    return made


class Collection:
    # A material parameter collection with its scalar parameters.
    def __init__(self, scalars=()):
        self.props = {"scalar_parameters": list(scalars)}

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = list(value)

    def get_name(self):
        return "MPC_Plynth"


# Returns a context that records what it claims.
def context():
    claimed = []
    ctx = types.SimpleNamespace(claimed=claimed)
    ctx.claim_shared = lambda asset, path, action, tag: claimed.append((path, action, tag))
    return ctx


# Returns the scalar names and values of a collection.
def values_of(collection):
    return dict((str(item.get_editor_property("parameter_name")), item.get_editor_property("default_value"))
                for item in collection.get_editor_property("scalar_parameters"))


class CollectionTests(unittest.TestCase):
    # Runs ensure_mpc with the asset store given as path to asset, and asset tools that make a new collection.
    def ensure(self, store, ctx=None, refuse=False):
        ctx = ctx or context()
        made = []

        def create(name, folder, cls, factory):
            if refuse:
                return None
            collection = Collection()
            made.append((folder + "/" + name, collection))
            store[folder + "/" + name] = collection
            return collection
        tools = types.SimpleNamespace(create_asset=create)
        helpers = types.SimpleNamespace(get_asset_tools=lambda: tools)
        with mock.patch.object(night.ue, "load", lambda path: store.get(path)), \
                mock.patch.object(night.ue, "make_folder", lambda path: None), \
                mock.patch.object(night.ue, "warn", lambda message: None), \
                mock.patch.object(unreal, "AssetToolsHelpers", helpers, create=True):
            return night.ensure_mpc(ctx), ctx, made

    # The contract names: the path, the two parameters and their defaults.
    def test_contract(self):
        self.assertEqual(night.MPC_PATH, "/Game/Plynth/Classes/MPC_Plynth")
        self.assertEqual(night.SCALARS, {"NightAmount": 0.0, "LitShare": 0.6})

    # The first send makes the collection with day and 60 percent of windows lit, and claims it as shared.
    def test_made_the_first_time(self):
        collection, ctx, made = self.ensure({})
        self.assertEqual([path for path, _ in made], [night.MPC_PATH])
        self.assertEqual(values_of(collection), {"NightAmount": 0.0, "LitShare": 0.6})
        self.assertEqual(ctx.claimed, [(night.MPC_PATH, "created", night.TAG)])

    # A collection that is there keeps the user's values and extra parameters; only a missing one is added.
    def test_user_values_are_kept(self):
        mine = Collection([scalar("NightAmount", 0.8), scalar("Rain", 1.0)])
        collection, ctx, made = self.ensure({night.MPC_PATH: mine})
        self.assertIs(collection, mine)
        self.assertEqual(made, [])
        self.assertEqual(values_of(mine), {"NightAmount": 0.8, "Rain": 1.0, "LitShare": 0.6})
        self.assertEqual(ctx.claimed, [(night.MPC_PATH, "updated", night.TAG)])
        again, second, _ = self.ensure({night.MPC_PATH: mine})
        self.assertIs(again, mine)
        self.assertEqual(second.claimed, [(night.MPC_PATH, "unchanged", night.TAG)])

    # A second call in the same send returns the same collection without claiming it again.
    def test_once_per_send(self):
        store = {}
        first, ctx, _ = self.ensure(store)
        second, ctx, made = self.ensure(store, ctx)
        self.assertIs(first, second)
        self.assertEqual(made, [])
        self.assertEqual(len(ctx.claimed), 1)

    # An engine that makes no collection gives None, so the master keeps the day look.
    def test_engine_without_a_collection(self):
        collection, ctx, _ = self.ensure({}, refuse=True)
        self.assertIsNone(collection)
        self.assertEqual(ctx.claimed, [])


# Builds the master with the stand-in engine and returns the recorder.
def build(collection=COLLECTION):
    recorder = fake_unreal.RECORDER
    recorder.made, recorder.links, recorder.outputs = [], [], {}
    recorder.functions_exist = True
    recorder.refuse = set()
    defaults = dict((role, object()) for role in parameters.ALL_DEFAULT_ROLES)
    master_graph.build_graph(fake_unreal.Expression(), defaults, master_graph.MODE_OVERRIDE, collection)
    return recorder


# Returns the source feeding an input of a node.
def source(recorder, target, name):
    found = [link[0] for link in recorder.links if link[2] is target and link[3] == name]
    return found[0] if found else None


# Returns the parameter name of a node, or its class name.
def label(node):
    return node.properties.get("parameter_name") or type(node).__name__


# Returns every parameter name read by a node and the nodes before it.
def reads(recorder, node, seen=None):
    seen = seen if seen is not None else set()
    if id(node) in seen:
        return set()
    seen.add(id(node))
    found = {label(node)}
    for link in recorder.links:
        if link[2] is node:
            found |= reads(recorder, link[0], seen)
    return found


class GraphTests(unittest.TestCase):
    # With UseNightWindows off, the glow is the one of 0.5.4: the room picture times InteriorLight for an interior
    # window, the material's own glow for everything else.
    def test_switch_off_gives_the_old_glow(self):
        recorder = build()
        glow = recorder.outputs["MaterialProperty.MP_EMISSIVE_COLOR"]
        self.assertEqual(label(glow), "UseInteriorMapping")
        room, own = source(recorder, glow, "True"), source(recorder, glow, "False")
        for switch in (room, own):
            self.assertEqual(label(switch), "UseNightWindows")
        old_room = source(recorder, room, "False")
        self.assertEqual(type(old_room).__name__, "MaterialExpressionMultiply")
        self.assertIn("InteriorLight", reads(recorder, old_room))
        old_own = source(recorder, own, "False")
        self.assertEqual(label(old_own), "UseEmissive")
        for node in (old_room, old_own):
            found = reads(recorder, node)
            for name in ("NightAmount", "LitShare", "NightLitGlow", "NightWindowColor", "UseNightWindows"):
                self.assertNotIn(name, found)

    # The night code reads NightAmount and LitShare from the collection and its glow parameters from the instance.
    def test_night_code_reads_the_collection(self):
        recorder = build()
        code = [n for n in recorder.made if n.properties.get("description") == "Plynth night"]
        self.assertEqual(len(code), 1)
        fed = dict((link[3], link[0]) for link in recorder.links if link[2] is code[0])
        for name, parameter in (("Night", "NightAmount"), ("Share", "LitShare")):
            self.assertEqual(type(fed[name]).__name__, "MaterialExpressionCollectionParameter")
            self.assertIs(fed[name].properties["collection"], COLLECTION)
            self.assertEqual(fed[name].properties["parameter_name"], parameter)
        self.assertEqual(label(fed["Glow"]), "NightLitGlow")
        self.assertEqual(label(fed["Dark"]), "NightDarkGlow")
        # A pane of the building glass brings its window's baked value in V of the leaf marks map, read only on a component
        # that says its mesh has the marks; on any other the factor is 0 and the value is worked out by the pixel.
        self.assertEqual(type(fed["Win"]).__name__, "MaterialExpressionMultiply")
        factors = [link[0] for link in recorder.links if link[2] is fed["Win"]]
        self.assertEqual(sorted(type(node).__name__ for node in factors),
                         ["MaterialExpressionComponentMask", "MaterialExpressionScalarParameter"])
        self.assertIn(fed["Known"], factors)
        self.assertEqual(label(fed["Known"]), "PlynthRoomKnown")
        self.assertIn("bool known = Win >= 0.5;", master_graph.NIGHT_CODE)
        self.assertIn("float value = Win - 1.0;", master_graph.NIGHT_CODE)

    # At night a lit room is tinted by the warm window colour of the far glass, by the night code's window share, so
    # At night the room picture of an interior window takes no moonlight as a surface: its base colour fades with
    # NightAmount behind the UseNightWindows switch, so unlit rooms read dim and lit ones keep their warm glow. With
    # the switch off it takes the light as before.
    def test_room_picture_takes_no_moonlight_at_night(self):
        recorder = build()
        base = recorder.outputs["MaterialProperty.MP_BASE_COLOR"]
        self.assertEqual(label(base), "UseInteriorMapping")
        found = reads(recorder, source(recorder, base, "True"))
        self.assertIn("NightAmount", found)
        self.assertIn("UseNightWindows", found)
        self.assertIn("InteriorReflection", found)
        day = [n for n in recorder.made if label(n) == "UseNightWindows" and
               type(source(recorder, n, "False")).__name__ == "MaterialExpressionConstant" and
               source(recorder, n, "False").properties["r"] == 1.0]
        self.assertEqual(len(day), 1)
        self.assertEqual(type(source(recorder, day[0], "True")).__name__, "MaterialExpressionOneMinus")

    # near and far windows match; each lit window glows 0.7 to 1.3 times NightLitGlow by its own hash.
    def test_lit_rooms_glow_warm_and_vary(self):
        recorder = build()
        glow = recorder.outputs["MaterialProperty.MP_EMISSIVE_COLOR"]
        night_room = source(recorder, source(recorder, glow, "True"), "True")
        tint = source(recorder, night_room, "B")
        self.assertEqual(type(tint).__name__, "MaterialExpressionLinearInterpolate")
        self.assertEqual(type(source(recorder, tint, "A")).__name__, "MaterialExpressionConstant3Vector")
        self.assertEqual(label(source(recorder, tint, "B")), "NightWindowColor")
        self.assertIn("Plynth night", [n.properties.get("description") for n in recorder.made])
        self.assertIn("Glow * (0.7 + 0.6 * frac(h * 7.31))", master_graph.NIGHT_CODE)
        self.assertEqual(parameters.default_of("NightLitGlow"), 0.3)
        red, green, blue = parameters.default_of("NightWindowColor")[:3]
        self.assertTrue(red > green > blue)

    # Without the collection the night code reads the day values, so nothing lights up.
    def test_day_values_without_the_collection(self):
        recorder = build(None)
        code = [n for n in recorder.made if n.properties.get("description") == "Plynth night"][0]
        night_input = source(recorder, code, "Night")
        self.assertEqual(type(night_input).__name__, "MaterialExpressionConstant")
        self.assertEqual(night_input.properties["r"], 0.0)

    # At a NightAmount of 0 the code gives exactly 1 for the room and 0 for the window glow before any maths, so
    # the day picture is the one of 0.5.4 pixel for pixel; and the older code texts are unchanged.
    def test_day_is_unchanged(self):
        first = [line.strip() for line in master_graph.NIGHT_CODE.strip().splitlines()][0]
        self.assertEqual(first, "if (Night <= 0.0) return float2(1.0, 0.0);")
        for name, digest in CODE_0_5_4.items():
            text = getattr(master_graph, name)
            self.assertEqual(hashlib.sha1(text.encode("utf-8")).hexdigest(), digest, name)

    # The far glass and the interior windows turn the night on, the other materials leave it off, and the switch
    # has its reason on the budget list.
    def test_plans_and_budget(self):
        glass = {"values": {"base_color": [0.9, 0.95, 1.0]}}
        wanted = {"switches": {"UseTransmission": True}, "textures": {}, "scalars": {}, "vectors": {},
                  "two_sided": False, "overrides": {"blend": "translucent", "model": "standard", "two_sided": False}}
        self.assertTrue(instance_plan.opaque_glass_plan(glass, wanted)["switches"]["UseNightWindows"])
        self.assertNotIn("UseNightWindows", wanted["switches"])
        self.assertIn("UseNightWindows", shader_budget.STATIC_SWITCHES)
        self.assertEqual(shader_budget.unlisted_switches(shader_budget.table_switches()), [])
        self.assertIs(parameters.default_of("UseNightWindows"), False)


# The lit choice of the night code, in Python, to check the formula: a cell's place, the side it faces (one of 64
# directions) and the seed, with the code's integer hash in 32 bits.
def lit(cell_x, cell_y, normal, seed, share):
    mask = 0xFFFFFFFF
    side = (int(math.floor(math.atan2(normal[1], normal[0]) * 10.18591636 + 0.5)) + 64) % 64
    value = (((cell_x + 65536) & mask) * 73856093) & mask
    value ^= (((cell_y + 65536) & mask) * 19349663) & mask
    value ^= (side * 83492791) & mask
    value ^= value >> 13
    value = (value * 1540483477) & mask
    value ^= value >> 15
    shift = seed[1] * 7.31 + seed[2] * 3.77
    value = (value & 16777215) / 16777216.0 + shift - math.floor(shift)
    return (value - math.floor(value)) < share


class FormulaTests(unittest.TestCase):
    # About LitShare of the windows are lit, none at a share of 0 and all at 1.
    def test_share(self):
        cells = [(x, y) for x in range(-40, 40) for y in range(0, 8)]
        seed = (0.3, 0.61, 0.17)
        count = sum(lit(x, y, (1.0, 0.0), seed, 0.6) for x, y in cells)
        self.assertAlmostEqual(count / float(len(cells)), 0.6, delta=0.08)
        self.assertEqual(sum(lit(x, y, (1.0, 0.0), seed, 0.0) for x, y in cells), 0)
        self.assertEqual(sum(lit(x, y, (1.0, 0.0), seed, 1.0) for x, y in cells), len(cells))

    # A room seen from the front and the same cell seen from the side are lit apart, and so are two copies: a copy's
    # seed shifts every window's value, as the far version's glow does, so copies whose shifts lie apart differ.
    def test_front_side_and_copies_differ(self):
        cells = [(x, y) for x in range(0, 40) for y in range(0, 4)]
        seed = (0.3, 0.61, 0.17)
        front = [lit(x, y, (1.0, 0.0), seed, 0.5) for x, y in cells]
        side = [lit(x, y, (0.0, 1.0), seed, 0.5) for x, y in cells]
        other = [lit(x, y, (1.0, 0.0), (0.3, 0.5, 0.0), 0.5) for x, y in cells]
        self.assertGreater(sum(a != b for a, b in zip(front, side)), len(cells) // 4)
        self.assertGreater(sum(a != b for a, b in zip(front, other)), len(cells) // 4)

    # The glass twin and the far version shift a window's value by the same seed, so they light the same windows.
    def test_near_and_far_shift_alike(self):
        from plynth_unreal.steps import far_proxy
        self.assertIn("frac(dot(seed.yz, float2(7.31, 3.77)))", far_proxy.GLOW_CODE)
        self.assertIn("frac(dot(Seed.yz, float2(7.31, 3.77)))", master_graph.NIGHT_CODE)
        self.assertNotIn("131.0", master_graph.NIGHT_CODE)

    # A pane's side comes from its own flat face turned to the camera, not from the smoothed vertex normal, and its
    # value from an integer hash, so one pane never mixes lit and dark pixels.
    def test_one_value_for_a_pane(self):
        code = master_graph.NIGHT_CODE
        self.assertIn("cross(ddy(Pos), ddx(Pos))", code)
        self.assertIn("dot(face, Cam) < 0.0", code)
        self.assertNotIn("Nrm", code)
        self.assertNotIn("sin(dot(", code)
        self.assertTrue(lit(3, 1, (1.0, 0.0), (0.0, 0.0, 0.0), 1.0))
        tilted = [lit(x, 1, (1.0, 0.03), (0.0, 0.2, 0.4), 0.5) for x in range(40)]
        self.assertEqual(tilted, [lit(x, 1, (1.0, 0.0), (0.0, 0.2, 0.4), 0.5) for x in range(40)])


class Library:
    # The static switch values of instances, by instance name.
    def __init__(self, switches):
        self.switches = switches

    def get_material_instance_static_switch_parameter_value(self, instance, name):
        return self.switches.get(instance.get_name(), {}).get(name, False)


class Named:
    # An asset with a name.
    def __init__(self, name):
        self.name = name

    def get_name(self):
        return self.name


class CheckTests(unittest.TestCase):
    # Runs the night check with the store, the instances and their switches given.
    def run_check(self, store, instances, switches, pack=True, tags=None):
        ctx = types.SimpleNamespace(pack=pack, master_folder="/Game/Plynth/Library/Master", instances=instances)
        material_class = type("Material", (), {})
        if "/Game/Plynth/Library/Master/M_Plynth_Master" in store:
            store["/Game/Plynth/Library/Master/M_Plynth_Master"] = material_class()
        with mock.patch.object(night_check.ue, "load", lambda path: store.get(path)), \
                mock.patch.object(night_check.ue, "get_tag", lambda asset, tag: (tags or {}).get(tag, "")), \
                mock.patch.object(unreal, "Material", material_class, create=True), \
                mock.patch.object(unreal, "MaterialEditingLibrary", Library(switches)):
            return night_check.run(ctx)

    # The check is registered under the id the result schema has.
    def test_registered(self):
        from plynth_unreal.registry import CHECKS
        self.assertIn("night", [entry.id for entry in CHECKS.ordered()])

    # A good send passes and counts the far glass and interior window materials.
    def test_pass(self):
        collection = Collection([scalar("NightAmount", 0.0), scalar("LitShare", 0.6)])
        instances = {looks.variant_key("glass", looks.FAR): Named("MI_glass_Far"),
                     looks.variant_key("glass", looks.INTERIOR): Named("MI_glass_Interior"),
                     "brick": Named("MI_brick")}
        switches = {"MI_glass_Far": {"UseNightWindows": True}, "MI_glass_Interior": {"UseNightWindows": True}}
        status, message = self.run_check({night.MPC_PATH: collection,
                                          "/Game/Plynth/Library/Master/M_Plynth_Master": None}, instances, switches)
        self.assertEqual(status, "pass", message)
        self.assertIn("2 far glass and interior window materials", message)

    # A far glass material with its night switch off fails, and so does a collection without LitShare.
    def test_fail(self):
        collection = Collection([scalar("NightAmount", 0.0), scalar("LitShare", 0.6)])
        instances = {looks.variant_key("glass", looks.FAR): Named("MI_glass_Far")}
        status, message = self.run_check({night.MPC_PATH: collection}, instances, {})
        self.assertEqual(status, "fail")
        self.assertIn("MI_glass_Far does not light up at night", message)
        status, message = self.run_check({night.MPC_PATH: Collection([scalar("NightAmount", 0.0)])}, {}, {})
        self.assertEqual(status, "fail")
        self.assertIn("LitShare", message)

    # A master made without the collection fails; a missing collection is a warning; no pack passes.
    def test_master_without_night_and_no_collection(self):
        collection = Collection([scalar("NightAmount", 0.0), scalar("LitShare", 0.6)])
        status, message = self.run_check({night.MPC_PATH: collection,
                                          "/Game/Plynth/Library/Master/M_Plynth_Master": None}, {}, {},
                                         tags={master_graph.TAG_MASTER_PROBLEMS: "height,night"})
        self.assertEqual(status, "fail")
        self.assertIn("day look", message)
        self.assertEqual(self.run_check({}, {}, {})[0], "warning")
        self.assertEqual(self.run_check({}, {}, {}, pack=False)[0], "pass")


if __name__ == "__main__":
    unittest.main()
