import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import StaticMesh, Store, engine, temp_folder, write_json  # noqa: E402
from plynth_unreal import jobfile, kit_shared, ue  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import kit  # noqa: E402

UNREAL = fake_engine.UNREAL
KIT = "/Game/Plynth/Kit"
WALL = {"id": "Wall_50x300x20_a1b2c3d4e5f6", "mesh": "SM_Kit_Wall_50x300x20_a1b2c3d4e5f6", "kind": "wall",
        "hash": "a1b2c3d4e5f60718", "slots": ["S0", "S1", "S2"]}
CORNER = {"id": "Corner_20x300x20_0f1e2d3c4b5a", "mesh": "SM_Kit_Corner_20x300x20_0f1e2d3c4b5a", "kind": "corner",
          "hash": "0f1e2d3c4b5a6978", "slots": ["S0", "S1", "S2", "S3", "S4"]}


# Returns the entry of a kit piece in a link bundle, as a native send writes it.
def entry(piece):
    return {"id": "mesh_" + piece["id"][-12:], "hash": "b" * 40, "asset": piece["mesh"], "folder": "Meshes",
            "file": "Meshes/" + "b" * 40 + ".glb", "streams": [], "slots": piece["slots"], "submeshes": [[0, 3]], "vertices": 3,
            "triangles": 1, "translucent": False, "collision": "ucx", "lods": 0, "changed": True}


class FakeLibrary:
    # Stands in for the plugin: builds each wanted mesh at the content root and the folder of its entry.
    calls = []
    state = "built"
    store = None
    root = "/Game/Plynth/House"
    bundle = None

    @staticmethod
    def get_protocol_version():
        return 1

    @staticmethod
    def run_bundle(path, ids, textures):
        FakeLibrary.calls.append((list(ids), textures))
        results = []
        for item in FakeLibrary.bundle["meshes"]:
            if item["id"] in ids:
                if FakeLibrary.state != "failed":
                    FakeLibrary.store.add(StaticMesh(FakeLibrary.root + "/" + item["folder"] + "/" + item["asset"], ["S0"]))
                results.append({"id": item["id"], "state": FakeLibrary.state, "ms": 5, "message": "no memory"})
        result = {"format": "plynth-link-result", "version": 1, "ok": True, "engine_version": "5.9.0",
                  "steps": [{"step": "mesh_build", "ms": 40}], "meshes": results, "peak_bytes": 1}
        out = path[:-len("_link.json")] + "_link_result.json"
        with open(out, "w", encoding="utf-8") as handle:
            json.dump(result, handle)
        return True, out


# Returns a kit layout of version 2 with the given pieces.
def layout(*pieces):
    return {"format": "plynth-kit-layout", "version": 2, "project": "House", "kit_file": "House_Kit.fbx",
            "coordinates": "blender_world_metres", "floors": [], "pieces": list(pieces), "placements": []}


class BundleKitTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        FakeLibrary.calls = []
        FakeLibrary.state = "built"
        FakeLibrary.store = self.store
        UNREAL.PlynthLinkLibrary = FakeLibrary
        self.renames = []
        self.real_rename = ue.rename
        ue.rename = self.fake_rename

    def tearDown(self):
        ue.rename = self.real_rename
        del UNREAL.PlynthLinkLibrary
        self.engine.__exit__(None, None, None)
        self.manager.__exit__(None, None, None)

    # Moves an asset to another package path.
    def fake_rename(self, old, new):
        self.renames.append((old, new))
        asset = self.store.assets.pop(old, None)
        if asset is None:
            return False
        asset.path = new
        self.store.assets[new] = asset
        return True

    # Returns a context for a native send of a building with these pieces: no kit file, a bundle that holds the pieces.
    def building(self, *pieces, root="/Game/Plynth/House"):
        write_json(self.folder, "House_Kit_layout.json", layout(*pieces))
        bundle = {"format": "plynth-link-bundle", "version": 1, "building": "House", "assembly_file": "House_assembly.json",
                  "settings": {"content_root": root}, "meshes": [entry(piece) for piece in pieces], "materials": [],
                  "textures": [], "steps": []}
        write_json(self.folder, "House_link.json", bundle)
        write_json(self.folder, "House_assembly.json",
                   {"format": "plynth-export-assembly", "version": 1, "building": "House", "meshes": [], "components": []})
        FakeLibrary.bundle = bundle
        FakeLibrary.root = root
        return fake_engine.context(self.folder, building="House", content_path="/Game/Plynth/House", assembly_file="House_assembly.json",
                                   kit={"content_path": KIT, "pieces": [p["mesh"] for p in pieces], "bundle": True},
                                   data_files=["House_Kit_layout.json"])

    def test_the_pieces_are_built_by_the_plugin_and_moved_to_the_shared_folder(self):
        ctx = self.building(WALL, CORNER)
        self.assertNotIn("file", ctx.job["kit"])
        kit.run(ctx)
        self.assertEqual(len(FakeLibrary.calls), 1)
        self.assertEqual(sorted(FakeLibrary.calls[0][0]), sorted(entry(p)["id"] for p in (WALL, CORNER)))
        self.assertFalse(FakeLibrary.calls[0][1])
        for piece in (WALL, CORNER):
            path = kit_shared.piece_path(KIT, piece)
            asset = self.store.assets[path]
            self.assertEqual(asset.tags[ue.TAG_SOURCE], piece["hash"])
            self.assertEqual(asset.tags[kit_shared.TAG_KIT], "1")
            self.assertEqual(ctx.result.asset_action(path), "created")
            self.assertEqual(ctx.mesh_assets[piece["mesh"]], path)
        self.assertNotIn("/Game/Plynth/House/Kit/Wall/" + WALL["mesh"], self.store.assets)

    # The move saves the piece, and a send can be stopped any time after it.
    def test_a_piece_has_its_own_fingerprint_before_it_is_moved(self):
        moved = []
        plain = self.fake_rename

        def rename(old, new):
            moved.append(dict(self.store.assets[old].tags))
            return plain(old, new)

        ue.rename = rename
        kit.run(self.building(WALL))
        self.assertEqual(moved[0][ue.TAG_SOURCE], WALL["hash"])
        self.assertEqual(moved[0][kit_shared.TAG_KIT], "1")
        self.assertEqual(moved[0][kit_shared.TAG_CONTENT], kit_shared.CONTENT_VERSION)

    # The layout keeps every piece of the kit, the ones that joined the building's own walls too. The job names the ones the
    # send holds, and only those are asked for, also in a project that has none yet.
    def test_a_piece_that_joined_the_building_is_not_asked_for(self):
        ctx = self.building(WALL)
        write_json(self.folder, "House_Kit_layout.json", layout(WALL, CORNER))
        kit.run(ctx)
        self.assertEqual(FakeLibrary.calls[0][0], [entry(WALL)["id"]])
        self.assertIn(kit_shared.piece_path(KIT, WALL), self.store.assets)
        self.assertNotIn(kit_shared.piece_path(KIT, CORNER), self.store.assets)
        self.assertEqual(ctx.kit_piece_paths(), [kit_shared.piece_path(KIT, WALL)])

    def test_a_piece_that_is_already_shared_is_not_built_again(self):
        kit.run(self.building(WALL))
        FakeLibrary.calls.clear()
        ctx = self.building(WALL, CORNER)
        kit.run(ctx)
        self.assertEqual(FakeLibrary.calls[0][0], [entry(CORNER)["id"]])
        self.assertEqual(ctx.result.asset_action(kit_shared.piece_path(KIT, WALL)), "unchanged")
        self.assertEqual(ctx.result.asset_action(kit_shared.piece_path(KIT, CORNER)), "created")

    def test_nothing_is_built_when_every_piece_is_there(self):
        kit.run(self.building(WALL))
        FakeLibrary.calls.clear()
        kit.run(self.building(WALL))
        self.assertEqual(FakeLibrary.calls, [])

    def test_a_piece_with_another_fingerprint_is_still_refused(self):
        kit.run(self.building(WALL))
        with self.assertRaises(LinkError) as caught:
            kit.run(self.building(dict(WALL, hash="ffffffffffffffff")))
        self.assertIn("never overwritten", caught.exception.message)

    def test_the_plugin_may_build_at_the_content_path_of_the_building(self):
        ctx = self.building(WALL, root="/Game/Plynth")
        FakeLibrary.root = "/Game/Plynth/House"
        kit.run(ctx)
        self.assertIn(kit_shared.piece_path(KIT, WALL), self.store.assets)

    def test_a_piece_the_plugin_failed_to_build_stops_the_send(self):
        FakeLibrary.state = "failed"
        with self.assertRaises(LinkError) as caught:
            kit.run(self.building(WALL))
        self.assertEqual(caught.exception.code, "import_failed")
        self.assertIn("no memory", caught.exception.message)
        self.assertEqual(self.renames, [])

    def test_a_bundle_without_the_piece_is_refused(self):
        ctx = self.building(WALL)
        with open(self.folder + "/House_link.json", encoding="utf-8") as handle:
            bundle = json.load(handle)
        bundle["meshes"] = []
        write_json(self.folder, "House_link.json", bundle)
        with self.assertRaises(LinkError) as caught:
            kit.run(ctx)
        self.assertIn(WALL["mesh"], caught.exception.message)

    def test_without_the_plugin_the_send_stops_instead_of_looking_for_a_kit_file(self):
        ctx = self.building(WALL)
        del UNREAL.PlynthLinkLibrary
        try:
            with self.assertRaises(LinkError) as caught:
                kit.run(ctx)
        finally:
            UNREAL.PlynthLinkLibrary = FakeLibrary
        self.assertIn("Plynth Link plugin", caught.exception.message)

    def test_the_job_check_takes_the_bundle_flag_and_nothing_else_unknown(self):
        good = {"content_path": KIT, "pieces": [WALL["mesh"]], "bundle": True}
        jobfile.validate_kit(good)
        with self.assertRaises(Exception):
            jobfile.validate_kit(dict(good, bundle="yes"))
        with self.assertRaises(Exception):
            jobfile.validate_kit(dict(good, other=1))


if __name__ == "__main__":
    unittest.main()
