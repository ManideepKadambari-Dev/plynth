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
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import component_state, live, live_paint, ue, user_slots  # noqa: E402
from test_live import at, component  # noqa: E402

CONTENT = "/Game/Plynth/House"
WALLS = CONTENT + "/Meshes/SM_Walls"
PICTURE = "/Game/Plynth/Library/Textures/T_brick"


# A material instance of the project.
class Material:
    def __init__(self, path):
        self.path = path

    def get_path_name(self):
        return self.path + "." + self.path.rsplit("/", 1)[-1]


# A part of the building, the Blueprint's own or a placed one.
class Part:
    def __init__(self, materials=()):
        self.values = {"override_materials": list(materials), "component_tags": []}

    def get_editor_property(self, name):
        return self.values[name]

    def set_editor_property(self, name, value, notify=None):
        self.values[name] = value

    # Puts one material on, as the engine does: the list grows but never gets shorter.
    def set_material(self, index, material):
        held = self.values["override_materials"]
        held += [None] * (index + 1 - len(held))
        held[index] = material

    def get_name(self):
        return "Walls"


# The entry of a brick material in the materials file.
def brick(slot="Living_Wall", blend="opaque"):
    return {"key": slot, "name": slot, "material": "brick", "asset": None, "blend": blend, "two_sided": False,
            "textures": dict(dict.fromkeys(("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")),
                             base_color="Textures/brick.png"),
            "texture_hashes": {"base_color": "abc"},
            "values": {"base_color": [1.0, 1.0, 1.0], "roughness": 1.0, "metallic": 0.0, "opacity": 1.0},
            "settings": {"mapping": "uv", "tiling": [1.0, 1.0], "offset": [0.0, 0.0], "rotation": 0.0,
                         "world_tile_size": [2.0, 2.0], "tint": [1.0, 1.0, 1.0], "roughness_scale": 1.0,
                         "metallic_scale": 1.0, "normal_strength": 1.0, "occlusion_strength": 1.0, "emissive": None}}


# The paint of one slot with brick.
def paint(sent=2.0, entry=None):
    return {"slot": "Living_Wall", "material": "brick", "entry": entry or brick(), "sent_tile": [sent, sent],
            "tile": [2.0, 2.0]}


# What the last full send kept: walls that show their paint through a shared instance, and two chairs.
def sent_base():
    walls = {"name": "Walls", "kind": "mesh", "group": "shell",
             "values": {"mesh": WALLS, "transform": live.assembly.unreal_transform(at(0.0)),
                        "materials": ["", "Living_Wall@copy3"], "custom_data": [1.0]}}
    chairs = component("Chairs", "instanced", "SM_chair", [1.0, 2.0])
    known = {"building": "House", "content_path": CONTENT, "project_folder": "P", "texture_folder": "/Game/T",
             "graph": live_paint.GRAPH_VERSION, "master": "/Game/Master", "weathering": False, "shape_wear": False,
             "glowing": [], "textures": {"abc:base_color": PICTURE},
             "instances": {"Living_Wall@copy3": "/Game/Shared/MI_old"}, "meshes": {WALLS: ["Hall_Wall", "Living_Wall"]}}
    base = {"job": "one", "blueprint": CONTENT + "/BP_House", "groups": ["props", "shell"], "static": True,
            "components": [walls, chairs], "paint": known}
    base["fingerprint"] = live.fingerprint_of(base["components"], base["groups"], True)
    return base


# The message of a paint.
def message(**parts):
    return dict({"format": live.FORMAT, "version": live.FORMAT_VERSION, "base_job": "one", "content_path": CONTENT}, **parts)


class PaintedTest(unittest.TestCase):
    def setUp(self):
        self.base = sent_base()
        self.specs = self.base["components"]
        self.known = self.base["paint"]

    # Only the component that shows the slot changes, and an empty message gives the sent ones back.
    def test_slot(self):
        before = copy.deepcopy(self.specs)
        out = live_paint.painted(self.specs, {"paint": [paint()]}, self.known)
        self.assertEqual(["", live_paint.version_key(paint(), False)], out[0]["values"]["materials"])
        self.assertIs(self.specs[1], out[1])
        self.assertEqual(before, self.specs)
        self.assertTrue(live.only_places(self.specs[0], out[0]))
        self.assertIs(self.specs, live_paint.painted(self.specs, {}, self.known))

    # A part that shows its mesh's own materials names only the painted one.
    def test_mesh_material(self):
        self.specs[0]["values"].pop("materials")
        self.specs[0]["values"]["slots"] = ["Hall_Wall", "Living_Wall"]
        out = live_paint.painted(self.specs, {"paint": [paint()]}, self.known)
        self.assertEqual(["", live_paint.version_key(paint(), False)], out[0]["values"]["materials"])
        self.assertNotIn("slots", out[0]["values"])

    # A kit piece takes its own version, the far version of the building waits, and the user's own slot stays.
    def test_kinds(self):
        kit = {"name": "Kit", "kind": "mesh", "group": "shell",
               "values": {"mesh": "/Game/Plynth/Kit/A", "slots": ["S0"], "materials": ["Living_Wall@kit"]}}
        far = copy.deepcopy(self.specs[0])
        far["values"]["far"] = True
        out = live_paint.painted([kit, far], {"paint": [paint()]}, self.known)
        self.assertEqual([live_paint.version_key(paint(), True)], out[0]["values"]["materials"])
        self.assertEqual(["S0"], out[0]["values"]["slots"])
        self.assertIs(far, out[1])
        mine = {"paint": [paint()], "kept_slots": {WALLS: [1]}}
        self.assertIs(self.specs[0], live_paint.painted(self.specs, mine, self.known)[0])

    # The next full send writes a painted component again and does not take the live material for the user's.
    def test_next_send(self):
        out = live_paint.painted(self.specs, {"paint": [paint()]}, self.known)
        held = {"Walls": bp.read_tags(bp.spec_tags(out[0]))}
        self.assertEqual([self.specs[0]], bp.diff(held, [self.specs[0]], ["shell"])["change"])
        self.assertNotEqual(self.base["fingerprint"], live.fingerprint_of(out, self.base["groups"], True))

    # Other texture coordinates are corrected, equal ones and a kit piece's are not.
    def test_tiling(self):
        wanted = {"vectors": {}}
        self.assertIsNone(live_paint.corrected_tiling(paint(), wanted))
        self.assertEqual([0.5, 0.5, 0.0, 0.0], live_paint.corrected_tiling(paint(sent=1.0), wanted))
        self.assertEqual([1.5, 3.0, 0.0, 0.0],
                         live_paint.corrected_tiling(paint(sent=3.0), {"vectors": {"Tiling": [1.0, 2.0, 0.0, 0.0]}}))

    # Glass and paint after a send of another version wait for a full send.
    def test_waits(self):
        with mock.patch.object(ue, "exists", lambda path: True):
            self.assertEqual("", live_paint.problem(paint(), self.known))
            self.assertIn("next build", live_paint.problem(paint(entry=brick(blend="translucent")), self.known))
            self.assertIn("another version", live_paint.problem(paint(), None))
            self.assertIn("another version", live_paint.problem(paint(), dict(self.known, graph="old")))


class ApplyTest(unittest.TestCase):
    def setUp(self):
        self.base = sent_base()
        self.old = Material("/Game/Shared/MI_old")
        self.template = Part([None, self.old])
        self.template.values.update(relative_location=0.0, relative_rotation=0.0, relative_scale3d=0.0)
        self.placed = Part([None, self.old])
        self.chairs = Part()
        self.chairs.values.update(relative_location=0.0, relative_rotation=0.0, relative_scale3d=0.0)
        self.saved = mock.Mock()
        self.pictures = {PICTURE}
        self.user = Material("/Game/Mine/M_user")
        self.mesh_slot = self.old
        self.tags = {}
        self.built = []
        self.blueprint = mock.Mock(**{"get_name.return_value": "BP_House"})
        self.record({"walls": {"override_materials": component_state.fingerprint([None, self.old])}})
        self.tags[live.TAG_PLAN] = self.base["fingerprint"]
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        live._current.clear()
        for target, name, value in (
                (live, "base_file", lambda path: os.path.join(folder.name, "a.json")),
                (live, "base_of", lambda path: self.base),
                (live, "template_of", lambda blueprint, name: self.template if name == "Walls" else self.chairs),
                (live, "placed", lambda blueprint: [{"Walls": self.placed, "Chairs": self.chairs}]),
                (live, "write_places", mock.Mock()),
                (ue, "assets", lambda: self.saved),
                (ue, "exists", lambda path: path in self.pictures),
                (ue, "load", self.load), (ue, "get_tag", self.tag),
                (ue, "set_tag", lambda asset, name, value: self.tags.__setitem__(name, value)),
                (user_slots, "is_user_material", lambda ctx, material: material is self.user),
                (live_paint.instance_step, "kept_own", lambda ctx, entry: None),
                (live_paint.instance_step, "build", self.build)):
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)

    # Notes what Plynth wrote to the parts.
    def record(self, values):
        self.tags[component_state.TAG_VALUES] = component_state.dump(values)

    def tag(self, asset, name):
        return self.tags.get(name, "")

    def load(self, path):
        if path == WALLS:
            slots = [{"material_interface": None}, {"material_interface": self.mesh_slot}]
            return mock.Mock(get_editor_property=lambda name: [
                mock.Mock(get_editor_property=slot.__getitem__) for slot in slots])
        return {self.base["blueprint"]: self.blueprint, self.old.path: self.old}.get(path) or mock.Mock()

    def build(self, ctx, entry, wanted, parent, mode, owner=None):
        found = [item for item in self.built if item[1:] == (entry["key"], wanted, owner)]
        if found:
            return found[0][0]
        made = Material("%s/MI_%s_%d" % (owner[0] if owner else "/Game/Shared", entry["key"], len(self.built)))
        self.built.append((made, entry["key"], wanted, owner))
        ctx.result.asset(made.path, "material_instance", "created")
        return made

    def shown(self):
        return [part.values["override_materials"] for part in (self.template, self.placed)]

    # A paint shows on the Blueprint and its placed copy, and undo brings the sent material back.
    def test_paint_and_undo(self):
        answer = live.run(message(paint=[paint()]))
        self.assertEqual((True, 1, False, ""), tuple(answer[key] for key in ("ok", "changed", "needs_build", "message")))
        made, key, wanted, owner = self.built[0]
        self.assertEqual(("Living_Wall", None), (key, owner))
        self.assertEqual(PICTURE, wanted["textures"]["BaseColorMap"])
        self.assertEqual([[None, made]] * 2, self.shown())
        self.assertNotEqual(self.base["fingerprint"], self.tags[live.TAG_PLAN])
        self.assertEqual(0, live.run(message(paint=[paint()]))["changed"])
        self.saved.save_loaded_asset.assert_called_with(made, True)

        # The next send sees its own material there, not one the user chose.
        last = component_state.parse(self.tags[component_state.TAG_VALUES])["walls"]
        kept, _ = component_state.decide({"override_materials": [None, made]}, {"override_materials": [None, self.old]}, last)
        self.assertEqual([], kept)

        self.assertEqual(1, live.run(message())["changed"])
        self.assertEqual([[None, self.old]] * 2, self.shown())
        self.assertEqual(self.base["fingerprint"], self.tags[live.TAG_PLAN])

    # A part without materials of its own has none again after undo, or the placed copy would stop following the Blueprint.
    def test_undo_to_mesh(self):
        self.base["components"][0]["values"].pop("materials")
        self.base["fingerprint"] = live.fingerprint_of(self.base["components"], self.base["groups"], True)
        self.tags[live.TAG_PLAN] = self.base["fingerprint"]
        self.template.values["override_materials"], self.placed.values["override_materials"] = [], []
        self.record({"walls": {"override_materials": component_state.fingerprint([])}})
        live.run(message(paint=[paint()]))
        self.assertEqual(2, len(self.shown()[1]))
        live.run(message())
        self.assertEqual([[], []], self.shown())

    # Another tile size gets an instance of the building's own, which the next send cleans up.
    def test_tile_size(self):
        live.run(message(paint=[paint(sent=1.0)]))
        _, key, wanted, owner = self.built[0]
        self.assertEqual(("Living_Wall_Live", (CONTENT + "/Materials", None)), (key, owner))
        self.assertEqual([0.5, 0.5, 0.0, 0.0], wanted["vectors"]["Tiling"])

    # Paint and a moved chair go in one message.
    def test_combined(self):
        move = {"mesh": "SM_chair", "from": at(1.0), "to": at(4.0)}
        answer = live.run(message(paint=[paint()], parts=[move]))
        self.assertEqual((2, False), (answer["changed"], answer["needs_build"]))

    # A missing picture leaves the paint to a full send and the chair still moves.
    def test_missing_picture(self):
        self.pictures.clear()
        move = {"mesh": "SM_chair", "from": at(1.0), "to": at(4.0)}
        answer = live.run(message(paint=[paint()], parts=[move]))
        self.assertEqual((True, 1, True), (answer["ok"], answer["changed"], answer["needs_build"]))
        self.assertIn("The pictures of brick are not in this Unreal project yet", answer["message"])
        self.assertEqual([[None, self.old]] * 2, self.shown())
        self.assertEqual([], self.built)

    # The user's own material stays, on the mesh, on the Blueprint's part and on one placed copy.
    def test_user_material(self):
        self.mesh_slot = self.user
        self.assertEqual(0, live.run(message(paint=[paint()]))["changed"])
        self.mesh_slot = self.old
        self.placed.values["override_materials"] = [None, self.user]
        live.run(message(paint=[paint()]))
        self.assertEqual([None, self.user], self.shown()[1])
        self.template.values["override_materials"] = [None, self.user]
        answer = live.run(message())
        self.assertIn("override_materials", answer["message"])
        self.assertEqual([None, self.user], self.shown()[0])

    # A place the user changed is still known as the user's after a paint.
    def test_user_place(self):
        self.record({"walls": {"relative_location": "sent", "override_materials": component_state.fingerprint([None, self.old])}})
        live.run(message(paint=[paint()]))
        self.assertEqual("sent", component_state.parse(self.tags[component_state.TAG_VALUES])["walls"]["relative_location"])

    # After a restart without saving, the sent building is there again and takes the paint again.
    def test_restart(self):
        live.run(message(paint=[paint()]))
        live._current.clear()
        self.tags[live.TAG_PLAN] = self.base["fingerprint"]
        self.record({"walls": {"override_materials": component_state.fingerprint([None, self.old])}})
        self.template.values["override_materials"] = [None, self.old]
        self.placed.values["override_materials"] = [None, self.old]
        self.assertEqual(1, live.run(message(paint=[paint()]))["changed"])
        self.assertEqual([None, self.built[0][0]], self.shown()[0])


if __name__ == "__main__":
    unittest.main()
