import copy
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fake_unreal  # noqa: E402

fake_unreal.install()
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "engines", "unreal"))
from plynth_unreal import live  # noqa: E402


# A transform as the message holds it, in metres.
def at(x, y=0.0):
    return {"location": [x, y, 0.0], "rotation_z_degrees": 0.0, "scale": [1.0, 1.0, 1.0]}


# A component of the building that was sent.
def component(name, kind, mesh, places):
    places = [live.assembly.unreal_transform(at(x)) for x in places]
    values = {"mesh": "/Game/Plynth/Library/" + mesh, "transform": places[0]}
    if kind == "instanced":
        values = {"mesh": values["mesh"], "transform": live.assembly.unreal_transform(at(0.0)), "instances": places}
    return {"name": name, "kind": kind, "group": "props", "values": values}


class LiveTest(unittest.TestCase):
    def setUp(self):
        self.base = [component("Sofa", "mesh", "SM_sofa", [1.0]),
                     component("Chairs", "instanced", "SM_chair", [1.0, 2.0, 3.0])]
        self.sent = copy.deepcopy(self.base)

    # A move touches the one copy that stood at the old place, and the base stays as it was sent.
    def test_move(self):
        out = live.patched(self.base, {"parts": [{"mesh": "SM_chair", "from": at(2.0), "to": at(2.5)}]})
        self.assertEqual(live.assembly.unreal_transform(at(2.5)), out[1]["values"]["instances"][1])
        self.assertIs(out[0], self.base[0])
        self.assertEqual(self.sent, self.base)
        added, changed, removed = live.difference(self.base, out)
        self.assertEqual((0, 1, 0), (len(added), len(changed), len(removed)))
        self.assertTrue(live.only_places(*changed[0]))

    # Parts that trade places each go to their own new place.
    def test_swap(self):
        out = live.patched(self.base, {"parts": [{"mesh": "SM_chair", "from": at(1.0), "to": at(2.0)},
                                                 {"mesh": "SM_chair", "from": at(2.0), "to": at(1.0)}]})
        self.assertEqual([live.assembly.unreal_transform(at(x)) for x in (2.0, 1.0, 3.0)], out[1]["values"]["instances"])

    # An empty message is the building as it was sent, which is how undo works.
    def test_undo(self):
        self.assertEqual(([], [], []), live.difference(self.base, live.patched(self.base, {})))

    # A part with no new place goes, and its component with it when it was the last.
    def test_remove(self):
        out = live.patched(self.base, {"parts": [{"mesh": "SM_sofa", "from": at(1.0), "to": None},
                                                 {"mesh": "SM_chair", "from": at(1.0), "to": None}]})
        self.assertEqual(["Chairs"], [item["name"] for item in out])
        self.assertEqual(2, len(out[0]["values"]["instances"]))
        self.assertEqual(3, len(self.base[1]["values"]["instances"]))

    # One more copy goes into the component that holds the others, which needs no compile.
    def test_copy(self):
        out = live.patched(self.base, {"added": [{"mesh": "SM_chair", "like": at(1.0), "to": at(9.0)}]})
        self.assertEqual(4, len(out[1]["values"]["instances"]))
        self.assertTrue(live.only_places(self.base[1], out[1]))

    # A part that is not where the message says needs a full send.
    def test_unknown(self):
        with self.assertRaises(live.NeedsBuild):
            live.patched(self.base, {"parts": [{"mesh": "SM_chair", "from": at(7.0), "to": at(8.0)}]})

    # A live change is known again when nothing of it is left in memory, as after a restart or the send of another building.
    def test_kept(self):
        message = {"parts": [{"mesh": "SM_chair", "from": at(2.0), "to": at(2.5)}]}
        now = live.patched(self.base, message)
        tag = live.fingerprint_of(now, ["props"], True)
        base = {"job": "one", "fingerprint": "sent", "components": self.base, "groups": ["props"], "static": True}
        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.object(live, "base_file", lambda path: os.path.join(folder, "a.json")):
            with self.assertRaises(live.NeedsBuild):
                live.held("/Game/A", base, tag)
            live.keep_change("/Game/A", "one", tag, message)
            self.assertEqual(now, live.held("/Game/A", base, tag))
            with self.assertRaises(live.NeedsBuild):
                live.held("/Game/A", dict(base, job="two"), tag)
            for number in range(live.KEPT_CHANGES + 5):
                live.keep_change("/Game/A", "one", str(number), {})
            self.assertEqual(live.KEPT_CHANGES, len(live.kept_changes("/Game/A", "one")))


if __name__ == "__main__":
    unittest.main()
