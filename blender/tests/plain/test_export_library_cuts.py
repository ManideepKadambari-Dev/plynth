"""Tests that a library export writes its textures with the lossless cuts of a plain export (issue 182), in plain
Python with stand-ins for Blender and the texture writer: python -I test_export_library_cuts.py"""
import importlib.util
import os
import sys
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
PACKAGE = "plynth_library_cuts_stub"


class Recorder:
    # Records the calls the library export makes to the texture writer.
    def __init__(self):
        self.write_plan = []
        self.put_values = []
        self.raise_error = None


# Makes a stand-in module with the given attributes.
def module(name, **attributes):
    made = types.ModuleType(name)
    made.__dict__.update(attributes)
    return made


# Loads export_library.py with stand-ins for everything it imports and returns it with the recorder.
def load_library():
    recorder = Recorder()

    def write_plan(ctx, plan, folder, budget, lighten=True, channels=(), weight=None):
        if recorder.raise_error is not None:
            raise recorder.raise_error
        recorder.write_plan.append({"ctx": ctx, "plan": plan, "folder": folder, "budget": budget, "lighten": lighten,
                                    "channels": channels})
        for entry in plan:
            if entry.get("one_colour") and channels:
                ctx.state.setdefault("texture_constants", []).append((entry, (0.5, 0.5, 0.5, 1.0), tuple(channels)))
        return [{"file": entry["name"]} for entry in reversed(plan)]

    def put_values(materials, entry, value, channels):
        recorder.put_values.append((materials, entry["name"], value, channels))
        return False

    textures = module(PACKAGE + ".exporting.textures", plan_textures=lambda plan, prefix: ([dict(e) for e in plan["entries"]], []),
                      plan_orm=lambda plan, entries, prefix: [], fit_names=lambda entries, folder: None,
                      write_plan=write_plan, put_values=put_values)
    texture_budget = module(PACKAGE + ".exporting.texture_budget", merge_same_content=lambda entries, key: entries,
                            content_key=None)
    hidden_faces = module(PACKAGE + ".exporting.hidden_faces", is_translucent=lambda material, names: False)

    class WorkerError(Exception):
        def __init__(self, code, message):
            super().__init__(message)
            self.code = code

    package = module(PACKAGE)
    package.__path__ = [PLYNTH]
    tasks = module(PACKAGE + ".tasks")
    tasks.__path__ = [os.path.join(PLYNTH, "tasks")]
    exporting = module(PACKAGE + ".exporting", pascal=lambda text: text, sanitize=lambda text: text,
                       split_meshes=module("split_meshes"), texture_budget=texture_budget, textures=textures,
                       prepare=module("prepare"), profiles=module("profiles"))
    exporting.__path__ = []
    building = module(PACKAGE + ".building", assets=module("assets"), collision=module("collision"))
    building.__path__ = []
    # The name rules are plain Python, so the real module is used.
    names_spec = importlib.util.spec_from_file_location(PACKAGE + ".building.material_names",
                                                        os.path.join(PLYNTH, "building", "material_names.py"))
    material_names = importlib.util.module_from_spec(names_spec)
    names_spec.loader.exec_module(material_names)
    building.material_names = material_names
    exporters = module(PACKAGE + ".exporters", fbx=module("fbx"))
    exporters.__path__ = []
    registry_spec = importlib.util.spec_from_file_location(PACKAGE + ".registry", os.path.join(PLYNTH, "registry.py"))
    registry = importlib.util.module_from_spec(registry_spec)
    stubs = {
        "bpy": module("bpy"), "mathutils": module("mathutils", Matrix=object), PACKAGE: package,
        PACKAGE + ".tasks": tasks, PACKAGE + ".registry": registry, PACKAGE + ".shading": module(PACKAGE + ".shading"),
        PACKAGE + ".building": building, PACKAGE + ".building.assets": building.assets,
        PACKAGE + ".building.collision": building.collision, PACKAGE + ".building.material_names": material_names, PACKAGE + ".exporters": exporters,
        PACKAGE + ".exporters.fbx": exporters.fbx, PACKAGE + ".exporting": exporting,
        PACKAGE + ".exporting.textures": textures, PACKAGE + ".exporting.texture_budget": texture_budget,
        PACKAGE + ".exporting.hidden_faces": hidden_faces,
        PACKAGE + ".jobs": module(PACKAGE + ".jobs", WorkerError=WorkerError, progress=lambda *args: None),
    }
    saved = {name: sys.modules.get(name) for name in list(stubs) + [PACKAGE + ".tasks.export_library"]}
    sys.modules.update(stubs)
    try:
        registry_spec.loader.exec_module(registry)
        package.shading = stubs[PACKAGE + ".shading"]
        package.registry = registry
        spec = importlib.util.spec_from_file_location(PACKAGE + ".tasks.export_library",
                                                      os.path.join(PLYNTH, "tasks", "export_library.py"))
        library = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(library)
    finally:
        for name, saved_module in saved.items():
            if saved_module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = saved_module
    return library, recorder, WorkerError


class LibraryCutsTests(unittest.TestCase):
    def setUp(self):
        self.library, self.recorder, self.WorkerError = load_library()
        self.ctx = types.SimpleNamespace(state={}, params={})
        self.params = {"texture_budget": {"cap": 2048}, "texture_prefix": "T_", "output_folder": "C:/out",
                       "pack_orm": False, "id": "chair"}
        self.plan = {"entries": [{"name": "T_Chair_B.png", "one_colour": True}, {"name": "T_Chair_A.png"}]}

    # The textures go through the plain export's write_plan with the cuts on, the job's context and its budget.
    def test_cuts_are_on(self):
        files = self.library.write_textures(self.ctx, self.params, self.plan, False)
        self.assertEqual(len(self.recorder.write_plan), 1)
        call = self.recorder.write_plan[0]
        self.assertIs(call["ctx"], self.ctx)
        self.assertTrue(call["lighten"])
        self.assertEqual(call["budget"], {"cap": 2048})
        self.assertEqual(call["folder"], os.path.join("C:/out", "Textures"))
        self.assertEqual(call["channels"], ())
        self.assertEqual([entry["small"] for entry in call["plan"]], [False, False])
        self.assertEqual([item["file"] for item in files], ["T_Chair_A.png", "T_Chair_B.png"])
        self.assertEqual(self.recorder.put_values, [])

    # A one colour picture of a channel the mesh file keeps as a number becomes that number on the shader.
    def test_values_go_on_the_shader(self):
        self.library.write_textures(self.ctx, self.params, self.plan, True, ("opacity",))
        self.assertEqual(self.recorder.write_plan[0]["channels"], ("opacity",))
        self.assertEqual(len(self.recorder.put_values), 1)
        materials, name, _, channels = self.recorder.put_values[0]
        self.assertIs(materials, self.plan)
        self.assertEqual((name, channels), ("T_Chair_B.png", ("opacity",)))

    # A picture that cannot be written is an export_failed error, as before.
    def test_write_error(self):
        self.recorder.raise_error = OSError("disk full")
        with self.assertRaises(self.WorkerError) as caught:
            self.library.write_textures(self.ctx, self.params, self.plan, False)
        self.assertEqual(caught.exception.code, "export_failed")


if __name__ == "__main__":
    unittest.main()
