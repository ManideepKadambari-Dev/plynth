"""How the asset GLB conversion writes the library's opacity and extra maps into the materials of the GLB, checked
without Blender. Run: python -I blender/tests/plain/run_plain_tests.py test_convert_stamp.py
"""
import os
import shutil
import struct
import sys
import tempfile
import unittest
import zlib
from unittest import mock

try:
    import numpy  # noqa: F401
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

ADDED = [name for name in ("bpy", "bmesh", "bpy_extras", "bpy_extras.image_utils", "mathutils", "addon_utils",
                             "mathutils.bvhtree", "mathutils.geometry", "bpy.types", "bpy.props")
         if name not in sys.modules]
for stand_in in ADDED:
    sys.modules[stand_in] = mock.MagicMock()
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", ".."))

from plynth.tasks import convert_asset_glb  # noqa: E402

for stand_in in ADDED:
    sys.modules.pop(stand_in, None)


# Returns the bytes of an 8 bit PNG from rows of pixels, each pixel a tuple of 1 (grey), 3 (RGB) or 4 (RGBA) bytes.
# Every row is written with the given PNG filter.
def png(rows, row_filter=0):
    channels = len(rows[0][0])
    kind = {1: 0, 3: 2, 4: 6}[channels]
    raw = b""
    before = bytes(len(rows[0]) * channels)
    for row in rows:
        line = b"".join(bytes(pixel) for pixel in row)
        if row_filter == 1:
            packed = bytes((line[i] - (line[i - channels] if i >= channels else 0)) & 0xFF for i in range(len(line)))
        elif row_filter == 2:
            packed = bytes((line[i] - before[i]) & 0xFF for i in range(len(line)))
        else:
            packed = line
        raw += bytes([row_filter]) + packed
        before = line

    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, kind, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


# Returns a picture of one colour, side pixels wide and high.
def flat(value, side=4, channels=3):
    return png([[tuple([value] * channels)] * side] * side)


# Returns a look as make_materials gives it.
def look(maps, glass=False, **said):
    return convert_asset_glb.material_look(maps, said, glass)


class StampTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder, True)
        self.asset = os.path.join(self.folder, "asset")
        self.out = os.path.join(self.folder, "out")
        os.makedirs(self.out)

    # Writes a picture of the asset and returns its path.
    def write(self, relative, data):
        path = os.path.join(self.asset, *relative.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as handle:
            handle.write(data)
        return path

    # Returns a document with one material that has a base colour and a metallic roughness picture, and the entries
    # move_pictures would give for the two.
    def document(self, name="Leaf", occlusion=False):
        material = {"name": name, "alphaMode": "BLEND", "doubleSided": False,
                    "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicRoughnessTexture": {"index": 1}}}
        if occlusion:
            material["occlusionTexture"] = {"index": 1}
        document = {"materials": [material], "textures": [{"source": 0}, {"source": 1}],
                    "images": [{"uri": "textures/base.png"}, {"uri": "textures/rough.png"}]}
        by_image = {0: {"hash": "a" * 16, "file": "textures/base.png", "role": "base_color", "colour_space": "srgb",
                        "bits": 8, "width": 8, "height": 8},
                    1: {"hash": "b" * 16, "file": "textures/rough.png", "role": "metallic_roughness",
                        "colour_space": "linear", "bits": 8, "width": 8, "height": 8}}
        return document, by_image

    def stamp(self, document, by_image, looks):
        return convert_asset_glb.stamp_materials(document, looks, by_image, self.asset, self.out)

    def roles(self, document):
        return [(t["role"], t["file"], t["colour_space"]) for t in document["materials"][0]["extras"]["plynth_textures"]]

    def test_a_flat_picture_gives_its_value(self):
        self.assertAlmostEqual(convert_asset_glb.flat_value(self.write("a.png", flat(64))), 64 / 255.0)
        self.assertAlmostEqual(convert_asset_glb.flat_value(self.write("b.png", flat(255, channels=1))), 1.0)
        self.assertAlmostEqual(convert_asset_glb.flat_value(self.write("c.png", flat(0, channels=4))), 0.0)

    def test_a_flat_picture_is_read_through_every_row_filter(self):
        rows = [[(40, 40, 40)] * 4] * 4
        for row_filter in (0, 1, 2):
            path = self.write("f%d.png" % row_filter, png(rows, row_filter))
            self.assertAlmostEqual(convert_asset_glb.flat_value(path), 40 / 255.0)

    def test_a_picture_with_detail_a_large_one_and_no_picture_give_none(self):
        detail = png([[(0, 0, 0), (255, 255, 255)], [(255, 255, 255), (0, 0, 0)]])
        self.assertIsNone(convert_asset_glb.flat_value(self.write("d.png", detail)))
        self.assertIsNone(convert_asset_glb.flat_value(self.write("big.png", flat(9, side=16))))
        self.assertIsNone(convert_asset_glb.flat_value(self.write("photo.jpg", b"\xff\xd8\xff\xe0jpeg")))
        self.assertIsNone(convert_asset_glb.flat_value(os.path.join(self.asset, "missing.png")))

    def test_the_alpha_rules(self):
        alpha = convert_asset_glb.alpha_of
        self.assertEqual(alpha(look({}), None), ("MASK", 0.5))
        self.assertEqual(alpha(look({}, alpha_mode="mask", alpha_cutoff=0.3), None), ("MASK", 0.3))
        self.assertEqual(alpha(look({}, alpha_mode="blend"), None), ("BLEND", None))
        self.assertEqual(alpha(look({}, glass=True), None), ("BLEND", None))
        self.assertEqual(alpha(look({"transmission": "t.png"}), None), ("BLEND", None))
        self.assertEqual(alpha(look({}), 1.0), ("OPAQUE", None))
        self.assertEqual(alpha(look({}, alpha_mode="blend"), 1.0), ("OPAQUE", None))
        self.assertEqual(alpha(look({}), 0.4), ("BLEND", None))
        self.assertEqual(alpha(look({}, glass=True), 1.0), ("BLEND", None))

    def test_a_cut_out_is_masked_two_sided_and_names_its_opacity_map(self):
        opacity = self.write("textures/maps/leaf/opacity.png", png([[(0,), (255,)], [(255,), (0,)]]))
        document, by_image = self.document()
        added = self.stamp(document, by_image, {"Leaf": look({"opacity": opacity})})
        material = document["materials"][0]
        self.assertEqual((material["alphaMode"], material["alphaCutoff"], material["doubleSided"]), ("MASK", 0.5, True))
        self.assertEqual(self.roles(document), [("base_color", "textures/base.png", "srgb"),
                                                ("metallic_roughness", "textures/rough.png", "linear"),
                                                ("opacity", "textures/maps/leaf/opacity.png", "linear")])
        self.assertEqual([(t["role"], t["width"], t["height"], t["bits"]) for t in added], [("opacity", 2, 2, 8)])
        with open(os.path.join(self.out, "textures", "maps", "leaf", "opacity.png"), "rb") as copy:
            with open(opacity, "rb") as source:
                self.assertEqual(copy.read(), source.read())

    def test_glass_is_blended_two_sided_with_its_transmission(self):
        opacity = self.write("textures/maps/glass/opacity.png", flat(64))
        transmission = self.write("textures/maps/glass/transmission.png", flat(255))
        document, by_image = self.document("Glass")
        self.stamp(document, by_image, {"Glass": look({"opacity": opacity, "transmission": transmission})})
        material = document["materials"][0]
        self.assertEqual((material["alphaMode"], material["doubleSided"]), ("BLEND", True))
        self.assertNotIn("alphaCutoff", material)
        self.assertEqual([role for role, _file, _space in self.roles(document)],
                         ["base_color", "metallic_roughness", "opacity", "transmission"])

    def test_glass_without_an_opacity_map_is_blended_too(self):
        transmission = self.write("textures/maps/hose/transmission.png", flat(255))
        document, by_image = self.document("Hose")
        document["materials"][0].pop("alphaMode")
        self.stamp(document, by_image, {"Hose": look({"transmission": transmission})})
        material = document["materials"][0]
        self.assertEqual((material["alphaMode"], material["doubleSided"]), ("BLEND", True))
        self.assertEqual([role for role, _file, _space in self.roles(document)],
                         ["base_color", "metallic_roughness", "transmission"])

    def test_a_fully_opaque_flat_opacity_is_opaque_and_dropped(self):
        opacity = self.write("textures/maps/metal/opacity.png", flat(255))
        document, by_image = self.document("Metal")
        added = self.stamp(document, by_image, {"Metal": look({"opacity": opacity})})
        material = document["materials"][0]
        self.assertNotIn("alphaMode", material)
        self.assertFalse(material["doubleSided"])
        self.assertEqual([role for role, _file, _space in self.roles(document)], ["base_color", "metallic_roughness"])
        self.assertEqual(added, [])

    def test_an_even_part_opacity_is_blended(self):
        opacity = self.write("textures/maps/sheer/opacity.png", flat(100))
        document, by_image = self.document("Sheer")
        self.stamp(document, by_image, {"Sheer": look({"opacity": opacity})})
        self.assertEqual(document["materials"][0]["alphaMode"], "BLEND")

    def test_the_extra_maps_join_by_role_with_their_colour_space(self):
        specular = self.write("textures/maps/sofa/specular.png", flat(0))
        tint = self.write("textures/maps/sofa/sheen_tint.png", flat(200))
        emission = self.write("textures/maps/sofa/emission.png", flat(9))
        document, by_image = self.document("Sofa")
        document["materials"][0].pop("alphaMode")
        maps = {"specular": specular, "sheen_tint": tint, "emission": emission, "base_color": "x.png"}
        self.stamp(document, by_image, {"Sofa": look(maps)})
        self.assertNotIn("alphaMode", document["materials"][0])
        self.assertEqual(self.roles(document)[2:], [("specular", "textures/maps/sofa/specular.png", "linear"),
                                                    ("sheen_tint", "textures/maps/sofa/sheen_tint.png", "srgb")])

    def test_a_picture_shared_by_roughness_and_occlusion_is_the_packed_one(self):
        document, by_image = self.document("Packed", occlusion=True)
        self.stamp(document, by_image, {"Packed": look({})})
        self.assertEqual([role for role, _file, _space in self.roles(document)], ["base_color", "orm"])

    def test_what_the_model_file_said_about_two_sides_is_kept(self):
        document, by_image = self.document("Card")
        document["materials"][0].pop("alphaMode")
        self.stamp(document, by_image, {"Card": look({}, two_sided=True)})
        self.assertTrue(document["materials"][0]["doubleSided"])

    def test_a_material_the_library_has_no_look_for_is_left_alone(self):
        document, by_image = self.document("Other")
        before = dict(document["materials"][0])
        self.assertEqual(self.stamp(document, by_image, {}), [])
        self.assertEqual(document["materials"][0], before)

    def test_one_map_of_two_materials_is_added_once(self):
        specular = self.write("textures/maps/shared/specular.png", flat(30))
        document, by_image = self.document("A")
        second = dict(document["materials"][0])
        second["name"] = "B"
        document["materials"].append(second)
        added = self.stamp(document, by_image, {"A": look({"specular": specular}), "B": look({"specular": specular})})
        self.assertEqual(len(added), 1)
        self.assertEqual(document["materials"][1]["extras"]["plynth_textures"][-1]["file"],
                         "textures/maps/shared/specular.png")


class MixTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder, True)
        self.asset = os.path.join(self.folder, "asset")
        self.out = os.path.join(self.folder, "out")
        os.makedirs(self.out)

    # Writes a picture of the asset and returns its path.
    def write(self, relative, data):
        path = os.path.join(self.asset, *relative.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as handle:
            handle.write(data)
        return path

    # Returns a document whose one material reads its base colour from one picture inside the binary chunk.
    def document(self, data, name="Leaf"):
        return {"materials": [{"name": name, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
                "textures": [{"source": 0}],
                "images": [{"bufferView": 0, "mimeType": "image/png", "name": "base_color.png-opacity.png"}],
                "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(data)}],
                "buffers": [{"byteLength": len(data)}], "accessors": []}

    # Reads back an 8 bit PNG with colour and alpha that the worker wrote, as rows of pixel tuples.
    def read_png(self, path):
        with open(path, "rb") as handle:
            data = handle.read()
        width, height = int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big")
        self.assertEqual((data[24], data[25]), (8, 6))
        length = int.from_bytes(data[33:37], "big")
        self.assertEqual(data[37:41], b"IDAT")
        raw = zlib.decompress(data[41:41 + length])
        stride = width * 4
        rows, before = [], bytearray(stride)
        for y in range(height):
            start = y * (stride + 1)
            line = bytearray(raw[start + 1:start + 1 + stride])
            convert_asset_glb.unfilter(raw[start], line, before, 4)
            rows.append([tuple(line[x * 4:x * 4 + 4]) for x in range(width)])
            before = line
        return rows

    def test_the_mixed_pictures_are_named_by_image_with_their_two_files(self):
        base = self.write("textures/maps/leaf/base_color.png", flat(90, side=16))
        opacity = self.write("textures/maps/leaf/opacity.png", png([[(0,), (255,)], [(255,), (0,)]]))
        document = self.document(b"")
        found = convert_asset_glb.picture_mixes(document, {"Leaf": look({"base_color": base, "opacity": opacity})})
        self.assertEqual(found, {0: (base, opacity)})

    def test_a_fully_opaque_flat_opacity_leaves_only_the_base_colour(self):
        base = self.write("textures/maps/metal/base_color.png", flat(90, side=16))
        opacity = self.write("textures/maps/metal/opacity.png", flat(255))
        document = self.document(b"")
        found = convert_asset_glb.picture_mixes(document, {"Leaf": look({"base_color": base, "opacity": opacity})})
        self.assertEqual(found, {0: (base, None)})

    def test_a_material_without_an_opacity_map_or_a_look_has_no_mix(self):
        base = self.write("textures/maps/wood/base_color.png", flat(90, side=16))
        document = self.document(b"")
        self.assertEqual(convert_asset_glb.picture_mixes(document, {"Leaf": look({"base_color": base})}), {})
        self.assertEqual(convert_asset_glb.picture_mixes(document, {}), {})

    def test_a_smaller_picture_is_spread_by_repeating_its_pixels(self):
        small = numpy.arange(2 * 2 * 4, dtype=numpy.uint8).reshape(2, 2, 4)
        self.assertIs(convert_asset_glb.spread(small, 2, 2), small)
        large = convert_asset_glb.spread(small, 4, 4)
        self.assertEqual(large.shape, (4, 4, 4))
        self.assertEqual(large[0, 0].tolist(), small[0, 0].tolist())
        self.assertEqual(large[1, 1].tolist(), small[0, 0].tolist())
        self.assertEqual(large[3, 2].tolist(), small[1, 1].tolist())

    def test_the_mix_is_written_with_the_colours_and_the_alpha_of_the_two_files(self):
        colour = numpy.array([[[10, 20, 30, 255], [40, 50, 60, 255]], [[70, 80, 90, 255], [1, 2, 3, 255]]],
                             dtype=numpy.float32) / 255.0
        alpha = numpy.array([[[0, 0, 0, 255]], [[200, 200, 200, 255]]], dtype=numpy.float32) / 255.0
        target = os.path.join(self.out, "mixed.png")
        with mock.patch.object(convert_asset_glb.materials, "read_image", side_effect=[(colour, 8), (alpha, 8)]) as reader:
            convert_asset_glb.mix_pictures("base.png", "opacity.png", target)
        self.assertEqual([call.args for call in reader.call_args_list], [("base.png",), ("opacity.png",)])
        self.assertEqual(self.read_png(target), [[(10, 20, 30, 0), (40, 50, 60, 0)], [(70, 80, 90, 200), (1, 2, 3, 200)]])

    def test_a_16_bit_file_makes_the_mix_16_bit(self):
        colour = numpy.array([[[1.0, 0.5, 0.0, 1.0]]], dtype=numpy.float32)
        alpha = numpy.array([[[257 / 65535.0, 0.0, 0.0, 1.0]]], dtype=numpy.float32)
        target = os.path.join(self.out, "deep.png")
        with mock.patch.object(convert_asset_glb.materials, "read_image", side_effect=[(colour, 8), (alpha, 16)]):
            convert_asset_glb.mix_pictures("base.png", "opacity.png", target)
        with open(target, "rb") as handle:
            data = handle.read()
        self.assertEqual((data[24], data[25]), (16, 6))
        raw = zlib.decompress(data[41:41 + int.from_bytes(data[33:37], "big")])
        self.assertEqual(raw[0], 0)
        self.assertEqual([int.from_bytes(raw[1 + i * 2:3 + i * 2], "big") for i in range(4)], [65535, 32768, 0, 257])

    def test_the_exporters_mix_is_replaced_by_the_one_made_from_the_files(self):
        base = self.write("textures/maps/leaf/base_color.png", flat(90, side=16))
        opacity = self.write("textures/maps/leaf/opacity.png", png([[(0,), (255,)], [(255,), (0,)]]))
        dark = flat(20, side=16, channels=4)
        exact = flat(90, side=16, channels=4)
        document = self.document(dark)
        def write_exact(_base, _opacity, path):
            with open(path, "wb") as handle:
                handle.write(exact)

        with mock.patch.object(convert_asset_glb, "mix_pictures", side_effect=write_exact) as mixed:
            entries, _blob, by_image = convert_asset_glb.move_pictures(document, dark, {}, self.asset, self.out,
                                                                       {0: (base, opacity)})
        mixed.assert_called_once_with(base, opacity, os.path.join(self.out, "textures", "base_color.png-opacity.png"))
        self.assertEqual(document["images"][0]["uri"], "textures/base_color.png-opacity.png")
        with open(os.path.join(self.out, "textures", "base_color.png-opacity.png"), "rb") as handle:
            self.assertEqual(handle.read(), exact)
        self.assertEqual(entries, [by_image[0]])
        self.assertEqual((by_image[0]["width"], by_image[0]["height"], by_image[0]["bits"]), (16, 16, 8))

    def test_an_opacity_that_shows_nothing_gives_the_base_colour_file_itself(self):
        base = self.write("textures/maps/metal/base_color.png", flat(90, side=16))
        dark = flat(20, side=16, channels=4)
        document = self.document(dark)
        convert_asset_glb.move_pictures(document, dark, {}, self.asset, self.out, {0: (base, None)})
        self.assertEqual(document["images"][0]["uri"], "textures/maps/metal/base_color.png")
        with open(os.path.join(self.out, "textures", "maps", "metal", "base_color.png"), "rb") as copy:
            with open(base, "rb") as source:
                self.assertEqual(copy.read(), source.read())

    def test_a_mix_that_cannot_be_made_keeps_the_exporters_picture_and_warns(self):
        base = self.write("textures/maps/leaf/base_color.png", flat(90, side=16))
        opacity = self.write("textures/maps/leaf/opacity.png", flat(100))
        dark = flat(20, side=16, channels=4)
        document = self.document(dark)
        warnings = []
        with mock.patch.object(convert_asset_glb, "mix_pictures", side_effect=ValueError("no pixels")):
            convert_asset_glb.move_pictures(document, dark, {}, self.asset, self.out, {0: (base, opacity)},
                                            lambda code, message: warnings.append(code))
        self.assertEqual(warnings, ["material_not_exact"])
        with open(os.path.join(self.out, "textures", "base_color.png-opacity.png"), "rb") as handle:
            self.assertEqual(handle.read(), dark)


if __name__ == "__main__":
    unittest.main()
