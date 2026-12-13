import copy
import os
import unittest

import bpy
import numpy as np

import budget_helpers as scenes
from export_helpers import ExportTest
from plynth import shading
from plynth.exporting import texture_budget


class TextureBudgetTests(ExportTest):
    # Writes the maps of a material into a folder of its own and returns them as {channel: path}. sizes gives the
    # (width, height) of each channel and values the red value of each. Green has stripes a few steps lighter, a
    # different width for each channel, so no map is one colour or grey (the export makes those lighter, issue 182)
    # and no two channels hold the same pixels. Red, which the ORM pack reads, is the value everywhere.
    def make_maps(self, name, sizes, values=None):
        maps = {}
        for index, (channel, (width, height)) in enumerate(sizes.items()):
            path = self.path("maps", name, channel + ".png")
            os.makedirs(os.path.dirname(path), exist_ok=True)
            level = int(round((values or {}).get(channel, 0.5) * 255))
            samples = np.full((height, width, 3), level, dtype=np.uint8)
            stripes = (np.arange(width) // (index + 1)) % 2 == 1
            samples[:, stripes, 1] = level + 16 if level < 240 else level - 16
            texture_budget.write_png(path, samples)
            maps[channel] = path
        return maps

    # Makes a material of the maps named as shading makes it, so its nodes are labelled by channel.
    def make_material(self, name, maps):
        material = bpy.data.materials.new(name)
        shading.apply_maps(material, maps)
        return material

    # Saves the scene and returns the job params for it. entries are the job's materials list.
    def scene_params(self, entries, shaping=None, budget=True, **kwargs):
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True, **kwargs)
        params["materials"] = entries
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), remove_hidden_faces=False, **(shaping or {}))
        if budget:
            params["texture_budget"] = dict(scenes.TEXTURE_BUDGET)
        else:
            params.pop("texture_budget", None)
        return params

    # Runs the export and returns the output.
    def run_scene(self, entries, **kwargs):
        result = self.export(params=self.scene_params(entries, **kwargs))
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # Returns the texture_files entries whose file name starts with the text, by file name.
    def files_of(self, output, start):
        return {e["file"]: e for e in output["texture_files"] if e["file"].startswith(start)}

    # A 4096 wide map is written 2048 wide, a 1000 by 600 one 1024 by 512, a map already on powers of two within
    # the cap is copied as it is, and every entry names the size it came from. The source stays as it was.
    def test_caps_and_powers(self):
        scenes.empty_scene()
        big = self.make_maps("big", {"base_color": (4096, 2048)})
        odd = self.make_maps("odd", {"base_color": (1000, 600)})
        fine = self.make_maps("fine", {"base_color": (512, 256)})
        for name, maps, x in (("Big", big, 0), ("Odd", odd, 5), ("Fine", fine, 10)):
            scenes.add_box("Wall_" + name, (x, 0, 0), (x + 2, 0.2, 3), "walls", material=self.make_material(name, maps))
        output = self.run_scene([{"name": "Big"}, {"name": "Odd"}, {"name": "Fine"}])
        files = {e["file"]: e for e in output["texture_files"]}
        self.assertEqual((files["Big_BaseColor.png"]["width"], files["Big_BaseColor.png"]["height"]), (2048, 1024))
        self.assertEqual((files["Big_BaseColor.png"]["source_width"], files["Big_BaseColor.png"]["source_height"]),
                         (4096, 2048))
        self.assertEqual((files["Odd_BaseColor.png"]["width"], files["Odd_BaseColor.png"]["height"]), (1024, 512))
        self.assertEqual((files["Fine_BaseColor.png"]["width"], files["Fine_BaseColor.png"]["height"]), (512, 256))
        folder = self.path("export", ".staging", "Textures")
        size, _ = scenes.read_picture(os.path.join(folder, "Big_BaseColor.png"))
        self.assertEqual(size, (2048, 1024))
        size, _ = scenes.read_picture(big["base_color"])
        self.assertEqual(size, (4096, 2048))
        self.assertEqual(open(os.path.join(folder, "Fine_BaseColor.png"), "rb").read(),
                         open(fine["base_color"], "rb").read())
        self.assertEqual(sorted(os.listdir(folder)), output["textures"])
        self.assertEqual(files["Big_BaseColor.png"]["bytes"], os.path.getsize(os.path.join(folder, "Big_BaseColor.png")))

    # A higher budget keeps the larger size, and a job with no budget copies every picture as it is.
    def test_budget_choices(self):
        scenes.empty_scene()
        maps = self.make_maps("big", {"base_color": (4096, 1024)})
        scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Big", maps))
        params = self.scene_params([{"name": "Big"}])
        params["texture_budget"]["max_size"] = 4096
        output = self.export(params=params)["output"]
        self.assertEqual(output["texture_files"][0]["width"], 4096)
        params = self.scene_params([{"name": "Big"}], budget=False)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertEqual((output["texture_files"][0]["width"], output["texture_files"][0]["source_width"]), (4096, 4096))

    # Without caps (the full quality target, the default) a 4096 and an 8192 map are copied byte for byte at
    # their full size, small items included.
    def test_full_size_without_caps(self):
        scenes.empty_scene()
        big = self.make_maps("big", {"base_color": (4096, 4096)})
        huge = self.make_maps("huge", {"base_color": (8192, 512)}, {"base_color": 0.7})
        scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Big", big))
        scenes.add_box("cup_i1", (3, 0, 0), (3.1, 0.1, 0.12), "item", asset="cup", material=self.make_material("Huge", huge))
        params = self.scene_params([{"name": "Big"}, {"name": "Huge", "asset": "cup"}])
        params["texture_budget"]["max_size"] = None
        params["texture_budget"]["small_item_max_size"] = None
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        files = {e["file"]: e for e in result["output"]["texture_files"]}
        self.assertEqual((files["Big_BaseColor.png"]["width"], files["Big_BaseColor.png"]["height"]), (4096, 4096))
        cups = self.files_of(result["output"], "Cup_")
        self.assertEqual([(e["width"], e["height"], e["source_width"]) for e in cups.values()], [(8192, 512, 8192)])
        folder = self.path("export", ".staging", "Textures")
        self.assertEqual(open(os.path.join(folder, "Big_BaseColor.png"), "rb").read(), open(big["base_color"], "rb").read())
        self.assertEqual(open(os.path.join(folder, list(cups)[0]), "rb").read(), open(huge["base_color"], "rb").read())

    # Writes one channel map as an RGB PNG of the bit depth from whole numbers, the first row at the top.
    def write_values(self, name, channel, values, bits):
        path = self.path("maps", name, channel + ".png")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        dtype = np.uint16 if bits == 16 else np.uint8
        texture_budget.write_png(path, np.repeat(values.astype(dtype)[:, :, None], 3, axis=2))
        return path

    # Reads an ORM file back as whole numbers of its bit depth, the first row at the top, as data at full
    # precision.
    def read_orm(self, path, bits):
        image = bpy.data.images.load(path, check_existing=False)
        try:
            image.colorspace_settings.name = "Non-Color"
            image.alpha_mode = "CHANNEL_PACKED"
            if hasattr(image, "use_half_precision"):
                image.use_half_precision = False
            width, height = int(image.size[0]), int(image.size[1])
            pixels = np.zeros(width * height * 4, dtype=np.float32)
            image.pixels.foreach_get(pixels)
        finally:
            bpy.data.images.remove(image)
        top = 65535 if bits == 16 else 255
        pixels = pixels.reshape(height, width, 4)
        return np.rint(pixels[::-1, :, :3].astype(np.float64) * top).astype(np.int64)

    # The ORM pack loses nothing: three maps of one size, 8 bit or 16 bit, read back bit for bit from the packed
    # file in red, green and blue, which keeps their bit depth, with no cap.
    def test_pack_orm_bit_for_bit(self):
        width, height = 96, 64
        for bits in (8, 16):
            scenes.empty_scene()
            top = 65535 if bits == 16 else 255
            name = "lossless%d" % bits
            exact = {}
            maps = {"base_color": self.make_maps(name + "c", {"base_color": (64, 64)})["base_color"]}
            for seed, channel in enumerate(texture_budget.ORM_CHANNELS):
                values = (np.arange(width * height, dtype=np.int64) * 7919 + seed * 104729) % (top + 1)
                exact[channel] = values.reshape(height, width)
                maps[channel] = self.write_values(name, channel, exact[channel], bits)
            scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Steel", maps))
            params = self.scene_params([{"name": "Steel"}], shaping={"pack_orm": True})
            params["texture_budget"]["max_size"] = None
            params["texture_budget"]["small_item_max_size"] = None
            result = self.export(params=params)
            self.assertTrue(result["ok"], result["error"])
            files = {e["file"]: e for e in result["output"]["texture_files"]}
            packed = files["Steel_ORM.png"]
            self.assertEqual((packed["width"], packed["height"]), (width, height))
            self.assertEqual(packed["source_pixels"], 3 * width * height)
            path = self.path("export", ".staging", "Textures", "Steel_ORM.png")
            with open(path, "rb") as handle:
                self.assertEqual(handle.read(25)[24], bits)
            pixels = self.read_orm(path, bits)
            for index, channel in enumerate(texture_budget.ORM_CHANNELS):
                self.assertTrue(np.array_equal(pixels[:, :, index], exact[channel]), (bits, channel))

    # A cup's map is capped at 1024 while the same size on a chair keeps 2048.
    def test_small_item_cap(self):
        scenes.empty_scene()
        cup = self.make_maps("cup", {"base_color": (2048, 2048)})
        chair = self.make_maps("chair", {"base_color": (2048, 2048)}, {"base_color": 0.7})
        scenes.add_box("cup_i1", (0, 0, 0), (0.1, 0.1, 0.12), "item", asset="cup", material=self.make_material("Mug", cup))
        scenes.add_box("chair_i2", (2, 0, 0), (2.9, 0.9, 1.0), "item", asset="chair",
                       material=self.make_material("Seat", chair))
        output = self.run_scene([{"name": "Mug", "asset": "cup"}, {"name": "Seat", "asset": "chair"}])
        cups = self.files_of(output, "Cup_")
        chairs = self.files_of(output, "Chair_")
        self.assertEqual([e["width"] for e in cups.values()], [1024])
        self.assertEqual([e["source_width"] for e in cups.values()], [2048])
        self.assertEqual([e["width"] for e in chairs.values()], [2048])

    # A picture only decals show is written at its own size, above the general cap, while a wall's picture of the same
    # size is capped (issue 125). A decal picture a wall also shows is capped like the wall's.
    def test_decal_picture_is_never_capped(self):
        scenes.empty_scene()
        crack = self.make_maps("crack", {"base_color": (4096, 4096)})
        plaster = self.make_maps("plaster", {"base_color": (4096, 4096)}, {"base_color": 0.7})
        scenes.add_box("decal_d1", (0, 0, 0), (0.5, 0.003, 1.2), "decal", material=self.make_material("Crack", crack))
        scenes.add_box("Wall", (2, 0, 0), (4, 0.2, 3), "walls", material=self.make_material("Plaster", plaster))
        output = self.run_scene([{"name": "Crack"}, {"name": "Plaster"}])
        self.assertEqual([e["width"] for e in self.files_of(output, "Crack_").values()], [4096])
        self.assertEqual([e["width"] for e in self.files_of(output, "Plaster_").values()], [2048])

    # A picture that a small item and a larger thing both show gets the general cap.
    def test_shared_with_large(self):
        scenes.empty_scene()
        maps = self.make_maps("shared", {"base_color": (2048, 2048)})
        material = self.make_material("Shared", maps)
        scenes.add_box("cup_i1", (0, 0, 0), (0.1, 0.1, 0.12), "item", asset="cup", material=material)
        scenes.add_box("Wall", (2, 0, 0), (4, 0.2, 3), "walls", material=material)
        output = self.run_scene([{"name": "Shared"}])
        self.assertEqual([e["width"] for e in output["texture_files"]], [2048])

    # A part cap writes a picture only an item shows at the cap and, when streaming is asked, names its kind. A wall's
    # picture of the same size keeps its size and names no kind. With the item's catalog material a hero, its picture
    # keeps its size and names no kind. Each run starts from a fresh scene, since an export renames the materials of
    # the scene it leaves open and points its images at the written files.
    def test_part_cap(self):
        seat = self.make_maps("seat", {"base_color": (512, 512)})
        plaster = self.make_maps("plaster", {"base_color": (512, 512)}, {"base_color": 0.7})

        def run(seat_entry, heroes=None):
            scenes.empty_scene()
            scenes.add_box("chair_i1", (0, 0, 0), (0.9, 0.9, 1.0), "item", asset="chair",
                           material=self.make_material("Seat", seat))
            scenes.add_box("Wall", (2, 0, 0), (4, 0.2, 3), "walls", material=self.make_material("Plaster", plaster))
            params = self.scene_params([seat_entry, {"name": "Plaster"}])
            params["texture_budget"]["part_max_size"] = {"item": 128}
            params["texture_budget"]["part_streaming"] = True
            if heroes:
                params["texture_budget"]["hero_materials"] = heroes
            result = self.export(params=params)
            self.assertTrue(result["ok"], result["error"])
            return result["output"]

        output = run({"name": "Seat", "asset": "chair"})
        chairs = list(self.files_of(output, "Chair_").values())
        walls = list(self.files_of(output, "Plaster_").values())
        self.assertEqual([(e["width"], e["source_width"], e.get("part_kind")) for e in chairs], [(128, 512, "item")])
        self.assertEqual([(e["width"], e.get("part_kind")) for e in walls], [(512, None)])
        output = run({"name": "Seat", "asset": "chair", "material": "seat_cloth"}, ["seat_cloth"])
        chairs = list(self.files_of(output, "Chair_").values())
        self.assertEqual([(e["width"], e["source_width"], e.get("part_kind")) for e in chairs], [(512, 512, None)])

    # Two assets that use one picture, copied to two paths, give one file that both materials point at.
    def test_same_content_once(self):
        scenes.empty_scene()
        first = self.make_maps("one", {"base_color": (256, 256)}, {"base_color": 0.3})
        second = self.make_maps("two", {"base_color": (256, 256)}, {"base_color": 0.3})
        scenes.add_box("cup_i1", (0, 0, 0), (0.1, 0.1, 0.12), "item", asset="cup", material=self.make_material("A", first))
        scenes.add_box("mug_i2", (1, 0, 0), (1.1, 0.1, 0.12), "item", asset="mug", material=self.make_material("B", second))
        output = self.run_scene([{"name": "A", "asset": "cup"}, {"name": "B", "asset": "mug"}])
        self.assertEqual(len(output["texture_files"]), 1)
        self.assertEqual(len(output["textures"]), 1)
        self.assertEqual(os.listdir(self.path("export", ".staging", "Textures")), output["textures"])
        used = {os.path.basename(n.image.filepath) for m in bpy.data.materials if m.node_tree for n in m.node_tree.nodes
                if n.type == "TEX_IMAGE" and n.image}
        self.assertEqual(used, set(output["textures"]))

    # With pack_orm a material with the three maps gets one ORM image: occlusion in red, roughness in green and
    # metallic in blue, at the size of the largest map within the cap, and its three maps are not written.
    def test_pack_orm(self):
        scenes.empty_scene()
        maps = self.make_maps("steel", {"base_color": (256, 256), "roughness": (512, 512), "metallic": (256, 256),
                                        "occlusion": (128, 128)},
                              {"roughness": 0.6, "metallic": 0.9, "occlusion": 0.2})
        scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Steel", maps))
        output = self.run_scene([{"name": "Steel"}], shaping={"pack_orm": True})
        files = {e["file"]: e for e in output["texture_files"]}
        self.assertEqual(sorted(files), ["Steel_BaseColor.png", "Steel_ORM.png"])
        packed = files["Steel_ORM.png"]
        self.assertEqual(packed["packed"], ["occlusion", "roughness", "metallic"])
        self.assertEqual((packed["width"], packed["height"]), (512, 512))
        self.assertEqual(files["Steel_BaseColor.png"]["packed"], [])
        size, pixels = scenes.read_picture(self.path("export", ".staging", "Textures", "Steel_ORM.png"))
        self.assertEqual(size, (512, 512))
        for index, wanted in enumerate((0.2, 0.6, 0.9)):
            self.assertTrue(np.allclose(pixels[:, :, index], wanted, atol=0.01), (index, pixels[0, 0]))

    # A channel without a map takes the material's value, and a material with one map is not packed.
    def test_pack_orm_missing_channel(self):
        scenes.empty_scene()
        maps = self.make_maps("two", {"base_color": (64, 64), "roughness": (64, 64), "metallic": (64, 64)},
                              {"roughness": 0.4, "metallic": 0.1})
        one = self.make_maps("one", {"base_color": (64, 64), "roughness": (64, 64)}, {"roughness": 0.3})
        scenes.add_box("Wall_A", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Two", maps))
        scenes.add_box("Wall_B", (3, 0, 0), (5, 0.2, 3), "walls", material=self.make_material("One", one))
        output = self.run_scene([{"name": "Two"}, {"name": "One"}], shaping={"pack_orm": True})
        files = {e["file"]: e for e in output["texture_files"]}
        self.assertIn("Two_ORM.png", files)
        self.assertNotIn("One_ORM.png", files)
        self.assertIn("One_Roughness.png", files)
        self.assertNotIn("Two_Roughness.png", files)
        _, pixels = scenes.read_picture(self.path("export", ".staging", "Textures", "Two_ORM.png"))
        self.assertTrue(np.allclose(pixels[:, :, 0], 1.0, atol=0.01))
        self.assertTrue(np.allclose(pixels[:, :, 1], 0.4, atol=0.01))
        self.assertTrue(np.allclose(pixels[:, :, 2], 0.1, atol=0.01))

    # The plain job keeps separate maps: without pack_orm no ORM file is written.
    def test_no_orm_without_shaping(self):
        scenes.empty_scene()
        maps = self.make_maps("steel", {"base_color": (64, 64), "roughness": (64, 64), "metallic": (64, 64)})
        scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Steel", maps))
        output = self.run_scene([{"name": "Steel"}])
        self.assertEqual(sorted(e["file"] for e in output["texture_files"]),
                         ["Steel_BaseColor.png", "Steel_Metallic.png", "Steel_Roughness.png"])

    # A check only job writes nothing and lists no texture files, the unreal profile keeps its prefix.
    def test_check_only_and_prefix(self):
        scenes.empty_scene()
        maps = self.make_maps("steel", {"base_color": (64, 64), "roughness": (64, 64), "metallic": (64, 64)})
        scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=self.make_material("Steel", maps))
        params = self.scene_params([{"name": "Steel"}], shaping={"pack_orm": True}, write=False)
        output = self.export(params=params)["output"]
        self.assertEqual(output["texture_files"], [])
        self.assertEqual(output["textures"], [])
        params = self.scene_params([{"name": "Steel"}], shaping={"pack_orm": True}, profile="unreal")
        output = self.export(params=params)["output"]
        self.assertEqual(sorted(e["file"] for e in output["texture_files"]),
                         ["T_Steel_BaseColor.png", "T_Steel_ORM.png"])

    # The size of a PNG comes from its header and equals what Blender reads; a file with no readable header is
    # left to Blender, which cannot read it, and a missing file is 0 by 0.
    def test_image_size_from_the_header(self):
        path = self.path("sizes", "gray.png")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        scenes.write_gray(path, 96, 40)
        self.assertEqual(texture_budget.image_size(path), (96, 40))
        image = bpy.data.images.load(path, check_existing=False)
        try:
            self.assertEqual(texture_budget.image_size(path), (int(image.size[0]), int(image.size[1])))
        finally:
            bpy.data.images.remove(image)
        broken = self.path("sizes", "broken.png")
        with open(broken, "wb") as handle:
            handle.write(b"not a picture")
        self.assertEqual(texture_budget.image_size(broken), (0, 0))
        self.assertEqual(texture_budget.image_size(self.path("sizes", "missing.png")), (0, 0))


if __name__ == "__main__":
    unittest.main()
