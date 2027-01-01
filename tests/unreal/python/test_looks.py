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

from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import components, instance_plan, jobfile, looks, parameters, shader_budget  # noqa: E402
from plynth_unreal import master as master_graph  # noqa: E402
from plynth_unreal import assembly  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import looks as looks_step  # noqa: E402

from test_blueprint import Template  # noqa: E402


# Returns a materials file entry of a blend with the settings the plans read.
def entry(key, blend="opaque", tile=(1.0, 1.0), mapping="uv", colour=(0.9, 0.95, 1.0)):
    return {"key": key, "material": None, "asset": None, "surface": None, "name": key, "class": "other",
            "blend": blend, "two_sided": False,
            "textures": {"base_color": None, "normal": None, "roughness": None, "metallic": None, "opacity": None,
                         "occlusion": None, "orm": None},
            "values": {"base_color": list(colour), "roughness": 0.0, "metallic": 0.0,
                       "opacity": 0.2 if blend == "translucent" else 1.0},
            "settings": {"mapping": mapping, "tiling": [1.0, 1.0], "offset": [0.0, 0.0], "rotation": 0.0,
                         "world_tile_size": list(tile), "tint": [1.0, 1.0, 1.0], "roughness_scale": 1.0,
                         "metallic_scale": 1.0, "normal_strength": 1.0, "occlusion_strength": 1.0,
                         "emissive": None}}


# Returns the looks of a job with the given parts set.
def job_looks(**parts):
    found = {"variation": None, "copies": [], "shape_wear": False, "far_glass": None, "fake_interiors": False}
    found.update(parts)
    return {"looks": found}


GLASS = {"glass_clear"}
KIT_KEYS = {"brick"}


# Runs looks.apply with plain lookups: glass_clear is see-through, brick needs the kit tiling, and every mesh without
# named materials has the slots of slots.
def apply(specs, found, slots=()):
    return looks.apply(specs, found, lambda item: list(slots), lambda key: key in GLASS, lambda key: key in KIT_KEYS)


class ReadTests(unittest.TestCase):
    # A job without looks reads as nothing to do; a variation at its defaults reads as none.
    def test_defaults(self):
        found = looks.read({})
        self.assertEqual(found, {"custom_data": None, "copies": [], "shape_wear": False, "far_glass": None,
                                 "room_colour": None, "fake_interiors": False})
        plain = looks.read(job_looks(variation={"tint": [1, 1, 1], "wear": 0, "dirt": 0, "random": 0}))
        self.assertIsNone(plain["custom_data"])

    # The variation becomes the six custom data numbers in their order; copies keep their labels.
    def test_variation(self):
        found = looks.read(job_looks(variation={"tint": [0.9, 0.8, 0.7], "wear": 0.25, "dirt": 0.5, "random": 1.0},
                                     copies=[{"label": "Villa2", "tint": [1, 1, 1], "wear": 0.0, "dirt": 0.75,
                                              "random": 0.0}],
                                     far_glass={"distance": 60}, fake_interiors=True, shape_wear=True))
        self.assertEqual(found["custom_data"], [0.9, 0.8, 0.7, 0.25, 0.5, 1.0])
        self.assertEqual(found["copies"], [{"label": "Villa2", "custom_data": [1.0, 1.0, 1.0, 0.0, 0.75, 0.0]}])
        self.assertEqual(found["far_glass"], 60.0)
        self.assertTrue(found["fake_interiors"])
        self.assertTrue(found["shape_wear"])

    # The custom data indices fit the six numbers and match the master's parameters.
    def test_indices(self):
        self.assertEqual(parameters.CUSTOM_DATA_FLOATS, len(parameters.CUSTOM_DATA_DEFAULT))
        self.assertEqual(parameters.CUSTOM_DATA_INDEX, {"PlynthVariation": 0, "PlynthDirt": 4, "PlynthRandom": 5,
                                                        "PlynthCopyValues0": 6, "PlynthCopyValues1": 10,
                                                        "PlynthCopyValues2": 14, "PlynthCopyValues3": 18,
                                                        "PlynthLeafGlass": 22, "PlynthRoomKnown": 23,
                                                        "PlynthRoomBits": 24})
        self.assertEqual(parameters.default_of("PlynthVariation"), (1.0, 1.0, 1.0, 0.0))


class ApplyTests(unittest.TestCase):
    # The Blueprint's variation goes on every mesh and instanced component, never on lights, and an assembly's own
    # custom data wins.
    def test_custom_data(self):
        specs = [bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/M", materials=["brick_plain"]),
                 bp.spec("Own", "mesh", "shell", mesh="/Game/M", custom_data=[0.5, 0.5, 0.5, 0, 0, 0]),
                 bp.spec("Light_1", "light", "props", light="point", lumens=1, color=[1, 1, 1], radius=1,
                         shadows=True)]
        found = looks.read(job_looks(variation={"tint": [0.8, 0.8, 0.8], "wear": 0.1, "dirt": 0.2, "random": 0.3}))
        out, needed = apply(specs, found)
        self.assertEqual(out[0]["values"]["custom_data"], [0.8, 0.8, 0.8, 0.1, 0.2, 0.3])
        self.assertEqual(out[1]["values"]["custom_data"], [0.5, 0.5, 0.5, 0, 0, 0])
        self.assertNotIn("custom_data", out[2]["values"])
        self.assertEqual(needed, [])
        self.assertNotIn("custom_data", specs[0]["values"], "the plan given in is not changed")

    # No looks leaves every spec as it was, so a send without them keeps every fingerprint.
    def test_nothing(self):
        specs = [bp.spec("Shell_f1_Glass", "mesh", "shell", mesh="/Game/G", materials=[])]
        out, needed = apply(specs, looks.read({}), slots=["glass_clear"])
        self.assertEqual(out, specs)
        self.assertEqual(needed, [])

    # Far glass: the glass component stops at the distance and an opaque twin takes over from there, with the glass
    # keys swapped and the other slots left to the mesh's own material, as on the component itself; slot keys read
    # from the mesh go on in slot order.
    def test_far_glass(self):
        specs = [bp.spec("Shell_f1_Glass", "mesh", "shell", mesh="/Game/G", materials=[]),
                 bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S", materials=[])]
        out, needed = looks.apply(specs, looks.read(job_looks(far_glass={"distance": 80})),
                                  lambda item: ["frame", "glass_clear"] if item["name"].endswith("Glass") else ["wall"],
                                  lambda key: key in GLASS, lambda key: False)
        self.assertEqual([item["name"] for item in out], ["Shell_f1_Glass", "Shell_f1_Glass_Far", "Shell_f1"])
        near, far, wall = out
        self.assertEqual(near["values"]["max_distance"], 8000.0)
        self.assertEqual(near["values"]["materials"], [])
        self.assertEqual(far["values"]["min_distance"], 8000.0)
        self.assertEqual(far["values"]["materials"], ["", "glass_clear@far"])
        self.assertIn("Plynth.FarGlass", far["values"]["tags"])
        self.assertIs(far["values"]["collision"], False)
        self.assertNotIn("collision", near["values"])
        self.assertNotIn("max_distance", wall["values"])
        self.assertEqual(needed, [("glass_clear", "far")])

    # The glass of a tower that goes 50 m from its middle stays see-through up to 60 m in front of it, whether Unreal
    # measures to the middle or to the edges, and the twin throws no shadow, as the glass itself throws none.
    def test_far_glass_starts_in_front_of_a_big_component(self):
        tower = bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/G", materials=[], max_draw_cm=20000.0)
        out, _ = looks.apply([tower], looks.read(job_looks(far_glass={"distance": 60})), lambda item: ["glass_clear"],
                             lambda key: key in GLASS, lambda key: False, None, lambda item: 50.0)
        glass, twin = out
        self.assertEqual((glass["values"]["max_distance"], twin["values"]["min_distance"]), (11000.0, 11000.0))
        self.assertIs(twin["values"]["cast_shadow"], False)
        out, _ = looks.apply([tower], looks.read(job_looks(far_glass={"distance": 60})), lambda item: ["glass_clear"],
                             lambda key: key in GLASS, lambda key: False, None, lambda item: 50.0, True)
        self.assertEqual((out[0]["values"]["max_distance"], out[1]["values"]["min_distance"]), (6000.0, 16000.0))

    # A glass component with a farthest draw distance, such as one the far version takes over from, keeps it: the twin
    # stops there too, and a component that stops before the far glass distance gets no twin and no far glass limit.
    def test_far_glass_keeps_the_draw_limit(self):
        near_glass = bp.spec("Shell_f1_Glass", "mesh", "shell", mesh="/Game/G", materials=[], max_draw_cm=20000.0)
        short_glass = bp.spec("Shed_Glass", "mesh", "shell", mesh="/Game/G2", materials=[], max_draw_cm=5000.0)
        out, _ = looks.apply([near_glass, short_glass], looks.read(job_looks(far_glass={"distance": 80})),
                             lambda item: ["glass_clear"], lambda key: key in GLASS, lambda key: False)
        self.assertEqual([item["name"] for item in out], ["Shell_f1_Glass", "Shell_f1_Glass_Far", "Shed_Glass"])
        glass, twin, shed = out
        self.assertEqual(glass["values"]["max_distance"], 8000.0)
        self.assertEqual((twin["values"]["min_distance"], twin["values"]["max_distance"]), (8000.0, 20000.0))
        self.assertNotIn("max_distance", shed["values"])
        self.assertNotIn("min_distance", shed["values"])

    # Issue 283: the twin of a library asset with many slots, which names no materials, changes only its glass slot;
    # every other slot keeps the mesh's own material, never one key on all of them.
    def test_far_glass_library_asset_keeps_each_slot(self):
        car = bp.spec("Lib_car_0", "mesh", "props", mesh="/Game/Car", materials=[], tags=["Library.Asset:car"])
        slots = ["seat", "seat", "paint", "glass_clear", "tyre"]
        out, needed = looks.apply([car], looks.read(job_looks(far_glass={"distance": 60})), lambda item: list(slots),
                                  lambda key: key in GLASS, lambda key: False)
        near, twin = out
        self.assertEqual(twin["values"]["materials"], ["", "", "", "glass_clear@far", ""])
        self.assertNotIn("slots", twin["values"])
        self.assertEqual(near["values"]["materials"], [])
        self.assertEqual(twin["values"]["min_distance"], 6000.0)
        self.assertEqual(near["values"]["max_distance"], 6000.0)
        self.assertEqual(needed, [("glass_clear", "far")])

    # A component that names its materials by slot keeps them on its twin, with only the glass swapped.
    def test_far_glass_named_slots(self):
        win = bp.spec("Win", "instanced", "openings", mesh="/Game/W", materials=["frame", "glass_clear"],
                      slots=["Frame", "Glass"], instances=[bp.transform()])
        out, _ = apply([win], looks.read(job_looks(far_glass={"distance": 50})))
        twin = out[1]
        self.assertEqual(twin["values"]["materials"], ["frame", "glass_clear@far"])
        self.assertEqual(twin["values"]["slots"], ["Frame", "Glass"])

    # The far version of the building never gets a far glass twin, whatever its mesh's slots show.
    def test_far_version_gets_no_twin(self):
        far = bp.spec(assembly.FAR_NAME, "instanced", "shell", mesh="/Game/Far", materials=[], slots=[],
                      instances=[bp.transform()], min_draw_cm=20000.0, far=True)
        out, needed = looks.apply([far], looks.read(job_looks(far_glass={"distance": 60})),
                                  lambda item: ["glass_clear"], lambda key: key in GLASS, lambda key: False)
        self.assertEqual([item["name"] for item in out], [assembly.FAR_NAME])
        self.assertNotIn("max_distance", out[0]["values"])
        self.assertEqual(needed, [])

    # Fake interiors swap the glass for the interior window and make no twin, even with far glass on.
    def test_interiors(self):
        specs = [bp.spec("Win", "instanced", "openings", mesh="/Game/W", materials=["frame", "glass_clear"],
                         slots=["Frame", "Glass"], instances=[bp.transform()])]
        out, needed = apply(specs, looks.read(job_looks(far_glass={"distance": 50}, fake_interiors=True)))
        self.assertEqual(len(out), 1)
        self.assertEqual(out[0]["values"]["materials"], ["frame", "glass_clear@interior"])
        self.assertEqual(out[0]["values"]["slots"], ["Frame", "Glass"])
        self.assertNotIn("max_distance", out[0]["values"])
        self.assertEqual(needed, [("glass_clear", "interior")])

    # The back plane of the exterior-only version shows the rooms too, with fake interiors on, and keeps its own
    # material otherwise.
    def test_back_plane(self):
        specs = [bp.spec("Exterior", "mesh", "shell", mesh="/Game/E", materials=["wall", "back"],
                         slots=["Wall_Outside", "Window_Back"])]
        rooms = looks.read(job_looks(fake_interiors=True))
        out, needed = looks.apply(specs, rooms, lambda item: [], lambda key: False, lambda key: False,
                                  lambda key: key == "back")
        self.assertEqual(out[0]["values"]["materials"], ["wall", "back@interior"])
        self.assertEqual(needed, [("back", "interior")])
        plain, _ = looks.apply(specs, looks.read({}), lambda item: [], lambda key: False, lambda key: False,
                               lambda key: key == "back")
        self.assertEqual(plain[0]["values"]["materials"], ["wall", "back"])

    # A shared kit piece gets the kit version of a material whose tile is not one metre; other components and other
    # materials keep theirs.
    def test_kit(self):
        specs = [bp.spec("Kit_Wall_a_0", "instanced", "shell", mesh="/Game/Plynth/Kit/Wall/SM", materials=["brick", "paint"],
                         slots=["S0", "S1"], instances=[], tags=["Plynth.Kit"]),
                 bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S", materials=["brick"])]
        out, needed = apply(specs, looks.read({}))
        self.assertEqual(out[0]["values"]["materials"], ["brick@kit", "paint"])
        self.assertEqual(out[1]["values"]["materials"], ["brick"])
        self.assertEqual(needed, [("brick", "kit")])
        self.assertTrue(looks.is_kit(bp.spec("K", "instanced", "shell", slots=["S0", "S12"], instances=[])))
        self.assertFalse(looks.is_kit(bp.spec("K", "instanced", "shell", slots=["Wall_Outside"], instances=[])))

    # The far twin's name is still a valid, unique component name.
    def test_twin_names(self):
        long_name = "P" * 95
        specs = [bp.spec(long_name, "mesh", "shell", mesh="/Game/G", materials=["glass_clear"])]
        out, _ = apply(specs, looks.read(job_looks(far_glass={"distance": 10})))
        self.assertEqual(len(set(item["name"] for item in out)), 2)
        self.assertLessEqual(max(len(item["name"]) for item in out), bp.NAME_LIMIT)

    # The assembly's per instance custom data is filled up to six numbers for every instance.
    def test_assembly_instance_data(self):
        self.assertEqual(assembly.instance_data([0.5, 0.5]), [0.5, 0.5, 1.0, 0.0, 0.0, 0.0])
        self.assertEqual(assembly.instance_data(None), [1.0, 1.0, 1.0, 0.0, 0.0, 0.0])


class Material:
    # A material asset that knows its path.
    def __init__(self, path):
        self.path = path

    def get_path_name(self):
        return self.path + "." + self.path.rsplit("/", 1)[-1]


class Slot:
    # A mesh slot with its names and the material it shows.
    def __init__(self, name, material=None):
        self.props = {"material_slot_name": name, "imported_material_slot_name": name, "material_interface": material}

    def get_editor_property(self, name):
        return self.props[name]


class SlotKeyTests(unittest.TestCase):
    # Issue 283: a slot gets the key of its exact name, from the building's materials file or a library asset's own; a
    # shorter form of its name counts only when the slot shows that key's instance, so the slots of a library car
    # never all take the one key a shortened name finds.
    def test_shown_key(self):
        from plynth_unreal.context import Context

        class Ctx:
            slot_key = Context.slot_key

        ctx = Ctx()
        seat = Material("/Game/Plynth/Library/Car/MI_Car_Seat")
        ctx.slot_keys = {"car_seat": "Car_Seat", "wall": "Wall"}
        ctx.instances = {"Car_Seat": seat, "Wall": Material("/Game/B/MI_Wall")}
        ctx.library_docs = [{"doc": {"slots": [{"slot": "Car_Glass", "material": "Car_Glass"}]}}]
        library = looks_step.library_slot_keys(ctx)
        self.assertEqual(looks_step.shown_key(ctx, Slot("Car_Seat", seat), library), "Car_Seat")
        self.assertEqual(looks_step.shown_key(ctx, Slot("Car_Glass", Material("/Game/L/MI_Car_Glass")), library),
                         "Car_Glass")
        self.assertEqual(looks_step.shown_key(ctx, Slot("Car_Seat_Back", Material("/Game/L/MI_Car_Paint")), library),
                         "")
        self.assertEqual(looks_step.shown_key(ctx, Slot("Car_Seat_Back", seat), library), "Car_Seat")
        self.assertEqual(looks_step.shown_key(ctx, Slot("Tyre"), library), "")


class PlanTests(unittest.TestCase):
    # The far glass is opaque, dark, smooth and reflective, and takes out every see-through part. It is masked, so the
    # glass component's leaf glass switch hides the still leaves' panes in it too.
    def test_opaque_glass(self):
        glass = entry("glass_clear", "translucent")
        wanted = instance_plan.plan(glass, {})
        self.assertEqual(wanted["overrides"]["blend"], "translucent")
        far = instance_plan.opaque_glass_plan(glass, wanted)
        self.assertEqual(far["overrides"]["blend"], "masked")
        self.assertNotIn("Opacity", far["scalars"])
        self.assertTrue(far["switches"]["UseSpecular"])
        self.assertEqual(far["scalars"]["Roughness"], instance_plan.FAR_GLASS_ROUGHNESS)
        self.assertTrue(far["switches"]["UseNightWindows"], "far glass lights up at night (issue 270)")
        self.assertLess(max(far["vectors"]["BaseColor"][:3]), 0.1)
        self.assertEqual(wanted["overrides"]["blend"], "translucent", "the plan given in is not changed")

    # With the colour of the rooms the far glass shows them through its own tint.
    def test_opaque_glass_rooms(self):
        glass = entry("glass_clear", "translucent")
        wanted = instance_plan.plan(glass, {})
        tint = glass["values"]["base_color"]
        far = instance_plan.opaque_glass_plan(glass, wanted, [0.2, 0.3, 0.5])
        for shown, own, room in zip(far["vectors"]["BaseColor"], tint, (0.2, 0.3, 0.5)):
            self.assertAlmostEqual(shown, own * room, places=5)
        self.assertEqual(looks.read({"looks": {"far_glass": {"distance": 60, "colour": [0.2, 0.3, 0.5]}}})["room_colour"],
                         [0.2, 0.3, 0.5])
        self.assertIsNone(looks.read({"looks": {"far_glass": {"distance": 60}}})["room_colour"])

    # The interior window adds the switch, the atlas and the atlas layout and room size in centimetres.
    def test_interior(self):
        glass = entry("glass_clear", "translucent")
        found = instance_plan.interior_plan(glass, instance_plan.plan(glass, {}), {
            "asset": "/Game/Plynth/V/Textures/T_V_Interiors", "columns": 4, "rows": 2, "rooms": 6,
            "far_fraction": 0.5, "room_size": [4.0, 2.8, 5.0]})
        self.assertTrue(found["switches"]["UseInteriorMapping"])
        self.assertTrue(found["switches"]["UseNightWindows"])
        self.assertEqual(found["textures"]["InteriorAtlas"], "/Game/Plynth/V/Textures/T_V_Interiors")
        self.assertEqual(found["vectors"]["InteriorGrid"], [4.0, 2.0, 6.0, 0.5])
        self.assertEqual(found["vectors"]["InteriorRoomSize"], [400.0, 280.0, 500.0, 0.0])
        self.assertEqual(found["overrides"]["blend"], "masked", "masked, so it hides the still leaves' panes")
        far = instance_plan.opaque_glass_plan(glass, instance_plan.plan(glass, {}))
        self.assertEqual(far["overrides"]["blend"], "masked")

    # A kit piece's material gets its tile size into the tiling; one metre tiles and world mapping need nothing.
    def test_kit_tiling(self):
        brick = entry("brick", tile=(0.5, 0.25))
        found = instance_plan.kit_plan(brick, instance_plan.plan(brick, {}))
        self.assertEqual(found["vectors"]["Tiling"], [2.0, 4.0, 0.0, 0.0])
        self.assertIsNone(instance_plan.kit_plan(entry("paint"), instance_plan.plan(entry("paint"), {})))
        world = entry("stone", tile=(2.0, 2.0), mapping="world")
        self.assertIsNone(instance_plan.kit_tiling(world))

    # With the shape layer sent, building surfaces read it; with painted weathering the engine gets that layer
    # first, so the weathering keeps it; assets and glass never read it.
    def test_shape_wear(self):
        wall = instance_plan.plan(entry("wall"), {}, shape_wear=True)
        self.assertTrue(wall["switches"]["UseShapeWear"])
        painted = instance_plan.plan(entry("wall"), {}, weathering=True, shape_wear=True)
        self.assertTrue(painted["switches"]["UseWeathering"])
        self.assertNotIn("UseShapeWear", painted["switches"])
        self.assertNotIn("UseShapeWear", instance_plan.plan(entry("glass", "translucent"), {}, shape_wear=True)["switches"])
        self.assertNotIn("UseShapeWear", instance_plan.plan(entry("wall"), {}, weathering=True)["switches"])

    # The two new switches are on the agreed list with a reason, so the shader budget check passes.
    def test_budget(self):
        self.assertEqual(shader_budget.unlisted_switches(shader_budget.table_switches()), [])
        self.assertIn("UseShapeWear", shader_budget.STATIC_SWITCHES)
        self.assertIn("UseInteriorMapping", shader_budget.STATIC_SWITCHES)
        self.assertIn("UseNightWindows", shader_budget.STATIC_SWITCHES)
        self.assertEqual(shader_budget.missing_reasons(), [])


class GraphTests(unittest.TestCase):
    # Builds the master with the stand-in engine and returns the recorder.
    def build(self):
        recorder = fake_unreal.RECORDER
        recorder.made, recorder.links, recorder.outputs = [], [], {}
        recorder.functions_exist = True
        recorder.refuse = set()
        defaults = dict((role, object()) for role in parameters.ALL_DEFAULT_ROLES)
        master_graph.build_graph(fake_unreal.Expression(), defaults, master_graph.MODE_OVERRIDE, object())
        return recorder

    # The variation parameters read the custom primitive data at their indices, and each per instance read falls back
    # to them.
    def test_custom_primitive_data(self):
        recorder = self.build()
        found = dict((made.properties.get("parameter_name"), made) for made in recorder.made
                     if made.properties.get("use_custom_primitive_data"))
        self.assertEqual(sorted(found), ["PlynthCopyValues0", "PlynthCopyValues1", "PlynthCopyValues2",
                                         "PlynthCopyValues3", "PlynthDirt", "PlynthLeafGlass", "PlynthRandom",
                                         "PlynthRoomBits", "PlynthRoomKnown", "PlynthVariation"])
        for name, index in parameters.CUSTOM_DATA_INDEX.items():
            self.assertEqual(found[name].properties["primitive_data_index"], index)
        reads = [made for made in recorder.made if type(made).__name__ == "MaterialExpressionPerInstanceCustomData"]
        self.assertEqual(sorted(made.properties["data_index"] for made in reads), [0, 1, 2, 3, 4, 5])
        fed = [link for link in recorder.links if link[3] == "DefaultValue"]
        self.assertEqual(len(fed), 6)

    # The variation and interior code get every input their code reads, and the interior switch feeds the base colour
    # and the glow.
    def test_code_nodes(self):
        recorder = self.build()
        custom = [made for made in recorder.made if type(made).__name__ == "MaterialExpressionCustom"]
        self.assertEqual(sorted(made.properties["description"] for made in custom),
                         ["Plynth copy colour", "Plynth copy values", "Plynth interior", "Plynth night",
                          "Plynth variation"])
        for made in custom:
            names = [item.get_editor_property("input_name") for item in made.properties["inputs"]]
            wired = sorted(link[3] for link in recorder.links if link[2] is made)
            self.assertEqual(sorted(names), wired)
            for name in names:
                self.assertIn(name, made.properties["code"])
        base = recorder.outputs["MaterialProperty.MP_BASE_COLOR"]
        glow = recorder.outputs["MaterialProperty.MP_EMISSIVE_COLOR"]
        for output in (base, glow):
            self.assertEqual(output.properties["parameter_name"], "UseInteriorMapping")

    # Both readers of the vertex colours blend by their alpha to the values that change nothing, so a mesh without
    # colours, which Unreal shows white, is neither dirty nor worn all over.
    def test_mesh_without_vertex_colours_stays_clean(self):
        recorder = self.build()
        readers = [made for made in recorder.made if type(made).__name__ == "MaterialExpressionVertexColor"]
        self.assertEqual(len(readers), 2)
        clean = []
        for reader in readers:
            # The first output has only the three colours, so the alpha must come from the output named A.
            alpha = [link[2] for link in recorder.links if link[0] is reader and link[1] == "A"]
            colour = [link[2] for link in recorder.links if link[0] is reader and link[1] == ""]
            self.assertEqual((len(alpha), len(colour)), (1, 1))
            self.assertFalse(alpha[0].properties["a"])
            self.assertFalse(colour[0].properties["a"])
            blend = [link[2] for link in recorder.links if link[0] is alpha[0] and link[3] == "Alpha"]
            self.assertEqual(len(blend), 1)
            self.assertTrue(any(link[0] is colour[0] and link[2] is blend[0] and link[3] == "A" for link in recorder.links))
            clean += [link[0].properties["constant"] for link in recorder.links if link[2] is blend[0] and link[3] == "B"]
        self.assertEqual(len(clean), 2)

    # The graph version changed, so every project builds its master again once.
    def test_graph_version(self):
        self.assertEqual(master_graph.GRAPH_VERSION, "master-graph-17")

    # Glass hides the panes the second UV map marks by the PlynthLeafGlass custom data, which feeds the opacity.
    def test_leaf_panes(self):
        recorder = self.build()
        reads = [made for made in recorder.made if type(made).__name__ == "MaterialExpressionTextureCoordinate"
                 and made.properties.get("coordinate_index") == parameters.LEAF_GLASS_UV]
        # One for the leaf marks in U, one for the window values in V that the night code reads.
        self.assertEqual(len(reads), 2)
        self.assertEqual(parameters.LEAF_GLASS_UV, 1)
        self.assertEqual(parameters.LEAF_GLASS_INDEX, 22)
        kept = [made for made in recorder.made if type(made).__name__ == "MaterialExpressionOneMinus"
                and any(link[0] is not made and link[2] is made for link in recorder.links)]
        self.assertTrue(kept)
        mask = recorder.outputs["MaterialProperty.MP_OPACITY_MASK"]
        self.assertEqual(type(mask).__name__, "MaterialExpressionMultiply",
                         "the opacity mask, which a masked interior window uses, also hides the leaves' panes")
        self.assertTrue(any(link[0] in kept and link[2] is mask for link in recorder.links))

    # A component without custom data reads a tint of 0, which must leave the colour as it is, never black.
    def test_zero_tint_is_no_tint(self):
        code = master_graph.VARIATION_CODE
        self.assertIn("(Var.r + Var.g + Var.b) > 0.0 ? Var.rgb : float3(1.0, 1.0, 1.0)", code)
        self.assertIn("float3 tint = baseTint *", code)
        self.assertNotIn("float3 tint = Var.rgb", code)


class JobTests(unittest.TestCase):
    # A good looks section passes; each wrong part fails with its place named.
    def test_validate(self):
        good = {"variation": {"tint": [0.9, 1, 1], "wear": 0.2, "dirt": 0.1, "random": 0.5},
                "copies": [{"label": "Villa", "tint": [1, 1, 1], "wear": 0, "dirt": 0, "random": 0}],
                "shape_wear": True, "far_glass": {"distance": 60}, "fake_interiors": False}
        jobfile.validate_looks(good)
        jobfile.validate_looks(dict(good, far_glass={"distance": 60, "colour": [0.2, 0.3, 0.5]}))
        for change, where in ((("variation", {"tint": [1, 1], "wear": 0, "dirt": 0, "random": 0}), "looks.variation.tint"),
                              (("far_glass", {"distance": 0}), "looks.far_glass.distance"),
                              (("far_glass", {"distance": 60, "colour": [0.2, 2]}), "looks.far_glass.colour"),
                              (("copies", [good["copies"][0], good["copies"][0]]), "looks.copies[1].label"),
                              (("shape_wear", "yes"), "looks.shape_wear")):
            bad = copy.deepcopy(good)
            bad[change[0]] = change[1]
            with self.assertRaises(LinkError) as caught:
                jobfile.validate_looks(bad)
            self.assertIn(where, str(caught.exception))
        missing = copy.deepcopy(good)
        del missing["fake_interiors"]
        with self.assertRaises(LinkError):
            jobfile.validate_looks(missing)


class ComponentTests(unittest.TestCase):
    # A mesh template gets its custom data and draw distances; an instanced one its instance cull range and the
    # per instance data.
    def test_write_looks(self):
        mesh = Template("StaticMeshComponent")
        components.write_looks(mesh, {"custom_data": [0.5, 1, 1, 0, 0.25, 0], "max_distance": 6000.0}, False)
        self.assertEqual(components.custom_data_of(mesh), [0.5, 1.0, 1.0, 0.0, 0.25, 0.0])
        self.assertEqual(mesh.props["ld_max_draw_distance"], 6000.0)
        self.assertEqual(mesh.props["min_draw_distance"], 0.0)
        many = Template("InstancedStaticMeshComponent")
        many.set_custom_data_value = lambda index, slot, value, dirty: many.props.setdefault("data", []).append(
            (index, slot, value))
        components.write_instances(many, [bp.transform(), bp.transform()], [[0.5] * 6, [1.0] * 6])
        components.write_looks(many, {"min_distance": 6000.0}, True)
        self.assertEqual(many.props["num_custom_data_floats"], 6)
        self.assertEqual(len(many.props["data"]), 12)
        self.assertEqual(many.props["instance_min_draw_distance"], 6000)
        self.assertEqual(many.props["instance_start_cull_distance"], 0)
        self.assertEqual(many.props["instance_end_cull_distance"], components.NO_END_CM)
        self.assertNotIn("min_draw_distance", many.props, "two instances measure from their own places")
        self.assertEqual(components.custom_data_of(many), [])

    # Issue 283: an instanced far glass twin draws from its distance on, per instance, never from 0 with a fade that
    # only starts there; one instance also takes the component's own nearest distance. Its near component stops
    # where the twin starts, and the looks check reads both back with no problem.
    def test_twin_instance_distances(self):
        from plynth_unreal.checks import looks as looks_check
        near = bp.spec("Car", "instanced", "props", mesh="/Game/Car", instances=[bp.transform()],
                       max_distance=6000.0)
        twin = bp.spec("Car_Far", "instanced", "props", mesh="/Game/Car", instances=[bp.transform()],
                       min_distance=6000.0, max_distance=20000.0)
        near_template = Template("InstancedStaticMeshComponent")
        twin_template = Template("InstancedStaticMeshComponent")
        twin_template.props["instance_start_cull_distance"] = 6000
        components.write_looks(near_template, near["values"], True)
        components.write_looks(twin_template, twin["values"], True)
        self.assertEqual(near_template.props["instance_min_draw_distance"], 0)
        self.assertEqual(near_template.props["instance_end_cull_distance"], 6000)
        self.assertEqual(twin_template.props["instance_min_draw_distance"], 6000)
        self.assertEqual(twin_template.props["instance_start_cull_distance"], 0)
        self.assertEqual(twin_template.props["instance_end_cull_distance"], 20000)
        self.assertEqual(twin_template.props["min_draw_distance"], 6000.0)

        class Context:
            components = [near, twin]
            groups = ["props"]

        self.assertEqual(looks_check.template_problems(Context(), {"Car": near_template, "Car_Far": twin_template}),
                         [])

    # The far version, one instance, draws from its swap distance on: Nanite keeps an instance's nearest distance only
    # with an end, so the end lies past any level. The looks check reads the same range back with no problem.
    def test_far_version_instance_distances(self):
        from plynth_unreal.checks import looks as looks_check
        far = bp.spec(assembly.FAR_NAME, "instanced", "shell", mesh="/Game/Far", instances=[bp.transform()],
                      min_draw_cm=20000.0, far=True)
        template = Template("InstancedStaticMeshComponent")
        components.write_looks(template, far["values"], True)
        self.assertEqual(template.props["instance_min_draw_distance"], 20000)
        self.assertEqual(template.props["instance_end_cull_distance"], components.NO_END_CM)

        class Context:
            components = [far]
            groups = ["shell"]

        self.assertEqual(looks_check.template_problems(Context(), {far["name"]: template}), [])
        template.props["instance_end_cull_distance"] = 0
        self.assertEqual(len(looks_check.template_problems(Context(), {far["name"]: template})), 1)


class CopyComponent:
    # A Plynth component of a placed copy, holding its own custom data as the engine keeps it on the copy.
    def __init__(self, name, data, tags=(bp.MADE_TAG,)):
        self.name = name
        self.data = list(data)
        self.tags = list(tags)

    def get_name(self):
        return self.name

    def get_editor_property(self, name):
        if name == "component_tags":
            return self.tags
        if name == "custom_primitive_data":
            return type("Data", (), {"get_editor_property": lambda inner, key: self.data})()
        raise AttributeError(name)

    def modify(self):
        pass

    def set_default_custom_primitive_data_float(self, index, value):
        self.data += [0.0] * (index + 1 - len(self.data))
        self.data[index] = value


class CopyActor:
    # A placed copy of the building with its components.
    def __init__(self, label, parts):
        self.label = label
        self.parts = parts

    def get_actor_label(self):
        return self.label

    def modify(self):
        pass

    def get_components_by_class(self, cls):
        return self.parts


class CopyLooksTests(unittest.TestCase):
    # The whole list: the copy's six, the planned numbers after them, zeros over what an earlier send left beyond.
    def test_copy_custom_data(self):
        own = [0.5, 0.6, 0.7, 0.1, 0.2, 0.3]
        self.assertEqual(looks.copy_custom_data(own, None), own)
        planned = [1.0] * 6 + [0.25] * 16 + [1.0]
        self.assertEqual(looks.copy_custom_data(own, planned), own + [0.25] * 16 + [1.0])
        self.assertEqual(looks.copy_custom_data(own, [1.0] * 6, own + [0.25] * 16 + [1.0]), own + [0.0] * 17)

    # A copy with its own variation gets the numbers after its six as the Blueprint has them this send, so a leaf glass
    # switch or copy values of an earlier send do not stay on it; the looks check reads the same list.
    def test_copy_keeps_no_stale_numbers(self):
        from plynth_unreal.checks import looks as looks_check
        stale = [1.0] * 6 + [0.5] * 16 + [1.0]
        glass = CopyComponent("Shell_Glass", stale)
        wall = CopyComponent("Shell_f1", stale)
        leaf = CopyComponent("Static_Door_o1", [1.0] * 6, tags=(bp.MADE_TAG, "Plynth.StaticLeaf"))
        actor = CopyActor("Villa2", [glass, wall, leaf])

        class Context:
            job = {"looks": {"copies": [{"label": "Villa2", "tint": [0.5, 0.5, 0.5], "wear": 0, "dirt": 0,
                                         "random": 0}]}}
            components = [bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/G", materials=[],
                                  custom_data=[1.0] * 6 + [0.0] * 16 + [1.0]),
                          bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S", materials=[])]
            result = type("Result", (), {"note": lambda inner, text: None})()
            looks = None
        ctx = Context()
        ctx.looks = looks.read(ctx.job)
        with mock.patch.object(looks_step.blueprint_step, "placed_copies", lambda c: [actor]), \
                mock.patch.object(looks_check.steps, "placed_copies", lambda c: [actor]), \
                mock.patch.object(unreal, "ScopedEditorTransaction", mock.MagicMock(), create=True), \
                mock.patch.object(unreal, "PrimitiveComponent", object, create=True):
            looks_step.copies(ctx)
            self.assertEqual(glass.data, [0.5, 0.5, 0.5, 0.0, 0.0, 0.0] + [0.0] * 16 + [1.0])
            self.assertEqual(wall.data, [0.5, 0.5, 0.5, 0.0, 0.0, 0.0] + [0.0] * 17)
            self.assertEqual(leaf.data, [1.0] * 6)
            self.assertEqual(looks_check.copy_problems(ctx), [])
            wall.data[22] = 1.0
            self.assertEqual(len(looks_check.copy_problems(ctx)), 1)


class InteriorsFileTests(unittest.TestCase):
    # A good interiors file reads; a wrong one is refused.
    def test_read(self):
        good = {"format": "plynth-interiors", "version": 1, "atlas": "Textures/T_V_Interiors.png", "columns": 4,
                "rows": 2, "rooms": 5, "room_size": [4.0, 2.8, 4.5], "far_fraction": 0.5, "pictures": []}
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "V_interiors.json")
            for doc, ok in ((good, True), (dict(good, rooms=0), False), (dict(good, atlas="T.png"), False),
                            (dict(good, far_fraction=1.0), False), (dict(good, version=2), False)):
                with open(path, "w", encoding="utf-8") as handle:
                    json.dump(doc, handle)
                if ok:
                    self.assertEqual(looks_step.read_interiors(path)["rooms"], 5)
                else:
                    with self.assertRaises(LinkError):
                        looks_step.read_interiors(path)

    # A send whose export pictured no room keeps the glass and says why; one whose atlas is gone is refused.
    def test_no_rooms_and_a_missing_atlas(self):
        notes = []
        with tempfile.TemporaryDirectory() as folder:
            ctx = type("Context", (), {})()
            ctx.source_folder = folder
            ctx.source = lambda relative: os.path.join(folder, relative)
            ctx.result = type("Result", (), {"note": lambda inner, text: notes.append(text)})()
            self.assertIsNone(looks_step.import_interiors(ctx))
            self.assertEqual(len(notes), 1)
            self.assertIn("no room large enough to picture", notes[0])
            # The file as the export writes it for one room and for three pictures of a folder.
            doc = {"format": "plynth-interiors", "version": 1, "atlas": "Textures/T_Sample_Interiors.png", "columns": 1,
                   "rows": 1, "rooms": 1, "room_size": [4.0, 2.7, 3.0], "far_fraction": 0.5,
                   "pictures": [{"source": "room", "room": "r1"}]}
            path = os.path.join(folder, "Sample_interiors.json")
            for changes in ({}, {"columns": 3, "rooms": 3, "room_size": [4.0, 2.7, 4.0],
                                 "pictures": [{"source": "folder", "file": "%s.png" % name} for name in "abc"]}):
                with open(path, "w", encoding="utf-8") as handle:
                    json.dump(dict(doc, **changes), handle)
                self.assertEqual(looks_step.read_interiors(path)["rooms"], dict(doc, **changes)["rooms"])
            with self.assertRaises(LinkError) as caught:
                looks_step.import_interiors(ctx)
            self.assertIn("T_Sample_Interiors.png is missing", str(caught.exception))
            self.assertEqual(len(notes), 1)


if __name__ == "__main__":
    unittest.main()


class ClearGraphTests(unittest.TestCase):
    # The engine's delete call removes half the nodes each time, so the master is cleared by calling it until none is
    # left, and a graph that never empties is refused.
    def test_clear_until_empty(self):
        from unittest import mock
        from plynth_unreal.steps import master as master_step
        left = {"count": 385, "calls": 0}

        def delete(material):
            left["calls"] += 1
            left["count"] //= 2

        with mock.patch.object(unreal.MaterialEditingLibrary, "delete_all_material_expressions", delete, create=True), \
                mock.patch.object(unreal.MaterialEditingLibrary, "get_num_material_expressions",
                                  lambda material: left["count"], create=True):
            master_step.clear_graph(object())
            self.assertEqual(left["count"], 0)
            self.assertGreater(left["calls"], 1)
            left["count"] = 1
            with mock.patch.object(unreal.MaterialEditingLibrary, "delete_all_material_expressions",
                                   lambda material: None, create=True):
                material = mock.Mock()
                material.get_name.return_value = "M_Plynth_Master"
                with self.assertRaises(LinkError):
                    master_step.clear_graph(material)
