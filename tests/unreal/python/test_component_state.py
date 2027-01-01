import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import component_state as state  # noqa: E402
from plynth_unreal import components, ue  # noqa: E402


class Template:
    # A component template that holds its properties; one it lacks raises, as the engine does.
    def __init__(self, **props):
        self.props = dict(props)

    def get_editor_property(self, name):
        if name not in self.props:
            raise AttributeError(name)
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


class Material:
    # A material asset known by its path.
    def __init__(self, path):
        self.path = path

    def get_path_name(self):
        return self.path


# Returns a light template as Plynth wrote it.
def light(intensity=800.0, radius=500.0, shadows=True):
    return Template(intensity=intensity, attenuation_radius=radius, cast_shadows=shadows,
                    relative_location=fake_unreal.Vector(1.0, 2.0, 3.0), component_tags=[])


# Returns a stand-in of components.write that writes the plan's light values, as write_light does.
def writer(intensity, radius, shadows):
    def write(ctx, template, item):
        template.set_editor_property("intensity", intensity)
        template.set_editor_property("attenuation_radius", radius)
        template.set_editor_property("cast_shadows", shadows)
    return write


class PlainValueTests(unittest.TestCase):
    # Two reads of the same value give one fingerprint, whatever the object or its address.
    def test_same_value_same_fingerprint(self):
        self.assertEqual(state.fingerprint(fake_unreal.Vector(1.0, 2.0, 3.0)),
                         state.fingerprint(fake_unreal.Vector(1.00001, 2.0, 3.0)))
        self.assertEqual(state.fingerprint([Material("/Game/M_A.M_A")]), state.fingerprint([Material("/Game/M_A.M_A")]))
        self.assertNotEqual(state.fingerprint([Material("/Game/M_A.M_A")]), state.fingerprint([Material("/Game/M_B.M_B")]))

    # An object without fields or a path is compared by its text without its memory address.
    def test_address_is_left_out(self):
        class Thing:
            def __init__(self, address):
                self.address = address

            def __str__(self):
                return "<Struct 'Thing' (0x%X) {a: 1}>" % self.address
        self.assertEqual(state.plain(Thing(0x1234)), state.plain(Thing(0xBEEF)))

    # The record reads back what it wrote, and text that is no record gives an empty one.
    def test_record_round_trip(self):
        record = {"light_l1": {"intensity": "abc"}}
        self.assertEqual(state.parse(state.dump(record)), record)
        self.assertEqual(state.parse(""), {})
        self.assertEqual(state.parse("not json"), {})
        self.assertEqual(state.parse("[1, 2]"), {})


class DecideTests(unittest.TestCase):
    # A value the user did not change takes the plan's new value.
    def test_untouched_value_follows_the_plan(self):
        last = {"intensity": state.fingerprint(800.0)}
        kept, wrote = state.decide({"intensity": 800.0}, {"intensity": 400.0}, last)
        self.assertEqual(kept, [])
        self.assertEqual(wrote["intensity"], state.fingerprint(400.0))

    # A value the user changed stays when the plan would change it.
    def test_users_value_stays(self):
        last = {"intensity": state.fingerprint(800.0)}
        kept, wrote = state.decide({"intensity": 120.0}, {"intensity": 400.0}, last)
        self.assertEqual(kept, ["intensity"])
        self.assertEqual(wrote["intensity"], state.fingerprint(400.0))

    # Without a note from an earlier send the component is Plynth's, as before 0.6.1.
    def test_no_note_writes_the_plan(self):
        kept, _ = state.decide({"intensity": 120.0}, {"intensity": 400.0}, None)
        self.assertEqual(kept, [])

    # A value the user set to what the plan now gives is not reported as kept.
    def test_user_value_equal_to_the_plan(self):
        last = {"intensity": state.fingerprint(800.0)}
        kept, _ = state.decide({"intensity": 400.0}, {"intensity": 400.0}, last)
        self.assertEqual(kept, [])

    # A skipped value is never kept.
    def test_skip(self):
        last = {"relative_location": state.fingerprint([0.0, 0.0, 0.0])}
        kept, _ = state.decide({"relative_location": [5.0, 0.0, 0.0]}, {"relative_location": [9.0, 0.0, 0.0]}, last,
                               state.TRANSFORM)
        self.assertEqual(kept, [])

    # The report names each component with the values it keeps.
    def test_sentence(self):
        text = state.kept_sentence("BP_House", {"Light_l1": ["intensity", "cast_shadows"]})
        self.assertIn("BP_House: 1 components keep values you changed in Unreal", text)
        self.assertIn("Light_l1 (intensity, cast_shadows)", text)


class GuardedWriteTests(unittest.TestCase):
    # Writes the plan into a template the way the Blueprint step does and returns what it gives.
    def write(self, template, last, plan):
        with mock.patch.object(components, "write", writer(*plan)):
            return components.guarded_write(None, template, {"name": "Light_l1"}, last)

    # The first send notes what it wrote; the next send with a new plan writes the values the user left alone and
    # keeps the one the user changed in the editor (issue 289).
    def test_user_change_survives_a_new_plan(self):
        template = light()
        last, kept = self.write(template, None, (800.0, 500.0, True))
        self.assertEqual(kept, [])
        template.set_editor_property("intensity", 90.0)
        _, kept = self.write(template, last, (400.0, 300.0, False))
        self.assertEqual(kept, ["intensity"])
        self.assertEqual(template.props["intensity"], 90.0)
        self.assertEqual(template.props["attenuation_radius"], 300.0)
        self.assertFalse(template.props["cast_shadows"])

    # A value set back to what Plynth wrote follows the plan again.
    def test_value_set_back_follows_the_plan(self):
        template = light()
        last, _ = self.write(template, None, (800.0, 500.0, True))
        _, kept = self.write(template, last, (400.0, 500.0, True))
        self.assertEqual(kept, [])
        self.assertEqual(template.props["intensity"], 400.0)

    # A component made again under another class carries the user's values over from the old one.
    def test_remade_component_keeps_the_users_values(self):
        old = light()
        last, _ = self.write(old, None, (800.0, 500.0, True))
        old.set_editor_property("cast_shadows", False)
        new = light()
        with mock.patch.object(components, "write", writer(800.0, 500.0, True)):
            _, kept = components.guarded_write(None, new, {"name": "Light_l1"}, last, components.snapshot(old),
                                               state.TRANSFORM)
        self.assertEqual(kept, ["cast_shadows"])
        self.assertFalse(new.props["cast_shadows"])

    # Only the values a template has are read.
    def test_snapshot_reads_only_what_the_class_has(self):
        found = components.snapshot(light())
        self.assertEqual(sorted(found), ["attenuation_radius", "cast_shadows", "intensity", "relative_location"])


class ChangingTemplateTests(unittest.TestCase):
    # A light of a placed building is only written where it differs, and the engine is not told about each value.
    def test_only_changed_values_quietly(self):
        writes = []

        class Watched(Template):
            def set_editor_property(self, name, value, notify=None):
                writes.append((name, notify))
                self.props[name] = value

        modes = mock.Mock(NEVER="never")
        with mock.patch.object(unreal, "PropertyAccessChangeNotifyMode", modes, create=True):
            template = Watched(intensity=800.0, attenuation_radius=500.0)
            with ue.changing_template(quiet=True):
                ue.try_set(template, "intensity", 900.0)
                ue.try_set(template, "attenuation_radius", 500.0)
            ue.try_set(template, "attenuation_radius", 500.0)
        self.assertEqual(writes, [("intensity", "never"), ("attenuation_radius", None)])
        self.assertEqual(template.props["intensity"], 900.0)

    # The engine keeps its own copy of the draw distance and the mesh, which only its own calls bring in line.
    def test_a_quiet_draw_distance_and_mesh_go_through_the_engine_calls(self):
        calls = []

        class Part(Template):
            def set_cull_distance(self, value):
                calls.append(value)
                self.props["ld_max_draw_distance"] = value

            def set_static_mesh(self, mesh):
                calls.append(mesh)
                self.props["static_mesh"] = mesh
                return True

        template = Part(ld_max_draw_distance=0.0, static_mesh=None)
        with mock.patch.object(unreal, "PropertyAccessChangeNotifyMode", mock.Mock(NEVER="never"), create=True):
            with ue.changing_template(quiet=True):
                ue.try_set(template, "ld_max_draw_distance", 4000.0)
                ue.try_set(template, "ld_max_draw_distance", 4000.0)
                ue.try_set(template, "static_mesh", "chair")
        self.assertEqual(calls, [4000.0, "chair"])

    # A placed building shows the new value, except where the user set their own.
    def test_placed_copies_follow_a_quiet_write(self):
        class Part(Template):
            def set_editor_property(self, name, value, notify=None):
                self.props[name] = value

        template, same, own = Part(static_mesh="wall"), Part(static_mesh="wall"), Part(static_mesh="mine")
        with mock.patch.object(unreal, "PropertyAccessChangeNotifyMode", mock.Mock(NEVER="never"), create=True):
            with ue.changing_template(quiet=True, copies=[same, own]):
                with ue.changing_template(quiet=True):
                    ue.try_set(template, "static_mesh", "wall with a window")
            ue.try_set(template, "static_mesh", "later")
        self.assertEqual([template.props["static_mesh"], same.props["static_mesh"], own.props["static_mesh"]],
                         ["later", "wall with a window", "mine"])

    # A part is hidden from the engine's search while it is written and shown again after, also for a value that can only be
    # written to a pattern.
    def test_a_part_is_hidden_while_it_is_written(self):
        class Part(Template):
            hidden = False

            def set_editor_property(self, name, value, notify=None):
                writes.append((name, self.hidden))
                if name == "pattern_only" and self.hidden:
                    raise RuntimeError("not on a placed part")
                self.props[name] = value

        def hide(part, on):
            part.hidden = on
            return True

        writes, part = [], Part(intensity=1.0, pattern_only=True)
        with mock.patch.object(unreal, "PropertyAccessChangeNotifyMode", mock.Mock(NEVER="never"), create=True):
            with ue.changing_template(quiet=True, hide=hide):
                self.assertTrue(ue.try_set(part, "intensity", 2.0))
                self.assertTrue(ue.try_set(part, "pattern_only", False))
            ue.try_set(part, "intensity", 3.0)
        self.assertEqual([("intensity", True), ("pattern_only", True), ("pattern_only", False), ("intensity", False)], writes)
        self.assertEqual((False, 3.0, False), (part.hidden, part.props["intensity"], part.props["pattern_only"]))


class EngineList:
    # A list as the engine gives it, which is no Python list.
    def __init__(self, items):
        self.items = items

    def __iter__(self):
        return iter(self.items)

    def __len__(self):
        return len(self.items)

    def __getitem__(self, index):
        return self.items[index]

    def __str__(self):
        return str([item and item.path for item in self.items])


class LostMaterials(unittest.TestCase):
    # A slot the plan leaves empty is not lost, and a repaired part is not reported as changed by the user.
    def test_the_engines_own_list_is_compared(self):
        old, new = Material("/Game/Plynth/Old"), Material("/Game/Plynth/New")
        before = {"override_materials": EngineList([None, old])}
        same = state.without_lost_materials(before, {"override_materials": EngineList([None, new])})
        self.assertIs(same, before)
        after = {"override_materials": EngineList([new, new])}
        filled = state.without_lost_materials(before, after)
        self.assertEqual(state.decide(filled, after, {"override_materials": "x"})[0], [])

    # A slot whose material was deleted is filled from the plan, and a slot with the user's own material keeps it.
    def test_an_empty_slot_is_no_choice_of_the_user(self):
        old, new, mine = Material("/Game/Plynth/Old"), Material("/Game/Plynth/New"), Material("/Game/Mine")
        last = {"override_materials": state.fingerprint([old, old])}
        for held, stays in (([None, old], []), ([None, None], []), ([None, mine], ["override_materials"])):
            template = Template(override_materials=held)
            with mock.patch.object(components, "write",
                                   lambda ctx, made, item: made.set_editor_property("override_materials", [new, new])):
                _, kept = components.guarded_write(None, template, {"name": "Shell"}, last)
            self.assertEqual(kept, stays)
            self.assertEqual(template.props["override_materials"], [new, mine if stays else new])


if __name__ == "__main__":
    unittest.main()
