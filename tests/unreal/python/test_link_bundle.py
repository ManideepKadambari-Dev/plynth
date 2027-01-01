import json
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import StaticMesh, Store, context, engine, temp_folder, write_json  # noqa: E402
from plynth_unreal import assembly, jobfile, library_manifest, link, link_bundle, result, ue  # noqa: E402
from plynth_unreal import openings_near as near  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import library_meshes  # noqa: E402
from plynth_unreal.registry import STEPS, discover  # noqa: E402
from plynth_unreal import steps as step_package  # noqa: E402
from plynth_unreal.steps import meshes  # noqa: E402

UNREAL = fake_engine.UNREAL
MESHES = "/Game/Plynth/House/Meshes"
LIBRARY = "/Game/Plynth/Library/Assets/Oak"


# The end of a send: what Unreal cannot compile is named, since the send itself worked and nothing else would say it.
class BrokenMaterialTests(unittest.TestCase):
    def report(self, *lines):
        library = type("Library", (), {"broken_materials": staticmethod(lambda folder: list(lines))})
        old = link_bundle.plugin_library
        link_bundle.plugin_library = lambda: library
        try:
            found = result.Result("link-1")
            link.check_materials(None, found)
        finally:
            link_bundle.plugin_library = old
        return found.checks

    def test_nothing_is_said_when_every_material_compiles(self):
        self.assertEqual(self.report(), [])

    def test_broken_materials_are_named_with_the_first_error(self):
        checks = self.report("MI_Floor\tNot enough components", "MI_Wall\tNot enough components")
        self.assertEqual([(c["id"], c["status"]) for c in checks], [("materials_compile", "warning")])
        self.assertEqual(checks[0]["message"], "2 materials do not compile in Unreal and show as a grey checkerboard: MI_Floor, "
                         "MI_Wall. Unreal says: Not enough components")

    def test_one_broken_material_and_a_long_list(self):
        self.assertTrue(self.report("MI_Wall\tBad node")[0]["message"].startswith(
            "1 material does not compile in Unreal and shows as a grey checkerboard: MI_Wall. "))
        many = self.report(*["MI_%d\tBad node" % number for number in range(8)])
        self.assertIn("MI_4 and 3 more. Unreal says: Bad node", many[0]["message"])


# Returns a mesh entry of a bundle.
def mesh_entry(mesh_id, asset, folder="Meshes", library=None, lods=0):
    entry = {"id": mesh_id, "hash": "a" * 40, "asset": asset, "folder": folder, "file": asset + ".glb",
             "streams": [], "slots": ["Wall_w1"], "submeshes": [[0, 3]], "vertices": 3, "triangles": 1,
             "translucent": False, "collision": "box", "lods": lods, "changed": True}
    if library is not None:
        entry["library"] = library
    return entry


# Returns a version 1 bundle.
def bundle(meshes_list, textures=()):
    return {"format": "plynth-link-bundle", "version": 1, "building": "House", "assembly_file": "House_assembly.json",
            "to_unreal": {"axis": [0, 2, 1], "sign": [1, 1, 1], "scale": 100},
            "settings": {"nanite": True, "keep_triangle_percent": 1, "trim_relative_error": 0, "lightmap_uvs": False,
                         "distance_fields": False, "build_in_parallel": True, "batch_megabytes": 1024,
                         "content_root": "/Game/Plynth/House"},
            "meshes": meshes_list, "materials": [], "textures": list(textures), "steps": []}


class FakeLibrary:
    # Stands in for the plugin's function library: answers with the states it was told to and keeps the calls.
    calls = []
    states = {}
    version = 1
    # Unreal 5.9 answers None, not the result path, when the plugin's function returns false.
    drops_path = False

    @staticmethod
    def get_protocol_version():
        return FakeLibrary.version

    @staticmethod
    def run_bundle(path, ids, textures):
        FakeLibrary.calls.append((path, list(ids), textures))
        result = {"format": "plynth-link-result", "version": 1, "ok": True, "engine_version": "5.9.0",
                  "steps": [{"step": "mesh_build", "ms": 40}],
                  "meshes": [{"id": item, "state": FakeLibrary.states.get(item, "built"), "ms": 5} for item in ids],
                  "peak_bytes": 1}
        out = path[:-len("_link.json")] + "_link_result.json"
        with open(out, "w", encoding="utf-8") as handle:
            json.dump(result, handle)
        if FakeLibrary.drops_path:
            return None
        # As in Unreal, the result path comes back only when no mesh failed.
        failed = any(mesh["state"] == "failed" for mesh in result["meshes"])
        return (False, "") if failed else (True, out)


class LinkBundleTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        FakeLibrary.calls = []
        FakeLibrary.states = {}
        FakeLibrary.version = 1
        FakeLibrary.drops_path = False
        UNREAL.PlynthLinkLibrary = FakeLibrary
        self.ctx = context(self.folder, assembly_file="House_assembly.json")

    def tearDown(self):
        del UNREAL.PlynthLinkLibrary
        self.engine.__exit__(None, None, None)
        self.manager.__exit__(None, None, None)

    def write(self, value):
        write_json(self.folder, "House_link.json", value)

    def test_no_bundle_does_nothing(self):
        self.assertIsNone(link_bundle.prepare(self.ctx, ["SM_House"]))
        self.assertIsNone(link_bundle.mesh_state(self.ctx, "SM_House"))
        self.assertEqual(FakeLibrary.calls, [])

    def test_missing_plugin_or_wrong_version_calls_nothing(self):
        self.write(bundle([mesh_entry("m1", "SM_House")]))
        FakeLibrary.version = 2
        self.assertIsNone(link_bundle.prepare(self.ctx, ["SM_House"]))
        del UNREAL.PlynthLinkLibrary
        self.assertIsNone(link_bundle.prepare(self.ctx, ["SM_House"]))
        UNREAL.PlynthLinkLibrary = FakeLibrary
        self.assertEqual(FakeLibrary.calls, [])

    def test_a_bundle_of_another_version_stops_the_send(self):
        old = bundle([mesh_entry("m1", "SM_House")])
        old["version"] = 2
        self.write(old)
        with self.assertRaises(LinkError) as raised:
            link_bundle.prepare(self.ctx, ["SM_House"])
        self.assertEqual(raised.exception.code, "import_failed")

    def test_a_plugin_without_a_result_stops_the_send(self):
        self.write(bundle([mesh_entry("m1", "SM_House")]))
        saved = FakeLibrary.run_bundle
        FakeLibrary.run_bundle = staticmethod(lambda path, ids, textures: (False, ""))
        try:
            with self.assertRaises(LinkError) as raised:
                link_bundle.prepare(self.ctx, ["SM_House"])
        finally:
            FakeLibrary.run_bundle = saved
        self.assertIn("wrote no result", raised.exception.message)

    # Only the building's glass mesh has a third UV set, and only such a mesh carries the marks of its window panes. A
    # glass mesh of an earlier send that the tag wrongly names as marked is put right although the plugin built nothing.
    def test_the_pane_marks_follow_the_streams_of_the_mesh(self):
        glass = mesh_entry("m1", "SM_House_Glass")
        glass["streams"] = [{"name": name} for name in ("position", "uv0", "uv1", "uv2", "index")]
        plain = mesh_entry("m2", "SM_House_f1_o1_Window_Glass")
        plain["streams"] = [{"name": name} for name in ("position", "uv0", "uv1", "index")]
        self.write(bundle([glass, plain]))
        FakeLibrary.states = {"m1": "cached", "m2": "cached"}
        link_bundle.prepare(self.ctx, ["SM_House_Glass", "SM_House_f1_o1_Window_Glass"])
        self.assertTrue(link_bundle.pane_marks(self.ctx, "SM_House_Glass"))
        self.assertFalse(link_bundle.pane_marks(self.ctx, "SM_House_f1_o1_Window_Glass"))
        self.assertFalse(link_bundle.pane_marks(self.ctx, "SM_House"))
        for name, before, after in (("SM_House_Glass", "0", "1"), ("SM_House_f1_o1_Window_Glass", "1", "0")):
            mesh = self.store.add(StaticMesh(MESHES + "/" + name, ["Glass"]))
            mesh.tags[near.LEAF_MARKS_TAG] = before
            self.ctx.claim(mesh, MESHES + "/" + name, "unchanged")
            meshes.mark_leaf_glass(self.ctx, mesh, MESHES + "/" + name)
            self.assertEqual(mesh.tags[near.LEAF_MARKS_TAG], after)

    def plugin_folder(self, present):
        project = os.path.join(self.folder, "Project")
        os.makedirs(os.path.join(project, "Plugins", "PlynthLink"), exist_ok=True)
        uplugin = os.path.join(project, "Plugins", "PlynthLink", "PlynthLink.uplugin")
        if present:
            with open(uplugin, "w", encoding="utf-8") as handle:
                handle.write("{}")
        return project

    def require(self, project):
        saved = link_bundle.ue.project_folder_on_disk
        link_bundle.ue.project_folder_on_disk = lambda: project
        try:
            link_bundle.require_plugin()
        finally:
            link_bundle.ue.project_folder_on_disk = saved

    def test_the_send_check_passes_with_the_plugin_loaded(self):
        self.require(self.plugin_folder(True))

    def test_the_send_check_names_a_missing_plugin(self):
        del UNREAL.PlynthLinkLibrary
        try:
            with self.assertRaises(LinkError) as raised:
                self.require(self.plugin_folder(False))
        finally:
            UNREAL.PlynthLinkLibrary = FakeLibrary
        self.assertEqual(raised.exception.code, "plugin_not_loaded")
        self.assertIn("not installed", raised.exception.message)
        self.assertIn("plynth link unreal plugin install", raised.exception.message)

    def test_the_send_check_asks_for_a_restart_when_the_plugin_is_not_loaded_yet(self):
        del UNREAL.PlynthLinkLibrary
        try:
            with self.assertRaises(LinkError) as raised:
                self.require(self.plugin_folder(True))
        finally:
            UNREAL.PlynthLinkLibrary = FakeLibrary
        self.assertEqual(raised.exception.code, "plugin_not_loaded")
        self.assertEqual(raised.exception.message, link_bundle.NOT_LOADED)

    def test_the_send_check_asks_for_a_restart_when_an_old_plugin_is_loaded(self):
        FakeLibrary.version = 0
        with self.assertRaises(LinkError) as raised:
            self.require(self.plugin_folder(True))
        self.assertEqual(raised.exception.code, "plugin_not_loaded")
        self.assertEqual(raised.exception.message, link_bundle.OLD_LOADED)

    def test_a_send_without_the_plugin_stops_before_its_first_step(self):
        from plynth_unreal import link
        from plynth_unreal.result import Result
        self.bundle_job()
        self.ctx.job["action"] = "send"
        result = Result("job")
        del UNREAL.PlynthLinkLibrary
        saved = link_bundle.ue.project_folder_on_disk
        link_bundle.ue.project_folder_on_disk = lambda: self.plugin_folder(True)
        ran = []
        saved_ordered = STEPS.ordered
        STEPS.ordered = lambda: ran.append("asked") or []
        try:
            code = link.deliver_steps(self.ctx, self.ctx.job, result, "", 0)
        finally:
            STEPS.ordered = saved_ordered
            link_bundle.ue.project_folder_on_disk = saved
            UNREAL.PlynthLinkLibrary = FakeLibrary
        self.assertEqual(code, 1)
        self.assertEqual(ran, [])
        self.assertEqual(result.error, {"code": "plugin_not_loaded", "message": link_bundle.NOT_LOADED})

    def test_built_cached_and_failed_meshes(self):
        self.write(bundle([mesh_entry("m1", "SM_House"), mesh_entry("m2", "SM_Chair"), mesh_entry("m3", "SM_Door"),
                           mesh_entry("m4", "SM_Other", folder="Meshes/Shell")]))
        FakeLibrary.states = {"m2": "cached", "m3": "failed"}
        run = link_bundle.prepare(self.ctx, ["SM_House", "SM_Chair", "SM_Door", "SM_Other"])
        self.assertEqual(FakeLibrary.calls[0][1], ["m1", "m2", "m3"])
        self.assertEqual(link_bundle.mesh_state(self.ctx, "SM_House"), "built")
        self.assertEqual(link_bundle.mesh_state(self.ctx, "SM_Chair"), "cached")
        self.assertIsNone(link_bundle.mesh_state(self.ctx, "SM_Door"))
        self.assertIsNone(link_bundle.mesh_state(self.ctx, "SM_Other"))
        self.assertEqual(link_bundle.mesh_hash(self.ctx, "SM_House"), "a" * 40)
        self.assertEqual(run.steps, [("mesh_build", 40)])
        self.assertEqual(self.ctx.result.steps, [{"step": "link_mesh_build", "ms": 40}])
        self.assertIn("built 1 meshes and skipped 1", link_bundle.summary(self.ctx))

    def test_a_failed_mesh_still_gives_the_result_of_the_others(self):
        self.write(bundle([mesh_entry("m1", "SM_House"), mesh_entry("m2", "SM_Door")]))
        write_json(self.folder, "House_link_result.json", {"format": "plynth-link-result", "meshes": []})
        FakeLibrary.states = {"m2": "failed"}
        FakeLibrary.drops_path = True
        run = link_bundle.prepare(self.ctx, ["SM_House", "SM_Door"])
        self.assertIsNotNone(run)
        self.assertEqual(link_bundle.mesh_state(self.ctx, "SM_House"), "built")
        self.assertIsNone(link_bundle.mesh_state(self.ctx, "SM_Door"))

    def test_textures_come_by_hash_once(self):
        texture = {"hash": "b" * 16, "file": "Textures/Oak_BaseColor.png", "role": "base_color",
                   "colour_space": "srgb", "bits": 8, "width": 4, "height": 4}
        self.write(bundle([mesh_entry("m1", "SM_House")], [texture]))
        link_bundle.prepare(self.ctx, ["SM_House"])
        self.assertTrue(FakeLibrary.calls[0][2])
        self.assertEqual(link_bundle.texture_asset(self.ctx, "Textures/Oak_BaseColor.png"), "T_" + "b" * 16)
        self.assertIsNone(link_bundle.texture_asset(self.ctx, "Textures/Other.png"))
        link_bundle.prepare(self.ctx, ["SM_House"])
        self.assertFalse(FakeLibrary.calls[1][2])

    def test_library_meshes_need_the_expected_path(self):
        good = mesh_entry("l1", "Trunk", folder="Assets/Oak", library={"asset": "oak", "variant": "", "key": "c" * 16})
        wrong = mesh_entry("l2", "Leaf", folder="Elsewhere/Oak", library={"asset": "oak", "variant": "", "key": "c" * 16})
        self.write(bundle([good, wrong]))
        item = {"id": "oak", "variant": "", "key": "k", "meshes": [{"name": "Trunk", "translucent": False},
                                                                     {"name": "Leaf", "translucent": False}]}
        link_bundle.prepare(self.ctx, [], [item])
        self.assertEqual(FakeLibrary.calls[0][1], ["l1"])
        self.assertEqual(link_bundle.library_state(self.ctx, LIBRARY + "/Trunk"), "built")
        self.assertIsNone(link_bundle.library_state(self.ctx, LIBRARY + "/Leaf"))

    def test_bring_in_claims_what_the_plugin_built(self):
        self.write(bundle([mesh_entry("m1", "SM_House")]))
        self.store.add(StaticMesh(MESHES + "/SM_House", ["Wall_w1"]))
        link_bundle.prepare(self.ctx, ["SM_House"])
        meshes.bring_in_bundled(self.ctx, ["SM_House"], set(), [0, 0])
        self.assertEqual(self.ctx.result.asset_action(MESHES + "/SM_House"), "updated")
        self.assertEqual(self.ctx.mesh_assets["SM_House"], MESHES + "/SM_House")

    def test_a_job_with_no_fbx_takes_every_mesh_from_the_bundle(self):
        self.write(bundle([mesh_entry("m1", "SM_House"), mesh_entry("m2", "SM_Door")]))
        self.store.add(StaticMesh(MESHES + "/SM_House", ["Wall_w1"]))
        self.store.add(StaticMesh(MESHES + "/SM_Door", ["Wall_w1"]))
        job = {"meshes": [{"group": "shell", "file": "House_link.json", "actor": "House",
                           "assets": [{"asset": "SM_House", "translucent": False}, {"asset": "SM_Door", "translucent": False}]}]}
        self.assertTrue(link_bundle.bundle_job(job))
        self.assertFalse(link_bundle.bundle_job({"meshes": [{"file": "House.fbx"}]}))
        jobfile.validate_meshes(job["meshes"])
        link_bundle.prepare(self.ctx, ["SM_House", "SM_Door"])
        counts = [0, 0]
        meshes.bring_in_bundled(self.ctx, ["SM_House", "SM_Door"], set(), counts)
        self.assertEqual(counts, [2, 0])
        self.assertEqual(self.ctx.mesh_assets["SM_Door"], MESHES + "/SM_Door")

    def test_a_bundle_job_without_the_plugin_stops_with_a_plain_message(self):
        self.write(bundle([mesh_entry("m1", "SM_House")]))
        del UNREAL.PlynthLinkLibrary
        link_bundle.prepare(self.ctx, ["SM_House"])
        UNREAL.PlynthLinkLibrary = FakeLibrary
        with self.assertRaises(LinkError) as raised:
            meshes.bring_in_bundled(self.ctx, ["SM_House"], set(), [0, 0])
        self.assertIn("Plynth Link plugin", str(raised.exception))

    def test_every_library_component_resolves_to_where_the_plugin_builds_its_mesh(self):
        rug = "SM_geometric_modern_rug_geometric_modern_rug"
        entry = mesh_entry("m9", rug, folder="Assets/" + library_manifest.pascal("geometric_modern_rug"),
                           library={"asset": "geometric_modern_rug", "variant": "", "key": "c" * 16})
        self.write(bundle([mesh_entry("m1", "SM_House"), entry]))
        self.ctx.job["meshes"] = [{"group": "shell", "file": "House_link.json", "actor": "House",
                                   "assets": [{"asset": "SM_House", "translucent": False}]}]
        doc = {"format": assembly.ASSEMBLY_FORMAT, "version": assembly.ASSEMBLY_VERSION, "building": "House",
               "meshes": [{"id": "shell_House", "asset": "SM_House", "folder": "Meshes/Shell", "role": "shell"},
                          {"id": "library:geometric_modern_rug", "asset": rug, "folder": "Library", "role": "library"}],
               "components": [{"name": "Lib_rug_0", "kind": "mesh", "mesh": "library:geometric_modern_rug",
                               "tags": ["Plynth.Library", "Library.Asset:geometric_modern_rug"]}]}
        specs, _ = assembly.from_assembly(self.ctx.job, doc, "House", assembly.import_places(self.ctx))
        found = [item for item in specs if item["name"] == "Lib_rug_0"]
        self.assertEqual(len(found), 1)
        with open(os.path.join(self.folder, "House_link.json"), encoding="utf-8") as handle:
            library = [mesh for mesh in json.load(handle)["meshes"] if "library" in mesh]
        target = link_bundle.library_path(self.ctx, library[0])
        self.assertEqual(found[0]["values"]["mesh"], target)
        self.assertEqual(target, "/Game/Plynth/Library/Assets/GeometricModernRug/" + rug)

    def bundle_job(self):
        self.ctx.job["meshes"] = [{"group": "shell", "file": "House_link.json", "actor": "House",
                                   "assets": [{"asset": "SM_House", "translucent": False}]}]

    def test_a_bundle_job_skips_the_fbx_era_steps(self):
        discover(step_package)
        entries = dict((entry.name, entry) for entry in STEPS.ordered())
        self.ctx.job["meshes"] = [{"group": "shell", "file": "House.fbx", "actor": "House", "assets": []}]
        self.assertTrue(entries["lod_reduction"].applies(self.ctx))
        self.bundle_job()
        self.assertNotIn("lods", entries)
        self.assertFalse(entries["lod_reduction"].applies(self.ctx))

    def test_a_mesh_the_plugin_found_unchanged_still_gets_the_jobs_nanite_and_collision(self):
        self.write(bundle([mesh_entry("m1", "SM_House"), mesh_entry("m2", "SM_Chair")]))
        FakeLibrary.states = {"m2": "cached"}
        self.bundle_job()
        self.store.add(StaticMesh(MESHES + "/SM_House", ["Wall_w1"]))
        self.store.add(StaticMesh(MESHES + "/SM_Chair", ["Wall_w1"]))
        link_bundle.prepare(self.ctx, ["SM_House", "SM_Chair"])
        self.assertEqual(link_bundle.state_of_path(self.ctx, MESHES + "/SM_House"), "built")
        self.assertEqual(link_bundle.state_of_path(self.ctx, MESHES + "/SM_Chair"), "cached")
        self.assertIsNone(link_bundle.state_of_path(self.ctx, MESHES + "/SM_Other"))
        finished = []
        original = meshes.finish
        meshes.finish = lambda ctx, asset, path, translucent, flagged=True: finished.append(path)
        try:
            meshes.claim_built(self.ctx, ["SM_House", "SM_Chair"], set(), True, [0, 0])
        finally:
            meshes.finish = original
        self.assertEqual(finished, [MESHES + "/SM_House", MESHES + "/SM_Chair"])
        self.assertEqual(self.ctx.mesh_assets["SM_Chair"], MESHES + "/SM_Chair")

    def test_plugin_built_library_items_are_sent_to_the_plugin(self):
        rug = "SM_geometric_modern_rug_geometric_modern_rug"
        lamp = "SM_lamp_a_lamp_a"
        folder_rug = "Assets/" + library_manifest.pascal("geometric_modern_rug")
        entries = [mesh_entry("library:rug", rug, folder=folder_rug,
                              library={"asset": "geometric_modern_rug", "variant": "", "key": "c" * 16}),
                   mesh_entry("library:lamp", lamp, folder="Assets/LampA",
                              library={"asset": "lamp_a", "variant": "", "key": "d" * 16})]
        self.write(bundle([mesh_entry("m1", "SM_House")] + entries))
        FakeLibrary.states = {"library:lamp": "cached"}
        items = [{"id": "geometric_modern_rug", "variant": "", "key": "k", "plugin_built": True,
                  "meshes": [{"name": rug, "translucent": False}]},
                 {"id": "lamp_a", "variant": "", "key": "k", "plugin_built": True,
                  "meshes": [{"name": lamp, "translucent": False}]}]
        self.ctx.library = {"assets": items}
        self.store.add(StaticMesh("/Game/Plynth/Library/Assets/GeometricModernRug/" + rug, ["Wall_w1"]))
        self.store.add(StaticMesh("/Game/Plynth/Library/Assets/LampA/" + lamp, ["Wall_w1"]))
        link_bundle.prepare(self.ctx, [], items)
        self.assertEqual(FakeLibrary.calls[0][1], ["library:rug", "library:lamp"])
        library_meshes.take_built(self.ctx, items)
        self.assertEqual(self.ctx.result.asset_action("/Game/Plynth/Library/Assets/GeometricModernRug/" + rug), "updated")
        self.assertEqual(self.ctx.result.asset_action("/Game/Plynth/Library/Assets/LampA/" + lamp), "unchanged")
        # The path the plugin built is the one the Blueprint's component uses.
        self.assertEqual(library_meshes.asset_folder(self.ctx, items[0]) + "/" + rug,
                         link_bundle.library_path(self.ctx, entries[0]))

    # The plugin is told the material of every slot of the library meshes it is about to make, and of no others.
    def test_new_library_meshes_get_their_materials_with_the_build(self):
        told = []
        rug = mesh_entry("library:rug", "SM_rug", folder="Assets/Rug", library={"asset": "rug", "variant": "", "key": "c" * 16})
        rug["slots"] = ["Wool.001", "Unknown"]
        self.ctx.library_made = {("rug", ""): ({"wool": "MI_wool"}, {"wool_001": "wool"}, {})}
        plugin = mock.Mock(set_next_materials=lambda *found: told.append(found))
        with mock.patch.object(link_bundle, "plugin_library", lambda: plugin):
            link_bundle.expect_materials(self.ctx, [({"id": "rug", "variant": ""}, rug, "/Game/Rug/SM_rug"),
                                                    ({"id": "lamp", "variant": ""}, rug, "/Game/Lamp/SM_lamp")])
        self.assertEqual(told[0], (["/Game/Rug/SM_rug"], ["Wool.001"], ["MI_wool"]))

    # The building's own meshes get their materials and tags before the plugin saves them, and the claim that follows
    # writes only what is missing.
    def test_the_plugin_gets_the_materials_and_tags_of_the_buildings_meshes(self):
        told, tags = [], []
        self.ctx.slot_keys = {"oak": "Oak"}
        self.ctx.instances["Oak"] = "MI_oak"
        plugin = mock.Mock(set_next_materials=lambda *found: told.append(found), set_next_tags=lambda *found: tags.append(found))
        with mock.patch.object(link_bundle, "plugin_library", lambda: plugin):
            link_bundle.expect_materials(self.ctx, [], [({"slots": ["Oak", "Unknown"]}, "/Game/House/SM_Walls")])
        self.assertEqual([(["/Game/House/SM_Walls"], ["Oak"], ["MI_oak"])], told)
        made = dict(zip(*tags[0]))
        self.assertEqual(self.ctx.own_tags(), made)
        with mock.patch.object(ue, "get_tag", lambda asset, tag: made.get(tag, "")), mock.patch.object(ue, "set_tag") as write:
            self.ctx.claim(mock.Mock(), "/Game/House/SM_Walls", "updated", "hash")
        self.assertEqual([ue.TAG_SOURCE], [call.args[1] for call in write.call_args_list])

    def test_a_library_mesh_the_plugin_did_not_build_stops_the_send(self):
        self.write(bundle([mesh_entry("m1", "SM_House")]))
        items = [{"id": "lamp_a", "variant": "", "key": "k", "plugin_built": True,
                  "meshes": [{"name": "SM_lamp_a", "translucent": False}]}]
        link_bundle.prepare(self.ctx, [], items)
        with self.assertRaises(LinkError):
            library_meshes.take_built(self.ctx, items)


class PlacedParts(unittest.TestCase):
    # Parts come back in order. A refusal or an older plugin leaves them to be added one by one.
    def test_add_parts(self):
        library = mock.Mock(spec=["add_parts"])
        with mock.patch.object(link_bundle, "plugin_library", lambda: library):
            library.add_parts.return_value = ["a", "b"]
            self.assertEqual(["a", "b"], link_bundle.add_parts("bp", "Root", ["Wall", "Lamp"], ["mesh", "light"]))
            library.add_parts.return_value = []
            self.assertIsNone(link_bundle.add_parts("bp", "Root", ["Wall", "Lamp"], ["mesh", "light"]))
            library.add_parts.reset_mock()
            self.assertIsNone(link_bundle.add_parts("bp", "Root", [], []))
            library.add_parts.assert_not_called()
        for old in (None, mock.Mock(spec=["run_bundle"])):
            with mock.patch.object(link_bundle, "plugin_library", lambda: old):
                self.assertIsNone(link_bundle.add_parts("bp", "Root", ["Wall"], ["mesh"]))

    # The parts that follow come by lower case name. An older plugin cannot tell, so the caller does it the slow way.
    def test_followers(self):
        library = mock.Mock(spec=["find_followers", "hide_pattern", "update_placed_parts", "needs_compile"])
        library.find_followers.return_value = (["Wall", "Door", "Wall"], ["a", "b", "c"])
        library.update_placed_parts.return_value = True
        library.needs_compile.return_value = True
        with mock.patch.object(link_bundle, "plugin_library", lambda: library):
            self.assertEqual({"wall": ["a", "c"], "door": ["b"]}, link_bundle.followers("bp"))
            self.assertTrue(link_bundle.update_placed("bp", {"Wall", "Door"}))
            library.update_placed_parts.assert_called_once_with("bp", ["Door", "Wall"])
            self.assertTrue(link_bundle.needs_compile("bp"))
        for old in (None, mock.Mock(spec=["run_bundle"])):
            with mock.patch.object(link_bundle, "plugin_library", lambda: old):
                self.assertIsNone(link_bundle.followers("bp"))
                self.assertFalse(link_bundle.update_placed("bp", {"Wall"}))
                self.assertFalse(link_bundle.needs_compile("bp"))
                link_bundle.keep_loaded()


if __name__ == "__main__":
    unittest.main()
