import json
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Material, MaterialInstanceConstant, Obj, StaticMesh, Store, Texture  # noqa: E402
from fake_engine import context, document, engine, material, temp_folder, write_json  # noqa: E402
from plynth_unreal import assembly, facts, kept, library_manifest, link, link_bundle, mesh_settings  # noqa: E402
from plynth_unreal import result, slot_audit, ue  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import instances, library_instances, library_meshes, library_textures  # noqa: E402
from plynth_unreal.steps import looks as looks_step  # noqa: E402
from plynth_unreal.steps import meshes, ownership, slots  # noqa: E402

UNREAL = fake_engine.UNREAL
HOUSE = "/Game/Plynth/House"
MESH = HOUSE + "/Meshes/SM_House"
WALL = HOUSE + "/Materials/MI_Wall"
MASTER = "/Game/Plynth/Library/Master/M_Plynth"
TEXTURES = "/Game/Plynth/Library/Textures"
CHAIR = "/Game/Plynth/Library/Assets/Chair/SM_Chair"
SEAT = "/Game/Plynth/Library/Assets/Chair/MI_Seat"


# A static mesh with the settings the steps look at.
def mesh_of(path, names, nanite=True):
    made = StaticMesh(path, names)
    made.props["body_setup"] = Obj(collision_trace_flag=UNREAL.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
    made.props["nanite_settings"] = Obj(enabled=nanite, fallback_relative_error=0.0, keep_percent_triangles=1.0)
    made.get_bounds = lambda: Bounds()
    return made


class Bounds:
    # The bounds of a mesh two metres wide.
    sphere_radius = 100.0
    box_extent = type("Extent", (), {"x": 100.0, "y": 50.0, "z": 25.0})()

    # Returns the extent as the engine's property does.
    def get_editor_property(self, name):
        return getattr(self, name)


class Project:
    # A pretend project with package files on disk: it counts loads, and a tag or setting written marks an asset unsaved.
    def __init__(self, folder):
        self.folder = folder
        self.store = Store()
        self.dirty = set()
        self.memory = set()
        self.loads = []
        self.clock = 1000000000

    # Returns the package file of an asset.
    def file(self, path):
        return self.folder + "/Content" + path[len("/Game"):] + ".uasset"

    # Writes the file of an asset, a little later than the last one written, and clears its unsaved mark.
    def save(self, path):
        name = self.file(path)
        os.makedirs(os.path.dirname(name), exist_ok=True)
        with open(name, "w", encoding="utf-8") as handle:
            handle.write(path)
        self.clock += 1
        os.utime(name, (self.clock, self.clock))
        self.dirty.discard(path)

    # Adds a saved asset.
    def add(self, asset):
        self.store.add(asset)
        self.save(asset.path)
        return asset

    # Saves everything unsaved and forgets what is in memory, as closing the editor does.
    def restart(self):
        for path in list(self.dirty):
            self.save(path)
        self.memory.clear()
        self.loads = []

    # Loads an asset and counts it.
    def load(self, path):
        if path in self.store.assets:
            self.loads.append(path)
            self.memory.add(path)
        return self.store.assets.get(path)

    # Returns an asset only when it is loaded.
    def loaded(self, path):
        return self.store.assets.get(path) if path in self.memory else None

    # Writes a tag, which marks the asset unsaved.
    def set_tag(self, asset, tag, value):
        asset.tags[tag] = value
        self.dirty.add(asset.path)
        self.memory.add(asset.path)

    # Takes an asset and its file away.
    def remove(self, path):
        del self.store.assets[path]
        self.memory.discard(path)
        os.remove(self.file(path))


class Plugin:
    # Stands in for the plugin: answers each mesh it is asked for as unchanged, and keeps the ids and the bundle it got.
    def __init__(self, project):
        self.project = project
        self.calls = []
        self.saves = True

    def get_protocol_version(self):
        return 1

    def run_bundle(self, path, ids, textures):
        with open(path, encoding="utf-8") as handle:
            self.calls.append((os.path.basename(path), list(ids), [mesh["id"] for mesh in json.load(handle)["meshes"]]))
        out = path[:-len("_link.json")] + "_link_result.json"
        with open(out, "w", encoding="utf-8") as handle:
            json.dump({"format": "plynth-link-result", "meshes": [{"id": item, "state": "cached"} for item in ids]}, handle)
        return True, out

    def wait_for_memory(self, size):
        return True

    def finish_texture_batch(self, paths):
        for path in paths:
            if self.saves:
                self.project.save(path)
            self.project.dirty.discard(path)
            self.project.memory.discard(path)
        return "done"

    def save_and_free(self, paths):
        for path in paths:
            self.project.save(path)
            self.project.memory.discard(path)
        return True


class FactsCase(unittest.TestCase):
    def setUp(self):
        manager = temp_folder()
        self.folder = manager.__enter__()
        self.addCleanup(manager.__exit__, None, None, None)
        self.project = Project(self.folder)
        patched = engine(self.project.store)
        patched.__enter__()
        self.addCleanup(patched.__exit__, None, None, None)
        self.plugin = Plugin(self.project)
        for target, name, value in (
                (ue, "load", self.project.load), (ue, "loaded", self.project.loaded),
                (ue, "set_tag", self.project.set_tag), (ue, "dirty_packages", lambda: set(self.project.dirty)),
                (ue, "dirty_maps", lambda: set()), (ue, "content_folder_on_disk", lambda: self.folder + "/Content"),
                (ue, "project_folder_on_disk", lambda: self.folder), (ue, "engine_version", lambda: "5.9.0"),
                (ue, "collision_count", lambda mesh: 1),
                (mesh_settings, "nanite_settings", lambda mesh: mesh.props.get("nanite_settings"))):
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        UNREAL.PlynthLinkLibrary = self.plugin
        self.addCleanup(lambda: UNREAL.__dict__.pop("PlynthLinkLibrary", None))
        self.addCleanup(facts.end)
        module = self.folder + "/Plugins/PlynthLink/Binaries/Win64/UnrealEditor-PlynthLink.dll"
        os.makedirs(os.path.dirname(module))
        self.module = module
        with open(module, "w", encoding="utf-8") as handle:
            handle.write("one")

    # Opens the facts as the start of a send does and forgets the loads so far.
    def begin(self, **job):
        self.project.loads = []
        return facts.begin(job)

    # Ends a send over some assets and closes the editor.
    def close(self, paths=(), forget=()):
        for path in list(self.project.dirty):
            self.project.save(path)
        facts.book().finish(paths, forget)
        facts.end()
        self.project.restart()


class BookTests(FactsCase):
    def setUp(self):
        super().setUp()
        self.master = self.project.add(Material(MASTER))
        self.wall = MaterialInstanceConstant(WALL)
        self.wall.props["parent"] = self.master
        self.project.add(self.wall)
        self.mesh = mesh_of(MESH, ["Wall_w1"])
        self.mesh.set_material(0, self.wall)
        self.mesh.tags[ue.TAG_SOURCE] = "abc"
        self.project.add(self.mesh)
        self.begin()
        facts.book().tag(MESH, ue.TAG_SOURCE)
        facts.book().get(WALL, "edited")
        self.close()

    # Says which assets a new send loads to answer what the steps ask.
    def loads(self, **job):
        book = self.begin(**job)
        self.assertEqual(book.tag(MESH, ue.TAG_SOURCE), self.mesh.tags[ue.TAG_SOURCE])
        self.assertEqual(book.get(MESH, "slots")[0][1], ["Wall_w1"])
        book.get(WALL, "edited")
        return sorted(set(self.project.loads))

    def test_nothing_is_loaded_when_nothing_changed(self):
        self.assertEqual(self.loads(), [])
        self.assertEqual(facts.book().get(MESH, "side_m"), 2.0)
        self.assertEqual(facts.book().get(MESH, "radius_cm"), 100.0)
        self.assertEqual(facts.book().get(MESH, "slots"), [["Wall_w1", ["Wall_w1"], WALL]])
        self.assertEqual(self.project.loads, [])

    def test_an_asset_saved_again_is_looked_at_again(self):
        self.mesh.tags[ue.TAG_SOURCE] = "def"
        self.project.save(MESH)
        self.assertEqual(self.loads(), [MESH])

    def test_an_asset_with_unsaved_changes_is_looked_at_again(self):
        self.project.dirty.add(MESH)
        self.assertEqual(self.loads(), [MESH])

    def test_a_deleted_asset_is_missing(self):
        self.project.remove(MESH)
        book = self.begin()
        self.assertIsNone(book.tag(MESH, ue.TAG_SOURCE))
        self.assertFalse(book.knows(MESH, "kind"))

    # A moved asset leaves a file at its old path that leads to the new one. What it leads to is not kept for the old path.
    def test_a_moved_asset_is_looked_at_again_every_time(self):
        self.project.remove(MESH)
        moved = self.project.add(mesh_of("/Game/Mine/SM_House", ["Wall_w1"]))
        self.project.store.assets[MESH] = moved
        self.project.save(MESH)
        for _ in range(2):
            self.begin()
            facts.book().tag(MESH, ue.TAG_SOURCE)
            self.assertEqual(self.project.loads, [MESH])
            self.close()

    def test_a_mesh_whose_material_is_gone_is_looked_at_again(self):
        self.project.remove(WALL)
        self.begin()
        facts.book().get(MESH, "slots")
        self.assertEqual(self.project.loads, [MESH])

    def test_an_instance_is_looked_at_again_when_its_parent_changed(self):
        self.project.save(MASTER)
        self.assertEqual(self.loads(), [WALL])
        self.close()
        self.project.dirty.add(MASTER)
        self.assertEqual(self.loads(), [WALL])

    def test_a_job_that_turns_reuse_off_looks_at_everything(self):
        self.assertEqual(self.loads(reuse=False), [WALL, MESH])

    def test_other_scripts_or_another_engine_look_at_everything(self):
        with mock.patch.object(facts, "reader_stamp", lambda: "other"):
            self.assertEqual(self.loads(), [WALL, MESH])
        facts.end()
        with mock.patch.object(ue, "engine_version", lambda: "5.9.1"):
            self.assertEqual(self.loads(), [WALL, MESH])

    def test_a_damaged_file_is_ignored(self):
        name = self.folder + "/" + facts.FILE_NAME
        with open(name, encoding="utf-8") as handle:
            good = json.load(handle)
        for text in ("", "{", "[]", json.dumps(dict(good, version=0)), json.dumps(dict(good, assets=[])),
                     json.dumps(dict(good, assets={MESH: {"state": 1}, WALL: None}))):
            with open(name, "w", encoding="utf-8") as handle:
                handle.write(text)
            self.assertEqual(self.loads(), [WALL, MESH], text)
            facts.end()
            self.project.restart()

    def test_an_asset_a_step_changes_is_read_from_the_asset(self):
        book = self.begin()
        book.change(MESH)
        self.mesh.tags[ue.TAG_SOURCE] = "new"
        self.assertEqual(book.tag(MESH, ue.TAG_SOURCE), "new")

    def test_an_asset_that_could_not_be_saved_is_not_kept(self):
        book = self.begin()
        self.project.load(MESH)
        self.project.set_tag(self.mesh, ue.TAG_SOURCE, "new")
        book.change(MESH)
        held = book.before_save([MESH])
        self.assertIn(MESH, held)
        self.project.dirty.discard(MESH)  # freed with its changes lost: the file is still the old one
        self.mesh.tags[ue.TAG_SOURCE] = "abc"
        book.saved(held)
        self.assertEqual(book.tag(MESH, ue.TAG_SOURCE), "abc")

    def test_a_note_holds_only_for_the_same_file(self):
        self.begin()
        facts.book().note(MESH, "made_from", "one")
        self.close()
        self.begin()
        self.assertTrue(facts.book().holds(MESH, "made_from", "one"))
        self.assertFalse(facts.book().holds(MESH, "made_from", "two"))
        self.project.save(MESH)
        facts.book().refresh()
        self.assertFalse(facts.book().holds(MESH, "made_from", "one"))

    def test_a_broken_material_is_looked_at_in_the_next_send(self):
        self.begin()
        self.close(forget=["MI_Wall"])
        self.assertEqual(self.loads(), [WALL])

    def test_the_hash_of_a_sent_file_is_kept_until_the_file_changes(self):
        with temp_folder() as folder:
            name, kept = folder + "/wall.png", folder + "/asset-facts.json"
            with open(name, "wb") as handle:
                handle.write(b"wall")
            made = []
            read = lambda path: made.append(path) or "hash%d" % len(made)
            with mock.patch.object(ue, "dirty_packages", lambda: set()), mock.patch.object(ue, "dirty_maps", lambda: set()):
                book = facts.FactBook(kept, "one")
                self.assertEqual([book.file_hash(name, read), book.file_hash(name, read)], ["hash1", "hash1"])
                book.write()
                self.assertEqual(facts.FactBook(kept, "one").file_hash(name, read), "hash1")
                self.assertEqual(facts.FactBook(kept, "two").file_hash(name, read), "hash2")
                with open(name, "wb") as handle:
                    handle.write(b"another wall")
                self.assertEqual(facts.FactBook(kept, "one").file_hash(name, read), "hash3")

    def test_without_a_send_nothing_is_kept(self):
        facts.end()
        self.project.loads = []
        facts.book().tag(MESH, ue.TAG_SOURCE)
        facts.book().tag(MESH, ue.TAG_SOURCE)
        self.assertEqual(self.project.loads, [MESH, MESH])


class KeptTests(FactsCase):
    def test_an_instance_is_loaded_when_it_is_asked_for(self):
        wall = self.project.add(MaterialInstanceConstant(WALL))
        found = kept.Assets(Wall=kept.Kept(WALL))
        self.assertEqual(kept.path_of(found, "Wall"), WALL)
        self.assertEqual(kept.path_of(found, "Other"), "")
        self.assertIn("Wall", found)
        self.assertEqual(self.project.loads, [])
        self.assertIs(found.get("Wall"), wall)
        self.assertIs(found["Wall"], wall)
        self.assertEqual(found.items(), [("Wall", wall)])
        self.assertEqual(self.project.loads, [WALL])
        self.assertIsNone(found.get("Other"))


class StepTests(FactsCase):
    def setUp(self):
        super().setUp()
        self.master = self.project.add(Material(MASTER))
        self.source = self.folder + "/Export"
        os.makedirs(self.source)
        self.doc = document([material("Wall")], [("Wall_w1", "Wall")])
        mesh = mesh_of(MESH, ["Wall_w1"])
        mesh.tags.update({ue.TAG_BUILDING: "House", ue.TAG_PROJECT: "C:/Plynth/House", ue.TAG_SOURCE: "a" * 40})
        self.mesh = self.project.add(mesh)
        chair = mesh_of(CHAIR, ["Seat"])
        chair.tags.update({ue.TAG_SOURCE: "c" * 40, library_manifest.TAG_LIBRARY: "asset:chair"})
        self.chair = self.project.add(chair)
        self.item = {"id": "chair", "variant": "", "key": "k", "plugin_built": True,
                     "meshes": [{"name": "SM_Chair", "translucent": False}]}
        self.bundle = {"format": "plynth-link-bundle", "version": 1, "to_unreal": {"scale": 100},
                       "settings": {"nanite": True}, "textures": [],
                       "meshes": [self.entry("m1", "SM_House", "Meshes", "a"),
                                  self.entry("l1", "SM_Chair", "Assets/Chair", "c",
                                             library={"asset": "chair", "variant": "", "key": "k"}),
                                  self.entry("x1", "SM_Other", "Meshes", "d"), self.entry("x2", "SM_More", "Meshes", "e")]}

    # Returns a mesh entry of the bundle.
    def entry(self, name, asset, folder, letter, **more):
        return dict({"id": name, "asset": asset, "folder": folder, "hash": letter * 40, "slots": [], "changed": True},
                    **more)

    # Runs the steps that look at every asset and returns the context. The assets they loaded are in project.loads.
    def send(self, **job):
        write_json(self.source, "House_link.json", self.bundle)
        write_json(self.source, "House_assembly.json", {"format": assembly.ASSEMBLY_FORMAT, "version": 1, "meshes": [],
                                                        "components": []})
        ctx = context(self.source, self.doc, assembly_file="House_assembly.json", library={"manifest_file": "L.json"},
                      **job)
        ctx.parents["master"] = self.master
        ctx.texture_folder = ctx.library_textures_folder
        ctx.library = {"assets": [self.item], "materials": []}
        ctx.library_docs = [{"item": self.item, "texture_assets": {},
                             "doc": document([material("Seat", asset="chair")], [("Seat", "Seat")])}]
        self.plugin.calls = []
        self.begin(**job)
        ownership.run(ctx)
        for step in (self.take_meshes, library_meshes.run, instances.run, library_instances.run, slots.run):
            facts.book().refresh()
            step(ctx)
        facts.book().refresh()
        ctx.slot_problems = slot_audit.problems(ctx)
        self.item_spec = {"name": "Walls", "kind": "mesh", "group": "shell", "values": {"mesh": MESH}}
        ctx.glow = (assembly.largest_side(self.item_spec), assembly.glass_reach_m(self.item_spec),
                    assembly.is_emissive(ctx, self.item_spec), looks_step.mesh_keys(ctx, self.item_spec),
                    looks_step.own_slot_keys(ctx, self.item_spec))
        return ctx

    # Brings in the house mesh as the meshes step does.
    def take_meshes(self, ctx):
        link_bundle.prepare(ctx, ["SM_House"])
        meshes.bring_in_bundled(ctx, ["SM_House"], set(), [0, 0])

    # Ends the send and closes the editor.
    def finish(self, ctx):
        self.close(ctx.expected | set(ctx.result.asset_places))

    # Sends twice, so the next send knows everything.
    def settle(self):
        for _ in range(2):
            self.finish(self.send())

    def test_an_unchanged_send_loads_nothing_and_asks_the_plugin_nothing(self):
        first = self.send()
        self.finish(first)
        self.finish(self.send())
        again = self.send()
        self.assertEqual(self.project.loads, [])
        self.assertEqual(self.plugin.calls, [])
        self.assertEqual(self.project.dirty, set())
        self.assertEqual(again.glow, first.glow)
        self.assertEqual(again.glow, (2.0, 1.0, False, ["Wall"], ["Wall"]))
        self.assertEqual(again.slot_problems, [])
        self.assertEqual(set(entry["action"] for entry in again.result.assets), {"unchanged"})
        self.assertEqual(sorted((entry["path"], entry["kind"]) for entry in again.result.assets),
                         sorted((entry["path"], entry["kind"]) for entry in first.result.assets))
        self.assertEqual(again.expected, first.expected)
        self.assertEqual(again.nanite_wanted, first.nanite_wanted)
        self.assertEqual(again.library_nanite, first.library_nanite)

    def test_the_second_send_already_knows_everything(self):
        self.finish(self.send())
        self.send()
        self.assertEqual(self.project.loads, [])
        self.assertEqual(self.plugin.calls, [])

    def test_only_the_changed_mesh_goes_to_the_plugin_in_a_bundle_of_its_own(self):
        self.settle()
        self.bundle["meshes"][0]["hash"] = "b" * 40
        self.send()
        self.assertEqual(self.plugin.calls, [("House_changed_link.json", ["m1"], ["m1"])])
        self.assertEqual([name for name in os.listdir(self.source) if "changed" in name], [])
        self.assertNotIn(CHAIR, self.project.loads)

    def test_a_changed_setting_or_plugin_asks_about_every_mesh(self):
        self.settle()
        self.bundle["settings"]["nanite"] = False
        self.finish(self.send())
        self.assertEqual([call[1] for call in self.plugin.calls], [["m1"], ["l1"]])
        with open(self.module, "w", encoding="utf-8") as handle:
            handle.write("another")
        self.finish(self.send())
        self.assertEqual([call[1] for call in self.plugin.calls], [["m1"], ["l1"]])
        os.remove(self.module)
        for _ in range(2):
            self.finish(self.send())
            self.assertEqual([call[1] for call in self.plugin.calls], [["m1"], ["l1"]])

    def test_the_word_changed_of_an_export_is_not_a_change_of_the_mesh(self):
        self.settle()
        self.bundle["meshes"][0]["changed"] = False
        self.send()
        self.assertEqual(self.plugin.calls, [])

    # Textures of the bundle still go to the plugin, with one mesh, since no mesh at all means every mesh to it.
    def test_textures_are_asked_for_with_one_known_mesh(self):
        self.settle()
        self.bundle["textures"] = [{"hash": "f" * 16, "file": "Textures/A.png"}]
        write_json(self.source, "House_link.json", self.bundle)
        self.plugin.calls = []
        self.begin()
        ctx = context(self.source, self.doc, assembly_file="House_assembly.json")
        link_bundle.prepare(ctx, ["SM_House"])
        self.assertEqual(self.plugin.calls, [("House_changed_link.json", ["m1"], ["m1"])])
        self.assertEqual(link_bundle.mesh_state(ctx, "SM_House"), "cached")
        link_bundle.prepare(ctx, ["SM_House"])
        self.assertEqual(len(self.plugin.calls), 1)

    def test_a_mesh_the_user_saved_or_deleted_goes_to_the_plugin(self):
        self.settle()
        self.project.save(MESH)
        ctx = self.send()
        self.assertEqual([call[1] for call in self.plugin.calls], [["m1"]])
        self.assertIn(MESH, self.project.loads)
        self.finish(ctx)
        os.remove(self.project.file(CHAIR))
        self.send()
        self.assertEqual([call[1] for call in self.plugin.calls], [["l1"]])

    def test_a_material_the_user_put_on_a_slot_is_kept(self):
        self.settle()
        mine = self.project.add(Material("/Game/Mine/M_Mine"))
        self.mesh.set_material(0, mine)
        self.project.save(MESH)
        for _ in range(3):
            ctx = self.send()
            self.assertEqual(ctx.result.user_slots, [{"mesh": MESH, "slot": "Wall_w1", "material": mine.path,
                                                      "state": "kept"}])
            self.assertIs(self.mesh.props["static_materials"][0].props["material_interface"], mine)
            self.finish(ctx)
        self.assertEqual(self.project.loads, [])

    def test_an_instance_the_user_edited_is_kept(self):
        self.settle()
        path = next(path for path in self.project.store.assets if path.startswith("/Game/Plynth/Shared/Materials/"))
        instance = self.project.store.assets[path]
        fake_engine.put_override(instance, "scalar_parameter_values", "RoughnessScale", 7.0)
        self.project.save(path)
        for _ in range(2):
            ctx = self.send()
            self.assertEqual(ctx.edited, [path])
            self.finish(ctx)

    def test_a_deleted_instance_is_made_again(self):
        self.settle()
        path = next(path for path in self.project.store.assets if path.startswith("/Game/Plynth/Shared/Materials/"))
        self.project.remove(path)
        self.mesh.set_material(0, None)
        ctx = self.send()
        self.assertEqual(ctx.result.asset_action(path), "created")
        shown = self.mesh.props["static_materials"][0].props["material_interface"]
        self.assertIs(shown, self.project.store.assets[path])

    def test_another_quality_target_changes_the_meshes(self):
        self.settle()
        ctx = self.send(nanite=False)
        self.assertFalse(self.mesh.props["nanite_settings"].props["enabled"])
        self.assertFalse(self.chair.props["nanite_settings"].props["enabled"])
        self.assertEqual(ctx.result.asset_action(MESH), "updated")

    def test_a_folder_of_another_project_is_refused_without_loading(self):
        self.settle()
        self.begin()
        ctx = context(self.source, project_folder="C:/Plynth/Other")
        with self.assertRaises(LinkError):
            ownership.run(ctx)
        self.assertEqual(self.project.loads, [])


class TextureTests(FactsCase):
    def setUp(self):
        super().setUp()
        self.path = TEXTURES + "/T_Oak"
        self.source = "texture:%s:base_color" % ("a" * 16)
        self.ctx = context(self.folder)

    # Imports the texture as a batch does.
    def bring_in(self):
        entry = {"import": True, "path": self.path, "kind": None, "action": "created", "file": "C:/lib/T_Oak.png",
                 "name": "T_Oak", "role": "base_color", "content": "a" * 16, "source": self.source, "bytes": 1}

        # Makes the texture in memory with its unsaved mark.
        def make(folder, files):
            made = self.project.store.add(Texture(self.path))
            self.project.memory.add(self.path)
            return [made]
        with mock.patch.object(library_textures.importing, "import_textures", make), \
                mock.patch.object(library_textures.texture_settings, "apply"):
            library_textures.finish(self.ctx, [entry])

    def test_textures_saved_in_a_batch_are_known_without_loading(self):
        self.begin()
        self.bring_in()
        self.assertEqual(library_textures.present_textures(self.ctx), {self.source: "T_Oak"})
        self.close()
        self.begin()
        self.assertEqual(library_textures.present_textures(self.ctx), {self.source: "T_Oak"})
        self.assertEqual(self.project.loads, [])

    def test_a_texture_that_was_not_saved_is_looked_at_again(self):
        old = Texture(self.path)
        old.tags[ue.TAG_SOURCE] = "texture:old:base_color"
        self.project.add(old)
        self.begin()
        self.plugin.saves = False
        self.bring_in()
        self.project.store.assets[self.path] = old  # the file still holds the old picture
        self.assertEqual(library_textures.present_textures(self.ctx), {"texture:old:base_color": "T_Oak"})
        self.assertEqual(self.project.loads, [self.path])


class SendTests(FactsCase):
    def test_a_failure_to_keep_the_facts_does_not_stop_the_send(self):
        ctx = context(self.folder)
        with mock.patch.object(facts.FactBook, "finish", side_effect=RuntimeError("no")):
            link.keep_facts(ctx)
        self.assertEqual([step["step"] for step in ctx.result.steps], ["keep_facts"])

    def test_an_editor_that_cannot_list_unsaved_assets_looks_at_everything(self):
        self.project.add(mesh_of(MESH, ["Wall_w1"]))
        with mock.patch.object(ue, "dirty_packages", side_effect=RuntimeError("no")):
            book = self.begin()
            book.get(MESH, "slots")
            book.get(MESH, "slots")
            self.assertEqual(self.project.loads, [MESH, MESH])
            book.finish([MESH])
        self.assertFalse(os.path.exists(self.folder + "/" + facts.FILE_NAME))

    def test_a_later_record_of_an_asset_or_slot_replaces_the_earlier_one(self):
        found = result.Result("job")
        found.asset(MESH, "static_mesh", "unchanged")
        found.asset(CHAIR, "static_mesh", "created")
        found.asset(MESH, "static_mesh", "updated")
        self.assertEqual([(entry["path"], entry["action"]) for entry in found.assets],
                         [(MESH, "updated"), (CHAIR, "created")])
        found.user_slot(MESH, "A", "M1", "gone")
        found.user_slot(MESH, "B", "M2", "kept")
        found.user_slot(MESH, "A", "M1", "kept")
        self.assertEqual([(entry["slot"], entry["state"]) for entry in found.user_slots], [("A", "kept"), ("B", "kept")])
        self.assertNotIn("asset_places", found.to_json())


if __name__ == "__main__":
    unittest.main()
