import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
import fake_unreal  # noqa: E402
from plynth_unreal import assembly  # noqa: E402
from plynth_unreal.checks import hlod as hlod_check  # noqa: E402
from plynth_unreal.steps import hlod_material, world  # noqa: E402

UNREAL = fake_engine.UNREAL
FAR = assembly.FAR_HLOD_LAYER
FAR1 = assembly.FAR_HLOD_PARENT_LAYER


class HLODBuilderMeshApproximateSettings(fake_engine.Obj):
    # The settings an approximated layer gets, with the material bake settings inside.
    def __init__(self):
        super().__init__(mesh_approximation_settings=fake_engine.Obj(
            material_settings=fake_engine.Obj(emissive_map=False, normal_map=True)), hlod_material=None)


class HLODBuilderInstancingSettings(fake_engine.Obj):
    # The settings an instancing layer gets.
    pass


class HLODLayer(fake_engine.Asset):
    # An HLOD layer with the engine's defaults. Setting the type makes the settings of that type, as the engine does.
    def __init__(self, path):
        super().__init__(path, layer_type="HLODLayerType.INSTANCING", parent_layer=None, is_spatially_loaded=True,
                         cell_size=25600, loading_range=51200.0, force_ray_tracing_far_field=False,
                         hlod_builder_settings=HLODBuilderInstancingSettings())

    # Sets a property; a new type brings new settings.
    def set_editor_property(self, name, value, notify=None):
        if name == "layer_type" and value != self.props.get(name):
            approximate = value == "HLODLayerType.MESH_APPROXIMATE"
            self.props["hlod_builder_settings"] = (HLODBuilderMeshApproximateSettings() if approximate
                                                   else HLODBuilderInstancingSettings())
        super().set_editor_property(name, value)


class OldHLODLayer(HLODLayer):
    # An HLOD layer of an engine without parent layers.
    def __init__(self, path):
        super().__init__(path)
        del self.props["parent_layer"]


class FakeMaterialLibrary:
    # The material calls the HLOD material uses: the flatten material's glow comes from one texture expression.
    links = []
    outputs = {}
    glow_source = None

    @staticmethod
    def get_material_property_input_node(material, prop):
        return FakeMaterialLibrary.glow_source

    @staticmethod
    def get_material_property_input_node_output_name(material, prop):
        return "RGB"

    @staticmethod
    def create_material_expression(material, cls, x, y):
        return cls()

    @staticmethod
    def connect_material_expressions(source, output, target, target_input):
        FakeMaterialLibrary.links.append((source, output, target, target_input))
        return True

    @staticmethod
    def connect_material_property(source, output, prop):
        FakeMaterialLibrary.outputs[prop] = source
        return True

    @staticmethod
    def recompile_material(material):
        pass


class WorldHlodTests(unittest.TestCase):
    def setUp(self):
        self.folder = fake_engine.temp_folder()
        self.store = fake_engine.Store()
        self.root = self.folder.__enter__()
        self.engine = fake_engine.engine(self.store)
        self.engine.__enter__()
        FakeMaterialLibrary.links = []
        FakeMaterialLibrary.outputs = {}
        FakeMaterialLibrary.glow_source = fake_unreal.Expression()
        self.names = mock.patch.dict(UNREAL.__dict__, {
            "HLODLayer": HLODLayer, "HLODLayerFactory": lambda: None,
            "HLODLayerType": fake_unreal.EnumStandIn("HLODLayerType"),
            "MaterialProperty": fake_unreal.EnumStandIn("MaterialProperty"),
            "EditorAssetLibrary": type("Assets", (), {"duplicate_asset": staticmethod(self.duplicate)})})
        self.names.start()
        UNREAL.MaterialEditingLibrary = FakeMaterialLibrary
        self.night = mock.patch.object(hlod_material, "night_collection", lambda ctx: "MPC_Plynth")
        self.night.start()

    def tearDown(self):
        for patch in reversed(getattr(self, "modifier_patches", [])):
            patch.stop()
        self.night.stop()
        self.names.stop()
        self.engine.__exit__(None, None, None)
        self.folder.__exit__(None, None, None)

    # Copies an engine material into the store, as the editor's duplicate call does.
    def duplicate(self, source, path):
        return self.store.add(fake_engine.Material(path))

    # Returns a context for a send with or without a far version and the world settings given.
    def context(self, far=True, layer=None, loaded=True):
        ctx = fake_engine.context(self.root, world={"spatially_loaded": loaded, "hlod_layer": layer})
        if far:
            ctx.far_proxy = {"mesh": "/Game/Plynth/House/Meshes/Far/SM_House_Far", "distance_cm": 15000.0}
        return ctx

    # Runs the world step's layer part and the check, and returns the check's answer.
    def send(self, ctx):
        world.apply(ctx)
        return hlod_check.run(ctx)

    # Plynth's far layer gets the approximated parent with its cells, range, far field, baked glow and the night
    # material, and the check passes.
    def test_chain_is_made(self):
        ctx = self.context()
        status, message = self.send(ctx)
        self.assertEqual(status, "pass", message)
        self.assertIn("glows at night", message)
        layer, parent = self.store.assets[FAR], self.store.assets[FAR1]
        self.assertEqual(layer.props["layer_type"], "HLODLayerType.INSTANCING")
        self.assertIs(layer.props["parent_layer"], parent)
        self.assertEqual(parent.props["layer_type"], "HLODLayerType.MESH_APPROXIMATE")
        self.assertEqual((parent.props["cell_size"], parent.props["loading_range"]), (102400, 409600.0))
        self.assertIs(parent.props["is_spatially_loaded"], True)
        self.assertIs(parent.props["force_ray_tracing_far_field"], True)
        settings = parent.props["hlod_builder_settings"]
        self.assertIs(settings.props["mesh_approximation_settings"].props["material_settings"].props["emissive_map"],
                      True)
        self.assertIs(settings.props["hlod_material"], self.store.assets[hlod_material.PATH])
        self.assertEqual(parent.tags[world.CHAIN_TAG], world.CHAIN_VERSION)
        self.assertEqual(layer.tags[world.CHAIN_TAG], world.CHAIN_VERSION)
        self.assertTrue(any(note.startswith("HLOD chain: HLOD_Plynth_Far places the far versions up to 512 m")
                            for note in ctx.result.notes), ctx.result.notes)

    # The night material multiplies what fed the glow by the night amount of Plynth's collection.
    def test_material_follows_the_night(self):
        self.send(self.context())
        source = FakeMaterialLibrary.glow_source
        times = [link[2] for link in FakeMaterialLibrary.links if link[0] is source]
        self.assertEqual(len(times), 1)
        self.assertEqual(FakeMaterialLibrary.links[0][1:], ("RGB", times[0], "A"))
        night = [link[0] for link in FakeMaterialLibrary.links if link[2] is times[0] and link[3] == "B"][0]
        self.assertEqual(night.properties, {"collection": "MPC_Plynth", "parameter_name": "NightAmount"})
        self.assertIs(FakeMaterialLibrary.outputs["MaterialProperty.MP_EMISSIVE_COLOR"], times[0])
        self.assertEqual(self.store.assets[hlod_material.PATH].tags.get("PlynthSource"), hlod_material.VERSION)

    # Without the night collection the chain is still made and the far mesh keeps its day look, with a note.
    def test_no_night_collection(self):
        with mock.patch.object(hlod_material, "night_collection", lambda ctx: None):
            ctx = self.context()
            status, message = self.send(ctx)
        self.assertEqual(status, "pass", message)
        self.assertIn("day look", message)
        self.assertNotIn(hlod_material.PATH, self.store.assets)
        self.assertTrue(any("no night collection" in note for note in ctx.result.notes), ctx.result.notes)

    # A flatten material with no glow input is removed again and the chain keeps the engine's material.
    def test_material_without_glow(self):
        FakeMaterialLibrary.glow_source = None
        ctx = self.context()
        status, message = self.send(ctx)
        self.assertEqual(status, "pass", message)
        self.assertNotIn(hlod_material.PATH, self.store.assets)
        self.assertIsNone(self.store.assets[FAR1].props["hlod_builder_settings"].props["hlod_material"])

    # Puts the engine's modifier and Plynth's Blueprint calls on the stand-in module for one test. Returns the engine's
    # modifier class, the class Plynth's modifier Blueprint makes and its default object.
    def modifier_engine(self):
        class Modifier(fake_engine.Obj):
            pass

        class Blueprint(fake_engine.Asset):
            pass

        # The engine's struct and class carry only the properties its headers give them: ParameterName and
        # OverrideValue, MPC and ScalarParameters.
        made_class = fake_engine.Asset(world.MODIFIER_PATH + "_C")
        default = Modifier(mpc=None, scalar_parameters=[])
        assets = type("Assets", (), {"duplicate_asset": staticmethod(self.duplicate),
                                     "load_blueprint_class": staticmethod(
                                         lambda path: made_class if path in self.store.assets else None)})
        patches = [mock.patch.object(UNREAL, "MaterialParameterCollectionHLODModifier", Modifier, create=True),
                   mock.patch.object(UNREAL, "HLODModifierScalarParameter",
                                     lambda: fake_engine.Obj(parameter_name="None", override_value=0.0), create=True),
                   mock.patch.object(UNREAL, "get_default_object",
                                     lambda cls: default if cls is made_class else None, create=True),
                   mock.patch.object(UNREAL, "Blueprint", Blueprint, create=True),
                   mock.patch.object(UNREAL, "BlueprintFactory", lambda: fake_engine.Obj(parent_class=None),
                                     create=True),
                   mock.patch.object(UNREAL, "BlueprintEditorLibrary", mock.Mock(), create=True),
                   mock.patch.object(UNREAL, "EditorAssetLibrary", assets, create=True)]
        for patch in patches:
            patch.start()
        self.modifier_patches = patches
        return Modifier, made_class, default

    # Adds Plynth's parent layer of an engine whose layers take a modifier class.
    def layer_with_modifier(self, modifier_class=None):
        made = HLODLayer(FAR1)
        made.props["hlod_modifier_class"] = modifier_class
        return self.store.add(made)

    # With the engine's modifier the parent layer bakes with NightAmount at 1, once, and the send says nothing about it.
    # The layer takes Plynth's Blueprint child of the modifier, whose saved defaults name the collection and the value,
    # since the engine class's own defaults last only for the editor session.
    def test_night_is_baked(self):
        _, made_class, default = self.modifier_engine()
        self.layer_with_modifier()
        ctx = self.context()
        self.send(ctx)
        parent = self.store.assets[FAR1]
        self.assertIn(world.MODIFIER_PATH, self.store.assets)
        self.assertIs(parent.props["hlod_modifier_class"], made_class)
        made = default.props["scalar_parameters"][0]
        self.assertEqual(default.props, {"mpc": "MPC_Plynth", "scalar_parameters": [made]})
        self.assertEqual(made.props, {"parameter_name": "NightAmount", "override_value": 1.0})
        self.assertEqual(parent.tags[world.NIGHT_TAG], world.NIGHT_VERSION)
        self.assertEqual(ctx.result.asset_action(world.MODIFIER_PATH), "created")
        self.assertIs(ctx.hlod_chain["night_bake"], True)
        self.assertFalse(any("bake the night" in note for note in ctx.result.notes), ctx.result.notes)
        again = self.context()
        world.apply(again)
        self.assertIs(again.hlod_chain["night_bake"], True)
        self.assertEqual(again.result.asset_action(world.MODIFIER_PATH), "unchanged")

    # A layer an earlier version tagged while it set the engine's own class gets Plynth's Blueprint on the next send.
    def test_night_bake_moves_to_the_blueprint(self):
        modifier, made_class, default = self.modifier_engine()
        parent = self.layer_with_modifier(modifier)
        parent.tags[world.NIGHT_TAG] = world.NIGHT_VERSION
        ctx = self.context()
        self.send(ctx)
        self.assertIs(parent.props["hlod_modifier_class"], made_class)
        self.assertEqual(default.props["mpc"], "MPC_Plynth")
        self.assertIs(ctx.hlod_chain["night_bake"], True)

    # An engine without the modifier gets a note, and the chain is still made and passes its check.
    def test_night_bake_missing(self):
        ctx = self.context()
        status, message = self.send(ctx)
        self.assertEqual(status, "pass", message)
        self.assertIs(ctx.hlod_chain["night_bake"], False)
        self.assertTrue(any("bake the night" in note for note in ctx.result.notes), ctx.result.notes)
        self.assertNotIn(world.NIGHT_TAG, self.store.assets[FAR1].tags)

    # A layer the job names is the user's: no parent is set and no parent layer is made.
    def test_user_layer_left_alone(self):
        mine = self.store.add(HLODLayer("/Game/Mine/HLOD_City"))
        ctx = self.context(layer="/Game/Mine/HLOD_City")
        status, message = self.send(ctx)
        self.assertEqual(status, "pass", message)
        self.assertIn("leaves as it is", message)
        self.assertIsNone(mine.props["parent_layer"])
        self.assertEqual(mine.tags.get(world.CHAIN_TAG), None)
        self.assertNotIn(FAR1, self.store.assets)
        self.assertNotIn(FAR, self.store.assets)

    # A send without a far version has no Plynth layer and no chain.
    def test_no_far_version(self):
        ctx = self.context(far=False)
        status, message = self.send(ctx)
        self.assertEqual((status, message), ("pass", "The copies use no HLOD layer."))
        self.assertNotIn(FAR, self.store.assets)
        self.assertNotIn(FAR1, self.store.assets)
        self.assertFalse(world.uses_chain(ctx))

    # Copies that do not stream use no layer, so no chain either.
    def test_always_loaded_copies(self):
        ctx = self.context(loaded=False)
        self.assertEqual(self.send(ctx)[0], "pass")
        self.assertNotIn(FAR1, self.store.assets)

    # The far layer of an earlier Plynth, made without a parent, gets the chain on the next send.
    def test_older_far_layer_gets_the_chain(self):
        old = self.store.add(HLODLayer(FAR))
        ctx = self.context()
        self.assertEqual(self.send(ctx)[0], "pass")
        self.assertIs(old.props["parent_layer"], self.store.assets[FAR1])
        self.assertEqual(ctx.result.asset_action(FAR), "updated")

    # Changes made in the editor to a chain set before stay, and the check warns instead of failing.
    def test_user_changes_kept(self):
        self.send(self.context())
        parent = self.store.assets[FAR1]
        parent.props["loading_range"] = 800000.0
        status, message = self.send(self.context())
        self.assertEqual(parent.props["loading_range"], 800000.0)
        self.assertEqual(status, "warning", message)
        self.assertIn("loading_range", message)

    # A chain setting that did not hold in the send that set it fails the check.
    def test_setting_that_did_not_hold(self):
        ctx = self.context()
        world.apply(ctx)
        self.store.assets[FAR].props["parent_layer"] = None
        status, message = hlod_check.run(ctx)
        self.assertEqual(status, "fail", message)
        self.assertIn("parent", message)

    # An engine without parent layers keeps the far layer as it is and the check warns with a clear sentence.
    def test_engine_without_parent_layers(self):
        with mock.patch.dict(UNREAL.__dict__, {"HLODLayer": OldHLODLayer}):
            ctx = self.context()
            status, message = self.send(ctx)
        self.assertEqual(status, "warning", message)
        self.assertIn("no parent setting", message)
        self.assertNotIn(FAR1, self.store.assets)

    # An engine without the far field setting still gets the rest of the chain, with a warning naming it.
    def test_engine_without_far_field(self):
        real = HLODLayer.__init__

        def without(layer, path):
            real(layer, path)
            del layer.props[world.FAR_FIELD]
        with mock.patch.object(HLODLayer, "__init__", without):
            status, message = self.send(self.context())
        self.assertEqual(status, "warning", message)
        self.assertIn(world.FAR_FIELD, message)
        self.assertIs(self.store.assets[FAR].props["parent_layer"], self.store.assets[FAR1])


if __name__ == "__main__":
    unittest.main()
