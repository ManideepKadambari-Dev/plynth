import copy
import os
import types
import unittest

import bpy
import numpy as np

import budget_helpers as scenes
from export_helpers import ExportTest
from plynth import shading
from plynth.exporting import bake_wear, bake_wear_rules, sheet_rules, texture_budget


# Atlases (issue 122), trim sheets (issue 121) and the baked wear layer (issue 161), end to end: the pictures land on
# the pages unscaled, every corner of every face reads the same texel it read before, and a job without the switches
# is left as it was.
class SheetTests(ExportTest):
    # Writes a picture of the given size in which every pixel differs, by seed, and returns its path.
    def make_picture(self, name, width, height, seed):
        path = self.path("maps", name + ".png")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        x = np.arange(width)[None, :]
        y = np.arange(height)[:, None]
        samples = np.stack([(x * 3 + y * 5 + seed * 41) % 251, (x * 7 + y * 2 + seed * 17) % 241,
                            (x * 11 + y * 13 + seed * 5) % 239], axis=2).astype(np.uint8)
        texture_budget.write_png(path, samples)
        return path

    # Makes a material with a base colour and a roughness picture of one size.
    def make_material(self, name, width, height, seed):
        maps = {"base_color": self.make_picture(name + "_base", width, height, seed),
                "roughness": self.make_picture(name + "_rough", width, height, seed + 7)}
        material = bpy.data.materials.new(name)
        shading.apply_maps(material, maps)
        return material, maps

    # Adds a box and gives its faces the UVs the corners list gives for every face: a quad each.
    def add_prop(self, name, low, high, material, corners, kind="item", asset=None, trim=None):
        obj = scenes.add_box(name, low, high, kind, asset=asset, material=material)
        mesh = obj.data
        layer = mesh.uv_layers.new(name="UVMap")
        values = np.zeros(len(mesh.loops) * 2)
        for polygon in mesh.polygons:
            for slot, corner in zip(range(polygon.loop_start, polygon.loop_start + polygon.loop_total), corners):
                values[slot * 2:slot * 2 + 2] = corner
        layer.uv.foreach_set("vector", values)
        if trim:
            obj["plynth_trim"] = trim
        return obj

    # Saves the scene once (a later export has opened and changed the one in memory) and returns the job params with
    # the given shaping words added.
    def scene_params(self, entries, **shaping):
        path = self.path("scene", "building.blend")
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True)
        params["materials"] = entries
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), remove_hidden_faces=False, **shaping)
        params["texture_budget"] = dict(scenes.TEXTURE_BUDGET, max_size=None, small_item_max_size=None)
        return params

    # Runs the export and returns the output.
    def run_scene(self, entries, **shaping):
        result = self.export(params=self.scene_params(entries, **shaping))
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # Returns the material names without the asset a furniture material is named after.
    def plain(self, names):
        return [name.split("_")[-1] for name in names]

    # Reads an exported picture as (size, pixels) the way the source pictures are read.
    def exported(self, name):
        return scenes.read_picture(self.path("export", ".staging", "Textures", name))

    # Reads the group's FBX back into an empty scene and returns its mesh objects by name.
    def imported(self):
        scenes.empty_scene()
        found = [n for n in os.listdir(self.path("export", ".staging")) if n.lower().endswith(".fbx")]
        bpy.ops.import_scene.fbx(filepath=self.path("export", ".staging", found[0]))
        return {o.name: o for o in bpy.data.objects if o.type == "MESH"}

    # Returns the UV of every corner of an imported object's first UV map as (count, 2).
    def corner_uvs(self, obj):
        layer = obj.data.uv_layers[0]
        values = np.zeros(len(obj.data.loops) * 2)
        layer.uv.foreach_get("vector", values)
        return values.reshape(-1, 2)

    # Returns the pixel a picture holds at a UV, for pictures read as (size, pixels).
    def texel(self, picture, uv):
        (width, height), pixels = picture
        return pixels[min(int(uv[1] * height), height - 1) % height, min(int(uv[0] * width), width - 1) % width, :3]

    # Eight small props with their own materials go on one atlas page, nothing is made smaller, and every corner of every
    # face reads the same texel as before.
    def test_atlas_keeps_every_texel(self):
        scenes.empty_scene()
        names = ["Prop%d" % i for i in range(8)]
        sizes = {name: (100, 100, i + 1) for i, name in enumerate(names)}
        sources = {}
        shift = 1 / 100
        corners = [(0.25 + shift, 0.25 + shift), (0.75 + shift, 0.25 + shift), (0.75 + shift, 0.75 + shift),
                   (0.25 + shift, 0.75 + shift)]
        for index, (name, (width, height, seed)) in enumerate(sizes.items()):
            material, maps = self.make_material(name, width, height, seed)
            sources[name] = maps
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners, asset="asset_" + name)
        output = self.run_scene([{"name": name, "asset": "asset_" + name} for name in sizes], atlas=True)
        entry = output["sheets"]["atlas"]
        self.assertEqual(len(entry["pages"]), 1, entry["skipped"])
        page = entry["pages"][0]
        self.assertEqual(sorted(self.plain(page["members"])), names)
        self.assertEqual(entry["materials_before"] - entry["materials_after"], 7)
        self.assertGreaterEqual(entry["pixels_after"], entry["pixels_before"])
        base = [f for f in output["texture_files"] if f["file"].endswith("BaseColor.png")]
        self.assertEqual(len(base), 1)
        self.assertEqual(len(output["texture_files"]), 2)
        meshes = self.imported()
        picture = self.exported(base[0]["file"])
        rough = self.exported([f for f in output["texture_files"] if f["file"].endswith("Roughness.png")][0]["file"])
        for name, (width, height, seed) in sizes.items():
            source = scenes.read_picture(sources[name]["base_color"])
            source_rough = scenes.read_picture(sources[name]["roughness"])
            uvs = self.corner_uvs(meshes[name])
            self.assertGreater(len(uvs), 0)
            self.assertEqual((width, height), source[0])
            wanted = {tuple(np.round(self.texel(source, c), 4)) for c in corners}
            got = {tuple(np.round(self.texel(picture, uv), 4)) for uv in uvs}
            self.assertEqual(wanted, got, name)
            wanted_rough = {tuple(np.round(self.texel(source_rough, c), 4)) for c in corners}
            got_rough = {tuple(np.round(self.texel(rough, uv), 4)) for uv in uvs}
            self.assertEqual(wanted_rough, got_rough, name)

    # Pictures that already fill their power of two sizes would cost memory on a page, so they stay separate and the
    # report says why.
    def test_atlas_never_costs_memory(self):
        scenes.empty_scene()
        corners = [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9)]
        names = ["Prop%d" % i for i in range(3)]
        for index, name in enumerate(names):
            material, _ = self.make_material(name, 128, 128, index + 1)
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners, asset="a" + name)
        output = self.run_scene([{"name": n, "asset": "a" + n} for n in names], atlas=True)
        entry = output["sheets"]["atlas"]
        self.assertEqual(entry["pages"], [])
        self.assertEqual(entry["materials_before"], entry["materials_after"])
        self.assertEqual(len(entry["skipped"]), 3)
        self.assertIn("more memory", entry["skipped"][0]["reason"])
        self.assertEqual(len([f for f in output["texture_files"] if f["file"].endswith("BaseColor.png")]), 3)

    # A job without the switch leaves the textures and materials as they were.
    def test_atlas_off_by_default(self):
        scenes.empty_scene()
        corners = [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9)]
        for index, name in enumerate(("PropA", "PropB")):
            material, _ = self.make_material(name, 100, 100, index + 1)
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners, asset="a" + name)
        output = self.run_scene([{"name": "PropA", "asset": "aPropA"}, {"name": "PropB", "asset": "aPropB"}])
        self.assertNotIn("sheets", output)
        self.assertEqual(len([f for f in output["texture_files"] if f["file"].endswith("BaseColor.png")]), 2)

    # A material whose faces repeat the picture across a face stays as it was, and the reason is reported.
    def test_atlas_leaves_a_repeating_material(self):
        scenes.empty_scene()
        flat = [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9)]
        tiled = [(0.0, 0.0), (3.0, 0.0), (3.0, 3.0), (0.0, 3.0)]
        for index, (name, corners) in enumerate((("PropA", flat), ("PropB", flat), ("PropC", tiled))):
            material, _ = self.make_material(name, 100, 100, index + 1)
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners, asset="a" + name)
        output = self.run_scene([{"name": n, "asset": "a" + n} for n in ("PropA", "PropB", "PropC")], atlas=True)
        entry = output["sheets"]["atlas"]
        self.assertEqual(self.plain(entry["pages"][0]["members"]), ["PropA", "PropB"])
        self.assertEqual(self.plain([s["material"] for s in entry["skipped"]]), ["PropC"])
        self.assertIn("repeats", entry["skipped"][0]["reason"])

    # When the pictures do not fit one page they go on more pages and none is made smaller.
    def test_atlas_splits_pages_instead_of_shrinking(self):
        scenes.empty_scene()
        old = sheet_rules.MAX_PAGE
        sheet_rules.MAX_PAGE = 256
        self.addCleanup(setattr, sheet_rules, "MAX_PAGE", old)
        corners = [(0.1, 0.1), (0.9, 0.1), (0.9, 0.9), (0.1, 0.9)]
        names = ["Prop%d" % i for i in range(8)]
        for index, name in enumerate(names):
            material, _ = self.make_material(name, 100, 100, index + 1)
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners, asset="a" + name)
        output = self.run_scene([{"name": n, "asset": "a" + n} for n in names], atlas=True)
        entry = output["sheets"]["atlas"]
        self.assertEqual(len(entry["pages"]), 2)
        for page in entry["pages"]:
            self.assertLessEqual(max(page["width"], page["height"]), 256)
        self.assertGreaterEqual(entry["pixels_after"], entry["pixels_before"])
        for texture in output["texture_files"]:
            self.assertEqual((texture["width"], texture["height"]), (texture["source_width"], texture["source_height"]))

    # Trims whose pictures have one width share one sheet, each cut to the rows it uses, and a corner far along U reads
    # the same texel as before.
    def test_trim_sheet_keeps_every_texel(self):
        scenes.empty_scene()
        sizes = {"Skirting": (256, 128, 1), "Sill": (256, 64, 2), "Rail": (256, 256, 3)}
        bands = {"Skirting": (0.25, 0.5), "Sill": (0.0, 0.5), "Rail": (0.5, 0.75)}
        sources = {}
        corners = {}
        for index, (name, (width, height, seed)) in enumerate(sizes.items()):
            material, maps = self.make_material(name, width, height, seed)
            sources[name] = maps
            low, high = bands[name]
            v0, v1 = low + 0.5 / height, high - 0.5 / height
            corners[name] = [(0.5 / width, v0), (3.5 + 0.5 / width, v0), (3.5 + 0.5 / width, v1), (0.5 / width, v1)]
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners[name], kind="part",
                          trim=name.lower())
        output = self.run_scene([{"name": name} for name in sizes], trim_sheet=True)
        entry = output["sheets"]["trim_sheet"]
        self.assertEqual(len(entry["pages"]), 1)
        self.assertEqual(sorted(entry["pages"][0]["members"]), ["Rail", "Sill", "Skirting"])
        self.assertEqual(entry["pages"][0]["width"], 256)
        base = [f for f in output["texture_files"] if f["file"].endswith("BaseColor.png")]
        self.assertEqual(len(base), 1)
        self.assertEqual(base[0]["width"], 256)
        meshes = self.imported()
        picture = self.exported(base[0]["file"])
        for name, (width, height, seed) in sizes.items():
            source = scenes.read_picture(sources[name]["base_color"])
            uvs = self.corner_uvs(meshes[name])
            wanted = {tuple(np.round(self.texel(source, (c[0] % 1.0, c[1])), 4)) for c in corners[name]}
            got = {tuple(np.round(self.texel(picture, (uv[0] % 1.0, uv[1])), 4)) for uv in uvs}
            self.assertEqual(wanted, got, name)

    # Trims of different widths never share a sheet, since that would repeat or stretch a picture.
    def test_trim_sheet_keeps_widths_apart(self):
        scenes.empty_scene()
        corners = [(0.0, 0.1), (2.0, 0.1), (2.0, 0.4), (0.0, 0.4)]
        for index, (name, width) in enumerate((("TrimA", 128), ("TrimB", 128), ("TrimC", 256), ("TrimD", 256))):
            material, _ = self.make_material(name, width, 64, index + 1)
            self.add_prop(name, (index * 2, 0, 0), (index * 2 + 0.3, 0.3, 0.3), material, corners, kind="part", trim="sill")
        output = self.run_scene([{"name": n} for n in ("TrimA", "TrimB", "TrimC", "TrimD")], trim_sheet=True)
        pages = output["sheets"]["trim_sheet"]["pages"]
        self.assertEqual(sorted(page["width"] for page in pages), [128, 256])

    # The occlusion, edge and thickness layer: a concave inner corner is darker and reads below 0.5 on the edge, an outer
    # edge reads above 0.5, and a thin plate is thinner than a thick block.
    def test_wear_layer_values(self):
        scenes.empty_scene()
        profile = [(0, 0), (2, 0), (2, 0.1), (0.1, 0.1), (0.1, 2), (0, 2)]
        vertices = [(x, y, z) for y in (0.0, 1.0) for x, z in profile]
        faces = [[0, 1, 2, 3, 4, 5], [11, 10, 9, 8, 7, 6]]
        for i in range(6):
            j = (i + 1) % 6
            faces.append([j, i, 6 + i, 6 + j])
        corner = scenes.add_polygons("Corner", vertices, faces, "walls")
        block = scenes.add_box("Block", (10, 0, 0), (12, 2, 2), "walls")
        plate = scenes.add_box("Plate", (20, 0, 0), (22, 2, 0.02), "slab")
        ctx = types.SimpleNamespace(params={"shaping": {"bake_wear": True}}, state={"meshes": [corner, block, plate]})
        bake_wear.run(ctx)
        self.assertEqual(ctx.state["wear_report"]["objects"], 3)

        def layer(obj):
            mesh = obj.data
            attribute = mesh.color_attributes[bake_wear_rules.LAYER]
            colours = np.zeros(len(mesh.loops) * 4, dtype=np.float32)
            attribute.data.foreach_get("color", colours)
            by_vertex = {}
            for loop, colour in zip(mesh.loops, colours.reshape(-1, 4)):
                by_vertex[loop.vertex_index] = colour
            return {tuple(round(c, 3) for c in mesh.vertices[i].co): by_vertex[i] for i in by_vertex}

        found = layer(corner)
        inner = found[(0.1, 0.0, 0.1)]
        outer = found[(2.0, 0.0, 0.0)]
        self.assertLess(inner[1], 0.5)
        self.assertGreater(outer[1], 0.5)
        self.assertLess(inner[0], outer[0])
        self.assertAlmostEqual(float(inner[3]), 1.0)
        thick = layer(block)[(10.0, 0.0, 0.0)]
        thin = layer(plate)[(20.0, 0.0, 0.0)]
        self.assertAlmostEqual(float(thick[2]), 1.0, places=2)
        self.assertLess(float(thin[2]), 0.1)

    # The layer reaches the file, and a job without the switch writes none.
    def test_wear_layer_in_the_file(self):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0, 0, 0), (4, 0.2, 3), "walls")
        scenes.add_box("Wall_B", (0, 0.2, 0), (0.2, 3, 3), "walls")
        output = self.run_scene([], bake_wear=True)
        self.assertEqual(output["sheets"]["bake_wear"]["layer"], "Plynth_Shape")
        meshes = self.imported()
        names = {a.name for o in meshes.values() for a in o.data.color_attributes}
        self.assertIn(bake_wear_rules.LAYER, names)
        output = self.run_scene([])
        self.assertNotIn("sheets", output)
        meshes = self.imported()
        names = {a.name for o in meshes.values() for a in o.data.color_attributes}
        self.assertNotIn(bake_wear_rules.LAYER, names)


if __name__ == "__main__":
    unittest.main()
