"""Tests the words of the transforms check in plain Python with a stand-in for Blender:
python -I blender/tests/plain/run_plain_tests.py test_transforms_check.py"""
import importlib.util
import os
import sys
import types
import unittest

try:
    import numpy  # noqa: F401, quality._common needs it
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
PACKAGE = "plynth_transforms_stub"
IDENTITY = [[1.0 if r == c else 0.0 for c in range(4)] for r in range(4)]


# Loads a module of the plynth folder under the stand-in package, as a package when folder is given.
def load(name, path, folder=None):
    spec = importlib.util.spec_from_file_location(PACKAGE + "." + name, path,
                                                  submodule_search_locations=[folder] if folder else None)
    module = importlib.util.module_from_spec(spec)
    sys.modules[PACKAGE + "." + name] = module
    spec.loader.exec_module(module)
    return module


# Loads the registry, the quality package and the transforms check with a stand-in bpy. Returns the check module.
def load_check():
    fake_bpy = types.ModuleType("bpy")
    fake_bpy.context = types.SimpleNamespace(view_layer=types.SimpleNamespace(update=lambda: None))
    package = types.ModuleType(PACKAGE)
    package.__path__ = [PLYNTH]
    names = ["bpy", PACKAGE] + [PACKAGE + "." + n for n in ("registry", "quality", "quality._common",
                                                             "quality.transforms")]
    saved = {name: sys.modules.get(name) for name in names}
    sys.modules.update({"bpy": fake_bpy, PACKAGE: package})
    try:
        load("registry", os.path.join(PLYNTH, "registry.py"))
        load("quality", os.path.join(PLYNTH, "quality", "__init__.py"), os.path.join(PLYNTH, "quality"))
        load("quality._common", os.path.join(PLYNTH, "quality", "_common.py"))
        return load("quality.transforms", os.path.join(PLYNTH, "quality", "transforms.py"))
    finally:
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module


# Returns a stand-in export context with objects at the origin and the given job params.
def context(params):
    obj = types.SimpleNamespace(name="SM_Flat_f1", parent=None, matrix_world=IDENTITY, get=lambda key, default=None: None)
    return types.SimpleNamespace(state={"meshes": [obj], "collision": []}, params=params)


class TransformsCheckTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.check = load_check()

    # The pass says repeated items share one mesh placed by their transform, as every export does.
    def test_pass_names_shared_meshes(self):
        answer = self.check.run(context({}))
        self.assertEqual(answer["status"], "pass")
        self.assertIn("Repeated items share one mesh in the file, placed by their transform.", answer["message"])
        self.assertNotIn("identity transform", answer["message"])

    # With sharing turned off every object keeps the identity transform, and the pass says so.
    def test_pass_without_sharing(self):
        answer = self.check.run(context({"shaping": {"share_repeats": False}}))
        self.assertEqual(answer["message"], "Every object has an identity transform and no parent.")


if __name__ == "__main__":
    unittest.main()
