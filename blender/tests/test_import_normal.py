import os
import unittest

import bpy
import numpy as np

import helpers  # noqa: F401
from blend_helpers import image_material
from cleanup_helpers import CleanupTest
from plynth.materials import read_pixels, to_bytes, write_png

# A normal map colour whose green is far from the middle, so a flip is easy to see: 64 becomes 191.
TILTED = (100, 64, 255)


# Returns a flat RGB image.
def flat(rgb, size=16):
    return np.tile(np.array(rgb, dtype=np.uint8), (size, size, 1))


class NormalTest(CleanupTest):
    # Writes the images of one material into the input folder and returns the material. The normal map gets the
    # file name given and the tilted colour.
    def material(self, name, normal_name, height_name=None):
        folder = self.path("in")
        os.makedirs(folder, exist_ok=True)
        files = {}
        for channel, rgb in (("base_color", (180, 120, 60)), ("roughness", (128, 128, 128)), ("metallic", (0, 0, 0))):
            files[channel] = os.path.join(folder, "%s_%s.png" % (name.lower(), channel))
            write_png(files[channel], flat(rgb))
        files["normal"] = os.path.join(folder, normal_name)
        write_png(files["normal"], flat(TILTED))
        return image_material(name, files)

    # Adds a cube with UVs that uses the materials.
    def cube(self, materials, x=0.0):
        bpy.ops.mesh.primitive_cube_add(size=0.5, location=(x, 0, 0.25))
        for material in materials:
            bpy.context.active_object.data.materials.append(material)
        return bpy.context.active_object

    # Saves the scene as a .blend next to its images and cleans it.
    def clean_blend(self, **overrides):
        source = self.path("in", "model.blend")
        bpy.ops.wm.save_as_mainfile(filepath=source, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return self.cleanup(source, "blend", **overrides)

    # Exports the scene as an FBX next to its images and cleans it.
    def clean_fbx(self, **overrides):
        source = self.path("in", "model.fbx")
        bpy.ops.export_scene.fbx(filepath=source, path_mode="RELATIVE")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return self.cleanup(source, "fbx", **overrides)

    # Returns one pixel of the normal map of a material of the result.
    def normal_pixel(self, result, name):
        entry = next(e for e in result["output"]["material_maps"] if e["name"] == name)
        pixels = to_bytes(read_pixels(self.path("item", *entry["maps"]["normal"]["file"].split("/"))))
        return tuple(int(v) for v in pixels[3, 5][:3])

    # Returns the normal_convention warnings of a result.
    def convention_warnings(self, result):
        return [w["message"] for w in result["warnings"] if w["code"] == "normal_convention"]


class NormalConventionTests(NormalTest):
    def setUp(self):
        super().setUp()
        bpy.ops.wm.read_factory_settings(use_empty=True)

    # A normal map with DX in its file name has its green flipped, and one with GL is copied as it is. Neither
    # needs a warning.
    def test_name_decides(self):
        self.cube([self.material("Crate", "crate_Normal_DX.png"), self.material("Lid", "lid_normal_gl.png")])
        result = self.clean_blend()
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertEqual(self.normal_pixel(result, "Crate"), (100, 191, 255))
        self.assertEqual(self.normal_pixel(result, "Lid"), TILTED)
        self.assertEqual(self.convention_warnings(result), [])

    # The directx option flips every normal map, whatever its name says, and warns about nothing.
    def test_directx_option_flips_all(self):
        self.cube([self.material("Crate", "crate_n.png"), self.material("Lid", "lid_normal_gl.png")])
        result = self.clean_blend(normal="directx")
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(self.normal_pixel(result, "Crate"), (100, 191, 255))
        self.assertEqual(self.normal_pixel(result, "Lid"), (100, 191, 255))
        self.assertEqual(self.convention_warnings(result), [])

    # The opengl option leaves a map alone even when its name says DirectX.
    def test_opengl_option_keeps_all(self):
        self.cube([self.material("Crate", "crate_Normal_DX.png")])
        result = self.clean_blend(normal="opengl")
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(self.normal_pixel(result, "Crate"), TILTED)
        self.assertEqual(self.convention_warnings(result), [])

    # Normal maps nothing speaks for are read as OpenGL with one warning for the whole model, which names the
    # option to use.
    def test_unnamed_maps_warn_once(self):
        self.cube([self.material("Crate", "crate_n.png"), self.material("Lid", "lid_n.png")])
        result = self.clean_blend()
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(self.normal_pixel(result, "Crate"), TILTED)
        warnings = self.convention_warnings(result)
        self.assertEqual(len(warnings), 1, warnings)
        self.assertIn("--normal directx", warnings[0])
        self.assertIn("crate_n.png", warnings[0])
        self.assertIn("lid_n.png", warnings[0])

    # An FBX with an unnamed normal map warns once, and the directx option flips it.
    def test_fbx_by_option(self):
        self.cube([self.material("Crate", "crate_n.png")])
        result = self.clean_fbx()
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(self.normal_pixel(result, "Crate"), TILTED)
        self.assertEqual(len(self.convention_warnings(result)), 1)

        bpy.ops.wm.read_factory_settings(use_empty=True)
        result = self.cleanup(self.path("in", "model.fbx"), "fbx", normal="directx",
                              output_folder=self.path("item_dx"))
        self.assertTrue(result["ok"], result["error"])
        entry = next(e for e in result["output"]["material_maps"] if e["name"] == "Crate")
        pixels = to_bytes(read_pixels(self.path("item_dx", *entry["maps"]["normal"]["file"].split("/"))))
        self.assertEqual(tuple(int(v) for v in pixels[3, 5][:3]), (100, 191, 255))
        self.assertEqual(self.convention_warnings(result), [])

    # A GLB is OpenGL by its format, so an unnamed normal map gives no warning.
    def test_glb_is_silent(self):
        self.cube([self.material("Crate", "crate_n.png")])
        source = self.path("in", "model.glb")
        bpy.ops.export_scene.gltf(filepath=source, export_format="GLB")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        result = self.cleanup(source, "gltf")
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(self.convention_warnings(result), [])

    # A normal map that is drawn again (its Normal Map node has another strength) is flipped too: the green of the
    # written map lies on the other side of the middle.
    def test_baked_normal_is_flipped(self):
        greens = {}
        for choice in ("opengl", "directx"):
            bpy.ops.wm.read_factory_settings(use_empty=True)
            material = self.material("Crate", "crate_n.png")
            node = next(n for n in material.node_tree.nodes if n.bl_idname == "ShaderNodeNormalMap")
            node.inputs["Strength"].default_value = 0.5
            self.cube([material])
            result = self.clean_blend(normal=choice, output_folder=self.path("item_" + choice))
            self.assertTrue(result["ok"], result["error"])
            entry = next(e for e in result["output"]["material_maps"] if e["name"] == "Crate")
            self.assertEqual(entry["maps"]["normal"]["from"], "baked")
            pixels = to_bytes(read_pixels(self.path("item_" + choice, *entry["maps"]["normal"]["file"].split("/"))))
            greens[choice] = int(pixels[3, 5][1])
        self.assertLess(greens["opengl"], 118)
        self.assertGreater(greens["directx"], 138)

    # A value that is not a convention is a bad job.
    def test_bad_value(self):
        self.cube([self.material("Crate", "crate_n.png")])
        result = self.clean_blend(normal="sideways")
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "bad_job")


if __name__ == "__main__":
    unittest.main()
