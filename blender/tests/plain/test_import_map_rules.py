"""The map naming, material.json range, colour and 16 bit PNG rules of the import, checked without Blender. Run:
python -I blender/tests/plain/run_plain_tests.py test_import_map_rules.py
"""
import os
import struct
import sys
import tempfile
import unittest
import zlib
from unittest import mock

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

ADDED = [name for name in ("bpy", "bpy_extras", "bpy_extras.image_utils", "mathutils") if name not in sys.modules]
for stand_in in ADDED:
    sys.modules[stand_in] = mock.MagicMock()
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))

from plynth import materials  # noqa: E402
from plynth.cleanup import collect_textures, import_source  # noqa: E402
from plynth.importers import mtl  # noqa: E402
from plynth.materials import names, sidecar  # noqa: E402
from plynth.stores import fab_names  # noqa: E402

# Other test files must see no stand-in bpy.
for stand_in in ADDED:
    sys.modules.pop(stand_in, None)


# Reads a PNG as write_png writes it (no interlace, filters none, sub and up) into an array of (height, width,
# channels), uint8 or uint16, checking every chunk's check sum.
def read_png(path):
    with open(path, "rb") as handle:
        data = handle.read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    position = 8
    header = None
    body = b""
    while position < len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind = data[position + 4:position + 8]
        chunk = data[position + 8:position + 8 + length]
        crc = struct.unpack(">I", data[position + 8 + length:position + 12 + length])[0]
        assert zlib.crc32(kind + chunk) & 0xFFFFFFFF == crc
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", chunk)
        elif kind == b"IDAT":
            body += chunk
        position += 12 + length
    width, height, depth, color_type = header[:4]
    channels = {0: 1, 2: 3, 6: 4}[color_type]
    step = channels * depth // 8
    raw = zlib.decompress(body)
    stride = width * step
    rows = []
    previous = bytearray(stride)
    for row in range(height):
        start = row * (stride + 1)
        kind = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        for index in range(stride):
            if kind == 1:
                line[index] = (line[index] + (line[index - step] if index >= step else 0)) & 255
            elif kind == 2:
                line[index] = (line[index] + previous[index]) & 255
            else:
                assert kind == 0
        rows.append(bytes(line))
        previous = line
    flat = np.frombuffer(b"".join(rows), dtype=">u2" if depth == 16 else np.uint8)
    return depth, flat.reshape(height, width, channels)


class NameTests(unittest.TestCase):
    # Every name the issue lists lands on its channel.
    def test_issue_names(self):
        cases = {
            "Leaf_BaseColor_Alpha.png": "base_color", "T_Leaf_Base_Color_Alpha_2K.png": "base_color",
            "Leaf_Albedo_Opacity.tga": "base_color", "Rusty_Metal_Sheet_4K_Cavity.jpg": "ignored",
            "Rough_Rock_4K_Cavity.jpg": "ignored", "Rock_Curvature.png": "ignored", "Moss_Fuzz_2K.png": "sheen",
            "Cloth_Smoothness.png": "gloss", "Rock_Bump.png": "height", "Rock_Displacement.png": "height",
            "T_Rock_BC.png": "base_color", "T_Rock_D.png": "base_color", "T_Rock_N.png": "normal",
            "T_Rock_R.png": "roughness", "T_Rock_M.png": "metallic", "T_Rock_MRA.png": "packed",
            "T_Rock_RMA.png": "packed", "T_Rock_ORDp.png": "packed", "Wood_Normal_LOD0.png": "normal",
            "Wood066_4K_NormalGL.png": "normal", "wood_diff_4k_v2.png": "base_color",
        }
        for name, expected in cases.items():
            self.assertEqual(names.classify(name)[0], expected, name)

    # Only the last word decides: an earlier channel word in the item's name is not used.
    def test_no_earlier_word(self):
        for name in ("Rusty_Metal_Sheet_Grunge.png", "Normal_Brick_Wall.png", "M_Wood.png", "4K.png"):
            self.assertIsNone(names.classify(name)[0], name)

    # A base color whose name ends in an opacity word holds the opacity in its alpha.
    def test_alpha_in_base_color(self):
        self.assertTrue(names.alpha_is_opacity("Leaf_BaseColor_Alpha.png"))
        self.assertTrue(names.alpha_is_opacity("Leaf_Base_Color_Mask_2K.png"))
        self.assertFalse(names.alpha_is_opacity("Leaf_BaseColor.png"))
        self.assertFalse(names.alpha_is_opacity("Leaf_Alpha.png"))
        self.assertEqual(names.classify("Leaf_Alpha.png")[0], "opacity")

    # Displacement is taken before bump and base color before diffuse, whatever the sizes say.
    def test_rank(self):
        self.assertEqual(names.word_rank("Rock_Bump.png"), 0)
        self.assertEqual(names.word_rank("Rock_Displacement.png"), 1)
        self.assertEqual(names.word_rank("Rock_Diffuse.png"), 0)
        found = names.match(["Rock_Bump.png", "Rock_Displacement.png", "Rock_Diffuse.png", "Rock_BaseColor.png"],
                            rank=lambda path: 9 if "Bump" in path or "Diffuse" in path else 1)
        self.assertEqual(found, {"height": "Rock_Displacement.png", "base_color": "Rock_BaseColor.png"})

    # Each packed name gives its own order of channels.
    def test_packed_layouts(self):
        self.assertEqual(names.packed_layout("Rock_ORM.png"), (("occlusion", 0), ("roughness", 1), ("metallic", 2)))
        self.assertEqual(names.packed_layout("rock_arm.png"), (("occlusion", 0), ("roughness", 1), ("metallic", 2)))
        self.assertEqual(names.packed_layout("T_Rock_MRA.png"), (("metallic", 0), ("roughness", 1), ("occlusion", 2)))
        self.assertEqual(names.packed_layout("T_Rock_RMA.png"), (("roughness", 0), ("metallic", 1), ("occlusion", 2)))
        self.assertEqual(names.packed_layout("T_Rock_ORDp.png"), (("occlusion", 0), ("roughness", 1), ("height", 2)))
        self.assertEqual(names.packed_layout("T_Rock_MRAO.png"), (("metallic", 0), ("roughness", 1), ("occlusion", 2)))
        self.assertEqual(names.packed_layout("T_Rock_RMO.png"), (("roughness", 0), ("metallic", 1), ("occlusion", 2)))
        self.assertEqual(names.packed_layout("T_Rock_ORD.png"), (("occlusion", 0), ("roughness", 1), ("height", 2)))
        self.assertEqual(names.packed_layout("T_Rock_ORMH.png"),
                         (("occlusion", 0), ("roughness", 1), ("metallic", 2), ("height", 3)))

    # Channel words written as one word name a packed map: the packed export of a paint tool, glTF's metallic and
    # roughness picture and Unity's two, whose smoothness sits in the alpha.
    def test_joined_packed_names(self):
        orm = (("occlusion", 0), ("roughness", 1), ("metallic", 2))
        gltf = (("roughness", 1), ("metallic", 2))
        cases = {
            "T_Chair_OcclusionRoughnessMetallic.png": orm, "Chair_AmbientOcclusionRoughnessMetallic_4K.png": orm,
            "ChairAoRoughMetal.png": orm, "Chair_metallicRoughness.png": gltf, "Chair_RoughnessMetallic_2k.png": gltf,
            "chair_metallicroughness.png": gltf,
            "Wood_MetallicSmoothness.png": (("metallic", 0), ("gloss", 3)),
            "Wood_MaskMap.png": (("metallic", 0), ("occlusion", 1), ("gloss", 3)),
        }
        for name, layout in cases.items():
            self.assertEqual(names.classify(name)[0], "packed", name)
            self.assertEqual(names.packed_layout(name), layout, name)
            self.assertEqual(fab_names.classify(name)[0], "packed", name)
        self.assertEqual(fab_names.set_key("T_Chair_OcclusionRoughnessMetallic.png"), "chair")

    # A material's own name is never read as a packed map: words apart keep their last word, and two short words
    # written as one are a name.
    def test_names_that_are_not_packed(self):
        cases = {
            "Rusty_Metal_Roughness.png": "roughness", "Metal_Rough.png": "roughness", "Leaf_Mask.png": "opacity",
            "Leaf_Mask_Map.png": "opacity", "RoughMetal_BaseColor.png": "base_color",
            "Rock_Metallic_Roughness.png": "roughness",
        }
        for name, kind in cases.items():
            self.assertEqual(names.classify(name)[0], kind, name)

    # Three or four channel words apart in a known order may name one packed map; two words and unknown orders never.
    def test_separated_names(self):
        orm = ("occlusion", "roughness", "metallic")
        cases = {
            "rock_ao_rough_metal.png": orm, "Rock_AO_Roughness_Metallic.png": orm,
            "rock_occlusion_roughness_metallic_4k.png": orm, "Rock_Ambient_Occlusion_Roughness_Metallic.png": orm,
            "rock_metallic_roughness_ao.png": ("metallic", "roughness", "occlusion"),
            "rock_roughness_metallic_occlusion.png": ("roughness", "metallic", "occlusion"),
            "rock_ao_roughness_height.png": ("occlusion", "roughness", "height"),
            "rock_ao_roughness_metallic_height.png": orm + ("height",),
            "Rough_Metal_AO.png": ("roughness", "metallic", "occlusion"),
        }
        for name, layout in cases.items():
            self.assertEqual(names.separated_layout(name), layout, name)
        for name in ("Rusty_Metal_Roughness.png", "Metal_Rough.png", "Rock_Metallic_Roughness.png",
                     "rock_roughness_ao_metallic.png", "rock_ao_ao_metal.png", "rock_basecolor.png",
                     "T_Chair_OcclusionRoughnessMetallic.png"):
            self.assertIsNone(names.separated_layout(name), name)
        self.assertEqual(names.packed_layout("rock_ao_rough_metal.png"),
                         (("occlusion", 0), ("roughness", 1), ("metallic", 2)))
        self.assertEqual(names.packed_layout("rock_metallic_roughness_ao.png"),
                         (("metallic", 0), ("roughness", 1), ("occlusion", 2)))

    # The picture decides: different colours make a name packed, a grey picture is the single map its last word names.
    def test_split_separated(self):
        files = ["rock_basecolor.png", "rock_ao_rough_metal.png", "Rough_Metal_AO.png", "Rusty_Metal_Roughness.png"]
        groups, found = names.split_separated(names.group(files), lambda path: path.startswith("rock_"))
        self.assertEqual(groups["packed"], ["rock_ao_rough_metal.png"])
        self.assertEqual(groups["channels"]["occlusion"], ["Rough_Metal_AO.png"])
        self.assertEqual(groups["channels"]["roughness"], ["Rusty_Metal_Roughness.png"])
        self.assertNotIn("metallic", groups["channels"])
        self.assertEqual([(path, packed) for path, _, packed in found],
                         [("rock_ao_rough_metal.png", True), ("Rough_Metal_AO.png", False)])

    # The warning says how the name was read.
    def test_separated_message(self):
        layout = ("occlusion", "roughness", "metallic")
        packed = names.separated_message("a/rock_ao_rough_metal.png", layout, True, "metallic")
        grey = names.separated_message("a/rock_ao_rough_metal.png", layout, False, "metallic")
        self.assertIn("rock_ao_rough_metal.png", packed)
        self.assertIn("read as occlusion, roughness, metallic in red, green and blue", packed)
        self.assertIn("same grey", grey)
        self.assertIn("read as the metallic map", grey)

    # Red, green and blue that differ make a packed picture, a grey one does not, and the Fab set key drops the words.
    def test_planes_and_fab_key(self):
        import numpy as np
        grey = np.full((8, 8, 3), 0.4)
        packed = np.dstack([np.full((8, 8), 0.9), np.full((8, 8), 0.5), np.full((8, 8), 0.0)])
        self.assertFalse(materials.map_math.planes_differ(grey))
        self.assertFalse(materials.map_math.planes_differ(grey + 0.005))
        self.assertTrue(materials.map_math.planes_differ(packed))
        self.assertEqual(fab_names.packed_set_key("T_Rock_AO_Roughness_Metallic_4K.png"), "rock")
        self.assertEqual(fab_names.packed_set_key("Rock_Ambient_Occlusion_Roughness_Metallic.png"), "rock")
        self.assertEqual(fab_names.packed_set_key("Rock_BaseColor.png"), "rock")

    # Words of other tools land on their channel: a specular colour is no base color, bits after a word are left
    # out, and a transparency after a colour word is the alpha of that picture.
    def test_more_tool_words(self):
        cases = {
            "Rock_SpecularColor.png": ("specular", None), "rock_REFL_2K.jpg": ("specular", None),
            "rock_DISP16_2K.tif": ("height", None), "rock_NRM16_2K.tif": ("normal", None),
            "Rock_Scattering.png": ("subsurface", None), "rock_normal-ogl.png": ("normal", "opengl"),
            "T_Rock_H.png": ("height", None), "T_Rock_E.png": ("emission", None), "H.png": (None, None),
            "Wood_AlbedoTransparency.png": ("base_color", None), "Rock_Transparency.png": (None, None),
        }
        for name, expected in cases.items():
            self.assertEqual(names.classify(name), expected, name)
        self.assertTrue(names.alpha_is_opacity("Wood_AlbedoTransparency.png"))

    # The names that worked before still work.
    def test_old_names(self):
        cases = {
            "brick_color.jpg": ("base_color", None), "metal_plate_diff.png": ("base_color", None),
            "brick_nor_gl.png": ("normal", "opengl"), "NormalDX.png": ("normal", "directx"),
            "x_Normal_DirectX.png": ("normal", "directx"), "x_Normal_OpenGL.png": ("normal", "opengl"), "tile_gloss.png": ("gloss", None),
            "rock_ARM.png": ("packed", None), "thumb.png": ("ignored", None), "notes.png": (None, None),
            "paint_ClearcoatRoughness.png": ("coat_roughness", None), "velvet_SheenTint.png": ("sheen_tint", None),
            "subsurface_radius.png": ("subsurface_radius", None), "base_color.png": ("base_color", None),
            "stone_albedo_2k.png": ("base_color", None), "tile_AmbientOcclusion.png": ("occlusion", None),
        }
        for name, expected in cases.items():
            self.assertEqual(names.classify(name), expected, name)

    # Fab names follow the same rules, and the set key leaves out both words of a two channel name.
    def test_fab_names(self):
        self.assertEqual(fab_names.classify("Item_High_4K_Cavity.jpg")[0], "ignored")
        self.assertEqual(fab_names.classify("Item_High_4K_Fuzz.jpg")[0], "sheen")
        self.assertEqual(fab_names.classify("Item_High_4K_Smoothness.jpg")[0], "gloss")
        self.assertEqual(fab_names.classify("T_Item_MRA.png")[0], "packed")
        self.assertEqual(fab_names.classify("Rusty_Metal_Sheet_4K_Cavity.jpg")[0], "ignored")
        self.assertEqual(fab_names.classify("T_Oak_Bump_2K.png")[2], 0)
        self.assertEqual(fab_names.classify("T_Oak_Diffuse_2K.png")[2], 0)
        base = fab_names.set_key("T_Leaf_BaseColor_2K.png")
        self.assertEqual(base, "leaf")
        for name in ("T_Leaf_BaseColor_Alpha_2K.png", "T_Leaf_Base_Color_2K.png", "T_Leaf_ORDp.png",
                     "T_Leaf_Coat_Roughness_2K.png", "T_Leaf_N.png"):
            self.assertEqual(fab_names.set_key(name), base, name)


class SidecarRangeTests(unittest.TestCase):
    # Each range is the one core accepts.
    def test_ranges_equal_core(self):
        self.assertEqual(sidecar.SURFACE_RANGES, {
            "emission_strength": (0.0, 1000.0), "height_scale": (0.0, 100.0), "height_midlevel": (0.0, 1.0),
            "ior": (1.0, 100.0), "subsurface_scale": (0.0, 100.0), "coat_ior": (1.0, 100.0)})
        self.assertEqual(set(sidecar.SURFACE_RANGES), set(sidecar.SURFACE_VALUES))

    # Numbers outside the range are cut and listed; the rest stay as they are.
    def test_clamp(self):
        values = {"height_scale": 150, "ior": 0.5, "coat_ior": 1.6, "roughness": 0.4, "displacement": "bump"}
        kept, changes = sidecar.clamp_surface(values)
        self.assertEqual(kept, {"height_scale": 100.0, "ior": 1.0, "coat_ior": 1.6, "roughness": 0.4,
                                "displacement": "bump"})
        self.assertEqual(changes, [("height_scale", 150, 100.0), ("ior", 0.5, 1.0)])
        self.assertEqual(values["height_scale"], 150)
        self.assertEqual(sidecar.clamp_surface({"ior": 1.45}), ({"ior": 1.45}, []))

    # Each cut number gives one value_out_of_range warning naming the file, the key and both numbers.
    def test_clamp_warns(self):
        ctx = mock.Mock(warnings=[])
        ctx.warn = lambda code, message: ctx.warnings.append((code, message))
        kept = sidecar.clamp_with_warnings(ctx, {"height_scale": 150, "ior": 1.5}, "material.json")
        self.assertEqual(kept, {"height_scale": 100.0, "ior": 1.5})
        self.assertEqual(len(ctx.warnings), 1)
        code, message = ctx.warnings[0]
        self.assertEqual(code, "value_out_of_range")
        for part in ("material.json", "height_scale", "150", "100"):
            self.assertIn(part, message)
        self.assertEqual(sidecar.clamp_with_warnings(ctx, {}, "material.json"), {})
        self.assertEqual(len(ctx.warnings), 1)


class SearchFolderTests(unittest.TestCase):
    # The model's folder comes first, then each job folder that exists, once.
    def test_order_and_existing_only(self):
        with tempfile.TemporaryDirectory() as root:
            chair = os.path.join(root, "Chair")
            source = os.path.join(chair, "source")
            os.makedirs(os.path.join(chair, "textures"))
            os.makedirs(source)
            model = os.path.join(source, "chair.fbx")
            folders = import_source.search_folders(model, [chair, os.path.join(root, "gone"), source, chair])
            self.assertEqual([os.path.normcase(f) for f in folders],
                             [os.path.normcase(os.path.abspath(source)), os.path.normcase(os.path.abspath(chair))])
            self.assertEqual(import_source.search_folders(model, []), [os.path.abspath(source)])


class ColourTests(unittest.TestCase):
    # Linear to sRGB and back give the known points and the same values.
    def test_linear_and_srgb(self):
        linear = np.array([0.0, 0.0031308, 0.04, 0.18, 0.5, 1.0, 2.0, -1.0])
        srgb = materials.linear_to_srgb(linear)
        self.assertAlmostEqual(float(srgb[2]), 0.2209, places=3)
        self.assertAlmostEqual(float(srgb[3]), 0.4614, places=3)
        self.assertAlmostEqual(float(srgb[5]), 1.0, places=9)
        self.assertAlmostEqual(float(srgb[6]), 1.0, places=9)
        self.assertEqual(float(srgb[7]), 0.0)
        back = materials.srgb_to_linear(srgb[:6])
        np.testing.assert_allclose(back, linear[:6], atol=1e-9)

    # A Megascans dielectric specular of 0.2209 (sRGB) is F0 0.04, so the level is 0.5 at IOR 1.5.
    def test_specular_level(self):
        f0 = materials.srgb_to_linear(np.array([0.2209]))
        levels, exact = materials.specular_level(f0, 1.5)
        self.assertAlmostEqual(float(levels[0]), 0.5, places=3)
        self.assertTrue(exact)
        levels, exact = materials.specular_level(np.array([0.04, 0.9]), 1.5)
        self.assertFalse(exact)
        self.assertEqual(float(levels[1]), 1.0)


class PngTests(unittest.TestCase):
    # Makes a scratch folder for the written files.
    def setUp(self):
        self.folder = tempfile.mkdtemp(prefix="plynth_png_")

    # Removes the written files.
    def tearDown(self):
        for name in os.listdir(self.folder):
            os.remove(os.path.join(self.folder, name))
        os.rmdir(self.folder)

    # A 16 bit picture of every channel count is written as 16 bit and reads back equal.
    def test_16_bit_round_trip(self):
        rng = np.random.default_rng(7)
        for channels in (1, 3, 4):
            data = rng.integers(0, 65536, size=(9, 13, channels), dtype=np.uint16)
            data[0, :, 0] = np.arange(13, dtype=np.uint16) * 5000
            path = os.path.join(self.folder, "deep_%d.png" % channels)
            materials.write_png(path, data)
            depth, back = read_png(path)
            self.assertEqual(depth, 16)
            np.testing.assert_array_equal(back.astype(np.uint16), data)

    # An 8 bit picture stays 8 bit and reads back equal.
    def test_8_bit_round_trip(self):
        data = np.random.default_rng(3).integers(0, 256, size=(7, 5, 3), dtype=np.uint8)
        path = os.path.join(self.folder, "flat.png")
        materials.write_png(path, data)
        depth, back = read_png(path)
        self.assertEqual(depth, 8)
        np.testing.assert_array_equal(back, data)

    # Floats become 16 bit words with no step lost between neighbouring 8 bit values.
    def test_to_words(self):
        words = materials.to_words(np.array([0.0, 1.0 / 65535.0, 0.5, 1.0, 1.5]))
        self.assertEqual(words.dtype, np.uint16)
        self.assertEqual(list(words), [0, 1, 32768, 65535, 65535])


class MtlLibraryTests(unittest.TestCase):
    # Writes an OBJ with the given text and the given MTL files beside it, and returns the OBJ's path.
    def write(self, text, libraries=()):
        self.folder = tempfile.mkdtemp(prefix="plynth_mtl_")
        for name in libraries:
            with open(os.path.join(self.folder, name), "w", encoding="utf-8") as handle:
                handle.write("newmtl A\n")
        path = os.path.join(self.folder, "a.obj")
        with open(path, "w", encoding="utf-8") as handle:
            handle.write(text)
        return path

    # Removes the scratch folder.
    def tearDown(self):
        for name in os.listdir(self.folder):
            os.remove(os.path.join(self.folder, name))
        os.rmdir(self.folder)

    # One mtllib line with several files gives each, in order and once.
    def test_several_files(self):
        path = self.write("mtllib a.mtl b.mtl\nmtllib c.mtl a.mtl\no A\n", ("a.mtl", "b.mtl"))
        self.assertEqual(mtl.library_names(path), ["a.mtl", "b.mtl", "c.mtl"])

    # A file whose name holds a space is kept whole when it is there.
    def test_name_with_space(self):
        path = self.write("mtllib my wood.mtl\n", ("my wood.mtl",))
        self.assertEqual(mtl.library_names(path), ["my wood.mtl"])


class TextureSearchTests(unittest.TestCase):
    # Makes Wood/Color.png and Metal/Color.png and two loose copies of Grain.png in a scratch folder.
    def setUp(self):
        self.folder = tempfile.mkdtemp(prefix="plynth_search_")
        for parts in (("Wood", "Color.png"), ("Metal", "Color.png"), ("a", "Grain.png"), ("b", "Grain.png")):
            os.makedirs(os.path.join(self.folder, parts[0]), exist_ok=True)
            with open(os.path.join(self.folder, *parts), "wb") as handle:
                handle.write(b"x")

    # Removes the scratch folder.
    def tearDown(self):
        for current, _, files in os.walk(self.folder, topdown=False):
            for name in files:
                os.remove(os.path.join(current, name))
            os.rmdir(current)

    # The folder named in the stored path decides between two files of one name, whatever the walk order.
    def test_relative_path_first(self):
        for stored, folder in (("C:\\author\\Wood\\Color.png", "Wood"), ("//textures/Metal/color.PNG", "Metal")):
            found, ties = collect_textures.find_texture(stored, [self.folder])
            self.assertEqual(os.path.basename(os.path.dirname(found)), folder, stored)
            self.assertEqual(ties, 1, stored)

    # With nothing to tell them apart the first in sorted order is used and both are counted as tied.
    def test_ambiguous_in_sorted_order(self):
        found, ties = collect_textures.find_texture("Grain.png", [self.folder, self.folder])
        self.assertEqual(os.path.basename(os.path.dirname(found)), "a")
        self.assertEqual(ties, 2)
        self.assertEqual(collect_textures.find_texture("Nothing.png", [self.folder]), (None, 0))


if __name__ == "__main__":
    unittest.main()
