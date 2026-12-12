import copy
import os
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import test_blueprint as base  # noqa: E402
from plynth_unreal import jobfile, remove, ue, usage  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import cleanup, save, upgrade  # noqa: E402

CONTENT = base.CONTENT
KIT = "/Game/Plynth/Kit/Wall/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6"
OTHER_KIT = "/Game/Plynth/Kit/Wall/SM_Kit_Wall_100x300x20_0a0b0c0d0e0f"
LIBRARY = "/Game/Plynth/Library/Assets/SM_Chair"
OPEN_LEVEL = "/Game/Maps/Street"
QUIET = [mock.patch.object(ue, "warn", lambda message: None), mock.patch.object(ue, "log", lambda message: None)]


# Keeps the module's log lines out of the stand-in engine for every test here.
def setUpModule():
    for patch in QUIET:
        patch.start()


# Puts the log functions back.
def tearDownModule():
    for patch in QUIET:
        patch.stop()


class OldActor:
    # A loose actor an older send left in the level: a label, tags, a place, an outliner folder and what it hangs on.
    def __init__(self, label, tags, location=None, parent=None, folder="Plynth/Square"):
        self.label = label
        self.tags = list(tags)
        self.location = location or unreal.Vector(0.0, 0.0, 0.0)
        self.rotation = unreal.Rotator(0.0, 0.0, 0.0)
        self.parent = parent
        self.folder = folder

    def get_class(self):
        return "StaticMeshActor"

    def get_actor_label(self):
        return self.label

    def get_actor_location(self):
        return self.location

    def get_actor_rotation(self):
        return self.rotation

    def get_actor_scale3d(self):
        return unreal.Vector(1.0, 1.0, 1.0)

    def get_folder_path(self):
        return self.folder

    def get_attach_parent_actor(self):
        return self.parent


class Asset:
    # An asset of the fake editor with its Plynth tags.
    def __init__(self, path, building="Square", kind="static_mesh"):
        self.path = path
        self.tags = {ue.TAG_BUILDING: building} if building else {}
        self.kind = kind

    def get_path_name(self):
        return self.path + "." + self.path.rsplit("/", 1)[-1]

    def get_name(self):
        return self.path.rsplit("/", 1)[-1]


# Returns a version 4 job for the Square building.
def job(source, action="send", folder=None):
    made = {"format": "plynth-unreal-job", "version": 4, "action": action, "job_id": "link-0a0b0c0d",
            "plynth_version": "0.5.3", "building": "Square", "project_folder": "C:/Projects/Square",
            "content_path": CONTENT, "source_folder": source, "pack_materials": True,
            "send": {"shell": True, "openings": True, "props": True},
            "blueprint": {"name": "BP_Square", "route": "blueprint", "upgrade_old": True,
                          "classes": {"door": None, "window": None, "light": None}},
            "assembly_file": None, "world": {"spatially_loaded": True, "hlod_layer": None}, "library": None,
            "kit": None, "materials_file": None, "data_files": [],
            "level": {"place_actors": True, "tag": "Plynth:Square", "starter_level": False},
            "checks": None, "result_file": source + "/result.json",
            "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                        "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "parts": None}
    if folder is not None:
        made["remove"] = {"folder": folder}
    return made


class UpgradeTests(unittest.TestCase):
    context = base.StepTests.context
    send = base.StepTests.send

    # Opens the fake editor of the Blueprint tests, whose placed copies here remember where they were put, with the
    # actors of an older send in the level.
    def setUp(self):
        base.StepTests.setUp(self)
        spawn = self.editor.spawn

        def placed(actor_class, location, rotation):
            actor = spawn(actor_class, location, rotation)
            actor.location = location
            return actor
        self.actors_mock = ue.actors()
        self.actors_mock.spawn_actor_from_class.side_effect = placed
        self.actors_mock.destroy_actor.side_effect = self.editor.actors.remove
        self.editor.actors += self.old_send()

    # Returns the loose actors of a 0.5.2 send moved to (500, 300, 0), a starter level actor and one of the user.
    def old_send(self):
        where = unreal.Vector(500.0, 300.0, 0.0)
        group = OldActor("Square", ["Plynth:Square"], where)
        self.kept = [OldActor("Sun", ["Plynth:Square:Starter"]), OldActor("UsersChair", [])]
        return [group,
                OldActor("Square_Glass", ["Plynth:Square"], where, parent=group),
                OldActor("Square_Chair", ["Plynth:Square", "PlynthInstances"], where, parent=group),
                OldActor("Door_o1_Leaf", ["Plynth:Square:Openings"]),
                OldActor("Square_Light_ls1_00", ["Plynth:Square:Lights"]),
                OldActor("Square_Spot_cf1_00", ["Plynth:Square:Spots"]),
                OldActor("Square_Slot_i1", ["PlynthSlot:Square"])] + self.kept

    # Runs the upgrade search, then the send.
    def upgrade_send(self, ctx):
        if ctx.job["level"]["place_actors"]:
            upgrade.find(ctx)
        return self.send(ctx)

    # The first send with the Blueprint replaces every loose actor of the older send by one copy where the old
    # building stood, in its outliner folder, and leaves the starter level's actors and the user's alone.
    def test_replaces_old_actors(self):
        ctx = self.upgrade_send(self.context(job=job(self.source)))
        copies = [actor for actor in self.editor.actors if isinstance(actor, base.Actor)]
        self.assertEqual(len(copies), 1)
        self.assertEqual(copies[0].label, "Square")
        self.assertEqual([copies[0].location.x, copies[0].location.y, copies[0].location.z], [500.0, 300.0, 0.0])
        self.assertEqual(copies[0].folder, "Plynth/Square")
        self.assertEqual([actor.label for actor in self.editor.actors if isinstance(actor, OldActor)],
                         ["Sun", "UsersChair"])
        removed = [actor["label"] for actor in ctx.result.actors if actor["action"] == "removed"]
        self.assertEqual(len(removed), 7)
        self.assertTrue(any("replaced by one copy" in note for note in ctx.result.notes))

    # A later send finds nothing old and keeps the copy where it is.
    def test_second_send_keeps_copy(self):
        self.upgrade_send(self.context(job=job(self.source)))
        ctx = self.upgrade_send(self.context(job=job(self.source)))
        self.assertEqual(ctx.old_actors, [])
        self.assertEqual([actor["action"] for actor in ctx.result.actors], ["kept"])

    # When the level already has a copy of the Blueprint, the old actors go and the copy stays where it is.
    def test_copy_already_there(self):
        self.send(self.context(job=job(self.source)))
        ctx = self.upgrade_send(self.context(job=job(self.source)))
        copies = [actor for actor in self.editor.actors if isinstance(actor, base.Actor)]
        self.assertEqual(len(copies), 1)
        self.assertEqual(len([a for a in self.editor.actors if isinstance(a, OldActor)]), 2)
        self.assertIn("kept", [actor["action"] for actor in ctx.result.actors])

    # A send that places no actors finds nothing and changes nothing in the level.
    def test_no_actors_no_upgrade(self):
        made = job(self.source)
        made["level"]["place_actors"] = False
        before = list(self.editor.actors)
        self.upgrade_send(self.context(job=made))
        self.assertEqual(self.editor.actors, before)

    # Copies of every Blueprint of the building are never taken for an older send's actors, even when an earlier
    # version gave them the level tag: the outside only, inside and packed versions are kept like the building's own.
    def test_keeps_copies_of_every_building_blueprint(self):
        kept = []
        for name in ("BP_Square_Exterior", "BP_Square_Interior", "BPP_Square"):
            made = base.Blueprint(name)
            self.editor.assets[CONTENT + "/" + name] = made
            copy_of = base.Actor(base.ActorClass(made))
            copy_of.tags = ["Plynth", "Plynth:Square", "Plynth.Building"]
            kept.append(copy_of)
        self.editor.actors += kept
        ctx = self.upgrade_send(self.context(job=job(self.source)))
        for actor in kept:
            self.assertIn(actor, self.editor.actors)
        self.assertFalse(any(actor in kept for actor in upgrade.old_actors(ctx, None)))

    # The old building actor is the one labelled as the building that hangs from nothing.
    def test_building_actor(self):
        ctx = self.context(job=job(self.source))
        actors = upgrade.old_actors(ctx, None)
        self.assertEqual(upgrade.building_actor(ctx, actors).label, "Square")
        self.assertIsNone(upgrade.building_actor(ctx, [actor for actor in actors if actor.label != "Square"
                                                       and actor.parent is None and "Plynth:Square" not in actor.tags]))


class RegistryLoadingTests(unittest.TestCase):
    # An empty answer while the asset registry is still finding the project's files counts as an unknown user; once it
    # is done an empty answer means no user, and a registry that cannot say counts as still loading.
    def test_empty_answer_while_loading(self):
        library = mock.Mock()
        library.find_package_referencers_for_asset.return_value = []
        registry = mock.Mock()
        helpers = mock.Mock()
        helpers.get_asset_registry.return_value = registry
        with mock.patch.object(unreal, "EditorAssetLibrary", library, create=True), \
                mock.patch.object(unreal, "AssetRegistryHelpers", helpers, create=True):
            registry.is_loading_assets.return_value = True
            self.assertEqual(usage.referencers("/Game/A"), ["?"])
            self.assertEqual(usage.referencers_in_memory("/Game/A"), ["?"])
            registry.is_loading_assets.return_value = False
            self.assertEqual(usage.referencers("/Game/A"), [])
            library.find_package_referencers_for_asset.return_value = ["/Game/Maps/Town"]
            registry.is_loading_assets.return_value = True
            self.assertEqual(usage.referencers("/Game/A"), ["/Game/Maps/Town"])
            registry.is_loading_assets.side_effect = RuntimeError("no registry")
            library.find_package_referencers_for_asset.return_value = []
            self.assertEqual(usage.referencers("/Game/A"), ["?"])


class UsageTests(unittest.TestCase):
    # Users outside the building's folder: other levels, their World Partition actor files and other assets count;
    # the open level and the building's own assets do not.
    def test_users_outside(self):
        found = ["/Game/Maps/Town", "/Game/__ExternalActors__/Maps/Big/A/BC/0123", OPEN_LEVEL,
                 "/Game/__ExternalActors__/Maps/Street/1/23/4567", CONTENT + "/BP_Square", "/Game/Mine/BP_Mine"]
        with mock.patch.object(usage, "referencers", lambda path: found), \
                mock.patch.object(usage, "open_level", lambda: OPEN_LEVEL), \
                mock.patch.object(usage, "is_level", lambda package: package in ("/Game/Maps/Town", OPEN_LEVEL)):
            levels, others = usage.users_outside(CONTENT + "/Meshes/SM_Square", [CONTENT])
        self.assertEqual(levels, ["/Game/Maps/Big", "/Game/Maps/Town"])
        self.assertEqual(others, ["/Game/Mine/BP_Mine"])
        self.assertEqual(usage.short_level("/Game/Maps/Town"), "Town")

    # An asset whose users cannot be read is never treated as unused.
    def test_unknown_users_keep_asset(self):
        with mock.patch.object(usage, "open_level", lambda: OPEN_LEVEL), \
                mock.patch.object(unreal, "EditorAssetLibrary", None, create=True), \
                mock.patch.object(unreal, "AssetRegistryHelpers", None, create=True):
            self.assertEqual(usage.users_outside(CONTENT + "/Meshes/SM_Square", [CONTENT]), ([], ["?"]))

    # The cleanup keeps an old asset another level still uses and lists that level in the result.
    def test_cleanup_keeps_used(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        ctx = Context(job(folder.name), Result("link-0a0b0c0d"))
        old_mesh = CONTENT + "/Meshes/SM_Square_f1"
        hinged = CONTENT + "/Blueprints/BP_Square_HingedPiece"
        unused = CONTENT + "/Kit/SM_Kit_Wall_50x300x20_3f9a07"
        assets = {path: Asset(path) for path in (old_mesh, hinged, unused)}
        users = {old_mesh: (["/Game/Maps/Town"], []), hinged: (["/Game/Maps/Town"], []), unused: ([], [])}
        deleted = []
        with mock.patch.object(ue, "list_folder", lambda path, recursive=True: sorted(assets)), \
                mock.patch.object(ue, "load", lambda path: assets.get(path)), \
                mock.patch.object(ue, "get_tag", lambda asset, tag: asset.tags.get(tag, "")), \
                mock.patch.object(ue, "kind_of", lambda asset: asset.kind), \
                mock.patch.object(ue, "delete", lambda path: deleted.append(path) or True), \
                mock.patch.object(ue, "delete_folder_if_empty", lambda path: None), \
                mock.patch.object(usage, "users_outside", lambda path, folders: users[path]):
            cleanup.run(ctx)
        self.assertEqual(deleted, [unused])
        self.assertEqual(ctx.result.to_json()["old_actors_elsewhere"], ["/Game/Maps/Town"])
        self.assertTrue(any("Town" in note for note in ctx.result.notes))


class RemoveTests(unittest.TestCase):
    # A fake editor with the building's Blueprint placing a kit piece, its meshes, materials and starter level, two
    # copies and old actors in the open level, a kit piece another building uses and the library.
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.source = folder.name.replace("\\", "/")
        self.project = tempfile.TemporaryDirectory()
        self.addCleanup(self.project.cleanup)
        self.blueprint = base.Blueprint("BP_Square")
        template = base.Template("InstancedStaticMeshComponent")
        template.props["static_mesh"] = Asset(KIT, building=None)
        self.blueprint.handles.append(base.Handle("Kit_Wall_0", template, self.blueprint.handles[0]))
        self.blueprint.tags = {ue.TAG_BUILDING: "Square"}
        self.blueprint.kind = "blueprint"
        self.assets = {CONTENT + "/BP_Square": self.blueprint}
        for path, kind in ((CONTENT + "/Blueprints/BP_Square_Door_o1_Leaf", "blueprint"),
                           (CONTENT + "/Meshes/Shell/SM_Square_Shell_f1", "static_mesh"),
                           (CONTENT + "/Materials/MI_brick", "material_instance"),
                           (CONTENT + "/Textures/T_brick_C", "texture")):
            self.assets[path] = Asset(path, kind=kind)
        self.assets[CONTENT + "/Levels/L_Square"] = Asset(CONTENT + "/Levels/L_Square", building=None, kind="file")
        self.assets[CONTENT + "/Meshes/SM_Users_Own"] = Asset(CONTENT + "/Meshes/SM_Users_Own", building=None)
        for path in (KIT, OTHER_KIT, LIBRARY):
            self.assets[path] = Asset(path, building=None)
        self.users = {OTHER_KIT: ["/Game/Plynth/Other/BP_Other"], KIT: [CONTENT + "/BP_Square"]}
        self.outside = {}
        self.needs = {CONTENT + "/BP_Square": [CONTENT + "/Meshes/Shell/SM_Square_Shell_f1", KIT],
                      CONTENT + "/Meshes/Shell/SM_Square_Shell_f1": [CONTENT + "/Materials/MI_brick"],
                      CONTENT + "/Materials/MI_brick": [CONTENT + "/Textures/T_brick_C"]}
        self.actor_class = base.ActorClass(self.blueprint)
        copy_one = base.Actor(self.actor_class)
        copy_one.label = "Square"
        copy_two = base.Actor(self.actor_class)
        copy_two.label = "Square2"
        self.level = [copy_one, copy_two, OldActor("Door_o1_Leaf", ["Plynth:Square:Openings"]),
                      OldActor("Sun", ["Plynth:Square:Starter"]), OldActor("UsersChair", [])]
        actors = mock.Mock()
        actors.get_all_level_actors.side_effect = lambda: list(self.level)
        actors.destroy_actor.side_effect = self.level.remove
        loader = mock.Mock()
        self.inside_class = None
        loader.load_blueprint_class.side_effect = lambda path: (
            self.actor_class if path == CONTENT + "/BP_Square" else
            self.inside_class if path == CONTENT + "/BP_Square_Interior" else None)
        subsystem = mock.Mock()
        subsystem.k2_gather_subobject_data_for_blueprint.side_effect = lambda made: list(made.handles)
        data_folder = self.project.name.replace("\\", "/") + "/Plynth/Square/Data"
        os.makedirs(data_folder)
        with open(data_folder + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            handle.write("{}")
        self.data_folder = data_folder
        patches = [
            mock.patch.object(unreal, "get_engine_subsystem", lambda cls: subsystem, create=True),
            mock.patch.object(unreal, "SubobjectDataBlueprintFunctionLibrary", base.Library, create=True),
            mock.patch.object(unreal, "EditorAssetLibrary", loader, create=True),
            mock.patch.object(ue, "actors", lambda: actors),
            mock.patch.object(ue, "exists", lambda path: path in self.assets),
            mock.patch.object(ue, "load", lambda path: self.assets.get(path)),
            mock.patch.object(ue, "delete", lambda path: self.assets.pop(path, None) is not None),
            mock.patch.object(ue, "list_folder", lambda path, recursive=True: sorted(
                p for p in self.assets if p.startswith(path + "/"))),
            mock.patch.object(ue, "get_tag", lambda asset, tag: asset.tags.get(tag, "")),
            mock.patch.object(ue, "kind_of", lambda asset: asset.kind),
            mock.patch.object(ue, "delete_folder_if_empty", lambda path: None),
            mock.patch.object(ue, "project_folder_on_disk", lambda: self.project.name.replace("\\", "/")),
            mock.patch.object(usage, "open_level", lambda: OPEN_LEVEL),
            mock.patch.object(usage, "users_outside", lambda path, folders: self.outside.get(path, ([], []))),
            mock.patch.object(usage, "referencers", lambda path: list(self.users.get(path, []))),
            mock.patch.object(remove, "dependencies", lambda path: list(self.needs.get(path, []))),
        ]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def run_remove(self, folder):
        ctx = Context(job(self.source, "remove", folder), Result("link-0a0b0c0d"))
        remove.run(ctx)
        return ctx

    # Without the folder only the actors go: both copies and the old door, never the starter level's or the user's.
    def test_actors_only(self):
        ctx = self.run_remove(False)
        self.assertEqual([actor.get_actor_label() for actor in self.level], ["Sun", "UsersChair"])
        self.assertEqual(len([a for a in ctx.result.actors if a["action"] == "removed"]), 3)
        self.assertIn(CONTENT + "/BP_Square", self.assets)
        self.assertTrue(ctx.result.to_json()["removed"])
        self.assertTrue(os.path.isdir(self.data_folder))

    # A remove takes the interior copies out of the level with the building's, and with the folder their Blueprint goes too.
    def test_interior_copies_removed(self):
        inside = base.Blueprint("BP_Square_Interior")
        inside.tags = {ue.TAG_BUILDING: "Square"}
        inside.kind = "blueprint"
        self.assets[CONTENT + "/BP_Square_Interior"] = inside
        self.inside_class = base.ActorClass(inside)
        copy = base.Actor(self.inside_class)
        copy.label = "Square_Interior"
        self.level.append(copy)
        ctx = self.run_remove(True)
        self.assertEqual([actor.get_actor_label() for actor in self.level], ["Sun", "UsersChair"])
        actions = dict((entry["path"], entry["action"]) for entry in ctx.result.assets)
        self.assertEqual(actions[CONTENT + "/BP_Square_Interior"], "removed")
        self.assertIn({"label": "Square_Interior", "asset": CONTENT + "/BP_Square_Interior", "action": "removed"},
                      ctx.result.actors)

    # With the folder the building's own assets and its starter level go, then its kit piece nothing uses any more;
    # the user's asset, the kit piece of another building and the library stay.
    def test_with_folder(self):
        ctx = self.run_remove(True)
        left = sorted(path for path in self.assets if path.startswith(CONTENT))
        self.assertEqual(left, [CONTENT + "/Meshes/SM_Users_Own"])
        self.assertNotIn(KIT, self.assets)
        self.assertIn(OTHER_KIT, self.assets)
        self.assertIn(LIBRARY, self.assets)
        actions = dict((entry["path"], entry["action"]) for entry in ctx.result.assets)
        self.assertEqual(actions[CONTENT + "/BP_Square"], "removed")
        self.assertEqual(actions[KIT], "removed")
        self.assertNotIn("used_elsewhere", ctx.result.to_json())

    # The material instances and textures buildings share are never deleted with a building, like the library.
    def test_shared_materials_stay(self):
        shared = ("/Game/Plynth/Shared/Materials/MI_brick_0a1b2c3d", "/Game/Plynth/Shared/Textures/T_brick_C_4e5f6a7b")
        for path in shared:
            self.assets[path] = Asset(path, building=None)
        self.needs[CONTENT + "/Meshes/Shell/SM_Square_Shell_f1"] = [shared[0]]
        self.needs[shared[0]] = [shared[1]]
        ctx = self.run_remove(True)
        for path in shared:
            self.assertIn(path, self.assets)
        self.assertFalse([entry for entry in ctx.result.assets if entry["path"] in shared])

    # A Blueprint another level still uses is kept with everything it needs and that level is named; the rest goes,
    # and the kit piece it places stays.
    def test_blueprint_used_elsewhere(self):
        self.outside[CONTENT + "/BP_Square"] = (["/Game/Maps/Town"], [])
        ctx = self.run_remove(True)
        for path in (CONTENT + "/BP_Square", CONTENT + "/Meshes/Shell/SM_Square_Shell_f1", CONTENT + "/Materials/MI_brick",
                     CONTENT + "/Textures/T_brick_C", KIT):
            self.assertIn(path, self.assets)
        self.assertNotIn(CONTENT + "/Blueprints/BP_Square_Door_o1_Leaf", self.assets)
        self.assertEqual(ctx.result.to_json()["used_elsewhere"], ["/Game/Maps/Town"])
        self.assertTrue(any("Town" in note for note in ctx.result.notes))
        self.assertTrue(os.path.isdir(self.data_folder))

    # A kit piece only the inside, outside only or packed Blueprint places goes with the folder too, once nothing else
    # uses it.
    def test_kit_pieces_of_every_blueprint_in_the_folder(self):
        pieces = {}
        for name in ("BP_Square_Interior", "BP_Square_Exterior", "BPP_Square"):
            made = base.Blueprint(name)
            made.tags = {ue.TAG_BUILDING: "Square"}
            made.kind = "blueprint"
            piece = "/Game/Plynth/Kit/Wall/SM_Kit_Wall_%s_0a0b0c0d0e0f" % name
            template = base.Template("InstancedStaticMeshComponent")
            template.props["static_mesh"] = Asset(piece, building=None)
            made.handles.append(base.Handle("Kit", template, made.handles[0]))
            self.assets[CONTENT + "/" + name] = made
            self.assets[piece] = Asset(piece, building=None)
            self.users[piece] = [CONTENT + "/" + name]
            pieces[name] = piece
        ctx = Context(job(self.source, "remove", True), Result("link-0a0b0c0d"))
        self.assertEqual(remove.kit_pieces_of(ctx), sorted([KIT] + list(pieces.values())))
        self.run_remove(True)
        for piece in pieces.values():
            self.assertNotIn(piece, self.assets)

    # The kit piece is deleted only when no other Blueprint places it.
    def test_shared_kit_piece_kept(self):
        self.users[KIT] = [CONTENT + "/BP_Square", "/Game/Plynth/Other/BP_Other"]
        self.run_remove(True)
        self.assertIn(KIT, self.assets)

    # The open level is never deleted, even when it is the building's starter level.
    def test_open_level_kept(self):
        with mock.patch.object(usage, "open_level", lambda: CONTENT + "/Levels/L_Square"):
            ctx = self.run_remove(True)
        self.assertIn(CONTENT + "/Levels/L_Square", self.assets)
        self.assertTrue(any("open level" in note for note in ctx.result.notes))

    # The data files beside Content go when the whole folder went.
    def test_data_files(self):
        del self.assets[CONTENT + "/Meshes/SM_Users_Own"]
        ctx = self.run_remove(True)
        self.assertFalse(os.path.isdir(self.data_folder))
        self.assertIn("removed", [entry["action"] for entry in ctx.result.assets if entry["kind"] == "file"])


class JobAndSaveTests(unittest.TestCase):
    # A remove job is valid without the export's files and folder, and its remove object is checked.
    def test_remove_job(self):
        made = job("C:/Nowhere/at/all", "remove", True)
        made["pack_materials"] = True
        jobfile.validate(made)
        broken = copy.deepcopy(made)
        broken["remove"] = {"folder": "yes"}
        with self.assertRaises(Exception) as caught:
            jobfile.validate(broken)
        self.assertIn("remove.folder", caught.exception.message)
        broken["remove"] = {"folder": True, "more": 1}
        with self.assertRaises(Exception):
            jobfile.validate(broken)
        sending = job("C:/Nowhere/at/all")
        with self.assertRaises(Exception):
            jobfile.validate(sending)

    # The save step writes the building's folder and the shared library, kit, classes and shared materials folders
    # that are there.
    def test_saved_folders(self):
        ctx = mock.Mock()
        ctx.content_path, ctx.library_path, ctx.kit_folder = CONTENT, "/Game/Plynth/Library", "/Game/Plynth/Kit"
        tool = mock.Mock()
        tool.does_directory_exist.side_effect = lambda path: path != "/Game/Plynth/Classes"
        saved = []
        with mock.patch.object(ue, "assets", lambda: tool), mock.patch.object(ue, "save_folder", saved.append):
            save.run(ctx)
        self.assertEqual(saved, [CONTENT, "/Game/Plynth/Library", "/Game/Plynth/Kit", "/Game/Plynth/Shared"])

    # The result names the levels that still hold older actors, what still uses a removed building, and the remove.
    def test_result_fields(self):
        result = Result("link-0a0b0c0d")
        self.assertNotIn("old_actors_elsewhere", result.to_json())
        result.old_actors_in("/Game/Maps/B")
        result.old_actors_in("/Game/Maps/A")
        result.old_actors_in("/Game/Maps/A")
        result.used_in("/Game/Maps/C")
        result.removed = True
        answer = result.to_json()
        self.assertEqual(answer["old_actors_elsewhere"], ["/Game/Maps/A", "/Game/Maps/B"])
        self.assertEqual(answer["used_elsewhere"], ["/Game/Maps/C"])
        self.assertTrue(answer["removed"])


if __name__ == "__main__":
    unittest.main()
