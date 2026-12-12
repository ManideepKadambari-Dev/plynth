import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Library, Material, Store, Texture, document, engine, material, temp_folder  # noqa: E402
from plynth_unreal import importing, instance_state, looks, shared_content, texture_settings, ue  # noqa: E402
from plynth_unreal.steps import instances, textures  # noqa: E402
from plynth_unreal.steps import looks as looks_step  # noqa: E402

MASTER = "/Game/Plynth/Library/Master"
SHARED = shared_content.MATERIALS_FOLDER
TEXTURES = shared_content.TEXTURES_FOLDER
PICTURES = {"Textures/RedBrick_BaseColor.png": b"red brick", "Textures/OakPlanks_BaseColor.png": b"oak planks",
            "Textures/Slate_BaseColor.png": b"slate", "Textures/ClayTiles_BaseColor.png": b"clay tiles"}


# Returns a material entry with a colour map, or a plain one.
def entry(key, klass="other", picture=None, **changes):
    if picture is not None:
        changes["textures"] = {"base_color": picture}
    return material(key, klass=klass, **changes)


# The materials of the three samples, as the exports of the villa, the house and the apartment name them.
def samples():
    brick = lambda: entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png")
    plaster = lambda: entry("Plaster", "plaster", values={"roughness": 0.9})
    oak = lambda: entry("OakPlanks", "wood", "Textures/OakPlanks_BaseColor.png")
    glass = lambda: entry("Neutral_Glass", "glass", blend="translucent", values={"opacity": 0.3}, two_sided=True)
    concrete = lambda: entry("Concrete", "concrete", values={"roughness": 0.8})
    return {
        "Modern_Villa": [brick(), plaster(), oak(), glass(), entry("Slate", "stone", "Textures/Slate_BaseColor.png"),
                         concrete()],
        "House": [brick(), plaster(), oak(), glass(), entry("ClayTiles", "ceramic", "Textures/ClayTiles_BaseColor.png")],
        "Apartment": [concrete(), plaster(), glass(), entry("Steel", "metal", values={"metallic": 1.0})],
    }


class SharedBuildingMaterialTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))
        self.imports = []
        patches = [mock.patch.object(importing, "import_texture", self.import_texture),
                   mock.patch.object(texture_settings, "apply", lambda *args: None),
                   mock.patch.object(texture_settings, "apply_decal", lambda *args: None),
                   mock.patch.object(texture_settings, "apply_streaming", lambda *args: None),
                   mock.patch.object(ue, "project_folder_on_disk", lambda: self.folder + "/Project")]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Imports a texture into the pretend project as the engine would.
    def import_texture(self, filename, folder, name):
        self.imports.append(folder + "/" + name)
        return self.store.add(Texture(folder + "/" + name))

    # Writes a building's export with its pictures and runs the textures and instance steps of a send of it.
    def send(self, building, materials, pictures=None, **changes):
        source = self.folder + "/" + building
        os.makedirs(source + "/Textures", exist_ok=True)
        for name, data in (pictures or PICTURES).items():
            with open(source + "/" + name, "wb") as handle:
                handle.write(data)
        ctx = fake_engine.context(source, document(materials, []), building=building,
                                  content_path="/Game/Plynth/" + building, **changes)
        ctx.parents = {"master": self.master}
        textures.run(ctx)
        instances.run(ctx)
        return ctx

    # Returns the package paths in a folder.
    def paths(self, folder):
        return sorted(path for path in self.store.assets if path.startswith(folder + "/"))

    def test_two_buildings_with_equal_brick_share_one_instance_and_one_texture_set(self):
        brick = [entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png")]
        first = self.send("HouseA", brick)
        second = self.send("HouseB", brick)
        self.assertIs(first.instances["RedBrick"], second.instances["RedBrick"])
        self.assertEqual(len(self.paths(SHARED)), 1)
        self.assertEqual(len(self.paths(TEXTURES)), 1)
        self.assertEqual(len(self.imports), 1)
        self.assertRegex(self.paths(SHARED)[0], r"/MI_RedBrick_[0-9a-f]{8}$")
        self.assertRegex(self.paths(TEXTURES)[0], r"/T_RedBrick_BaseColor_[0-9a-f]{8}$")
        bound = first.instances["RedBrick"].props["texture_parameter_values"][0].props["parameter_value"]
        self.assertIs(bound, self.store.assets[self.paths(TEXTURES)[0]])
        self.assertFalse([path for path in self.store.assets if path.startswith("/Game/Plynth/House")])
        actions = dict((item["path"], item["action"]) for item in second.result.assets)
        self.assertEqual(actions[self.paths(SHARED)[0]], "unchanged")
        self.assertEqual(actions[self.paths(TEXTURES)[0]], "unchanged")

    # A second send whose changed section says every texture is the same reads no picture and imports nothing; the
    # building's map names the shared textures of the last send.
    def test_an_unchanged_second_send_hashes_and_imports_nothing(self):
        brick = [entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png")]
        first = self.send("HouseA", brick)
        same = {"everything": False, "meshes": {}, "materials": {}, "textures": {"RedBrick_BaseColor.png": False}}
        with mock.patch.object(textures, "file_hash", side_effect=AssertionError("hashed")):
            second = self.send("HouseA", brick, changed=same)
        self.assertEqual(len(self.imports), 1)
        self.assertIs(first.instances["RedBrick"], second.instances["RedBrick"])
        self.assertEqual(second.texture_assets, first.texture_assets)
        self.assertTrue(os.path.isfile(self.folder + "/Project/Plynth/HouseA/Data/.plynth/shared_textures.json"))

    # A texture the changed section marks as changed is hashed again, and a remembered texture that is gone is too.
    def test_a_changed_or_missing_texture_is_hashed_again(self):
        brick = [entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png")]
        self.send("HouseA", brick)
        changed = {"everything": False, "meshes": {}, "materials": {}, "textures": {"RedBrick_BaseColor.png": True}}
        newer = dict(PICTURES, **{"Textures/RedBrick_BaseColor.png": b"new brick"})
        second = self.send("HouseA", brick, newer, changed=changed)
        self.assertEqual(len(self.paths(TEXTURES)), 2)
        for path in self.paths(TEXTURES):
            self.store.delete(path)
        same = dict(changed, textures={"RedBrick_BaseColor.png": False})
        third = self.send("HouseA", brick, newer, changed=same)
        self.assertEqual(len(self.imports), 3)
        self.assertEqual(second.texture_assets, third.texture_assets)

    def test_a_changed_picture_gives_a_new_texture_and_a_new_instance(self):
        brick = [entry("RedBrick", "brick", "Textures/RedBrick_BaseColor.png")]
        first = self.send("HouseA", brick)
        second = self.send("HouseB", brick, dict(PICTURES, **{"Textures/RedBrick_BaseColor.png": b"darker brick"}))
        self.assertIsNot(first.instances["RedBrick"], second.instances["RedBrick"])
        self.assertEqual(len(self.paths(SHARED)), 2)
        self.assertEqual(len(self.paths(TEXTURES)), 2)
        self.assertIn(first.instances["RedBrick"].path, self.store.assets)

    def test_a_building_that_shows_the_material_differently_gets_its_own_shared_instance(self):
        self.send("HouseA", [entry("Plaster", "plaster", values={"roughness": 0.9})])
        self.send("HouseB", [entry("Plaster", "plaster", values={"roughness": 0.6})])
        self.assertEqual(len(self.paths(SHARED)), 2)

    def test_a_user_edited_own_instance_is_kept_by_its_building_only(self):
        plaster = [entry("Plaster", "plaster", values={"roughness": 0.9})]
        own = self.store.add(fake_engine.MaterialInstanceConstant("/Game/Plynth/HouseA/Materials/MI_Plaster"))
        own.tags[ue.TAG_BUILDING] = "HouseA"
        Library.set_material_instance_parent(own, self.master)
        instance_state.record(own)
        Library.set_material_instance_scalar_parameter_value(own, "RoughnessScale", 2.0)
        first = self.send("HouseA", plaster)
        second = self.send("HouseB", plaster)
        self.assertIs(first.instances["Plaster"], own)
        self.assertEqual(first.edited, [own.path])
        self.assertTrue(shared_content.is_shared(second.instances["Plaster"].path))
        self.assertEqual(second.edited, [])

    def test_the_far_glass_and_kit_versions_are_shared_too(self):
        glass = entry("Neutral_Glass", "glass", blend="translucent", values={"opacity": 0.3}, two_sided=True)
        tiled = entry("Plaster", "plaster", settings={"world_tile_size": [2.0, 2.0]})
        made = []
        for building in ("HouseA", "HouseB"):
            ctx = self.send(building, [glass, tiled])
            ctx.looks = {"shape_wear": False}
            entries = dict((item["key"], item) for item in ctx.doc["materials"])
            looks_step.make_version(ctx, entries, "Neutral_Glass", looks.FAR, None)
            looks_step.make_version(ctx, entries, "Plaster", looks.KIT, None)
            made.append(ctx)
        for key, kind in (("Neutral_Glass", looks.FAR), ("Plaster", looks.KIT)):
            first, second = (ctx.instances[looks.variant_key(key, kind)] for ctx in made)
            self.assertIs(first, second)
            self.assertTrue(shared_content.is_shared(first.path))
        names = sorted(path.rsplit("/", 1)[-1][:-9] for path in self.paths(SHARED))
        self.assertEqual(names, ["MI_Neutral_Glass", "MI_Neutral_Glass_Far", "MI_Plaster", "MI_Plaster_Kit"])

    # The three samples need 15 material instances when each building makes its own and 8 when equal ones are
    # shared; their 4 pictures are imported once.
    def test_the_three_samples_share_their_equal_materials(self):
        found = samples()
        before = sum(len(materials) for materials in found.values())
        for building, materials in found.items():
            self.send(building, materials)
        self.assertEqual(before, 15)
        self.assertEqual(len(self.paths(SHARED)), 8)
        self.assertEqual(len(self.paths(TEXTURES)), 4)

    def test_shared_names_end_with_eight_hex_of_the_content(self):
        self.assertEqual(shared_content.instance_name("RedBrick", "0123456789abcdef"), "MI_RedBrick_01234567")
        self.assertEqual(shared_content.texture_name("T_RedBrick_BaseColor", "fedcba9876"), "T_RedBrick_BaseColor_fedcba98")
        self.assertTrue(shared_content.can_share("/Game/Plynth/House", ["/Game/Plynth/Shared/Textures/T_A_01234567"]))
        self.assertFalse(shared_content.can_share("/Game/Plynth/House", ["/Game/Plynth/House/Textures/T_Rooms"]))
        self.assertTrue(shared_content.can_share("/Game/Plynth/House", ["/Game/Plynth/House2/Textures/T_A"]))


if __name__ == "__main__":
    unittest.main()
