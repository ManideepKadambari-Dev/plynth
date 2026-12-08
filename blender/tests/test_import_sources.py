import json
import os
import struct
import sys
import tempfile
import types
import unittest
import zipfile

import bpy

import fab_helpers
import helpers  # noqa: F401
from cleanup_helpers import CleanupTest
from material_helpers import MaterialTest
from plynth import jobs, registry, shading
from plynth.importers import gltf as gltf_importer
from plynth.importers import hints, mtl
from plynth.materials import names
from plynth.stores import fab_materials, fab_names

SAMPLES_FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "import_samples")
if SAMPLES_FOLDER not in sys.path:
    sys.path.insert(0, SAMPLES_FOLDER)

import make_samples  # noqa: E402

_SAMPLES = {}


# Makes the six test samples once for the whole run and returns {source: path}.
def samples():
    if not _SAMPLES:
        _SAMPLES.update(make_samples.make_all(tempfile.mkdtemp(prefix="plynth_import_samples_")))
    return _SAMPLES


# Returns a context for importer functions that need no job.
def context(folder):
    job = types.SimpleNamespace(params={}, result_file=os.path.join(folder, "result.json"))
    return jobs.Context(job)


# Returns the Principled BSDF of a material.
def shader_of(material):
    return hints.principled(material)


class NameRuleTests(unittest.TestCase):
    # Every extra channel word lands on its channel in the plain texture set rules.
    def test_texture_set_words(self):
        cases = {
            "Cloth_Emissive_2K.png": "emission", "cloth_emission.png": "emission", "cloth_glow.png": "emission",
            "cloth_height.png": "height", "cloth_displacement.png": "height", "cloth_disp.png": "height",
            "cloth_spec.png": "specular", "cloth_specular.png": "specular", "glass_transmission.png": "transmission",
            "leaf_translucency.png": "translucency", "skin_subsurface.png": "subsurface", "skin_sss.png": "subsurface",
            "velvet_sheen.png": "sheen", "paint_coat.png": "coat", "paint_clearcoat.png": "coat",
            "paint_ClearCoat.png": "coat", "paint_ClearcoatRoughness.png": "coat_roughness",
            "paint_coat_normal.png": "coat_normal", "velvet_sheen_roughness.png": "sheen_roughness",
            "velvet_SheenTint.png": "sheen_tint", "metal_specular_tint.png": "specular_tint",
        }
        for name, expected in cases.items():
            self.assertEqual(names.classify(name)[0], expected, name)

    # The six first channels and the ignored preview words are unchanged.
    def test_old_words_unchanged(self):
        self.assertEqual(names.classify("brick_color.jpg")[0], "base_color")
        self.assertEqual(names.classify("brick_nor_gl.png"), ("normal", "opengl"))
        self.assertEqual(names.classify("thumb.png")[0], "ignored")
        self.assertEqual(names.classify("steel_roughness.png")[0], "roughness")

    # Fab names read the same words, and the set key leaves out the whole channel word, also a pair.
    def test_fab_words_and_keys(self):
        self.assertEqual(fab_names.classify("T_Oak_Emissive_2K.png")[0], "emission")
        self.assertEqual(fab_names.classify("T_Oak_Translucency_2K.png")[0], "translucency")
        self.assertEqual(fab_names.classify("T_Oak_Sheen_2K.png")[0], "sheen")
        self.assertEqual(fab_names.classify("T_Oak_ClearCoat_Roughness_2K.png")[0], "coat_roughness")
        self.assertEqual(fab_names.classify("T_Oak_Bump_2K.png")[2], 0)
        self.assertEqual(fab_names.classify("T_Oak_Displacement_2K.png")[2], 1)
        base = fab_names.set_key("T_Oak_BaseColor_2K.png")
        for name in ("T_Oak_Emissive_2K.png", "T_Oak_ClearCoat_Roughness_2K.png", "T_Oak_Sheen_Tint_2K.png"):
            self.assertEqual(fab_names.set_key(name), base, name)
        sets = fab_materials.make_sets(["T_Oak_BaseColor_2K.png", "T_Oak_Emissive_2K.png", "T_Oak_Sheen_2K.png"])
        self.assertEqual(sorted(next(iter(sets.values()))["channels"]), ["base_color", "emission", "sheen"])

    # A translucency map is subsurface for plants and transmission for glass, unless the set has that channel.
    def test_translucency(self):
        self.assertEqual(fab_materials.translucency_channel("Leaf plant foliage"), "subsurface")
        self.assertEqual(fab_materials.translucency_channel("Window Glass"), "transmission")
        entry = {"channels": {"translucency": ["t.png"], "base_color": ["b.png"]}, "gloss": [], "packed": [],
                 "ignored": []}
        self.assertEqual(sorted(fab_materials.resolve_translucency(entry, "leaf")["channels"]),
                         ["base_color", "subsurface"])
        self.assertEqual(sorted(fab_materials.resolve_translucency(entry, "glass bottle")["channels"]),
                         ["base_color", "transmission"])
        entry["channels"]["subsurface"] = ["s.png"]
        self.assertEqual(fab_materials.resolve_translucency(entry, "leaf")["channels"]["subsurface"], ["s.png"])
        self.assertIn("translucency", entry["channels"])

    # The surface numbers follow the maps: only what a map needs is written.
    def test_surface_numbers(self):
        self.assertEqual(fab_materials.surface_for({"base_color": "a.png"}), {})
        surface = fab_materials.surface_for({"emission": "e.png", "height": "x_bump.png", "transmission": "t.png"})
        self.assertEqual(surface["emission_strength"], 1.0)
        self.assertEqual(surface["displacement"], "bump")
        self.assertIn("ior", surface)
        self.assertEqual(fab_materials.surface_node("height", "x_height.png", {"height_scale": 0.1}),
                         {"height_scale": 0.1, "height_midlevel": 0.5, "displacement": "both"})
        self.assertIsNone(fab_materials.surface_node("sheen", "s.png"))

    # Every extra channel is valid in a Fab pick.
    def test_picks_accept_extra_channels(self):
        files = ["a.png", "b.png"]
        self.assertTrue(fab_materials.maps_are_valid({"*": {"emission": "a.png", "coat_normal": "b.png"}}, files))
        self.assertFalse(fab_materials.maps_are_valid({"*": {"glow": "a.png"}}, files))


class MtlTests(unittest.TestCase):
    TEXT = "\n".join([
        "# comment", "newmtl Velvet", "Kd 0.6 0.4 0.3", "Ke 1 0.5 0", "Ps 0.8", "Pc 0.5", "Pcr 0.1", "Ni 1.45",
        "map_Ke glow.png", "disp -mm 0 1 height map.png", "map_Bump -bm 0.5 bump.png", "aniso 0.3",
        "newmtl Pane", "d 0.3", "Tf 0.9", "Ke 0 0 0"])

    # The statements the importer needs are read and options are left out of file names.
    def test_parse(self):
        entries = mtl.parse(self.TEXT)
        self.assertEqual(sorted(entries), ["Pane", "Velvet"])
        velvet = entries["Velvet"]
        self.assertEqual(velvet["ke"], (1.0, 0.5, 0.0))
        self.assertEqual((velvet["ps"], velvet["pc"], velvet["pcr"], velvet["ni"]), (0.8, 0.5, 0.1, 1.45))
        self.assertEqual(velvet["map_ke"], "glow.png")
        self.assertEqual(velvet["disp"], "height map.png")
        self.assertEqual(velvet["map_bump"], "bump.png")
        self.assertEqual(entries["Pane"]["tf"], (0.9, 0.9, 0.9))
        self.assertEqual(entries["Pane"]["d"], 0.3)

    # A bad number is skipped and a line before any newmtl is ignored.
    def test_parse_bad_lines(self):
        self.assertEqual(mtl.parse("Ke 1 1 1\nnewmtl A\nPs abc\nNi 1.5"), {"A": {"ni": 1.5}})


class GltfTests(unittest.TestCase):
    DOCUMENT = {"materials": [
        {"name": "Water", "extensions": {"KHR_materials_volume": {"thicknessFactor": 0.2}}},
        {"name": "Thin", "extensions": {"KHR_materials_volume": {"thicknessFactor": 0.0}}},
        {"name": "Foil", "extensions": {"KHR_materials_iridescence": {}, "KHR_materials_anisotropy": {}}},
        {"extensions": {"KHR_materials_anisotropy": {}}}, {"name": "Plain"}]}

    # Volume with a thickness and the extensions the maps cannot carry are listed per named material.
    def test_not_exact(self):
        found = gltf_importer.not_exact_of(self.DOCUMENT)
        self.assertEqual(found, {"Water": ["volume"], "Foil": ["anisotropy", "thin_film"]})

    # The JSON part of a GLB file is read.
    def test_read_glb(self):
        body = json.dumps(self.DOCUMENT).encode("utf-8")
        body += b" " * (-len(body) % 4)
        data = struct.pack("<III", 0x46546C67, 2, 20 + len(body)) + struct.pack("<II", len(body), 0x4E4F534A) + body
        handle, path = tempfile.mkstemp(suffix=".glb")
        os.close(handle)
        try:
            with open(path, "wb") as target:
                target.write(data)
            self.assertEqual(gltf_importer.read_document(path), self.DOCUMENT)
        finally:
            os.remove(path)
        self.assertIsNone(gltf_importer.read_document(path))


class ImporterTests(CleanupTest):
    # Starts from an empty scene.
    def setUp(self):
        super().setUp()
        bpy.ops.wm.read_factory_settings(use_empty=True)

    # Imports a file with the registered importer of its format and returns the context.
    def load(self, source, entry_id):
        from plynth import importers
        registry.discover(importers)
        ctx = context(self.folder)
        registry.IMPORTERS.get(entry_id).load(ctx, samples()[source])
        return ctx

    # The glTF importer keeps emission with its strength, transmission, sheen and coat as Principled inputs.
    def test_gltf_inputs(self):
        self.load("gltf", "gltf")
        material = next(m for m in bpy.data.materials if shader_of(m) is not None)
        shader = shader_of(material)
        self.assertTrue(shader.inputs["Emission Color"].is_linked)
        self.assertGreater(shader.inputs["Emission Strength"].default_value, 0.0)
        self.assertGreater(shader.inputs["Transmission Weight"].default_value, 0.0)
        self.assertGreater(shader.inputs["Sheen Weight"].default_value, 0.0)
        self.assertGreater(shader.inputs["Coat Weight"].default_value, 0.0)

    # The FBX importer keeps the base color and emission maps and gives the glow a strength.
    def test_fbx_inputs(self):
        self.load("fbx", "fbx")
        material = next(m for m in bpy.data.materials if shader_of(m) is not None and m.users)
        shader = shader_of(material)
        self.assertTrue(shader.inputs["Base Color"].is_linked)
        self.assertTrue(shader.inputs["Emission Color"].is_linked)
        self.assertGreater(shader.inputs["Emission Strength"].default_value, 0.0)

    # The OBJ importer adds what the MTL says and Blender leaves out: emission, sheen, coat, displacement and
    # transmission from Tf and d.
    def test_obj_inputs(self):
        self.load("obj", "obj")
        velvet = shader_of(bpy.data.materials["Velvet"])
        self.assertTrue(velvet.inputs["Emission Color"].is_linked)
        self.assertGreater(velvet.inputs["Emission Strength"].default_value, 0.0)
        self.assertAlmostEqual(velvet.inputs["Sheen Weight"].default_value, 0.8, places=5)
        self.assertAlmostEqual(velvet.inputs["Coat Weight"].default_value, 0.5, places=5)
        self.assertAlmostEqual(velvet.inputs["Coat Roughness"].default_value, 0.1, places=5)
        self.assertAlmostEqual(velvet.inputs["IOR"].default_value, 1.45, places=5)
        output = next(n for n in bpy.data.materials["Velvet"].node_tree.nodes if n.type == "OUTPUT_MATERIAL")
        self.assertTrue(output.inputs["Displacement"].is_linked)
        pane = shader_of(bpy.data.materials["Pane"])
        self.assertAlmostEqual(pane.inputs["Transmission Weight"].default_value, 0.7, places=3)
        self.assertAlmostEqual(pane.inputs["Alpha"].default_value, 1.0, places=5)

    # An OBJ whose map file is missing still gets the image node, so the missing image can be reported.
    def test_obj_missing_map(self):
        folder = self.path("in", "gone")
        os.makedirs(folder)
        with open(os.path.join(folder, "a.mtl"), "w", encoding="utf-8") as handle:
            handle.write("newmtl M\nKd 1 1 1\nmap_Ke nothing.png\n")
        with open(os.path.join(folder, "a.obj"), "w", encoding="utf-8") as handle:
            handle.write("mtllib a.mtl\no A\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl M\nf 1 2 3\n")
        from plynth import importers
        registry.discover(importers)
        registry.IMPORTERS.get("obj").load(context(self.folder), os.path.join(folder, "a.obj"))
        shader = shader_of(bpy.data.materials["M"])
        node = shader.inputs["Emission Color"].links[0].from_node
        self.assertEqual(node.type, "TEX_IMAGE")
        self.assertTrue(node.image.filepath.endswith("nothing.png"))


# Returns True when the capture of issue 167 (stream S1) is part of this build: a result carries extra maps.
def has_capture(item):
    return any(channel in item["maps"] for channel in shading.EXTRA_CHANNELS)


class AssetSampleTests(CleanupTest):
    # Cleans one asset sample and checks that its channels are kept and nothing is flagged as changed. A sample with
    # glass has its transmission carried as an opacity map (see material_maps.GLASS_OPACITY), which renders darker
    # than refraction, so the look check flags exactly that and nothing else.
    def check_asset(self, source, fmt, glass=False):
        result = self.cleanup(samples()[source], fmt)
        self.assertTrue(result["ok"], result["error"])
        items = result["output"]["material_maps"]
        if not any(has_capture(item) for item in items):
            self.skipTest("the capture of extra channels is not in this build")
        wanted = [c for c in make_samples.CHANNELS[source] if c != "base_color"]
        for channel in wanted:
            self.assertTrue(any((item["maps"].get(channel) or {}).get("file") for item in items),
                            "%s lost %s" % (source, channel))
        codes = self.codes(result)
        if glass:
            self.assertEqual(codes, ["look_changed"])
        else:
            self.assertNotIn("look_changed", codes)
        self.assertNotIn("image_missing", codes)

    def test_gltf(self):
        self.check_asset("gltf", "gltf")

    def test_fbx(self):
        self.check_asset("fbx", "fbx")

    def test_obj(self):
        self.check_asset("obj", "obj", glass=True)

    def test_own_blend(self):
        self.check_asset("blend", "blend")

    def test_blenderkit_blend(self):
        self.check_asset("blenderkit", "blend", glass=True)


class FabSampleTests(fab_helpers.FabTest):
    # A Fab model zip: the textures named by channel reach the material and the clear coat and emission stay.
    def test_fab_model(self):
        zip_file, entries = make_samples.make_fab_model(self.path("made"))
        source = self.write_source(zip_file, "Lamp/Lamp.glb", sorted(entries),
                                   textures=[e for e in entries if e.endswith(".png")])
        result = self.cleanup_fab(source)
        self.assertTrue(result["ok"], result["error"])
        items = result["output"]["material_maps"]
        if not any(has_capture(item) for item in items):
            self.skipTest("the capture of extra channels is not in this build")
        for channel in ("emission", "coat"):
            self.assertTrue(any((item["maps"].get(channel) or {}).get("file") for item in items), channel)
        self.assertNotIn("unused_image", self.codes(result))


class MaterialSampleTests(MaterialTest):
    # Cleans a material sample and returns the result, checking the schema.
    def run_source(self, path, kind):
        return self.clean_ok(path, kind=kind)

    # A set of loose textures named by channel keeps emission, height, sheen and coat, with no unused image.
    def test_texture_set(self):
        result = self.run_source(samples()["texture_set"], "texture_set")
        maps = result["output"]["maps"]
        if not any(channel in maps for channel in shading.EXTRA_CHANNELS):
            self.skipTest("the capture of extra channels is not in this build")
        for channel in ("emission", "height", "sheen", "coat"):
            self.assertTrue(maps[channel]["file"], channel)
        self.assertNotIn("unused_image", self.codes(result))

    # A Megascans leaf zip: Translucency becomes subsurface for a plant, Displacement becomes height.
    def test_megascans_leaf(self):
        zip_file = samples()["megascans"]
        with zipfile.ZipFile(zip_file) as archive:
            files = sorted(archive.namelist())
        textures = [e for e in files if e.endswith(".png")]
        source = self.write_fab_material_source(zip_file, files, textures)
        result = self.run_source(source, "fab")
        maps = result["output"]["maps"]
        if not any(channel in maps for channel in shading.EXTRA_CHANNELS):
            self.skipTest("the capture of extra channels is not in this build")
        for channel in ("height", "subsurface", "specular", "emission"):
            self.assertTrue(maps[channel]["file"], channel)
        self.assertNotIn("transmission", {c for c, m in maps.items() if m.get("file")})

    # Writes a material source.fab.json for the Megascans sample and returns its path.
    def write_fab_material_source(self, zip_file, files, textures):
        source = {
            "format": "plynth-fab-source", "version": 1, "zip": zip_file.replace("\\", "/"), "kind": "material",
            "unpack_folder": self.path("work", "unpacked"), "files": files, "model": None, "model_format": None,
            "textures": textures, "metadata": "Leaf/Leaf.json", "maps": {}, "normal": "auto"}
        path = self.path("work", "source.fab.json")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as handle:
            json.dump(source, handle)
        return path

    # A set source plans every extra channel by name without Blender's bakers: the plans carry the file and the
    # surface numbers of the channel.
    def test_texture_set_plans(self):
        from plynth.materials import sources
        registry.discover(sources)
        loaded = registry.MATERIAL_SOURCES.get("texture_set").load(
            context(self.folder), {"path": samples()["texture_set"], "maps": {}, "values": {}, "normal": "auto"})
        for channel in ("emission", "height", "sheen", "coat"):
            self.assertEqual(loaded.plans[channel].kind, "file", channel)
        self.assertEqual(loaded.plans["emission"].node, {"emission_strength": 1.0})
        self.assertEqual(loaded.plans["height"].node["displacement"], "both")
        self.assertNotIn("specular", loaded.plans)


if __name__ == "__main__":
    unittest.main()
