import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Obj  # noqa: E402
from plynth_unreal import assembly, components  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

FAR = {"mesh": "/Game/Plynth/House/Meshes/Far/SM_House_Far", "distance_cm": 15000.0}


class Leaf:
    # A leaf component of a door copy.
    def __init__(self, name, tags=()):
        self.name = name
        self.props = {"component_tags": list(tags), "ld_max_draw_distance": 0.0}

    def get_name(self):
        return self.name

    def get_editor_property(self, name):
        if name not in self.props:
            raise AttributeError(name)
        return self.props[name]

    def set_editor_property(self, name, value):
        self.props[name] = value


class DoorCopy:
    # The actor a child actor component makes, with its components.
    def __init__(self, leaves, hlod=True):
        self.leaves = leaves
        self.props = {"enable_auto_lod_generation": True} if hlod else {}

    def get_components_by_class(self, found_class):
        return self.leaves

    def get_editor_property(self, name):
        if name not in self.props:
            raise AttributeError(name)
        return self.props[name]

    def set_editor_property(self, name, value):
        self.props[name] = value


class Holder(Leaf):
    # The child actor component template.
    def __init__(self, actor):
        super().__init__("Door_o1")
        self.props["child_actor_template"] = actor


# Returns a door child spec of the openings group.
def door_spec(actor_class):
    data = gc.opening_data(None, 90.0, "o1", [])
    return bp.spec("Door_o1", "child", "openings", actor_class=actor_class, data=data)


class LeafDistanceTests(unittest.TestCase):
    # Runs add_draw_distances on specs with a far version, and an HLOD layer when asked.
    def planned(self, specs, hlod=None, far=True, loaded=True):
        ctx = fake_engine.context("x", world={"spatially_loaded": loaded, "hlod_layer": hlod})
        ctx.instance_doc = None
        ctx.far_proxy = dict(FAR) if far else None
        assembly.add_draw_distances(ctx, specs)
        return specs

    # A door leaf spec gets the far distance and a light does not.
    def test_leaf_distance_is_planned(self):
        light = bp.spec("Lamp", "child", "props", actor_class="/Game/My", data={"Intensity": 1.0})
        specs = self.planned([door_spec(gc.class_path("door")), light])
        self.assertEqual(specs[0]["values"]["leaf_max_draw_cm"], 15000.0)
        self.assertNotIn("leaf_max_draw_cm", specs[1]["values"])

    # A far version of copies that stream, with no HLOD layer named, goes into Plynth's own far layer; always loaded
    # copies need no HLOD.
    def test_far_version_without_a_layer_uses_plynths_layer(self):
        specs = self.planned([door_spec(gc.class_path("door"))])
        self.assertIs(specs[0]["values"]["hlod"], False)
        self.assertIs(specs[-1]["values"]["hlod"], True)
        ctx = fake_engine.context("x", world={"spatially_loaded": True, "hlod_layer": None})
        ctx.far_proxy = dict(FAR)
        self.assertEqual(assembly.hlod_layer(ctx), assembly.FAR_HLOD_LAYER)
        specs = self.planned([door_spec(gc.class_path("door"))], loaded=False)
        self.assertNotIn("hlod", specs[0]["values"])
        ctx.far_proxy = None
        self.assertIsNone(assembly.hlod_layer(ctx))

    # Without a far version nothing is planned for leaves.
    def test_no_far_no_leaf_distance(self):
        specs = self.planned([door_spec(gc.class_path("door"))], far=False)
        self.assertNotIn("leaf_max_draw_cm", specs[0]["values"])

    # With an HLOD layer only the far component is marked into the HLOD mesh.
    def test_only_far_goes_into_hlod(self):
        mesh = bp.spec("Walls", "mesh", "shell", mesh="/Game/W")
        specs = self.planned([mesh, door_spec(gc.class_path("door"))], hlod="/Game/Plynth/HLOD")
        self.assertIs(specs[0]["values"]["hlod"], False)
        self.assertIs(specs[1]["values"]["hlod"], False)
        far = specs[-1]
        self.assertEqual(far["name"], assembly.FAR_NAME)
        self.assertIs(far["values"]["hlod"], True)

    # An HLOD layer alone, with no far version, changes nothing.
    def test_hlod_without_far(self):
        mesh = bp.spec("Walls", "mesh", "shell", mesh="/Game/W")
        specs = self.planned([mesh], hlod="/Game/Plynth/HLOD", far=False)
        self.assertNotIn("hlod", specs[0]["values"])

    # The spec fingerprint changes when the leaf distance or the HLOD flag does, so the Blueprint is rewritten.
    def test_hash_changes(self):
        plain = door_spec(gc.class_path("door"))
        far = self.planned([door_spec(gc.class_path("door"))])[0]
        self.assertNotEqual(bp.spec_hash(plain), bp.spec_hash(far))


class WriteLeafTests(unittest.TestCase):
    # Writes a door child spec onto a template whose copy has the leaves given.
    def write(self, leaves, actor_class, hlod=True):
        ctx = fake_engine.context("x")
        item = door_spec(actor_class)
        item["values"]["leaf_max_draw_cm"] = 15000.0
        holder = Holder(DoorCopy(leaves, hlod))
        components.write_leaf_distance(ctx, holder, item)
        return ctx, holder

    # Plynth's class has its leaf found by name, and only the copy changes.
    def test_own_class_leaf_by_name(self):
        leaf, other = Leaf(gc.LEAF), Leaf("Frame")
        ctx, _ = self.write([other, leaf], gc.class_path("door"))
        self.assertEqual(leaf.props["ld_max_draw_distance"], 15000.0)
        self.assertEqual(other.props["ld_max_draw_distance"], 0.0)
        self.assertEqual(ctx.result.notes, [])

    # A user's class gets it on the tagged leaf.
    def test_user_class_tagged_leaf(self):
        leaf, other = Leaf("Panel", ["PlynthLeaf"]), Leaf(gc.LEAF)
        ctx, _ = self.write([other, leaf], "/Game/Mine/BP_MyDoor")
        self.assertEqual(leaf.props["ld_max_draw_distance"], 15000.0)
        self.assertEqual(other.props["ld_max_draw_distance"], 0.0)
        self.assertEqual(ctx.result.notes, [])

    # A user's class with no tagged leaf gets a note and nothing is set.
    def test_user_class_without_tag_is_a_note(self):
        leaf = Leaf(gc.LEAF)
        ctx, _ = self.write([leaf], "/Game/Mine/BP_MyDoor")
        self.assertEqual(leaf.props["ld_max_draw_distance"], 0.0)
        self.assertEqual(len(ctx.result.notes), 1)
        self.assertIn("PlynthLeaf", ctx.result.notes[0])

    # A spec without the value is left alone.
    def test_no_value_no_change(self):
        ctx = fake_engine.context("x")
        leaf = Leaf(gc.LEAF)
        holder = Holder(DoorCopy([leaf]))
        components.write_leaf_distance(ctx, holder, door_spec(gc.class_path("door")))
        self.assertEqual(leaf.props["ld_max_draw_distance"], 0.0)
        self.assertEqual(ctx.result.notes, [])


class WriteHlodTests(unittest.TestCase):
    # The flag is written under the first property name the engine has, and a spec without it changes nothing.
    def test_flags(self):
        mesh = Leaf("Walls")
        mesh.props["enable_auto_lod_generation"] = True
        components.write_hlod(mesh, {"hlod": False})
        self.assertIs(mesh.props["enable_auto_lod_generation"], False)
        components.write_hlod(mesh, {"hlod": True})
        self.assertIs(mesh.props["enable_auto_lod_generation"], True)
        components.write_hlod(mesh, {})
        self.assertIs(mesh.props["enable_auto_lod_generation"], True)

    # A later engine name is used when the first is missing.
    def test_other_name(self):
        mesh = Leaf("Walls")
        mesh.props["include_in_hlod"] = True
        components.write_hlod(mesh, {"hlod": False})
        self.assertIs(mesh.props["include_in_hlod"], False)

    # A missing template or an engine with no such property does not fail the send.
    def test_missing_is_quiet(self):
        components.write_hlod(None, {"hlod": False})
        components.write_hlod(Leaf("Walls"), {"hlod": False})


class LooksCheckTests(unittest.TestCase):
    # The looks check expects the far swap distance a send gave a mesh, not zero, and still catches a wrong one.
    def test_far_distance_is_expected(self):
        from plynth_unreal.checks import looks as looks_check
        item = bp.spec("Lib_door_0", "mesh", "shell", mesh="/Game/D", max_draw_cm=6000.0)
        item["values"]["transform"] = bp.transform()
        ctx = fake_engine.context("x")
        ctx.components = [item]
        ctx.groups = {"shell"}
        template = Leaf("Lib_door_0")
        template.props.update({"min_draw_distance": 0.0, "ld_max_draw_distance": 6000.0, "custom_primitive_data": None})
        self.assertEqual(looks_check.template_problems(ctx, {"Lib_door_0": template}), [])
        template.props["ld_max_draw_distance"] = 0.0
        self.assertEqual(len(looks_check.template_problems(ctx, {"Lib_door_0": template})), 1)


if __name__ == "__main__":
    unittest.main()
