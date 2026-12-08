"""Tests that the written files check reads a file back through its exporter's read_back, in plain Python with a
stand-in for Blender: python -I test_exporter_read_back.py"""
import importlib.util
import os
import sys
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
PACKAGE = "plynth_read_back_stub"


class Collection:
    # A bpy.data collection keyed by name.
    def __init__(self):
        self.items = {}

    # Returns the names.
    def keys(self):
        return list(self.items.keys())

    # Returns the item with the name.
    def __getitem__(self, name):
        return self.items[name]

    # Returns the item with the name, or None.
    def get(self, name):
        return self.items.get(name)

    # Removes an item.
    def remove(self, item):
        self.items.pop(item.name, None)

    # Walks the items.
    def __iter__(self):
        return iter(list(self.items.values()))


# Makes a mesh object with the given number of points.
def mesh_object(name, points=3):
    return types.SimpleNamespace(name=name, type="MESH", data=types.SimpleNamespace(vertices=[0] * points))


# Loads a module of the plynth folder under the stand-in package.
def load(name, path):
    spec = importlib.util.spec_from_file_location(PACKAGE + "." + name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[PACKAGE + "." + name] = module
    spec.loader.exec_module(module)
    return module


# Loads the registry, the exporter entry and fbx_scale.py with a stand-in bpy, and returns them.
def load_check():
    fake_bpy = types.ModuleType("bpy")
    fake_bpy.data = types.SimpleNamespace(**{kind: Collection() for kind in (
        "objects", "meshes", "materials", "images", "cameras", "lights", "collections", "armatures")})
    fake_bpy.context = types.SimpleNamespace(view_layer=types.SimpleNamespace(update=lambda: None))
    mathutils = types.ModuleType("mathutils")
    mathutils.Vector = tuple
    package = types.ModuleType(PACKAGE)
    package.__path__ = [PLYNTH]
    quality = types.ModuleType(PACKAGE + ".quality")
    quality.__path__ = [os.path.join(PLYNTH, "quality")]
    quality.QualityCheck = lambda *args: args
    quality.finding = lambda text, file=None: {"text": text, "file": file}
    quality.result = lambda status, summary, findings=None: {"status": status, "findings": findings or []}
    scale = types.ModuleType(PACKAGE + ".quality.scale")
    scale.bound_differences = lambda *args: []
    scene = types.ModuleType(PACKAGE + ".scene")
    scene.world_bounds = lambda objects: ((0.0, 0.0, 0.0), (float(len(objects)), 1.0, 1.0))
    fbx = types.ModuleType(PACKAGE + ".exporters.fbx")
    fbx.add_light_stand_ins = lambda: []
    fbx.light_setting_groups = lambda: []
    stubs = {"bpy": fake_bpy, "mathutils": mathutils, PACKAGE: package, PACKAGE + ".quality": quality,
             PACKAGE + ".quality.scale": scale, PACKAGE + ".scene": scene, PACKAGE + ".exporters.fbx": fbx}
    names = list(stubs) + [PACKAGE + "." + n for n in ("registry", "exporters", "quality.fbx_scale")]
    saved = {name: sys.modules.get(name) for name in names}
    sys.modules.update(stubs)
    try:
        registry = load("registry", os.path.join(PLYNTH, "registry.py"))
        spec = importlib.util.spec_from_file_location(PACKAGE + ".exporters", os.path.join(PLYNTH, "exporters", "__init__.py"),
                                                      submodule_search_locations=[os.path.join(PLYNTH, "exporters")])
        exporters = importlib.util.module_from_spec(spec)
        sys.modules[PACKAGE + ".exporters"] = exporters
        spec.loader.exec_module(exporters)
        check = load("quality.fbx_scale", os.path.join(PLYNTH, "quality", "fbx_scale.py"))
    finally:
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module
    return fake_bpy, registry, exporters, check


class ReadBackTests(unittest.TestCase):
    def setUp(self):
        self.bpy, self.registry, self.exporters, self.check = load_check()

    # An entry made without read_back has none, and one made with it keeps it.
    def test_entry_default(self):
        entry = self.exporters.ExporterEntry(".x", None)
        self.assertIsNone(entry.read_back)
        self.assertIsNone(entry.inspect)
        self.assertEqual(entry.values, ())
        reader = object()
        self.assertIs(self.exporters.ExporterEntry(".x", None, None, (), reader).read_back, reader)

    # The check calls the read_back of the file's own format, counts what it added and removes it again.
    def test_check_uses_the_format_entry(self):
        calls = []

        def read_back(path):
            calls.append(path)
            self.bpy.data.objects.items["Walls"] = mesh_object("Walls")
            self.bpy.data.objects.items["Roof.001"] = mesh_object("Roof.001")

        self.check.EXPORTERS.register("zzz", self.exporters.ExporterEntry(".zzz", None, None, (), read_back))
        count, bounds, each = self.check.read_back({"path": "C:/out/Flat.zzz", "format": "zzz"}, {"Walls"})
        self.assertEqual(calls, ["C:/out/Flat.zzz"])
        self.assertEqual(count, 2)
        self.assertIsNotNone(bounds)
        self.assertEqual(set(each), {"Walls", "Roof"})
        self.assertEqual(self.bpy.data.objects.keys(), [])

    # The format is found by the file's extension when the entry names none.
    def test_format_by_extension(self):
        calls = []
        self.check.EXPORTERS.register("yyy", self.exporters.ExporterEntry(".yyy", None, None, (), calls.append))
        self.check.read_back({"path": "C:/out/Flat.yyy"}, set())
        self.assertEqual(calls, ["C:/out/Flat.yyy"])

    # A format without read_back is a clear error, not a silent FBX import.
    def test_no_read_back(self):
        self.check.EXPORTERS.register("www", self.exporters.ExporterEntry(".www", None))
        with self.assertRaises(RuntimeError):
            self.check.read_back({"path": "C:/out/Flat.www", "format": "www"}, set())

    # The check does not switch on the GLB id, and the FBX and GLB entries set their read_back.
    def test_sources(self):
        with open(os.path.join(PLYNTH, "quality", "fbx_scale.py"), encoding="utf-8") as handle:
            self.assertNotIn("\"glb\"", handle.read())
        for name in ("fbx", "glb"):
            with open(os.path.join(PLYNTH, "exporters", name + ".py"), encoding="utf-8") as handle:
                text = handle.read()
            self.assertIn("def read_back(filepath):", text)
            self.assertRegex(text, r"EXPORTERS\.register\(\"%s\", ExporterEntry\([^)]*\)*, read_back\)\)" % name)


if __name__ == "__main__":
    unittest.main()
