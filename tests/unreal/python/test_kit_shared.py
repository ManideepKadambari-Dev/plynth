import json
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import StaticMesh, Store, engine, temp_folder, write_json  # noqa: E402
from plynth_unreal import assembly, kit_shared, ue  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import cleanup, kit  # noqa: E402

KIT = "/Game/Plynth/Kit"
WALL = {"id": "Wall_50x300x20_a1b2c3d4e5f6", "mesh": "SM_Kit_Wall_50x300x20_a1b2c3d4e5f6", "kind": "wall",
        "hash": "a1b2c3d4e5f60718", "slots": ["S0", "S1", "S2"]}
CORNER = {"id": "Corner_20x300x20_0f1e2d3c4b5a", "mesh": "SM_Kit_Corner_20x300x20_0f1e2d3c4b5a", "kind": "corner",
          "hash": "0f1e2d3c4b5a6978", "slots": ["S0", "S1", "S2", "S3", "S4"]}
OPENING = {"id": "Opening_100x300x20_99aa88bb77cc", "mesh": "SM_Kit_Opening_100x300x20_99aa88bb77cc",
           "kind": "opening", "hash": "99aa88bb77cc6655", "slots": ["S0", "S1"]}


# The materials file of a building with paint and glass.
GLASS_DOC = {"materials": [{"key": "Paint", "blend": "opaque", "textures": {}},
                           {"key": "ClearGlass", "blend": "translucent", "textures": {}}], "slots": []}


# Returns an assembly whose two components put paint on S0 and glass on S1 of the opening piece.
def glass_assembly():
    return {"format": "plynth-export-assembly", "version": 1, "building": "House",
            "meshes": [{"id": "kit:" + OPENING["id"], "role": "kit", "asset": OPENING["mesh"], "folder": "Kit/Opening",
                        "slots": ["S0", "S1"]}],
            "components": [{"name": "Kit_Opening_0", "kind": "instanced", "mesh": "kit:" + OPENING["id"],
                            "materials": ["Paint", "ClearGlass"]},
                           {"name": "Kit_Opening_1", "kind": "instanced", "mesh": "kit:" + OPENING["id"],
                            "materials": ["Paint", ""]}]}


# Returns a kit layout of version 2 with the given pieces.
def layout(*pieces):
    return {"format": "plynth-kit-layout", "version": 2, "project": "House", "kit_file": "House_Kit.fbx",
            "coordinates": "blender_world_metres", "floors": [], "pieces": list(pieces), "placements": []}


class SharedKitTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.imports = []
        self.patches = [mock.patch.object(kit, "build_missing", self.fake_build),
                        mock.patch.object(ue, "rename", self.fake_rename)]
        for patch in self.patches:
            patch.start()

    def tearDown(self):
        for patch in self.patches:
            patch.stop()
        self.folder_manager.__exit__(None, None, None)
        self.engine.__exit__(None, None, None)

    # Pretends the plugin built the missing pieces from the bundle, each at its own place in the shared folder.
    def fake_build(self, ctx, missing):
        self.imports.append([piece["mesh"] for piece, _ in missing])
        for piece, path in missing:
            self.store.add(StaticMesh(path, ["S0"]))

    # Pretends to move an asset to another package path.
    def fake_rename(self, old, new):
        asset = self.store.assets.pop(old, None)
        if asset is None:
            return False
        asset.path = new
        self.store.assets[new] = asset
        return True

    # Returns a context for a building whose kit has the given pieces, with the layout file written beside it.
    def building(self, name, *pieces):
        write_json(self.folder, name + "_Kit_layout.json", layout(*pieces))
        ctx = fake_engine.context(self.folder, building=name, content_path="/Game/Plynth/" + name,
                                  kit={"content_path": KIT, "bundle": True,
                                       "pieces": [piece["mesh"] for piece in pieces]},
                                  data_files=[name + "_Kit_layout.json"])
        return ctx

    # The package paths under the shared kit folder, staging included.
    def shared(self):
        return self.store.list_folder(KIT)

    def test_a_first_send_makes_the_pieces_in_the_shared_folder_by_kind(self):
        ctx = self.building("House", WALL, CORNER)
        kit.run(ctx)
        self.assertEqual(self.shared(), [kit_shared.piece_path(KIT, CORNER), kit_shared.piece_path(KIT, WALL)])
        for piece in (WALL, CORNER):
            path = kit_shared.piece_path(KIT, piece)
            asset = self.store.assets[path]
            self.assertEqual(asset.tags[ue.TAG_SOURCE], piece["hash"])
            self.assertEqual(asset.tags[kit_shared.TAG_KIT], "1")
            self.assertNotIn(ue.TAG_BUILDING, asset.tags)
            self.assertEqual(ctx.result.asset_action(path), "created")
            self.assertEqual(ctx.mesh_assets[piece["mesh"]], path)
        self.assertEqual(len(self.imports), 1)

    def test_a_second_building_with_the_same_pieces_imports_nothing(self):
        kit.run(self.building("House", WALL, CORNER))
        before = dict(self.store.assets)
        self.imports.clear()
        ctx = self.building("Cottage", CORNER, WALL)
        kit.run(ctx)
        self.assertEqual(self.imports, [])
        self.assertEqual(self.store.assets.keys(), before.keys())
        for path, asset in before.items():
            self.assertIs(self.store.assets[path], asset)
            self.assertEqual(ctx.result.asset_action(path), "unchanged")
        self.assertEqual(before[kit_shared.piece_path(KIT, WALL)].tags[ue.TAG_JOB], "link-0123abcd")

    def test_a_second_building_imports_only_the_pieces_that_are_new(self):
        kit.run(self.building("House", WALL))
        wall = self.store.assets[kit_shared.piece_path(KIT, WALL)]
        self.imports.clear()
        ctx = self.building("Cottage", WALL, OPENING)
        kit.run(ctx)
        self.assertEqual(len(self.imports), 1)
        self.assertIs(self.store.assets[kit_shared.piece_path(KIT, WALL)], wall)
        self.assertEqual(ctx.result.asset_action(kit_shared.piece_path(KIT, WALL)), "unchanged")
        self.assertEqual(ctx.result.asset_action(kit_shared.piece_path(KIT, OPENING)), "created")
        self.assertEqual(self.shared(), [kit_shared.piece_path(KIT, OPENING), kit_shared.piece_path(KIT, WALL)])

    def test_a_piece_with_another_fingerprint_stops_the_send_and_is_not_overwritten(self):
        kit.run(self.building("House", WALL))
        path = kit_shared.piece_path(KIT, WALL)
        wall = self.store.assets[path]
        self.imports.clear()
        other = dict(WALL, hash="ffffffffffffffff")
        with self.assertRaises(LinkError) as caught:
            kit.run(self.building("Cottage", other, OPENING))
        self.assertEqual(caught.exception.code, "import_failed")
        self.assertIn(WALL["mesh"], caught.exception.message)
        self.assertIn("never overwritten", caught.exception.message)
        self.assertEqual(self.imports, [])
        self.assertIs(self.store.assets[path], wall)
        self.assertEqual(wall.tags[ue.TAG_SOURCE], WALL["hash"])
        self.assertNotIn(kit_shared.piece_path(KIT, OPENING), self.store.assets)

    def test_an_asset_with_the_name_but_no_fingerprint_is_not_overwritten_either(self):
        path = kit_shared.piece_path(KIT, WALL)
        self.store.add(StaticMesh(path, ["S0"]))
        with self.assertRaises(LinkError) as caught:
            kit.run(self.building("House", WALL))
        self.assertIn("no Plynth fingerprint", caught.exception.message)

    def test_a_kit_that_is_not_made_of_bundle_meshes_is_refused(self):
        ctx = self.building("House", WALL)
        ctx.job["kit"] = {"content_path": KIT, "file": "House_Kit.fbx", "pieces": [WALL["mesh"]]}
        with self.assertRaises(LinkError) as caught:
            kit.run(ctx)
        self.assertEqual(caught.exception.code, "import_failed")

    def test_cleanup_never_deletes_a_piece_another_building_uses(self):
        kit.run(self.building("House", WALL))
        kit.run(self.building("Cottage", OPENING))
        old = self.store.add(StaticMesh("/Game/Plynth/Cottage/Kit/SM_Kit_Wall_50x300x20_3f9a07", ["S0"]))
        old.tags[ue.TAG_BUILDING] = "Cottage"
        ctx = self.building("Cottage", OPENING)
        kit.run(ctx)
        cleanup.run(ctx)
        self.assertEqual(self.shared(), [kit_shared.piece_path(KIT, OPENING), kit_shared.piece_path(KIT, WALL)])
        self.assertNotIn("/Game/Plynth/Cottage/Kit/SM_Kit_Wall_50x300x20_3f9a07", self.store.assets)

    def test_the_kit_pieces_are_in_the_mesh_paths_unless_asked_to_leave_them_out(self):
        ctx = self.building("House", WALL, CORNER)
        both = [kit_shared.piece_path(KIT, WALL), kit_shared.piece_path(KIT, CORNER)]
        self.assertEqual(ctx.kit_piece_paths(), both)
        for path in both:
            self.assertIn(path, ctx.all_mesh_paths())
            self.assertNotIn(path, ctx.all_mesh_paths(with_kit=False))

    def test_a_missing_or_old_layout_is_an_import_error(self):
        ctx = fake_engine.context(self.folder, kit={"content_path": KIT, "bundle": True, "pieces": []},
                                  data_files=[])
        with self.assertRaises(LinkError):
            ctx.read_kit_layout()
        old = layout(WALL)
        old["version"] = 1
        write_json(self.folder, "House_Kit_layout.json", old)
        ctx = fake_engine.context(self.folder, kit={"content_path": KIT, "bundle": True, "pieces": []},
                                  data_files=["House_Kit_layout.json"])
        with self.assertRaises(LinkError) as caught:
            ctx.read_kit_layout()
        self.assertIn("version", caught.exception.message)

    def test_the_placements_of_a_layout_are_read_only_when_asked_for(self):
        whole = layout(WALL, CORNER)
        whole["placements"] = [{"piece": WALL["id"], "floor": "f1"}, {"piece": CORNER["id"], "floor": "f1"}]
        name = "House_Kit_layout.json"
        for text in (json.dumps(whole, indent=2), json.dumps(whole), json.dumps(dict(whole, placements=[]), indent=2)):
            with open(os.path.join(self.folder, name), "w", encoding="utf-8") as handle:
                handle.write(text)
            written = json.loads(text)
            path = os.path.join(self.folder, name)
            self.assertEqual(kit_shared.read_layout(path), written)
            head = kit_shared.read_layout(path, placements=False)
            self.assertEqual(dict(head, placements=written["placements"]), written)
            ctx = fake_engine.context(self.folder, kit={"content_path": KIT, "bundle": True, "pieces": [WALL["mesh"]]},
                                      data_files=[name])
            self.assertEqual([piece["mesh"] for piece in ctx.read_kit_layout()["pieces"]], [WALL["mesh"]])
            self.assertEqual(ctx.read_kit_layout(placements=True)["placements"], written["placements"])

    def test_a_job_without_a_kit_has_no_kit_pieces(self):
        ctx = fake_engine.context(self.folder)
        self.assertEqual(ctx.kit_piece_paths(), [])
        self.assertEqual(ctx.kit_folder, KIT)
        self.assertEqual(ctx.old_kit_folder, "/Game/Plynth/House/Kit")


    # Returns the context of a building with the opening piece, its assembly and a materials file with glass.
    def glass_building(self):
        ctx = self.building("House", OPENING)
        write_json(self.folder, "House_assembly.json", glass_assembly())
        ctx.job["assembly_file"] = "House_assembly.json"
        ctx.doc = GLASS_DOC
        return ctx

    # The assembly gives the keys of each mesh by the slot they go on.
    def test_keys_by_asset_are_by_slot(self):
        found = assembly.keys_by_asset(self.glass_building())
        self.assertEqual(found, {OPENING["mesh"]: {"S0": {"Paint"}, "S1": {"ClearGlass"}}})

    # A piece whose glass went to the building's glass mesh lacks the glass slot, so the glass the components name for
    # it shows nowhere and the piece gets Nanite. A new piece the building places is marked with the content version.
    def test_a_piece_without_its_glass_slot_gets_nanite(self):
        ctx = self.glass_building()
        kit.run(ctx)
        path = kit_shared.piece_path(KIT, OPENING)
        self.assertIs(ctx.nanite_wanted[path], True)
        self.assertEqual(self.store.assets[path].tags[kit_shared.TAG_CONTENT], kit_shared.CONTENT_VERSION)

    # A piece an older send made, with its glass (same fingerprint, the older name), is never changed. The building
    # gets its own piece under the content version name, and a building sent before keeps the older one.
    def test_an_old_piece_stays_for_old_buildings_and_the_new_one_is_made_beside_it(self):
        old_path = KIT + "/Opening/" + OPENING["mesh"]
        old = self.store.add(StaticMesh(old_path, ["S0", "S1"]))
        old.tags[ue.TAG_SOURCE] = OPENING["hash"]
        ctx = self.glass_building()
        kit.run(ctx)
        path = kit_shared.piece_path(KIT, OPENING)
        self.assertEqual(path, old_path + kit_shared.CONTENT_SUFFIX)
        self.assertEqual(self.imports, [[OPENING["mesh"]]])
        self.assertIs(self.store.assets[old_path], old)
        self.assertEqual(old.tags, {ue.TAG_SOURCE: OPENING["hash"]})
        piece = self.store.assets[path]
        self.assertEqual(piece.tags[kit_shared.TAG_CONTENT], kit_shared.CONTENT_VERSION)
        self.assertEqual(piece.tags[ue.TAG_SOURCE], OPENING["hash"])
        self.assertEqual(ctx.result.asset_action(path), "created")
        self.assertIsNone(ctx.result.asset_action(old_path))
        self.assertEqual(ctx.mesh_assets[OPENING["mesh"]], path)
        self.assertIs(ctx.nanite_wanted[path], True)
        # The next send finds it current and leaves both alone.
        self.imports = []
        kit.run(self.glass_building())
        self.assertEqual(self.imports, [])
        self.assertIs(self.store.assets[old_path], old)

    # The assembly's kit meshes resolve to the same versioned paths the kit step makes.
    def test_the_assembly_places_the_versioned_piece(self):
        doc = glass_assembly()
        meshes = dict((mesh["id"], mesh) for mesh in doc["meshes"])
        job = {"kit": {"content_path": KIT}, "content_path": "/Game/Plynth/House"}
        self.assertEqual(assembly.mesh_path(job, meshes, "kit:" + OPENING["id"]), kit_shared.piece_path(KIT, OPENING))

    # A shared piece that still has its glass slot gets no Nanite once any building shows glass on it, and keeps none
    # when a building without glass is sent after it, so the setting does not flip from building to building.
    def test_a_shared_piece_with_glass_keeps_nanite_off(self):
        path = kit_shared.piece_path(KIT, OPENING)
        piece = self.store.add(StaticMesh(path, ["S0", "S1"]))
        piece.tags[ue.TAG_SOURCE] = OPENING["hash"]
        piece.tags[kit_shared.TAG_CONTENT] = kit_shared.CONTENT_VERSION
        ctx = self.glass_building()
        kit.run(ctx)
        self.assertIs(ctx.nanite_wanted[path], False)
        self.assertEqual(piece.tags[kit_shared.TAG_TRANSLUCENT], "1")
        plain = self.building("Cottage", OPENING)
        kit.run(plain)
        self.assertIs(plain.nanite_wanted[path], False)

    # A piece whose fingerprint differs was changed by someone else, so it keeps the conflict whatever its version.
    def test_a_changed_piece_keeps_the_conflict(self):
        path = kit_shared.piece_path(KIT, OPENING)
        changed = self.store.add(StaticMesh(path, ["S0", "S1"]))
        changed.tags[ue.TAG_SOURCE] = "0000000000000000"
        with self.assertRaises(LinkError) as caught:
            kit.run(self.glass_building())
        self.assertIn("never overwritten", caught.exception.message)
        self.assertEqual(self.imports, [])

    # A component keeps only the materials of the slots its mesh has, so the glass a kit piece's placements still name
    # is not glass the piece shows and gives it no far glass twin. A mesh with every slot, or none known, is left alone.
    def test_components_drop_the_materials_of_slots_their_mesh_lacks(self):
        path = kit_shared.piece_path(KIT, OPENING)
        self.store.add(StaticMesh(path, ["S0", "S1"]))
        lacking = bp.spec("Kit_Opening_0", "instanced", "shell", mesh=path, slots=["S0", "S1", "S7"],
                          materials=["Paint", "Paint", "ClearGlass"], instances=[])
        whole = bp.spec("Kit_Opening_1", "instanced", "shell", mesh=path, slots=["S0", "S1"],
                        materials=["Paint", "Brick"], instances=[])
        unknown = bp.spec("Part_0", "mesh", "props", mesh="/Game/Plynth/House/Meshes/SM_Missing", slots=["Glass"],
                          materials=["ClearGlass"])
        assembly.drop_missing_slots([lacking, whole, unknown])
        self.assertEqual(lacking["values"]["slots"], ["S0", "S1"])
        self.assertEqual(lacking["values"]["materials"], ["Paint", "Paint"])
        self.assertEqual((whole["values"]["slots"], whole["values"]["materials"]), (["S0", "S1"], ["Paint", "Brick"]))
        self.assertEqual(unknown["values"]["materials"], ["ClearGlass"])


class PlanTests(unittest.TestCase):
    # Keys for a slot the mesh lacks show nowhere; keys past the listed slots always count.
    def test_keys_on_slots(self):
        by_slot = {"S0": {"Paint"}, "S7": {"ClearGlass"}, None: {"Brick"}}
        self.assertEqual(assembly.keys_on_slots(by_slot, ["S0", "S1"]), {"Paint", "Brick"})
        self.assertEqual(assembly.keys_on_slots(by_slot, ["S0", "S7"]), {"Paint", "ClearGlass", "Brick"})
        self.assertEqual(assembly.keys_on_slots(None, ["S0"]), set())

    # A piece at the versioned path with its fingerprint is skipped, another fingerprint stays a conflict, and a piece
    # an older send made at the plain name is not looked at.
    def test_actions_by_versioned_path(self):
        wanted = layout(WALL, CORNER, OPENING)
        paths = [kit_shared.piece_path(KIT, piece) for piece in (WALL, CORNER, OPENING)]
        existing = {paths[0]: WALL["hash"], paths[1]: "changed", KIT + "/Opening/" + OPENING["mesh"]: OPENING["hash"]}
        actions = [action for _, _, action in kit_shared.plan_pieces(wanted, KIT, existing)]
        self.assertEqual(actions, ["skip", "conflict", "import"])

    def test_every_action(self):
        wanted = layout(WALL, CORNER, OPENING)
        existing = {kit_shared.piece_path(KIT, WALL): WALL["hash"], kit_shared.piece_path(KIT, CORNER): "other"}
        actions = [(piece["id"], action) for piece, _, action in kit_shared.plan_pieces(wanted, KIT, existing)]
        self.assertEqual(actions, [(WALL["id"], "skip"), (CORNER["id"], "conflict"), (OPENING["id"], "import")])

    def test_names(self):
        self.assertEqual(kit_shared.kind_folder("wall"), "Wall")
        self.assertEqual(kit_shared.piece_path(KIT + "/", WALL), KIT + "/Wall/" + WALL["mesh"] + "_c3")
        self.assertEqual(kit_shared.layout_name(["a.json", "House_Kit_layout.json"]), "House_Kit_layout.json")
        self.assertIsNone(kit_shared.layout_name(["a.json"]))


if __name__ == "__main__":
    unittest.main()
