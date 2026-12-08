"""Tests that the FBX importer reads a file with the light stand ins in place, in plain Python with a stand-in for
Blender: python -I blender/tests/plain/run_plain_tests.py test_fbx_import_lights.py"""
import importlib.util
import os
import sys
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
PACKAGE = "plynth_fbx_import_stub"


# A light property group as a render add-on adds it, without cast_shadow.
class CyclesLightSettings:
    bl_rna = types.SimpleNamespace(identifier="CyclesLightSettings", properties={})


# Loads a module of the plynth folder under the stand-in package, as a package when folder is given.
def load(name, path, folder=None):
    spec = importlib.util.spec_from_file_location(PACKAGE + "." + name, path,
                                                  submodule_search_locations=[folder] if folder else None)
    module = importlib.util.module_from_spec(spec)
    sys.modules[PACKAGE + "." + name] = module
    spec.loader.exec_module(module)
    return module


# Loads the registry, the real FBX exporter and importer with a stand-in bpy whose FBX import records whether the
# light settings had cast_shadow while it ran. Returns the importer module, the stand-in bpy and the record.
def load_importer(fail=False):
    seen = []

    def import_fbx(filepath):
        seen.append((filepath, hasattr(CyclesLightSettings, "cast_shadow")))
        if fail:
            raise RuntimeError("broken file")

    pointer = types.SimpleNamespace(type="POINTER", fixed_type=types.SimpleNamespace(identifier="CyclesLightSettings"))
    fake_bpy = types.ModuleType("bpy")
    fake_bpy.ops = types.SimpleNamespace(import_scene=types.SimpleNamespace(fbx=import_fbx))
    fake_bpy.props = types.SimpleNamespace(BoolProperty=lambda: "stand in")
    fake_bpy.types = types.SimpleNamespace(
        Light=types.SimpleNamespace(bl_rna=types.SimpleNamespace(properties=[pointer])),
        PropertyGroup=types.SimpleNamespace(__subclasses__=lambda: [CyclesLightSettings]))
    package = types.ModuleType(PACKAGE)
    package.__path__ = [PLYNTH]
    hints = types.ModuleType(PACKAGE + ".importers.hints")
    hints.fix_scene_emission = lambda: seen.append("emission")
    fbx_read = types.ModuleType(PACKAGE + ".exporters.fbx_read")
    fbx_read.inspect = lambda path: None
    stubs = {"bpy": fake_bpy, PACKAGE: package, PACKAGE + ".importers.hints": hints,
             PACKAGE + ".exporters.fbx_read": fbx_read}
    names = list(stubs) + [PACKAGE + "." + n for n in ("registry", "exporters", "exporters.fbx", "importers",
                                                       "importers.fbx")]
    saved = {name: sys.modules.get(name) for name in names}
    sys.modules.update(stubs)
    try:
        load("registry", os.path.join(PLYNTH, "registry.py"))
        load("exporters", os.path.join(PLYNTH, "exporters", "__init__.py"), os.path.join(PLYNTH, "exporters"))
        load("importers", os.path.join(PLYNTH, "importers", "__init__.py"), os.path.join(PLYNTH, "importers"))
        importer = load("importers.fbx", os.path.join(PLYNTH, "importers", "fbx.py"))
    finally:
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module
    return importer, seen


class FbxImportLightTests(unittest.TestCase):
    # The import runs with cast_shadow on the light settings, which is taken off again afterwards, and the glow
    # fix still runs.
    def test_stand_ins_while_reading(self):
        importer, seen = load_importer()
        importer.load(None, "chair.fbx")
        self.assertEqual(seen, [("chair.fbx", True), "emission"])
        self.assertFalse(hasattr(CyclesLightSettings, "cast_shadow"))

    # A file that fails to read still leaves the light settings as they were.
    def test_stand_ins_gone_after_a_failure(self):
        importer, seen = load_importer(fail=True)
        with self.assertRaises(RuntimeError):
            importer.load(None, "broken.fbx")
        self.assertEqual(seen, [("broken.fbx", True)])
        self.assertFalse(hasattr(CyclesLightSettings, "cast_shadow"))


if __name__ == "__main__":
    unittest.main()
