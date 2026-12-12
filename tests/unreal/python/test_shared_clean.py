import copy
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import test_remove_upgrade as base  # noqa: E402
from plynth_unreal import jobfile, library_manifest, link, shared_clean, ue, usage  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402

MI_USED = "/Game/Plynth/Shared/Materials/MI_brick_0a1b2c3d"
MI_FREE = "/Game/Plynth/Shared/Materials/MI_slate_1a2b3c4d"
MI_SELF = "/Game/Plynth/Shared/Materials/MI_roof_2b3c4d5e"
T_BRICK = "/Game/Plynth/Shared/Textures/T_brick_C_4e5f6a7b"
T_SLATE = "/Game/Plynth/Shared/Textures/T_slate_C_5f6a7b8c"
T_ROOF = "/Game/Plynth/Shared/Textures/T_roof_C_6a7b8c9d"
T_LOOSE = "/Game/Plynth/Shared/Textures/T_loose_C_7b8c9d0e"
USERS_OWN = "/Game/Plynth/Shared/Textures/T_users_own"
BLUEPRINT = "/Game/Plynth/Square/BP_Square"
LIBRARY_ITEM = "/Game/Plynth/Library/Assets/SM_Chair"
PATCHES = [mock.patch.object(ue, "warn", lambda message: None), mock.patch.object(ue, "log", lambda message: None)]


class Shared:
    # A shared asset of the fake editor with the library tag Plynth gives it.
    def __init__(self, path, kind, made=True):
        self.path = path
        self.kind = kind
        self.tags = {library_manifest.TAG_LIBRARY: "shared"} if made else {}


# Returns a clean_shared job for the Square building.
def clean_job(dry_run=True):
    made = base.job("C:/Nowhere/at/all", "clean_shared")
    made.pop("remove", None)
    made.pop("meshes", None)
    made.pop("instances", None)
    made.pop("parts", None)
    made["clean"] = {"dry_run": dry_run}
    return made


class CleanSharedTests(unittest.TestCase):
    # The shared folder of a fake editor: a brick instance a building uses with its texture, a slate instance and
    # texture nothing uses, a roof instance only a deleted-to-be texture chain holds, a loose texture, and the user's own.
    def setUp(self):
        self.assets = {}
        for path, kind in ((MI_USED, "material_instance"), (MI_FREE, "material_instance"), (MI_SELF, "material_instance"),
                           (T_BRICK, "texture"), (T_SLATE, "texture"), (T_ROOF, "texture"), (T_LOOSE, "texture")):
            self.assets[path] = Shared(path, kind)
        self.assets[USERS_OWN] = Shared(USERS_OWN, "texture", made=False)
        self.assets[LIBRARY_ITEM] = Shared(LIBRARY_ITEM, "static_mesh", made=False)
        self.users = {MI_USED: [BLUEPRINT], MI_FREE: [], MI_SELF: [MI_SELF],
                      T_BRICK: [MI_USED], T_SLATE: [MI_FREE], T_ROOF: [MI_SELF], T_LOOSE: []}
        self.refused = set()
        self.deleted = []

        def delete(path):
            if path in self.refused:
                return False
            self.deleted.append(path)
            return self.assets.pop(path, None) is not None

        patches = PATCHES + [
            mock.patch.object(ue, "list_folder", lambda path, recursive=True: sorted(
                p for p in self.assets if p.startswith(path + "/"))),
            mock.patch.object(ue, "load", lambda path: self.assets.get(path)),
            mock.patch.object(ue, "get_tag", lambda asset, tag: asset.tags.get(tag, "")),
            mock.patch.object(ue, "kind_of", lambda asset: asset.kind),
            mock.patch.object(ue, "delete", delete),
            mock.patch.object(ue, "delete_folder_if_empty", lambda path: None),
            mock.patch.object(usage, "referencers_in_memory", lambda path: list(self.users.get(path, []))),
        ]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def run_clean(self, dry_run):
        ctx = Context(clean_job(dry_run), Result("link-0a0b0c0d"))
        shared_clean.run(ctx)
        return ctx

    def actions(self, ctx):
        return dict((entry["path"], entry["action"]) for entry in ctx.result.assets)

    # A dry run lists what would go and deletes nothing.
    def test_dry_run_lists_and_keeps_everything(self):
        ctx = self.run_clean(True)
        self.assertEqual(self.deleted, [])
        actions = self.actions(ctx)
        self.assertEqual(actions[MI_FREE], "would_remove")
        self.assertEqual(actions[T_SLATE], "would_remove")
        self.assertEqual(actions[T_LOOSE], "would_remove")
        self.assertEqual(actions[MI_USED], "unchanged")
        self.assertEqual(actions[T_BRICK], "unchanged")
        self.assertTrue(any("would be deleted" in note for note in ctx.result.notes))

    # A real clean deletes the unused instance, then the textures only it held, and keeps what a building uses.
    def test_deletes_only_what_nothing_uses(self):
        ctx = self.run_clean(False)
        self.assertLess(self.deleted.index(MI_FREE), self.deleted.index(T_SLATE))
        for path in (MI_FREE, T_SLATE, T_LOOSE):
            self.assertNotIn(path, self.assets)
            self.assertEqual(self.actions(ctx)[path], "removed")
        for path in (MI_USED, T_BRICK):
            self.assertIn(path, self.assets)
            self.assertEqual(self.actions(ctx)[path], "unchanged")

    # A list the user confirmed limits the delete: what is not on it stays, and so does what it needs.
    def test_only_deletes_the_confirmed_list(self):
        job = clean_job(False)
        job["clean"]["only"] = [MI_FREE, T_SLATE]
        ctx = Context(job, Result("link-0a0b0c0d"))
        shared_clean.run(ctx)
        self.assertNotIn(MI_FREE, self.assets)
        self.assertNotIn(T_SLATE, self.assets)
        self.assertIn(T_LOOSE, self.assets)
        self.assertIn(MI_SELF, self.assets)
        self.assertEqual(self.actions(ctx)[T_LOOSE], "unchanged")

    # An asset on the list that something uses by now is kept.
    def test_only_keeps_a_listed_asset_that_is_used_by_now(self):
        self.users[MI_FREE] = ["/Game/Maps/Town"]
        job = clean_job(False)
        job["clean"]["only"] = [MI_FREE, T_SLATE]
        shared_clean.run(Context(job, Result("link-0a0b0c0d")))
        self.assertIn(MI_FREE, self.assets)
        self.assertIn(T_SLATE, self.assets)

    # An instance that only refers to itself is held by nothing outside, so it and its texture go; the user's own asset
    # in the shared folder and the library are never touched.
    def test_user_assets_and_library_untouched(self):
        self.run_clean(False)
        self.assertNotIn(MI_SELF, self.assets)
        self.assertNotIn(T_ROOF, self.assets)
        self.assertIn(USERS_OWN, self.assets)
        self.assertIn(LIBRARY_ITEM, self.assets)
        self.assertNotIn(LIBRARY_ITEM, self.deleted)

    # Another asset using a shared instance, such as a level or a user's Blueprint, keeps it and its texture.
    def test_other_users_keep_assets(self):
        self.users[MI_FREE] = ["/Game/Maps/Town"]
        self.run_clean(False)
        self.assertIn(MI_FREE, self.assets)
        self.assertIn(T_SLATE, self.assets)

    # A level or asset with unsaved changes may use a shared asset the lookup cannot see, so a clean that deletes is
    # refused and deletes nothing, while a dry run still lists and says so.
    def test_unsaved_changes_refuse_a_clean(self):
        utils = type("Utils", (), {
            "get_dirty_map_packages": staticmethod(lambda: [mock.Mock(get_name=lambda: "/Game/Maps/Street")]),
            "get_dirty_content_packages": staticmethod(lambda: [])})
        with mock.patch.object(unreal, "EditorLoadingAndSavingUtils", utils, create=True):
            with self.assertRaises(LinkError) as caught:
                self.run_clean(False)
            self.assertIn("unsaved changes", str(caught.exception))
            self.assertIn("Street", str(caught.exception))
            self.assertEqual(self.deleted, [])
            ctx = self.run_clean(True)
        self.assertEqual(self.actions(ctx)[MI_FREE], "would_remove")
        self.assertTrue(any("unsaved changes" in note for note in ctx.result.notes))

    # A user that cannot be read counts as a use, so nothing is deleted on a guess.
    def test_unknown_user_keeps_asset(self):
        self.users[T_LOOSE] = ["?"]
        self.run_clean(False)
        self.assertIn(T_LOOSE, self.assets)

    # An instance that cannot be deleted stays, and so does the texture it holds.
    def test_failed_delete_keeps_what_it_needs(self):
        self.refused.add(MI_FREE)
        ctx = self.run_clean(False)
        self.assertIn(MI_FREE, self.assets)
        self.assertIn(T_SLATE, self.assets)
        self.assertEqual(self.actions(ctx)[T_SLATE], "unchanged")
        self.assertNotIn(T_LOOSE, self.assets)

    # With nothing shared there is nothing to do and the result says so.
    def test_empty_folder(self):
        self.assets.clear()
        ctx = self.run_clean(False)
        self.assertEqual(ctx.result.assets, [])
        self.assertTrue(any("0 of 0" in note for note in ctx.result.notes))


class CleanJobTests(unittest.TestCase):
    # The clean_shared job is valid without the export's files, its clean object is checked and it needs one.
    def test_job(self):
        made = clean_job(True)
        jobfile.validate(made)
        missing = copy.deepcopy(made)
        del missing["clean"]
        with self.assertRaises(Exception) as caught:
            jobfile.validate(missing)
        self.assertIn("clean", caught.exception.message)
        good = copy.deepcopy(made)
        good["clean"] = {"dry_run": False, "only": [MI_FREE]}
        jobfile.validate(good)
        for broken in ({"dry_run": "yes"}, {"dry_run": True, "more": 1}, {}, {"dry_run": True, "only": [MI_FREE]},
                       {"dry_run": False, "only": MI_FREE}, {"dry_run": False, "only": [""]}):
            bad = copy.deepcopy(made)
            bad["clean"] = broken
            with self.assertRaises(Exception):
                jobfile.validate(bad)
        sending = base.job("C:/Nowhere/at/all")
        with self.assertRaises(Exception):
            jobfile.validate(sending)

    # The result of a clean_shared job carries the three asset actions the schema lists.
    def test_result_actions(self):
        result = Result("link-0a0b0c0d")
        result.asset(MI_FREE, "material_instance", "would_remove")
        result.asset(MI_USED, "material_instance", "unchanged")
        result.asset(T_LOOSE, "texture", "removed")
        self.assertEqual([entry["action"] for entry in result.to_json()["assets"]], ["would_remove", "unchanged", "removed"])

    # The link entry point sends a clean_shared job to the clean, not to the building steps.
    def test_link_routes_the_action(self):
        ctx = mock.Mock()
        ctx.job = clean_job(True)
        result = Result("link-0a0b0c0d")
        with mock.patch.object(shared_clean, "run") as ran, mock.patch.object(link, "finish", lambda *args: 0):
            self.assertEqual(link.clean_up(ctx, result, "", 0.0), 0)
        ran.assert_called_once_with(ctx)


if __name__ == "__main__":
    unittest.main()
