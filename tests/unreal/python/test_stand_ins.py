import json
import os
import struct
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import MaterialInterface, StaticMesh, Store, context, engine, temp_folder, write_json  # noqa: E402
from plynth_unreal import jobfile, library_manifest, link_bundle, registry, stand_ins, ue, usage  # noqa: E402
from plynth_unreal.checks import library as library_check  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import library_meshes, library_textures, starter_level  # noqa: E402

UNREAL = fake_engine.UNREAL
ASSETS = "/Game/Plynth/Library/Assets"
SOFA = ASSETS + "/Sofa/SM_sofa"
DOOR = ASSETS + "/OakDoor/SM_oak_door"
LOW, HIGH = [-1.0, 0.0, -0.5], [1.0, 0.8, 0.5]


class Plugin:
    # Stands in for the plugin: makes the meshes of a bundle in the store the way the real one does. A mesh whose tag holds
    # the same hash is cached, and a rebuilt one keeps the material of a slot of the same name.
    def __init__(self, store):
        self.store = store
        self.calls = []
        self.files = []
        self.next = {}
        self.memory = True
        self.asked = []

    def get_protocol_version(self):
        return 1

    def finish_texture_batch(self, *values):
        return ""

    def wait_for_memory(self, needed):
        self.asked.append(needed)
        return self.memory

    def set_next_materials(self, paths, slots, materials):
        self.next = dict(((path, slot), material) for path, slot, material in zip(paths, slots, materials))

    def set_mesh_materials(self, mesh, indices, materials):
        for index, material in zip(indices, materials):
            mesh.set_material(index, material)
        return True

    def run_bundle(self, path, ids, textures):
        with open(path, encoding="utf-8") as handle:
            doc = json.load(handle)
        self.calls.append((os.path.basename(path), list(ids)))
        answer = []
        for mesh in doc["meshes"]:
            if mesh["id"] not in ids:
                continue
            self.files.append(mesh)
            root = "/Game/Plynth/Library/" if "library" in mesh else "/Game/Plynth/House/"
            place = root + mesh["folder"] + "/" + mesh["asset"]
            old = self.store.assets.get(place)
            if old is not None and old.tags.get(ue.TAG_SOURCE) == mesh["hash"]:
                answer.append({"id": mesh["id"], "state": "cached", "ms": 0})
                continue
            made = StaticMesh(place, mesh["slots"])
            kept = dict((slot.props["material_slot_name"], slot.props["material_interface"])
                        for slot in old.props["static_materials"]) if old is not None else {}
            for index, name in enumerate(mesh["slots"]):
                made.set_material(index, kept.get(name) or self.next.get((place, name)))
            made.tags[ue.TAG_SOURCE] = mesh["hash"]
            self.store.add(made)
            answer.append({"id": mesh["id"], "state": "built", "ms": 1})
        self.next = {}
        out = path[:-len("_link.json")] + "_link_result.json"
        with open(out, "w", encoding="utf-8") as handle:
            json.dump({"format": "plynth-link-result", "version": 1, "ok": True, "meshes": answer, "steps": [],
                       "peak_bytes": 1}, handle)
        return True, out


# Returns a GLB with one list of points, with the corners in its header or not, and where the points start.
def glb(points, corners=True):
    accessor = {"bufferView": 0, "componentType": 5126, "count": len(points), "type": "VEC3"}
    if corners:
        accessor.update(min=[min(p[a] for p in points) for a in range(3)], max=[max(p[a] for p in points) for a in range(3)])
    data = struct.pack("<%df" % (3 * len(points)), *[value for point in points for value in point])
    head = json.dumps({"asset": {"version": "2.0"}, "accessors": [accessor],
                       "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(data)}]}).encode()
    head += b" " * (-len(head) % 4)
    start = 20 + len(head) + 8
    return struct.pack("<4sII", b"glTF", 2, start + len(data)) + struct.pack("<I4s", len(head), b"JSON") + head \
        + struct.pack("<I4s", len(data), b"BIN\0") + data, start, len(data)


# Returns the bundle entry of a library mesh whose points are in a file.
def library_entry(asset, folder, stream, triangles, slots=("Cloth", "Wood"), submeshes=((0, 30), (30, 60))):
    return {"id": "library:" + asset, "hash": (asset * 40)[:40], "asset": "SM_" + asset, "folder": "Assets/" + folder,
            "file": asset + ".glb", "streams": [stream], "slots": list(slots), "submeshes": [list(item) for item in submeshes],
            "vertices": 90, "triangles": triangles, "translucent": False, "collision": "box", "lods": 0, "changed": True,
            "library": {"asset": asset, "variant": "", "key": "c" * 16}}


class StandInTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        self.plugin = Plugin(self.store)
        UNREAL.PlynthLinkLibrary = self.plugin
        self.plain = self.store.add(MaterialInterface(stand_ins.MATERIAL))
        self.write()

    def tearDown(self):
        del UNREAL.PlynthLinkLibrary
        self.engine.__exit__(None, None, None)
        self.manager.__exit__(None, None, None)

    # Writes the files of a send: a house with a sofa and a door of the library.
    def write(self, triangles=20_000_000, corners=True, door_group="openings", sofa_components=(), points=None):
        data, start, length = glb(points or [LOW, HIGH, [0.0, 0.4, 0.0]], corners)
        stream = {"name": "position", "offset": start, "length": length, "count": 3, "type": "f32x3"}
        for name in ("sofa", "oak_door"):
            with open(self.folder + "/" + name + ".glb", "wb") as handle:
                handle.write(data)
        self.bundle = {
            "format": "plynth-link-bundle", "version": 1, "building": "House", "assembly_file": "House_assembly.json",
            "to_unreal": {"axis": [0, 2, 1], "sign": [1, 1, 1], "scale": 100},
            "settings": {"nanite": True, "distance_fields": True, "content_root": "/Game/Plynth/House"},
            "meshes": [library_entry("sofa", "Sofa", stream, triangles), library_entry("oak_door", "OakDoor", stream, 50)],
            "materials": [], "textures": [], "steps": []}
        write_json(self.folder, "House_link.json", self.bundle)
        components = [{"name": "Lib_sofa", "kind": "mesh", "mesh": "library:sofa", "group": "props",
                       "tags": ["Library.Asset:sofa"]},
                      {"name": "Door_o1", "kind": "door", "leaf_mesh": "library:oak_door", "group": door_group,
                       "tags": ["Library.Asset:oak_door"]}]
        write_json(self.folder, "House_assembly.json", {
            "format": "plynth-export-assembly", "version": 1,
            "meshes": [{"id": "library:sofa", "asset": "SM_sofa", "folder": "Library", "role": "library"},
                       {"id": "library:oak_door", "asset": "SM_oak_door", "folder": "Library", "role": "library"}],
            "components": components + list(sofa_components)})
        self.manifest = {"format": "plynth-library-manifest", "version": 1, "materials": [], "textures": [], "assets": [
            {"id": "sofa", "variant": "", "key": "k", "folder": self.folder + "/lib/sofa", "materials_file": "m.json", "plugin_built": True,
             "mesh_file": "sofa.glb", "meshes": [{"name": "SM_sofa", "translucent": False}]},
            {"id": "oak_door", "variant": "", "key": "k", "folder": self.folder + "/lib/oak_door", "materials_file": "m.json", "plugin_built": True,
             "mesh_file": "oak_door.glb", "meshes": [{"name": "SM_oak_door", "translucent": False}]}]}
        write_json(self.folder, "House_library.json", self.manifest)

    # Returns the context of a job, the quick one unless told otherwise.
    def send(self, quick=True, **changes):
        if quick:
            changes["quick_first"] = True
        ctx = context(self.folder, assembly_file="House_assembly.json",
                      library={"content_path": "/Game/Plynth/Library", "manifest_file": "House_library.json"}, **changes)
        ctx.library_kind_of = {"sofa": "item", "oak_door": "door"}
        ctx.library = library_manifest.read(ctx.source("House_library.json"))
        return ctx

    # Runs the steps that decide on the boxes and make the library meshes.
    def deliver(self, ctx):
        entry = self.entry("stand_ins")
        if entry.applies(ctx):
            entry.run(ctx)
        with mock.patch.object(library_meshes.mesh_settings, "slots_want_nanite", lambda ctx, slots, translucent: True), \
                mock.patch.object(library_meshes, "settled", lambda ctx, path, translucent: True):
            library_meshes.run(ctx)
        return ctx

    def entry(self, name):
        from plynth_unreal import steps
        registry.discover(steps)
        return next(entry for entry in registry.STEPS.ordered() if entry.name == name)

    def source(self, path):
        return self.store.assets[path].tags[ue.TAG_SOURCE]

    # The quick job runs on a first send with much furniture to make, and on no other.

    def test_a_first_send_makes_the_furniture_as_boxes_and_the_door_for_real(self):
        ctx = self.deliver(self.send())
        self.assertEqual(list(stand_ins.paths(ctx)), [SOFA])
        self.assertTrue(stand_ins.is_stand_in(SOFA))
        self.assertEqual(self.source(DOOR), self.bundle["meshes"][1]["hash"])
        self.assertEqual(self.plugin.calls, [("House_standin_link.json", ["library:sofa"]),
                                             ("House_changed_link.json", ["library:oak_door"])])
        self.assertEqual(ctx.result.asset_action(SOFA), "created")

    def test_a_job_that_does_not_ask_for_it_is_one_normal_job(self):
        ctx = self.deliver(self.send(quick=False))
        self.assertEqual(stand_ins.paths(ctx), {})
        self.assertEqual(self.plugin.calls, [("House_link.json", ["library:sofa", "library:oak_door"])])

    # Each of these sends is one normal job, with the same calls as without quick_first.
    def one_job(self, **changes):
        ctx = self.send(**changes)
        self.entry("stand_ins").run(ctx)
        self.assertEqual(stand_ins.paths(ctx), {})
        self.assertEqual(self.plugin.calls, [])

    def test_a_building_that_is_there_already_is_one_job(self):
        self.store.add(ue_asset("/Game/Plynth/House/BP_House"))
        self.one_job()

    def test_furniture_that_is_there_already_is_one_job(self):
        self.store.add(StaticMesh(SOFA, ["Cloth"])).tags[ue.TAG_SOURCE] = "another hash"
        self.one_job()
        self.assertEqual(self.source(SOFA), "another hash")

    def test_little_furniture_is_one_job(self):
        self.write(triangles=1000)
        self.one_job()

    def test_a_send_of_the_shell_alone_is_one_job(self):
        self.one_job(send={"shell": True, "openings": False, "props": False})

    def test_a_send_without_a_library_is_one_job(self):
        ctx = self.send()
        ctx.job["library"] = None
        self.assertEqual(stand_ins.plan(ctx), ({}, 0.0))

    def test_waiting_pictures_count_as_work_and_the_buildings_own_do_not(self):
        self.write(triangles=0)
        few = [{"hash": "%016x" % number, "file": self.folder + "/Textures/%d.png" % number, "role": "base_color"}
               for number in range(500)]
        self.manifest["textures"] = few
        write_json(self.folder, "House_library.json", self.manifest)
        self.assertEqual(stand_ins.plan(self.send())[1], 0.0)
        for texture in few:
            texture["file"] = texture["file"].replace("/Textures/", "/lib/sofa/")
        write_json(self.folder, "House_library.json", self.manifest)
        self.assertAlmostEqual(stand_ins.plan(self.send())[1], 500 * stand_ins.PICTURE_SECONDS)

    def test_furniture_that_also_fills_an_opening_is_made_for_real(self):
        self.write(sofa_components=[{"name": "Door_o2", "kind": "door", "leaf_mesh": "library:sofa", "group": "openings",
                                     "tags": ["Library.Asset:sofa"]}])
        self.assertEqual(stand_ins.plan(self.send())[0], {})

    def test_when_the_boxes_cannot_be_made_the_send_goes_on_as_one_job(self):
        ctx = self.send()
        with mock.patch.object(stand_ins, "build", side_effect=RuntimeError("no")):
            self.entry("stand_ins").run(ctx)
        self.assertEqual(stand_ins.paths(ctx), {})
        self.assertIn("plain boxes first: no", self.store.warnings[-1])

    # A box is as large as the real mesh and has its slots and parts.

    def box(self, low, high):
        return stand_ins.box_mesh(low, high)

    def test_the_box_has_the_bounds_of_the_mesh_from_the_header_or_the_points(self):
        for corners in (True, False):
            self.write(corners=corners)
            mesh = self.bundle["meshes"][0]
            low, high = stand_ins.bounds(self.folder + "/sofa.glb", mesh["streams"][0])
            for found, wanted in zip(low + high, LOW + HIGH):
                self.assertAlmostEqual(found, wanted, places=5)

    def test_every_side_faces_out(self):
        points, normals, _, triangles = self.box(LOW, HIGH)
        corner = [points[i:i + 3] for i in range(0, len(points), 3)]
        self.assertEqual([min(p[a] for p in corner) for a in range(3)], LOW)
        self.assertEqual([max(p[a] for p in corner) for a in range(3)], HIGH)
        self.assertEqual(len(triangles), 12)
        for a, b, c in triangles:
            one = [corner[b][i] - corner[a][i] for i in range(3)]
            two = [corner[c][i] - corner[a][i] for i in range(3)]
            cross = [one[1] * two[2] - one[2] * two[1], one[2] * two[0] - one[0] * two[2], one[0] * two[1] - one[1] * two[0]]
            self.assertGreater(sum(x * y for x, y in zip(cross, normals[a * 3:a * 3 + 3])), 0.0)

    def test_a_flat_mesh_gets_a_thin_box(self):
        points = self.box([0.0, 0.0, 0.0], [1.0, 0.0, 1.0])[0]
        self.assertAlmostEqual(max(points[1::3]) - min(points[1::3]), stand_ins.THINNEST)

    def test_the_slots_and_the_empty_parts_are_those_of_the_real_mesh(self):
        triangles = self.box(LOW, HIGH)[3]
        indices, ranges = stand_ins.share_out(triangles, [[0, 30], [30, 0], [30, 9]])
        self.assertEqual([count > 0 for _, count in ranges], [True, False, True])
        self.assertEqual(len(indices), 36)
        many = stand_ins.share_out(triangles, [[0, 3]] * 20)[1]
        self.assertTrue(all(count >= 3 for _, count in many))

    def test_the_box_files_are_removed_and_the_slots_are_plain(self):
        ctx = self.deliver(self.send())
        self.assertFalse([name for name in os.listdir(self.folder) if "standin" in name])
        slots = self.store.assets[SOFA].props["static_materials"]
        self.assertEqual([slot.props["material_slot_name"] for slot in slots], ["Cloth", "Wood"])
        self.assertTrue(all(slot.props["material_interface"] is self.plain for slot in slots))
        entry = self.plugin.files[0]
        self.assertEqual((entry["collision"], entry["translucent"], entry["lods"]), ("box", False, 0))
        self.assertTrue(ctx.library_nanite[SOFA])

    # What waits.

    def test_the_pictures_and_materials_of_boxes_wait_and_those_of_the_door_do_not(self):
        ctx = self.deliver(self.send())
        sofa, door = ctx.library["assets"]
        self.assertTrue(stand_ins.item_waits(ctx, sofa))
        self.assertFalse(stand_ins.item_waits(ctx, door))
        ctx.pack = True
        doc = {"materials": [{"key": "M", "textures": {}}]}
        brought = []
        with mock.patch.object(library_textures.materials_file, "read", lambda path: doc), \
                mock.patch.object(library_textures.materials_file, "texture_list", lambda found: [{"file": "a.png", "channel": "base_color", "asset": "T"}]), \
                mock.patch.object(library_textures, "bring_in", lambda ctx, made, present, index, path, *rest: brought.append(path) or "T"):
            library_textures.run(ctx)
        self.assertEqual(len(ctx.library_docs), 2)
        self.assertFalse([path for path in brought if "/lib/sofa" in path.replace("\\", "/")])
        self.assertTrue([path for path in brought if "/lib/oak_door" in path.replace("\\", "/")])

    def test_the_steps_that_need_the_real_furniture_wait(self):
        ctx = self.send()
        self.assertFalse(stand_ins.step_waits(ctx, "cleanup"))
        self.deliver(ctx)
        from plynth_unreal import steps
        registry.discover(steps)
        names = [entry.name for entry in registry.STEPS.ordered()]
        for name in stand_ins.LATER_STEPS:
            self.assertIn(name, names)
            self.assertTrue(stand_ins.step_waits(ctx, name))
        self.assertFalse(stand_ins.step_waits(ctx, "blueprint"))

    def test_the_building_is_drawn_only_when_furniture_waits_and_a_failure_there_does_not_stop_the_send(self):
        entry = self.entry("show_building")
        self.assertFalse(entry.applies(self.send(quick=False)))
        ctx = self.deliver(self.send())
        self.assertTrue(entry.applies(ctx))
        with mock.patch("plynth_unreal.screenshot.show", side_effect=RuntimeError("no view")):
            entry.run(ctx)
        self.assertIn("no view", self.store.warnings[-1])

    # The job after it, or any later send, builds the real mesh in place.

    def test_the_second_job_ends_with_what_one_normal_send_makes(self):
        wool = MaterialInterface("/Game/Wool")
        expect = mock.patch.object(link_bundle, "expect_materials", lambda ctx, meshes, own=(): self.plugin.set_next_materials(
            [path for _, mesh, path in meshes for _ in mesh["slots"]], [slot for _, mesh, _ in meshes for slot in mesh["slots"]],
            [wool for _, mesh, _ in meshes for _ in mesh["slots"]]))
        with expect:
            plain = self.deliver(self.send(quick=False))
            wanted = self.snapshot()
            self.store.assets = {stand_ins.MATERIAL: self.plain}
            self.deliver(self.send())
            self.assertNotEqual(self.snapshot(), wanted)
            self.plugin.calls = []
            second = self.deliver(self.send(quick=False))
        self.assertEqual(self.snapshot(), wanted)
        self.assertEqual(self.plugin.calls, [("House_link.json", ["library:sofa", "library:oak_door"])])
        self.assertEqual(second.library_meshes, plain.library_meshes)
        self.assertFalse(stand_ins.is_stand_in(SOFA))

    def snapshot(self):
        return dict((path, (asset.tags.get(ue.TAG_SOURCE),
                            [(slot.props["material_slot_name"], slot.props["material_interface"].get_path_name())
                             for slot in asset.props["static_materials"]]))
                    for path, asset in self.store.assets.items() if isinstance(asset, StaticMesh))

    def test_a_send_that_stopped_in_between_is_finished_by_the_next_one(self):
        self.deliver(self.send())
        self.store.add(ue_asset("/Game/Plynth/House/BP_House"))
        ctx = self.deliver(self.send())
        self.assertEqual(stand_ins.paths(ctx), {})
        self.assertEqual(self.source(SOFA), self.bundle["meshes"][0]["hash"])

    def test_boxes_of_another_building_are_not_taken_for_furniture(self):
        self.deliver(self.send())
        ctx = self.send()
        self.assertEqual(list(stand_ins.plan(ctx)[0]), [SOFA])
        self.assertEqual(library_check.run(self.checked(ctx)), ("fail", mock.ANY))

    def checked(self, ctx):
        ctx.doc = {"materials": []}
        return ctx

    def test_the_library_check_names_a_box_that_was_left(self):
        ctx = self.checked(self.deliver(self.send()))
        status, message = library_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("SM_sofa is still a plain box", message)

    def test_a_material_the_user_put_on_a_box_stays(self):
        self.deliver(self.send())
        mine = MaterialInterface("/Game/Mine/M_Red")
        mesh = self.store.assets[SOFA]
        mesh.set_material(1, mine)
        stand_ins.clear([SOFA, DOOR])
        self.assertEqual([slot.props["material_interface"] for slot in mesh.props["static_materials"]], [None, mine])

    def test_the_level_is_closed_from_the_first_material_to_the_last_mesh_only_when_boxes_are_replaced(self):
        calls = []
        with mock.patch.object(starter_level, "close_level", lambda: calls.append("close") or "/Game/L"), \
                mock.patch.object(starter_level, "open_level", calls.append), \
                mock.patch.object(usage, "open_level", lambda: calls[-1]), \
                mock.patch.object(link_bundle, "release_memory", lambda path: ""):
            first = self.deliver(self.send())
            self.entry("furniture_room").run(first)
            self.assertEqual(calls, [], "the boxes this job made stay in view")
            second = self.send(quick=False)
            shown = self.entry("furniture_shown")
            self.assertFalse(shown.applies(second))
            self.entry("furniture_room").run(second)
            self.assertEqual(calls, ["close"])
            self.assertTrue(shown.applies(second))
            self.deliver(second)
            shown.run(second)
            self.assertEqual(calls, ["close", "/Game/L"])
            stand_ins.show_again(second)
            self.assertEqual(calls, ["close", "/Game/L"], "it opens once")
            self.entry("furniture_room").run(self.send(quick=False))
            self.assertEqual(calls, ["close", "/Game/L"], "nothing is a box any more")
        names = [entry.name for entry in registry.STEPS.ordered()]
        self.assertLess(names.index("furniture_room"), names.index("library_textures"))
        self.assertLess(names.index("library_instances"), names.index("furniture_shown"))
        self.assertLess(names.index("furniture_shown"), names.index("blueprint"))

    def test_a_level_that_does_not_open_again_stops_the_send(self):
        ctx = self.send(quick=False)
        ctx.furniture_level = "/Game/L"
        tried = []
        with mock.patch.object(starter_level, "open_level", tried.append), \
                mock.patch.object(usage, "open_level", lambda: "/Temp/Untitled"):
            with self.assertRaises(LinkError):
                self.entry("furniture_shown").run(ctx)
            stand_ins.show_again(ctx)
        self.assertEqual(tried, ["/Game/L", "/Game/L"], "the end of the send tries once more")

    # What the job and its answer say.

    def test_the_answer_says_how_many_boxes_there_are_only_when_there_are_some(self):
        found = Result("link-1")
        self.assertNotIn("stand_ins", found.to_json())
        found.stand_ins = 3
        self.assertEqual(found.to_json()["stand_ins"], 3)

    def test_the_job_may_ask_for_boxes_first(self):
        job = fake_engine.job(self.folder, quick_first=True)
        jobfile.validate(job)
        job["quick_first"] = "yes"
        with self.assertRaises(LinkError):
            jobfile.validate(job)


# Returns an asset that is only there.
def ue_asset(path):
    return fake_engine.Asset(path)


if __name__ == "__main__":
    unittest.main()
