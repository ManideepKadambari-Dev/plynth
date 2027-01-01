import copy
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fake_unreal  # noqa: E402

fake_unreal.install()
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "engines", "unreal"))
from plynth_unreal import components, link_bundle, live, live_meshes, live_paint, mesh_settings, openings_near, ue  # noqa: E402
from plynth_unreal import user_slots  # noqa: E402
from test_live import at  # noqa: E402
from test_live_paint import CONTENT, WALLS, Material, message, paint, sent_base  # noqa: E402

GLASS = CONTENT + "/Meshes/SM_House_Glass"
SASH = CONTENT + "/Meshes/SM_Sash"
NEW = "SM_Walls_Live_12345678"


# What was sent: walls, the glass with its far twin, and the still version of a window.
def building():
    base = sent_base()
    place = live.assembly.unreal_transform(at(0.0))
    glass = {"name": "Glass", "kind": "mesh", "group": "shell", "values": {"mesh": GLASS, "transform": place}}
    far = {"name": "Glass_Far", "kind": "mesh", "group": "shell",
           "values": {"mesh": GLASS, "transform": place, "materials": ["Clear@far"]}}
    sash = {"name": "Static_Window_o1", "kind": "mesh", "group": "openings",
            "values": {"mesh": SASH, "transform": live.assembly.unreal_transform(at(1.0)), "materials": [],
                       "tags": [openings_near.STATIC_TAG, "Static_Window_o1"]}}
    base["components"] += [glass, far, sash]
    base["paint"]["meshes"].update({GLASS: ["Clear"], SASH: ["Frame"]})
    base["paint"]["plain"] = {"Hall_Wall": "/Game/MI_hall", "Living_Wall": "/Game/MI_living", "Clear": "/Game/MI_clear",
                              "Frame": "/Game/MI_frame"}
    base["fingerprint"] = live.fingerprint_of(base["components"], base["groups"], True)
    return base


# The changed meshes of a message.
def floors(**parts):
    return message(floors=dict({"bundle": "", "moved": 0, "copied": 0, "meshes": [], "swaps": [], "added": [], "leaves": [],
                                "looks": []}, **parts))


# A new version of the walls, with a slot more.
def walls_swap(keys=("Hall_Wall", "Living_Wall", "Frame")):
    return {"meshes": [{"asset": NEW, "hash": "h", "slot_names": ["Hall_Wall", "Living_Wall", "Frame"], "translucent": False,
                        "panes": False}],
            "swaps": [{"mesh": "SM_Walls", "from": at(0.0), "to": at(0.0), "new": NEW, "keys": list(keys),
                       "was_slots": ["Hall_Wall", "Living_Wall"]}]}


class ChangedTest(unittest.TestCase):
    def setUp(self):
        self.base = building()
        self.sent = copy.deepcopy(self.base)

    # Returns the components of a message by name, and the new meshes.
    def plan(self, text):
        specs, new = live.planned(self.base, text)
        self.assertEqual(self.sent, self.base)
        return dict((item["name"], item) for item in specs), new

    # The walls show the new mesh, and a slot that showed a version of its material goes on showing it.
    def test_mesh(self):
        out, new = self.plan(floors(**walls_swap()))
        values = out["Walls"]["values"]
        self.assertEqual(CONTENT + "/Meshes/" + NEW, values["mesh"])
        self.assertEqual(["", "Living_Wall@copy3"], values["materials"])
        self.assertEqual([1.0], values["custom_data"])
        self.assertEqual(["Hall_Wall", "Living_Wall", "Frame"], new[values["mesh"]]["keys"])
        self.assertIs(self.base["components"][1], out["Chairs"])

    # Nothing of a change is left when the message has none of it.
    def test_undo(self):
        self.assertEqual(([], [], []), live.difference(self.base["components"], live.wanted_of(self.base, message())))

    # Paint of a slot shows on the new mesh too.
    def test_paint_on_top(self):
        out, _ = self.plan(dict(floors(**walls_swap()), paint=[paint()]))
        self.assertEqual(["", live_paint.version_key(paint(), False)], out["Walls"]["values"]["materials"])

    # The user's own material on a slot stays when the slot is painted.
    def test_user_slot(self):
        text = dict(floors(**walls_swap()), paint=[paint()], kept_slots={WALLS: [1]})
        out, _ = self.plan(text)
        self.assertEqual(["", "Living_Wall@copy3"], out["Walls"]["values"]["materials"])

    # A part that only shows another material keeps its mesh, so nothing is compiled.
    def test_material(self):
        swap = {"mesh": "SM_Walls", "from": at(0.0), "to": at(0.0), "new": "", "keys": ["Frame", ""],
                "was_slots": ["Hall_Wall", "Living_Wall"]}
        out, new = self.plan(floors(swaps=[swap]))
        self.assertEqual(["Frame", "Living_Wall@copy3"], out["Walls"]["values"]["materials"])
        self.assertEqual({}, new)
        self.assertTrue(live.only_places(self.base["components"][0], out["Walls"]))

    # A material no send brought over waits.
    def test_unknown_material(self):
        with self.assertRaises(live.NeedsBuild):
            self.plan(floors(**walls_swap(("Hall_Wall", "Living_Wall", "Marble"))))

    # The glass and its far twin both show the new glass. A slot without a key keeps the material it had.
    def test_glass(self):
        name = "SM_House_Live_12345678_Glass"
        out, _ = self.plan(floors(
            meshes=[{"asset": name, "hash": "h", "slot_names": ["Glass"], "translucent": True, "panes": True}],
            swaps=[{"mesh": "SM_House_Glass", "from": at(0.0), "to": at(0.0), "new": name, "keys": [""], "was_slots": ["Glass"]}]))
        path = CONTENT + "/Meshes/" + name
        self.assertEqual([path, path], [out["Glass"]["values"]["mesh"], out["Glass_Far"]["values"]["mesh"]])
        self.assertEqual(["Clear@far"], out["Glass_Far"]["values"]["materials"])
        self.assertNotIn("materials", out["Glass"]["values"])
        self.assertTrue(openings_near.GLASS_MESH.search(name))

    # A changed window hides its slot of the glass, near and far, and shows its new panes as a small part beside it.
    def test_small_glass(self):
        name = "SM_House_Live_12345678_Glass"
        self.base["paint"]["meshes"][GLASS] = ["Clear", "Clear"]
        self.sent = copy.deepcopy(self.base)
        swap = {"mesh": "SM_House_Glass", "from": at(0.0), "to": at(0.0), "new": name, "keys": [""],
                "was_slots": ["Glass_o1", "Glass_o2"], "hide": ["Glass_o2"]}
        mesh = {"asset": name, "hash": "h", "slot_names": ["Glass_o2"], "translucent": True, "panes": True}
        out, new = self.plan(floors(meshes=[mesh], swaps=[swap]))
        path = CONTENT + "/Meshes/" + name
        self.assertEqual([GLASS, GLASS], [out["Glass"]["values"]["mesh"], out["Glass_Far"]["values"]["mesh"]])
        self.assertEqual(["", live_meshes.HIDDEN], out["Glass"]["values"]["materials"])
        self.assertEqual(["Clear@far", live_meshes.HIDDEN], out["Glass_Far"]["values"]["materials"])
        self.assertEqual(path, out["Glass_" + name]["values"]["mesh"])
        self.assertEqual(path, out["Glass_Far_" + name]["values"]["mesh"])
        self.assertEqual(["Clear"], new[path]["keys"])
        self.assertTrue(live_meshes.hides(list(out.values())))

    # A window that is gone only hides its slot.
    def test_hidden_glass(self):
        swap = {"mesh": "SM_House_Glass", "from": at(0.0), "to": at(0.0), "new": "", "keys": [], "was_slots": ["Glass_o1"],
                "hide": ["Glass_o1"]}
        out, new = self.plan(floors(swaps=[swap]))
        self.assertEqual({}, new)
        self.assertEqual([live_meshes.HIDDEN], out["Glass"]["values"]["materials"])
        self.assertEqual(len(self.base["components"]), len(out))

    # A window moves, goes, or comes as one like another.
    def test_leaves(self):
        leaf = {"name": "Window_o1", "like": "", "from": at(1.0), "to": at(2.0), "new": "", "glass_only": False, "keys": []}
        out, _ = self.plan(floors(leaves=[leaf]))
        self.assertEqual(live.assembly.unreal_transform(at(2.0)), out["Static_Window_o1"]["values"]["transform"])
        out, _ = self.plan(floors(leaves=[dict(leaf, to=None)]))
        self.assertNotIn("Static_Window_o1", out)
        new = dict(leaf, name="Window_o2", like="Window_o1", to=at(5.0))
        new["from"] = None
        out, _ = self.plan(floors(leaves=[new]))
        self.assertEqual([openings_near.STATIC_TAG, "Static_Window_o2"], out["Static_Window_o2"]["values"]["tags"])
        self.assertEqual(SASH, out["Static_Window_o2"]["values"]["mesh"])
        with self.assertRaises(live.NeedsBuild):
            self.plan(floors(leaves=[dict(leaf, glass_only=True)]))
        with self.assertRaises(live.NeedsBuild):
            self.plan(floors(leaves=[dict(leaf, name="Window_o9")]))

    # One more part is drawn like one that was sent, also when that one changes in the same message.
    def test_added(self):
        parts = walls_swap()
        parts["added"] = [{"name": "Live_1", "like_mesh": "SM_Walls", "like": at(0.0), "to": at(4.0), "new": NEW,
                           "keys": ["Hall_Wall", "Living_Wall", "Frame"]}]
        out, _ = self.plan(floors(**parts))
        self.assertEqual(live.assembly.unreal_transform(at(4.0)), out["Live_1"]["values"]["transform"])
        self.assertEqual("shell", out["Live_1"]["group"])
        tags = out["Live_1"]["values"].get("tags") or []
        parts["added"][0].update(like_tags=tags[:1], tags=["Part.Kind:overhang"])
        out, _ = self.plan(floors(**parts))
        self.assertEqual(tags[1:] + ["Part.Kind:overhang"], out["Live_1"]["values"]["tags"])

    # A building sent before the materials were kept waits for the next send.
    def test_older_send(self):
        del self.base["paint"]["plain"]
        with self.assertRaises(live.NeedsBuild):
            live.planned(self.base, floors(**walls_swap()))

    # Without the changed meshes, the furniture of the message is left.
    def test_without_floors(self):
        move = {"mesh": "SM_chair", "from": at(1.0), "to": at(3.0)}
        text = dict(floors(moved=1), parts=[move, {"mesh": "SM_Walls", "from": at(0.0), "to": None}])
        out = live.without_floors(text)
        self.assertEqual([move], out["parts"])
        self.assertNotIn("floors", out)


# A mesh of the project.
class Mesh:
    def __init__(self, slots):
        self.values = {"static_materials": [Slot(name, material) for name, material in slots]}
        self.tags = {}

    def get_editor_property(self, name):
        return self.values[name]

    def set_material(self, index, material):
        self.values["static_materials"][index].values["material_interface"] = material


# A material slot of a mesh.
class Slot:
    def __init__(self, name, material):
        self.values = {"material_slot_name": name, "material_interface": material}

    def get_editor_property(self, name):
        return self.values[name]


class BuildTest(unittest.TestCase):
    # The plugin builds a new mesh once, and it gets the sent materials, the user's own one and the building's tag.
    def test_build(self):
        base = building()
        mine = Material("/Game/Mine")
        assets = {WALLS: Mesh([("Hall_Wall", mine), ("Living_Wall", Material("/Game/MI_living"))])}
        for path in base["paint"]["plain"].values():
            assets[path] = Material(path)
        path = CONTENT + "/Meshes/" + NEW
        runs = []

        # Stands in for the plugin.
        def run_plugin(file, ids, textures):
            runs.append((ids, textures))
            assets[path] = Mesh([("Hall_Wall", None), ("Living_Wall", None), ("Frame", None)])
            return {"meshes": [{"id": "shell_walls", "state": "built"}]}

        text = floors(**walls_swap())
        with tempfile.TemporaryDirectory() as folder:
            text["floors"]["bundle"] = os.path.join(folder, "change_link.json")
            with open(text["floors"]["bundle"], "w", encoding="utf-8") as handle:
                json.dump({"version": link_bundle.PROTOCOL_VERSION, "meshes": [{"id": "shell_walls", "asset": NEW}]}, handle)
            _, new = live.planned(base, text)
            paints = live_paint.Paints(text, base)
            saved = mock.Mock()
            with mock.patch.object(ue, "load", assets.get), mock.patch.object(ue, "exists", lambda name: name in assets), \
                    mock.patch.object(ue, "assets", lambda: saved), \
                    mock.patch.object(ue, "get_tag", lambda asset, tag: asset.tags.get(tag)), \
                    mock.patch.object(ue, "set_tag", lambda asset, tag, value: asset.tags.update({tag: value})), \
                    mock.patch.object(live_paint, "context_of", lambda known, base: None), \
                    mock.patch.object(user_slots, "is_user_material", lambda ctx, material: material is mine), \
                    mock.patch.object(mesh_settings, "nanite_enabled", lambda mesh: True), \
                    mock.patch.object(link_bundle, "plugin_ready", lambda: True), \
                    mock.patch.object(link_bundle, "set_materials", lambda mesh, changed: False), \
                    mock.patch.object(link_bundle, "run_plugin", run_plugin):
                live_meshes.build(text, new, paints)
                live_meshes.build(text, new, paints)
                # It is saved after the change shows, not before.
                self.assertEqual(0, saved.save_loaded_asset.call_count)
                live_meshes.save_next(0.0)
        self.assertEqual([(["shell_walls"], False)], runs)
        mesh = assets[path]
        shown = [slot.get_editor_property("material_interface") for slot in mesh.values["static_materials"]]
        self.assertEqual([mine, assets["/Game/MI_living"], assets["/Game/MI_frame"]], shown)
        self.assertEqual("House", mesh.tags[ue.TAG_BUILDING])
        self.assertEqual(1, saved.save_loaded_asset.call_count)
        self.assertEqual(["Hall_Wall", "Living_Wall", "Frame"], components.mesh_slot_names(mesh))

    # Meshes that cannot be read wait, before anything of the building changes.
    def test_no_bundle(self):
        base = building()
        text = floors(**walls_swap())
        _, new = live.planned(base, text)
        with mock.patch.object(ue, "exists", lambda name: False):
            with self.assertRaises(live.NeedsBuild):
                live_meshes.build(text, new, live_paint.Paints(text, base))


if __name__ == "__main__":
    unittest.main()
