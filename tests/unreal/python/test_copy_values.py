import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
import fake_unreal  # noqa: E402
from fake_engine import Material, StaticMesh, Store, Texture, document, engine, material, temp_folder  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import (components, copy_values, importing, instance_plan, parameters,  # noqa: E402
                           shared_content, texture_settings, ue)
from plynth_unreal import master as master_graph  # noqa: E402
from plynth_unreal.steps import instances, textures  # noqa: E402
from plynth_unreal.steps import looks as looks_step  # noqa: E402

MASTER = "/Game/Plynth/Library/Master"
SHARED = shared_content.MATERIALS_FOLDER
PICTURES = {"Textures/RedBrick_BaseColor.png": b"red brick", "Textures/OakPlanks_BaseColor.png": b"oak planks",
            "Textures/Slate_BaseColor.png": b"slate", "Textures/ClayTiles_BaseColor.png": b"clay tiles"}
# The names of the master's parameters the copy values take over; every other one must stay as the building's own.
FOLDED = ("Tint", "BaseColor", "Roughness", "RoughnessScale", copy_values.LANE)


# Returns a material entry with a colour map, or a plain one.
def entry(key, klass="other", picture=None, **changes):
    if picture is not None:
        changes["textures"] = {"base_color": picture}
    return material(key, klass=klass, **changes)


# The materials of the three samples as the exports of the villa, the house and the apartment name them, each with
# the colours of its own style: the same plaster, brick and wood in other colours and roughness, as style presets
# give them.
def styled_samples():
    glass = lambda: entry("Neutral_Glass", "glass", blend="translucent", values={"opacity": 0.3}, two_sided=True)
    return {
        "Modern_Villa": [
            entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png"),
            entry("Plaster", "plaster", values={"base_color": [0.92, 0.91, 0.88], "roughness": 0.9}),
            entry("Plaster_Accent", "plaster", values={"base_color": [0.3, 0.35, 0.4], "roughness": 0.9}),
            entry("OakPlanks", "wood", "Textures/OakPlanks_BaseColor.png"),
            entry("Slate", "stone", "Textures/Slate_BaseColor.png"),
            entry("Concrete", "concrete", values={"roughness": 0.8}),
            glass()],
        "House": [
            entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png", settings={"tint": [0.85, 0.7, 0.6]}),
            entry("Plaster", "plaster", values={"base_color": [0.86, 0.8, 0.65], "roughness": 0.85}),
            entry("OakPlanks", "wood", "Textures/OakPlanks_BaseColor.png",
                  settings={"tint": [0.7, 0.55, 0.4], "roughness_scale": 1.2}),
            entry("ClayTiles", "ceramic", "Textures/ClayTiles_BaseColor.png"),
            glass()],
        "Apartment": [
            entry("Concrete", "concrete", values={"roughness": 0.75}),
            entry("Plaster", "plaster", values={"base_color": [0.6, 0.6, 0.62], "roughness": 0.9}),
            entry("Steel", "metal", values={"base_color": [0.55, 0.56, 0.57], "metallic": 1.0, "roughness": 0.35}),
            glass()],
    }


# The materials of the three samples as test_shared_building_materials has them: equal materials in every building.
def plain_samples():
    brick = lambda: entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png")
    plaster = lambda: entry("Plaster", "plaster", values={"roughness": 0.9})
    oak = lambda: entry("OakPlanks", "wood", "Textures/OakPlanks_BaseColor.png")
    glass = lambda: entry("Neutral_Glass", "glass", blend="translucent", values={"opacity": 0.3}, two_sided=True)
    concrete = lambda: entry("Concrete", "concrete", values={"roughness": 0.8})
    return {
        "Modern_Villa": [brick(), plaster(), oak(), glass(), entry("Slate", "stone", "Textures/Slate_BaseColor.png"),
                         concrete()],
        "House": [brick(), plaster(), oak(), glass(),
                  entry("ClayTiles", "ceramic", "Textures/ClayTiles_BaseColor.png")],
        "Apartment": [concrete(), plaster(), glass(), entry("Steel", "metal", values={"metallic": 1.0})],
    }


# Returns the planned components of a building: its shell with every material that is not glass in one mesh, its
# glass in another and a kit wall that names the first material. All stay out of the HLOD mesh, as with a far
# version.
def shell_components(materials):
    opaque = [item["key"] for item in materials if item["blend"] != "translucent"]
    glass = [item["key"] for item in materials if item["blend"] == "translucent"]
    return [bp.spec("Shell_0_Walls", "mesh", "shell", mesh="/Game/M/SM_Walls", materials=opaque, slots=[], hlod=False),
            bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/M/SM_Glass", materials=glass, slots=[], hlod=False),
            bp.spec("Kit_Wall", "instanced", "shell", mesh="/Game/Plynth/Kit/SM_Wall", materials=opaque[:1], slots=[],
                    instances=[bp.transform(), bp.transform((100.0, 0.0, 0.0))], hlod=False)]


# Returns the switches, scalars, vectors and textures an instance of the stand-in engine holds.
def held(instance):
    found = {"switches": dict(instance.switches), "scalars": {}, "vectors": {}, "textures": {}}
    for prop, kind in (("scalar_parameter_values", "scalars"), ("vector_parameter_values", "vectors"),
                       ("texture_parameter_values", "textures")):
        for item in instance.props[prop]:
            value = item.props["parameter_value"]
            if kind == "vectors":
                value = [value.r, value.g, value.b, value.a]
            elif kind == "textures":
                value = value.path
            found[kind][item.props["parameter_info"].props["name"]] = value
    return found


# Returns what an instance holds besides the parameters the copy values take over.
def unfolded(instance):
    found = held(instance)
    for kind in ("scalars", "vectors"):
        for name in FOLDED:
            found[kind].pop(name, None)
    return found


class SplitTests(unittest.TestCase):
    # Returns the plan of a material entry.
    def plan(self, item, **assets):
        return instance_plan.plan(item, dict(assets))

    def test_a_plain_colour_and_roughness_go_to_the_numbers(self):
        wanted = self.plan(entry("Plaster", values={"base_color": [0.9, 0.8, 0.7], "roughness": 0.6},
                                 settings={"tint": [0.5, 1.0, 1.0], "roughness_scale": 1.5}))
        shared, numbers, lane = copy_values.split(wanted)
        self.assertEqual(shared["vectors"]["BaseColor"], [1.0, 1.0, 1.0, 1.0])
        self.assertNotIn("Tint", shared["vectors"])
        self.assertEqual(shared["scalars"]["Roughness"], 1.0)
        self.assertNotIn("RoughnessScale", shared["scalars"])
        self.assertNotIn(copy_values.LANE, shared["scalars"])
        for got, want in zip(numbers, [0.45, 0.8, 0.7, 0.9]):
            self.assertAlmostEqual(got, want, places=9)
        self.assertIn(lane, range(parameters.COPY_LANES))
        self.assertEqual(copy_values.plan_for_lane(shared, 2)["scalars"][copy_values.LANE], 2.0)
        self.assertEqual(copy_values.plan_for_lane(shared, 0)["scalars"][copy_values.LANE], 0.0)

    def test_a_colour_map_keeps_its_picture_and_shares_only_the_tint(self):
        item = entry("Brick", picture="Textures/Brick.png", settings={"tint": [0.8, 0.7, 0.6]},
                     values={"roughness": 0.7})
        shared, numbers, _lane = copy_values.split(self.plan(item, **{"Textures/Brick.png": "T_Brick_01234567"}))
        self.assertEqual(shared["textures"]["BaseColorMap"], "T_Brick_01234567")
        self.assertNotIn("BaseColor", shared["vectors"])
        self.assertEqual(numbers[:3], [0.8, 0.7, 0.6])
        self.assertAlmostEqual(numbers[3], 0.7)

    def test_a_roughness_another_part_reads_stays_on_the_instance(self):
        item = entry("Cloth", settings={"roughness_scale": 0.5}, values={"roughness": 0.3})
        wanted = self.plan(item)
        wanted["switches"]["UseSheen"] = True
        shared, numbers, _lane = copy_values.split(wanted)
        self.assertEqual(shared["scalars"]["Roughness"], 0.3)
        self.assertEqual(numbers[3], 0.5)

    def test_black_glowing_and_room_windows_keep_their_own_instance(self):
        self.assertIsNone(copy_values.split(self.plan(entry("Ink", values={"base_color": [0.0, 0.0, 0.0]}))))
        wanted = self.plan(entry("Glass", blend="translucent"))
        far = instance_plan.opaque_glass_plan(entry("Glass", blend="translucent"), wanted)
        self.assertIsNone(copy_values.split(far))
        shared = copy_values.plan_for_lane(copy_values.split(self.plan(entry("Plaster")))[0], 1)
        self.assertIsNone(copy_values.split(shared))

    # Two plain colours share one plan; equal numbers always prefer the same lane.
    def test_the_lane_comes_from_the_numbers(self):
        first = copy_values.split(self.plan(entry("Plaster", values={"base_color": [0.9, 0.9, 0.9]})))
        second = copy_values.split(self.plan(entry("Paint", values={"base_color": [0.2, 0.3, 0.4]})))
        again = copy_values.split(self.plan(entry("Render", settings={"tint": [0.9, 0.9, 0.9]},
                                                  values={"base_color": [1.0, 1.0, 1.0]})))
        self.assertEqual(first[0], second[0])
        self.assertEqual(first[2], copy_values.lane_of(first[1]))
        self.assertEqual(first[2], again[2])

    # The resolved colour and roughness of a plan equal those of its shared plan with the numbers in any lane.
    def test_the_shared_plan_with_the_numbers_shows_the_same(self):
        items = [entry("A", values={"base_color": [0.9, 0.8, 0.7], "roughness": 0.6}),
                 entry("B", settings={"tint": [0.3, 0.6, 0.9], "roughness_scale": 1.3}, values={"roughness": 0.45}),
                 entry("C", picture="Textures/C.png", settings={"tint": [0.5, 0.5, 0.25]}),
                 entry("D", blend="translucent", values={"opacity": 0.3, "base_color": [0.1, 0.2, 0.3]})]
        for item in items:
            wanted = self.plan(item, **{"Textures/C.png": "T_C"})
            shared, numbers, _lane = copy_values.split(wanted)
            for lane in range(parameters.COPY_LANES):
                data = copy_values.custom_data(None, {lane: numbers})
                got = copy_values.resolved(copy_values.plan_for_lane(shared, lane), data)
                for a, b in zip(got, copy_values.resolved(wanted)):
                    self.assertAlmostEqual(a, b, places=9)

    # The zero rule of the master: no lane named, or a lane of all zero, changes nothing.
    def test_no_lane_or_a_zero_lane_changes_nothing(self):
        wanted = self.plan(entry("A", values={"base_color": [0.9, 0.8, 0.7], "roughness": 0.6}))
        self.assertEqual(copy_values.resolved(wanted, [5.0] * 22), copy_values.resolved(wanted))
        shared = copy_values.plan_for_lane(copy_values.split(wanted)[0], 1)
        self.assertEqual(copy_values.resolved(shared, []), [1.0, 1.0, 1.0, 1.0])


class ApplyTests(unittest.TestCase):
    # Gives every key a split of one shared plan with its own numbers and lane 1, except the keys in keep.
    def split_of(self, numbers, keep=()):
        return lambda key: None if key in keep else ({"same": True}, numbers[key], 1)

    def test_slots_take_the_shared_instance_and_the_component_the_numbers(self):
        item = bp.spec("Walls", "mesh", "shell", mesh="/Game/SM", materials=["A", "B", "C@kit", ""], slots=["a"],
                       hlod=False, custom_data=[0.9, 0.8, 0.7, 0.25, 0.5, 1.0])
        numbers = {"A": [0.5, 0.5, 0.5, 0.9], "B": [0.2, 0.3, 0.4, 0.6]}
        out, needed = copy_values.apply([item], self.split_of(numbers), lambda item: True, lambda item: [])
        values = out[0]["values"]
        self.assertEqual(values["materials"], ["A@copy1", "B@copy2", "C@kit", ""])
        self.assertEqual(values["slots"], ["a"])
        self.assertEqual(needed, [("A", 1), ("B", 2)])
        self.assertEqual(values["custom_data"][:6], [0.9, 0.8, 0.7, 0.25, 0.5, 1.0])
        self.assertEqual(len(values["custom_data"]), 6 + 3 * 4)
        self.assertEqual(values["custom_data"][10:14], numbers["A"])
        self.assertEqual(values["custom_data"][14:18], numbers["B"])
        self.assertEqual(values["custom_data"][6:10], [0.0] * 4)
        self.assertEqual(item["values"]["materials"], ["A", "B", "C@kit", ""], "the plan given is not changed")

    def test_equal_numbers_share_a_lane_and_a_full_component_keeps_its_own(self):
        keys = ["K%d" % index for index in range(6)]
        numbers = dict((key, [0.1 * (index + 1), 0.5, 0.5, 1.0]) for index, key in enumerate(keys))
        numbers["K5"] = numbers["K0"]
        item = bp.spec("Walls", "mesh", "shell", mesh="/Game/SM", materials=keys, slots=[], hlod=False)
        out, needed = copy_values.apply([item], self.split_of(numbers), lambda item: True, lambda item: [])
        self.assertEqual(out[0]["values"]["materials"], ["K0@copy1", "K1@copy2", "K2@copy3", "K3@copy0", "K4",
                                                         "K5@copy1"])
        self.assertEqual(len(out[0]["values"]["custom_data"]), 6 + 4 * 4)
        self.assertNotIn(("K4", 0), needed)

    def test_components_in_the_hlod_mesh_and_other_kinds_stay(self):
        numbers = {"A": [0.5, 0.5, 0.5, 0.9]}
        specs = [bp.spec("Walls", "mesh", "shell", mesh="/Game/SM", materials=["A"], slots=[]),
                 bp.spec("Far", "mesh", "shell", mesh="/Game/SM", materials=["A"], slots=[], far=True, hlod=True),
                 bp.spec("Lamp", "marker", "shell")]
        eligible = lambda item: item["values"].get("hlod") is False and not item["values"].get("far")
        out, needed = copy_values.apply(specs, self.split_of(numbers), eligible, lambda item: [])
        self.assertEqual(out, specs)
        self.assertEqual(needed, [])

    def test_mesh_slots_that_show_something_else_stay(self):
        numbers = {"A": [0.5, 0.5, 0.5, 0.9]}
        item = bp.spec("Walls", "mesh", "shell", mesh="/Game/SM", slots=["a", "b"], hlod=False)
        out, _needed = copy_values.apply([item], self.split_of(numbers), lambda item: True, lambda item: ["", "A"])
        self.assertEqual(out[0]["values"]["materials"], ["", "A@copy1"])
        self.assertNotIn("slots", out[0]["values"])


class SendTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))
        self.imports = []
        patches = [mock.patch.object(importing, "import_texture", self.import_texture),
                   mock.patch.object(texture_settings, "apply", lambda *args: None),
                   mock.patch.object(texture_settings, "apply_decal", lambda *args: None),
                   mock.patch.object(texture_settings, "apply_streaming", lambda *args: None),
                   mock.patch.object(ue, "project_folder_on_disk", lambda: self.folder + "/Project")]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Imports a texture into the pretend project as the engine would.
    def import_texture(self, filename, folder, name):
        self.imports.append(folder + "/" + name)
        return self.store.add(Texture(folder + "/" + name))

    # Runs the textures, instances and copy value work of a send of a building with its components. changes go to
    # the job.
    def send(self, building, materials, specs=None, pictures=None, **changes):
        source = self.folder + "/" + building
        os.makedirs(source + "/Textures", exist_ok=True)
        for name, data in (pictures or PICTURES).items():
            with open(source + "/" + name, "wb") as handle:
                handle.write(data)
        ctx = fake_engine.context(source, document(materials, []), building=building,
                                  content_path="/Game/Plynth/" + building, **changes)
        ctx.parents = {"master": self.master}
        textures.run(ctx)
        instances.run(ctx)
        ctx.looks = {"shape_wear": False}
        ctx.components = shell_components(materials) if specs is None else specs
        ctx.planned = [dict(item, values=dict(item["values"])) for item in ctx.components]
        entries = dict((item["key"], item) for item in materials)
        ctx.shared_count = looks_step.share_copy_values(ctx, entries)
        return ctx

    # Returns the instance each slot of each planned component shows, with the component's custom data.
    def shown(self, ctx):
        found = []
        for item in ctx.components:
            for key in item["values"].get("materials") or []:
                if key:
                    found.append((item["name"], key, ctx.instances[key], item["values"].get("custom_data")))
        return found

    # Checks every slot shows what the building's own instance of its material showed: the same colour and
    # roughness, worked out the master's way, and every other parameter the same.
    def assert_same_look(self, ctx):
        for before, after in zip(ctx.planned, ctx.components):
            for key, now in zip(before["values"]["materials"], after["values"]["materials"]):
                if not key:
                    continue
                own = ctx.instances[key]
                bound = ctx.instances[now]
                data = after["values"].get("custom_data")
                old = copy_values.resolved(held(own))
                new = copy_values.resolved(held(bound), data)
                for a, b in zip(old, new):
                    self.assertAlmostEqual(a, b, places=6, msg="%s %s" % (after["name"], key))
                self.assertEqual(unfolded(own), unfolded(bound), "%s %s" % (after["name"], key))
                self.assertIs(bound.props["parent"], self.master)

    # Returns the different instances the components of the sends show before and after the copy values.
    def counts(self, sends):
        before, after = set(), set()
        for ctx in sends:
            for planned, item in zip(ctx.planned, ctx.components):
                for key in planned["values"]["materials"]:
                    if key:
                        before.add(ctx.instances[key].path)
                for key in item["values"]["materials"]:
                    if key:
                        after.add(ctx.instances[key].path)
        return len(before), len(after)

    # The three samples in their own style colours: each building's own plaster, brick and wood differ only in colour
    # and roughness. Their components showed 14 different instances with equal materials shared (the first part of
    # issue 268) and show 10 now; each slot looks as before.
    def test_the_styled_samples_draw_fewer_instances_and_look_the_same(self):
        sends = [self.send(building, materials) for building, materials in styled_samples().items()]
        for ctx in sends:
            self.assert_same_look(ctx)
        self.assertEqual(self.counts(sends), (14, 10))

    # The merged small parts of a floor (0.5.6) hold at most four materials, one slot each, so every slot of the one
    # component takes a lane (slots with equal numbers share one) and shows the shared instance with the same colour and
    # roughness as before.
    def test_merged_parts_keep_a_lane_for_every_material(self):
        materials = styled_samples()["Modern_Villa"]
        opaque = [item["key"] for item in materials if item["blend"] != "translucent"][:4]
        merged = bp.spec("Part_0a1b2c_0", "mesh", "props", mesh="/Game/Plynth/Modern_Villa/Meshes/Parts/"
                         "SM_Modern_Villa_Merged_f1", materials=opaque, slots=[], hlod=False,
                         tags=[bp.PART_TAG, "Part.Kind:merged", "Plynth.Outside"])
        ctx = self.send("Modern_Villa", materials, specs=shell_components(materials) + [merged])
        self.assert_same_look(ctx)
        shown = ctx.components[-1]["values"]
        self.assertEqual(len(shown["materials"]), 4)
        self.assertTrue(all("@copy" in key for key in shown["materials"]), shown["materials"])
        lanes = {int(key.rsplit("@copy", 1)[1]) for key in shown["materials"]}
        self.assertLessEqual(len(shown["custom_data"]), parameters.CUSTOM_DATA_FLOATS +
                             parameters.COPY_LANES * parameters.COPY_LANE_FLOATS)
        self.assertEqual(len(shown["custom_data"]), parameters.CUSTOM_DATA_FLOATS +
                         (max(lanes) + 1) * parameters.COPY_LANE_FLOATS)

    # The plain samples already share every equal material, so they keep their 8 instances: the plaster and the
    # concrete, which differ only in roughness, now share one plan in two lanes.
    def test_the_plain_samples_draw_no_more_instances_and_look_the_same(self):
        sends = [self.send(building, materials) for building, materials in plain_samples().items()]
        for ctx in sends:
            self.assert_same_look(ctx)
        self.assertEqual(self.counts(sends), (8, 8))

    # The three samples in six styles, as a street of many buildings: every style colours the plaster, brick and wood
    # its own way. Before, each colour was an instance of its own (68); now a plan needs at most one instance per lane,
    # so the count stays near the number of plans whatever the colours (11).
    def test_many_styles_stay_near_the_number_of_plans(self):
        sends = []
        for style in range(6):
            for building, materials in styled_samples().items():
                for item in materials:
                    if item["blend"] != "translucent" and item["key"] != "Steel":
                        item["settings"]["tint"] = [round(1.0 - 0.05 * style, 3), round(1.0 - 0.03 * style, 3), 1.0]
                sends.append(self.send("%s_%d" % (building, style), materials))
        for ctx in sends:
            self.assert_same_look(ctx)
        self.assertEqual(self.counts(sends), (68, 11))

    def test_a_second_send_makes_nothing_new(self):
        materials = styled_samples()["House"]
        self.send("House", materials)
        made = sorted(self.store.assets)
        ctx = self.send("House", materials)
        self.assertEqual(sorted(self.store.assets), made)
        shared = [path for path in made if shared_content.is_shared(path) and copy_values.SUFFIX in path]
        actions = dict((item["path"], item["action"]) for item in ctx.result.assets)
        self.assertTrue(shared)
        for path in shared:
            self.assertEqual(actions[path], "unchanged")

    def test_the_far_glass_twin_and_the_hlod_parts_keep_their_own(self):
        materials = styled_samples()["House"]
        specs = shell_components(materials)
        for item in specs:
            item["values"].pop("hlod")
        ctx = self.send("House", materials, specs)
        self.assertEqual(ctx.shared_count, 0)
        self.assertEqual([item["values"]["materials"] for item in ctx.components],
                         [item["values"]["materials"] for item in ctx.planned])

    def test_no_copy_values_with_the_packed_level(self):
        ctx = self.send("House", styled_samples()["House"], packed_level=True)
        self.assertEqual(ctx.shared_count, 0)

    def test_a_shared_instance_the_user_changed_is_kept(self):
        materials = [entry("Plaster", "plaster", values={"base_color": [0.86, 0.8, 0.65]})]
        first = self.send("HouseA", materials)
        own = first.instances["Plaster"]
        fake_engine.Library.set_material_instance_scalar_parameter_value(own, "RoughnessScale", 2.0)
        second = self.send("HouseA", materials)
        self.assertIn(own.path, second.edited)
        self.assertEqual(second.components[0]["values"]["materials"], ["Plaster"])

    def test_mesh_slots_with_the_users_material_keep_it(self):
        materials = [entry("Plaster", "plaster", values={"base_color": [0.86, 0.8, 0.65]}),
                     entry("Paint", "plaster", values={"base_color": [0.2, 0.3, 0.4]})]
        mesh = self.store.add(StaticMesh("/Game/Plynth/House/Meshes/SM_Walls", ["Plaster", "Paint"]))
        mine = self.store.add(fake_engine.MaterialInstanceConstant("/Game/Mine/MI_Mine"))
        spec = bp.spec("Walls", "mesh", "shell", mesh=mesh.path, slots=["Plaster", "Paint"], hlod=False)
        source = self.folder + "/House"
        os.makedirs(source + "/Textures", exist_ok=True)
        ctx = fake_engine.context(source, document(materials, [("Plaster", "Plaster"), ("Paint", "Paint")]))
        ctx.parents = {"master": self.master}
        textures.run(ctx)
        instances.run(ctx)
        mesh.set_material(0, mine)
        mesh.set_material(1, ctx.instances["Paint"])
        ctx.looks = {"shape_wear": False}
        ctx.components = [spec]
        looks_step.share_copy_values(ctx, dict((item["key"], item) for item in materials))
        self.assertEqual(ctx.components[0]["values"]["materials"][0], "")
        self.assertTrue(ctx.components[0]["values"]["materials"][1].startswith("Paint@copy"))

    # Two keys with the same content are one instance, whatever their names.
    def test_equal_content_of_other_names_is_one_instance(self):
        first = self.send("HouseA", [entry("Plaster", "plaster", values={"roughness": 0.9})], specs=[])
        second = self.send("HouseB", [entry("Render", "plaster", values={"roughness": 0.9})], specs=[])
        self.assertIs(first.instances["Plaster"], second.instances["Render"])
        self.assertEqual(len([path for path in self.store.assets if path.startswith(SHARED + "/")]), 1)

    # Issue 121's trim sheets: two buildings whose sheets hold the same pictures, but whose first trim, which names
    # the sheet, differs, share one sheet texture and one trim instance; with other colours they share it too.
    def test_equal_trim_sheets_of_two_buildings_are_one_texture_and_instance(self):
        sheet = b"trim sheet of skirting, casing and sill"
        first = self.send("HouseA", [entry("Oak_Skirting", "wood", "Textures/Oak_Skirting_BaseColor.png")],
                          specs=[bp.spec("Trims", "mesh", "shell", mesh="/Game/SM_T", materials=["Oak_Skirting"],
                                         slots=[], hlod=False)],
                          pictures={"Textures/Oak_Skirting_BaseColor.png": sheet})
        second = self.send("HouseB", [entry("Ash_Casing", "wood", "Textures/Ash_Casing_BaseColor.png",
                                            settings={"tint": [0.8, 0.75, 0.7]})],
                           specs=[bp.spec("Trims", "mesh", "shell", mesh="/Game/SM_T", materials=["Ash_Casing"],
                                          slots=[], hlod=False)],
                           pictures={"Textures/Ash_Casing_BaseColor.png": sheet})
        self.assertEqual(len([p for p in self.store.assets if p.startswith(shared_content.TEXTURES_FOLDER + "/")]), 1)
        self.assertEqual(len(self.imports), 1)
        shown = [ctx.instances[ctx.components[0]["values"]["materials"][0]] for ctx in (first, second)]
        self.assertIs(shown[0], shown[1])
        self.assert_same_look(first)
        self.assert_same_look(second)


class ComponentTests(unittest.TestCase):
    # A placed copy's own variation changes only the first six numbers, also when the engine takes only a whole list.
    def test_a_copys_variation_keeps_the_copy_values(self):
        template = fake_engine.Obj(custom_primitive_data=fake_engine.Obj(data=[1.0] * 6 + [0.5, 0.4, 0.3, 0.9]))
        template.modify = lambda: None

        def refuse(index, value):
            raise RuntimeError("no such call")

        template.set_default_custom_primitive_data_float = refuse
        with mock.patch.object(ue, "warn", lambda message: None):
            self.assertTrue(components.set_copy_custom_data(template, [0.9, 0.8, 0.7, 0.2, 0.1, 0.0]))
        self.assertEqual(components.custom_data_of(template), [0.9, 0.8, 0.7, 0.2, 0.1, 0.0, 0.5, 0.4, 0.3, 0.9])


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

    # The lanes read the custom data after the variation, CopyLane starts below 0 and there is no new switch.
    def test_the_lanes_and_their_defaults(self):
        recorder = self.build()
        lanes = dict((made.properties["parameter_name"], made.properties["primitive_data_index"])
                     for made in recorder.made if made.properties.get("use_custom_primitive_data")
                     and made.properties["parameter_name"].startswith("PlynthCopyValues"))
        self.assertEqual(lanes, {"PlynthCopyValues0": 6, "PlynthCopyValues1": 10, "PlynthCopyValues2": 14,
                                 "PlynthCopyValues3": 18})
        self.assertEqual(parameters.default_of(copy_values.LANE), -1.0)
        self.assertEqual(parameters.default_of("PlynthCopyValues0"), (0.0, 0.0, 0.0, 0.0))
        self.assertNotIn("UseCopyValues", parameters.expected_parameters())
        self.assertLessEqual(parameters.CUSTOM_DATA_FLOATS + parameters.COPY_LANES * parameters.COPY_LANE_FLOATS, 36)

    # No lane, or a lane of all zero, gives 1 for colour and roughness, so every other instance looks as before.
    def test_the_zero_rule(self):
        code = master_graph.COPY_VALUES_CODE
        self.assertIn("(Lane > -0.5 && (v.r + v.g + v.b) > 0.0) ? v : float4(1.0, 1.0, 1.0, 1.0)", code)
        self.assertIn("Color.rgb * Values.rgb", master_graph.COPY_COLOR_CODE)
        recorder = self.build()
        rough = recorder.outputs["MaterialProperty.MP_ROUGHNESS"]
        self.assertEqual(type(rough).__name__, "MaterialExpressionSaturate")


if __name__ == "__main__":
    unittest.main()
