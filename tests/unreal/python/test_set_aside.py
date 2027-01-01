import enum
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_engine  # noqa: E402
import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import component_state as state  # noqa: E402
from plynth_unreal import jobfile, set_aside  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import blueprint as step  # noqa: E402


class Units(enum.Enum):
    LUMENS = 1
    CANDELAS = 2


class Point:
    # A vector of the engine: made without values, which are set after.
    def __init__(self, x=0.0, y=0.0, z=0.0):
        self.x, self.y, self.z = x, y, z


class Asset:
    # An asset known by its path.
    def __init__(self, path):
        self.path = path

    def get_path_name(self):
        return self.path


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


class PackTests(unittest.TestCase):
    # Every kind of value a user can change comes back as the value it was.
    def test_values_come_back(self):
        paint = Asset("/Game/Mine/M_Gold.M_Gold")
        for value, current in ((90.5, 1.0), (False, True), (3, 1), (Point(1.0, 2.5, -3.0), Point()),
                               (Units.CANDELAS, Units.LUMENS), ([paint, None], [])):
            back = set_aside.unpack(set_aside.pack(value), current, {paint.path: paint}.get)
            self.assertEqual(state.fingerprint(back), state.fingerprint(value))

    # Only what is no longer as Plynth wrote it is kept.
    def test_only_changed_values_are_kept(self):
        last = {"intensity": state.fingerprint(800.0), "visible": state.fingerprint(True)}
        self.assertIsNone(set_aside.entry_of({"intensity": 800.0, "visible": True}, last))
        self.assertIsNone(set_aside.entry_of({"intensity": 90.0}, None))
        entry = set_aside.entry_of({"intensity": 90.0, "visible": True}, last)
        self.assertEqual(list(entry["values"]), ["intensity"])
        self.assertEqual(set_aside.parse(set_aside.dump({"lamp": entry})), {"lamp": entry})

    # Text that is no record gives none, and no entries give no text.
    def test_bad_text(self):
        self.assertEqual(set_aside.parse("{"), {})
        self.assertEqual(set_aside.parse('{"lamp": {"last": 1}}'), {})
        self.assertEqual(set_aside.dump({}), "")


class SwitchTests(unittest.TestCase):
    # Starts with a Blueprint that holds one lamp as Plynth wrote it.
    def setUp(self):
        self.tags = {}
        self.parts = {"Lamp": (None, self.lamp())}
        self.tags[state.TAG_VALUES] = state.dump({"lamp": {"intensity": state.fingerprint(800.0),
                                                           "cast_shadows": state.fingerprint(True)}})

    # Returns a lamp as a send writes it.
    def lamp(self):
        return Template(intensity=800.0, cast_shadows=True)

    # Carries out a send that takes the lamp out or adds it.
    def send(self, shell_only, groups=("shell", "openings", "props"), adds=()):
        ctx = types.SimpleNamespace(job={"shell_only": True} if shell_only else {"format": "plynth-unreal-job"}, groups=groups)
        plan = {"remove": [name for name in self.parts if shell_only], "change": [],
                "add": [{"name": name, "kind": "light"} for name in adds]}

        def add(blueprint, parent, key, name):
            made = Template(intensity=5000.0, cast_shadows=True)  # the values of a new light of the engine
            self.parts[name] = (None, made)
            return None, made

        def write(ctx, template, item):
            template.props.update(self.lamp().props)

        with mock.patch.object(step.ue, "get_tag", lambda asset, tag: self.tags.get(tag, "")), \
                mock.patch.object(step.ue, "set_tag", lambda asset, tag, value: self.tags.__setitem__(tag, value)), \
                mock.patch.object(unreal, "PropertyAccessChangeNotifyMode", mock.Mock(NEVER="never"), create=True), \
                mock.patch.object(step.link_bundle, "hold_blueprint"), \
                mock.patch.object(step.link_bundle, "add_parts", return_value=None), \
                mock.patch.object(step.link_bundle, "followers", return_value=None), \
                mock.patch.object(step.components, "engine_class", return_value=None), \
                mock.patch.object(step.components, "remove", return_value=True), \
                mock.patch.object(step.components, "add", add), \
                mock.patch.object(step.components, "write", write), \
                mock.patch.object(step.bp, "class_key", return_value="light_point"):
            return step.write_parts(ctx, mock.Mock(), None, None, self.parts, plan)

    # A lamp the user dimmed goes with a shell only send and comes back dimmed with the whole building.
    def test_a_changed_lamp_comes_back(self):
        self.parts["Lamp"][1].props["intensity"] = 90.0
        self.send(True)
        self.assertEqual(self.parts, {})
        self.assertIn("lamp", set_aside.parse(self.tags[set_aside.TAG]))
        self.send(True)  # a second shell only send forgets nothing
        kept = self.send(False, adds=["Lamp"])
        self.assertEqual(self.parts["Lamp"][1].props, {"intensity": 90.0, "cast_shadows": True})
        self.assertEqual(kept, {"Lamp": ["intensity"]})
        self.assertEqual(self.tags[set_aside.TAG], "")
        # The next plan still knows that the user changed it.
        self.assertEqual(state.parse(self.tags[state.TAG_VALUES])["lamp"]["intensity"], state.fingerprint(800.0))

    # A lamp nobody touched leaves no note, and a part that is gone from the plan leaves none after a whole send.
    def test_nothing_is_left_behind(self):
        self.send(True)
        self.assertNotIn(set_aside.TAG, self.tags)
        self.parts["Lamp"] = (None, self.lamp())
        self.tags[state.TAG_VALUES] = state.dump({"lamp": {"intensity": state.fingerprint(700.0)}})
        self.send(True)
        self.assertTrue(self.tags[set_aside.TAG])
        self.send(False, groups=("shell",))
        self.assertTrue(self.tags[set_aside.TAG])
        self.send(False)
        self.assertEqual(self.tags[set_aside.TAG], "")

    # A part that goes because the plan changed is not set aside by a normal send.
    def test_a_normal_send_sets_nothing_aside(self):
        self.parts["Lamp"][1].props["intensity"] = 90.0
        with mock.patch.object(set_aside, "entry_of", side_effect=AssertionError("not asked for")):
            self.send(False)
        self.assertNotIn(set_aside.TAG, self.tags)


class JobTests(unittest.TestCase):
    # The job may say the send is a shell only one, as true or false.
    def test_shell_only_in_the_job(self):
        self.assertIn("shell_only", jobfile.OPTIONAL_KEYS)
        with tempfile.TemporaryDirectory() as folder:
            jobfile.validate(fake_engine.job(folder, shell_only=True))
            with self.assertRaises(LinkError):
                jobfile.validate(fake_engine.job(folder, shell_only="yes"))


if __name__ == "__main__":
    unittest.main()
