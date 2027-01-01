import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import MaterialInstanceConstant, Obj, Store, StaticMesh, Texture, engine, material, temp_folder  # noqa: E402
from plynth_unreal import library_manifest, slot_audit  # noqa: E402
from plynth_unreal.steps import library_instances  # noqa: E402

FOLDER = "/Game/Plynth/Library/Assets/PlanterConcreteLong"
MESH = FOLDER + "/SM_PlanterConcreteLong"
BOX = "PlanterConcreteLong_flowerBox"
BOX_1 = "PlanterConcreteLong_flowerBox_001"


# Returns a library instance of the planter, with a picture bound when pictured.
def instance(name, pictured=True):
    made = MaterialInstanceConstant(FOLDER + "/MI_" + name)
    made.tags[library_manifest.TAG_LIBRARY] = "asset:planter_concrete_long"
    if pictured:
        made.props["texture_parameter_values"].append(
            Obj(parameter_info=Obj(name="BaseColorMap"), parameter_value=Texture("/Game/T_" + name)))
    return made


class SlotAuditTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)
        self.folder_manager = temp_folder()
        self.addCleanup(self.folder_manager.__exit__, None, None, None)
        self.ctx = fake_engine.context(self.folder_manager.__enter__(), None)
        self.entries = dict((key, material(key, asset="planter_concrete_long",
                                           textures={"base_color": "Textures/T_%s_BaseColor.jpg" % key}))
                            for key in (BOX, BOX_1))
        # The materials file names the slots after the file's names; the engine keeps "flowerBox_001".
        self.slots = {library_instances.slot_key(BOX): BOX, library_instances.slot_key(BOX + ".001"): BOX_1}

    # Puts the planter mesh with its two slots in the store and the library plan on the context.
    def planter(self, keys):
        mesh = self.store.add(StaticMesh(MESH, [BOX, BOX_1]))
        for made in keys.values():
            self.store.add(made)
        library_instances.put_on_slots(self.ctx, mesh, keys, self.slots)
        self.ctx.library_slot_plans = {MESH: {"keys": keys, "slots": self.slots, "entries": self.entries}}
        return mesh

    # A file's X.001 slot and the engine's X_001 slot are the same slot, so each keeps its own instance (issue 284).
    def test_numbered_slots_get_their_own_instance(self):
        keys = {BOX: instance(BOX), BOX_1: instance(BOX_1)}
        mesh = self.planter(keys)
        slots = mesh.get_editor_property("static_materials")
        self.assertIs(slots[0].get_editor_property("material_interface"), keys[BOX])
        self.assertIs(slots[1].get_editor_property("material_interface"), keys[BOX_1])
        self.assertEqual(slot_audit.problems(self.ctx), [])

    # A slot left without a material is named as an error.
    def test_a_slot_on_the_default_material_is_named(self):
        self.planter({BOX: instance(BOX)})
        found = slot_audit.problems(self.ctx)
        self.assertEqual(len(found), 1)
        self.assertIn(BOX_1, found[0])
        self.assertIn("default material", found[0])
        self.assertIn("1 material slots are wrong", slot_audit.sentence(found))

    # An instance without a picture, for a material whose maps the file lists, is named too.
    def test_an_instance_without_its_pictures_is_named(self):
        self.planter({BOX: instance(BOX), BOX_1: instance(BOX_1, pictured=False)})
        found = slot_audit.problems(self.ctx)
        self.assertEqual(len(found), 1)
        self.assertIn("without any of its pictures", found[0])

    # Without Pack with materials nothing is checked.
    def test_nothing_without_pack(self):
        self.planter({})
        self.ctx.pack = False
        self.assertEqual(slot_audit.problems(self.ctx), [])

    # The slot key keeps letters, digits and underscores and makes the rest underscores, in lower case.
    def test_slot_key(self):
        self.assertEqual(library_instances.slot_key("LampUser3_AR3DMat Architectural Clear Glass.001"),
                         "lampuser3_ar3dmat_architectural_clear_glass_001")


if __name__ == "__main__":
    unittest.main()
