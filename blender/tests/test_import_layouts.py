import os
import types

import bpy
import numpy as np

from blend_helpers import new_material, node
from cleanup_helpers import CleanupTest
from material_helpers import MaterialTest, noise_image
from plynth import jobs, registry, scene
from plynth.importers import hints
from plynth.materials import read_pixels, write_png
from plynth.materials.bakers import eevee_render

RED = (220, 30, 30)
BLUE = (30, 30, 220)


# Writes a picture of one colour and returns its path.
def flat_png(path, rgb, size=32):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    write_png(path, np.tile(np.array(rgb, dtype=np.uint8), (size, size, 1)))
    return path


# Writes a picture whose left half is red and right half blue, and returns its path.
def halves_png(path, size=32):
    pixels = np.zeros((size, size, 3), dtype=np.uint8)
    pixels[:, :size // 2] = RED
    pixels[:, size // 2:] = BLUE
    os.makedirs(os.path.dirname(path), exist_ok=True)
    write_png(path, pixels)
    return path


# Adds a mesh of quads side by side, one metre each, with a UV map of each name in uvs. uvs maps a name to the
# list of UV corners for every quad, four (u, v) pairs each. The first name is the one the mesh renders with.
def add_quads(name, material, uvs):
    count = len(next(iter(uvs.values())))
    points, faces = [], []
    for index in range(count):
        base = len(points)
        points += [(index, 0, 0), (index + 1, 0, 0), (index + 1, 1, 0), (index, 1, 0)]
        faces.append((base, base + 1, base + 2, base + 3))
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(points, [], faces)
    for layer_name, corners in uvs.items():
        layer = mesh.uv_layers.new(name=layer_name)
        for polygon, quad in zip(mesh.polygons, corners):
            for loop, uv in zip(polygon.loop_indices, quad):
                layer.data[loop].uv = uv
    mesh.uv_layers[0].active_render = True
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# The four UV corners of the square of one UDIM tile, column across and row up.
def tile_square(column, row=0):
    return [(column, row), (column + 1, row), (column + 1, row + 1), (column, row + 1)]


# Returns the mean colour (0 to 255) of the left and the right half of a picture, as two arrays of three.
def half_means(path):
    pixels = read_pixels(path)[:, :, :3] * 255.0
    middle = pixels.shape[1] // 2
    margin = max(1, pixels.shape[1] // 8)
    return pixels[:, :middle - margin].mean(axis=(0, 1)), pixels[:, middle + margin:].mean(axis=(0, 1))


# Returns a context for importer functions that need no job.
def context(folder):
    job = types.SimpleNamespace(params={}, result_file=os.path.join(folder, "result.json"))
    return jobs.Context(job)


class LayoutTest(CleanupTest):
    # Starts from an empty scene.
    def setUp(self):
        super().setUp()
        bpy.ops.wm.read_factory_settings(use_empty=True)

    # Saves the current scene as a .blend source and cleans it. Returns the result.
    def clean_scene(self, **overrides):
        source = self.path("in", "model.blend")
        os.makedirs(os.path.dirname(source), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=source, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return self.cleanup(source, "blend", **overrides)

    # Returns the material_maps entry of a material by name.
    def entry(self, result, name):
        return next(e for e in result["output"]["material_maps"] if e["name"] == name)

    # Returns the absolute path of a map of an entry.
    def map_file(self, entry, channel):
        return self.path("item", *entry["maps"][channel]["file"].split("/"))

    # Asserts a colour is near one of RED or BLUE.
    def assert_near(self, colour, wanted, label):
        self.assertTrue(np.all(np.abs(np.asarray(colour) - np.asarray(wanted)) < 30), "%s is %s, not %s" % (
            label, np.round(colour), wanted))


class SiblingFolderTests(LayoutTest):
    # Writes Chair/source/chair.obj whose MTL names chair_BaseColor.png, kept in Chair/textures. Returns the
    # Chair folder and the OBJ path.
    def make_chair(self):
        chair = self.path("in", "Chair")
        source = os.path.join(chair, "source")
        os.makedirs(source)
        with open(os.path.join(source, "chair.mtl"), "w", encoding="utf-8") as handle:
            handle.write("newmtl Seat\nKd 1 1 1\nmap_Kd chair_BaseColor.png\n")
        with open(os.path.join(source, "chair.obj"), "w", encoding="utf-8") as handle:
            handle.write("mtllib chair.mtl\no Seat\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\n"
                         "vt 0 1\nusemtl Seat\nf 1/1 2/2 3/3 4/4\n")
        flat_png(os.path.join(chair, "textures", "chair_BaseColor.png"), RED)
        return chair, os.path.join(source, "chair.obj")

    # With the picked folder as a search folder the texture in the sibling folder is found and the base colour map
    # is made from it.
    def test_sibling_textures_found(self):
        chair, obj = self.make_chair()
        result = self.cleanup(obj, "obj", search_folders=[chair.replace("\\", "/")])
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertIn("textures/maps/seat/base_color.png", result["output"]["textures"])
        self.assertEqual(result["output"]["missing_textures"], [])
        self.assertEqual(self.entry(result, "Seat")["maps"]["base_color"]["detail"], "chair_BaseColor.png")

    # Without it the texture is missing, as before.
    def test_without_search_folder_missing(self):
        _, obj = self.make_chair()
        result = self.cleanup(obj, "obj")
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "images_missing")

    # A search folder that is not a list of paths is a bad job.
    def test_bad_search_folders(self):
        _, obj = self.make_chair()
        result = self.cleanup(obj, "obj", search_folders="Chair")
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "bad_job")


class UdimTests(LayoutTest):
    # Makes a material that reads Wood_BaseColor.<UDIM>.png with tiles 1001 (red) and 1002 (blue) of the sizes
    # given, on two quads in those tiles.
    def make_udim(self, first_size=32, second_size=32):
        folder = self.path("in", "udim")
        first = flat_png(os.path.join(folder, "Wood_BaseColor.1001.png"), RED, first_size)
        flat_png(os.path.join(folder, "Wood_BaseColor.1002.png"), BLUE, second_size)
        image = bpy.data.images.load(first, check_existing=False)
        image.source = "TILED"
        if 1002 not in {tile.number for tile in image.tiles}:
            image.tiles.new(tile_number=1002)
        image.reload()
        material, principled = new_material("Wood")
        texture = node(material.node_tree, "ShaderNodeTexImage", image=image)
        material.node_tree.links.new(texture.outputs["Color"], principled.inputs["Base Color"])
        add_quads("Plank", material, {"UVMap": [tile_square(0), tile_square(1)]})

    # Two tiles are laid out side by side in one picture and the UVs move into it, so nothing is flagged.
    def test_tiles_laid_out(self):
        self.make_udim()
        result = self.clean_scene(bake_size=0)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        entry = self.entry(result, "Wood")
        self.assertFalse(any("UDIM" in reason for reason in entry.get("not_exact", [])), entry.get("not_exact"))
        left, right = half_means(self.map_file(entry, "base_color"))
        self.assert_near(left, RED, "the left half")
        self.assert_near(right, BLUE, "the right half")

        objects = scene.mesh_objects(self.open_asset())
        for obj in objects:
            layer = next(item for item in obj.data.uv_layers if item.active_render)
            uv = np.zeros(len(obj.data.loops) * 2)
            layer.data.foreach_get("uv", uv)
            uv = uv.reshape(-1, 2)
            self.assertLessEqual(float(uv[:, 0].max()), 1.0 + 1e-4)
            self.assertGreaterEqual(float(uv[:, 0].min()), -1e-4)
            self.assertGreaterEqual(float(uv[:, 0].max()), 0.99)

    # Tiles of different sizes cannot be laid out: the material is flagged not exact, naming the UDIM tiles,
    # and the import still works.
    def test_tiles_that_differ_flagged(self):
        self.make_udim(32, 16)
        result = self.clean_scene(bake_size=0)
        self.assertTrue(result["ok"], result["error"])
        self.assertIn("material_not_exact", self.codes(result))
        entry = self.entry(result, "Wood")
        self.assertTrue(any("UDIM" in reason for reason in entry.get("not_exact", [])), entry.get("not_exact"))


class SecondUvTests(LayoutTest):
    # A material whose image reads the second UV map "Detail" through a node that needs a bake has its maps laid
    # out in that UV map: the bake reads the image through it, not through a squashed first UV map. The layout is
    # then moved into the first UV map, which every engine reads, and what that held is kept beside it.
    def test_bake_through_second_uv(self):
        picture = halves_png(self.path("in", "detail.png"))
        material, principled = new_material("Painted")
        tree = material.node_tree
        image = bpy.data.images.load(picture, check_existing=False)
        texture = node(tree, "ShaderNodeTexImage", image=image)
        uv_node = node(tree, "ShaderNodeUVMap", uv_map="Detail")
        tree.links.new(uv_node.outputs["UV"], texture.inputs["Vector"])
        hue = node(tree, "ShaderNodeHueSaturation")
        tree.links.new(texture.outputs["Color"], hue.inputs["Color"])
        tree.links.new(hue.outputs["Color"], principled.inputs["Base Color"])
        squashed = [[(0.1, 0.1)] * 4]
        add_quads("Panel", material, {"UVMap": squashed, "Detail": [tile_square(0)]})

        result = self.clean_scene(bake_size=256)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        entry = self.entry(result, "Painted")
        self.assertIsNone(entry.get("uv_map"))
        left, right = half_means(self.map_file(entry, "base_color"))
        self.assert_near(left, RED, "the left half")
        self.assert_near(right, BLUE, "the right half")

        self.open_asset()
        rebuilt = bpy.data.materials["Painted"]
        names = {n.uv_map for n in rebuilt.node_tree.nodes if n.bl_idname == "ShaderNodeUVMap"}
        self.assertEqual(names, set())
        layers = next(obj for obj in bpy.data.objects if obj.type == "MESH").data.uv_layers
        self.assertEqual([layer.name for layer in layers], ["UVMap", "Detail", "PlynthSource"])

        # Returns the UVs of a layer, rounded.
        def uvs(layer):
            return [tuple(round(value, 4) for value in item.vector) for item in layer.uv]

        self.assertEqual(uvs(layers["UVMap"]), uvs(layers["Detail"]))
        self.assertEqual(set(uvs(layers["PlynthSource"])), {(0.1, 0.1)})


class MtlBumpTests(LayoutTest):
    # Writes an OBJ of one quad with an MTL of the given lines and its pictures, imports it and returns the
    # material.
    def load_obj(self, lines, pictures):
        folder = self.path("in", "bump")
        os.makedirs(folder, exist_ok=True)
        for name, pixels in pictures.items():
            write_png(os.path.join(folder, name), pixels)
        with open(os.path.join(folder, "a.mtl"), "w", encoding="utf-8") as handle:
            handle.write("newmtl M\nKd 1 1 1\n" + "".join(line + "\n" for line in lines))
        with open(os.path.join(folder, "a.obj"), "w", encoding="utf-8") as handle:
            handle.write("mtllib a.mtl\no A\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                         "usemtl M\nf 1/1 2/2 3/3 4/4\n")
        from plynth import importers
        registry.discover(importers)
        registry.IMPORTERS.get("obj").load(context(self.folder), os.path.join(folder, "a.obj"))
        return bpy.data.materials["M"]

    # Returns the material output's Displacement socket.
    def displacement(self, material):
        output = next(n for n in material.node_tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output)
        return output.inputs["Displacement"]

    # A bump image that holds a normal map feeds the Normal input and adds no height.
    def test_bump_normal(self):
        normal = np.tile(np.array([128, 128, 255], dtype=np.uint8), (16, 16, 1))
        material = self.load_obj(["map_Bump bump_n.png"], {"bump_n.png": normal})
        shader = hints.principled(material)
        self.assertTrue(shader.inputs["Normal"].is_linked)
        self.assertEqual(shader.inputs["Normal"].links[0].from_node.bl_idname, "ShaderNodeNormalMap")
        self.assertFalse(self.displacement(material).is_linked)

    # A grey bump image becomes a height on the output, read as bump, and not a normal map.
    def test_bump_height(self):
        grey = np.random.RandomState(4).randint(0, 256, (16, 16, 1)).astype(np.uint8).repeat(3, axis=2)
        material = self.load_obj(["bump height.png"], {"height.png": grey})
        shader = hints.principled(material)
        behind = hints.image_behind(shader.inputs["Normal"])
        self.assertFalse(behind is not None and behind.endswith("height.png"), behind)
        self.assertTrue(self.displacement(material).is_linked)
        self.assertEqual(material.displacement_method, "BUMP")

    # With a disp statement the height comes from it and a grey bump adds nothing more.
    def test_disp_wins_over_bump(self):
        grey = np.random.RandomState(5).randint(0, 256, (16, 16, 1)).astype(np.uint8).repeat(3, axis=2)
        material = self.load_obj(["disp d.png", "bump height.png"], {"d.png": grey, "height.png": grey[::-1]})
        socket = self.displacement(material)
        self.assertTrue(socket.is_linked)
        height = socket.links[0].from_node.inputs["Height"].links[0].from_node
        self.assertTrue(height.image.filepath.endswith("d.png"))
        self.assertEqual(material.displacement_method, "BOTH")
        heights = [n for n in material.node_tree.nodes if n.bl_idname == "ShaderNodeDisplacement"]
        self.assertEqual(len(heights), 1)


class TiledBakeSizeTests(LayoutTest):
    # Makes a material that reads an image of the given side through a Mapping node of the given scale and a
    # node that needs a bake.
    def tiled_material(self, side, scale, vector_type="POINT"):
        material, principled = new_material("Tiles")
        tree = material.node_tree
        image = bpy.data.images.new("tiles", side, side)
        texture = node(tree, "ShaderNodeTexImage", image=image)
        mapping = node(tree, "ShaderNodeMapping", vector_type=vector_type)
        mapping.inputs["Scale"].default_value = (scale, scale, 1.0)
        coordinates = node(tree, "ShaderNodeTexCoord")
        tree.links.new(coordinates.outputs["UV"], mapping.inputs["Vector"])
        tree.links.new(mapping.outputs["Vector"], texture.inputs["Vector"])
        hue = node(tree, "ShaderNodeHueSaturation")
        tree.links.new(texture.outputs["Color"], hue.inputs["Color"])
        tree.links.new(hue.outputs["Color"], principled.inputs["Base Color"])
        return material

    # A tiled image keeps its pixels per repeat: 512 four times gives 2048, a Texture mapping of 0.25 the same,
    # an untiled one its own size, and a bake size in the job is used as given.
    def test_size_follows_repeats(self):
        ctx = types.SimpleNamespace(params={"bake_size": 0})
        self.assertEqual(eevee_render.bake_size(ctx, self.tiled_material(512, 4.0)), 2048)
        self.assertEqual(eevee_render.bake_size(ctx, self.tiled_material(512, 0.25, "TEXTURE")), 2048)
        self.assertEqual(eevee_render.bake_size(ctx, self.tiled_material(512, 1.0)), 512)
        self.assertEqual(eevee_render.bake_size(ctx, self.tiled_material(4096, 4.0)), eevee_render.MAX_SIZE)
        given = types.SimpleNamespace(params={"bake_size": 1024})
        self.assertEqual(eevee_render.bake_size(given, self.tiled_material(512, 4.0)), 1024)

    # A cleaned asset with bake size 0 gets its tiled map at the size of the repeats.
    def test_cleaned_map_size(self):
        picture = halves_png(self.path("in", "tile.png"), 128)
        material, principled = new_material("Floor")
        tree = material.node_tree
        image = bpy.data.images.load(picture, check_existing=False)
        texture = node(tree, "ShaderNodeTexImage", image=image)
        mapping = node(tree, "ShaderNodeMapping")
        mapping.inputs["Scale"].default_value = (4.0, 4.0, 1.0)
        coordinates = node(tree, "ShaderNodeTexCoord")
        tree.links.new(coordinates.outputs["UV"], mapping.inputs["Vector"])
        tree.links.new(mapping.outputs["Vector"], texture.inputs["Vector"])
        hue = node(tree, "ShaderNodeHueSaturation")
        tree.links.new(texture.outputs["Color"], hue.inputs["Color"])
        tree.links.new(hue.outputs["Color"], principled.inputs["Base Color"])
        add_quads("Floor", material, {"UVMap": [tile_square(0)]})
        result = self.clean_scene(bake_size=0)
        self.assertTrue(result["ok"], result["error"])
        entry = self.entry(result, "Floor")
        pixels = read_pixels(self.map_file(entry, "base_color"))
        self.assertEqual(pixels.shape[1], 512)


class ValueRangeTests(MaterialTest):
    # A material.json number outside core's range is cut to it with the warning value_out_of_range, and the
    # import still works.
    def test_out_of_range_clamped(self):
        grey = np.random.RandomState(6).randint(0, 256, (32, 32, 1)).astype(np.uint8).repeat(3, axis=2)
        folder = self.make_set("rock", {"Rock_BaseColor.png": noise_image(32), "Rock_Height.png": grey})
        self.write_sidecar(folder, values={"height_scale": 150, "height_midlevel": 0.5})
        result = self.clean_ok(folder)
        self.assertIn("value_out_of_range", self.codes(result))
        message = next(w["message"] for w in result["warnings"] if w["code"] == "value_out_of_range")
        self.assertIn("height_scale", message)
        self.assertIn("150", message)
        self.assertEqual(sum(1 for w in result["warnings"] if w["code"] == "value_out_of_range"), 1)
        self.assertEqual(result["output"]["surface"]["height_scale"], 100.0)
