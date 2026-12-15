import os
import shutil
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import fake_engine  # noqa: E402
from plynth_unreal import assembly, components, ies_profiles  # noqa: E402


# A light component of the assembly, with or without an IES profile.
def component(ies=None, brightness=None):
    light = {"name": "Light_l1_1", "kind": "light", "light": "spot", "intensity_lm": 800.0, "color": [1.0, 0.9, 0.8],
             "radius": 4.0, "cast_shadows": True, "cone_angles": [15.0, 30.0], "fixture": "l1", "group": "props"}
    if ies is not None:
        light["ies"] = ies
    if brightness is not None:
        light["ies_brightness"] = brightness
    return light


class Template(fake_engine.Obj):
    # A light component template.
    pass


class Ctx:
    # A send whose files are in a folder.
    def __init__(self, folder):
        self.folder = folder

    # Returns the path of a file of the send.
    def source(self, relative):
        return self.folder + "/" + relative


class SpecTests(unittest.TestCase):
    # A light with a profile names it and the texture's path; one without has neither, so older specs stay the same.
    def test_light_spec_names_the_profile(self):
        spec = assembly.light_spec(component("downlight_wide", True), "props", None, [])
        self.assertEqual(spec["values"]["ies"], "downlight_wide")
        self.assertEqual(spec["values"]["ies_path"], "/Game/Plynth/IES/IES_downlight_wide")
        self.assertIs(spec["values"]["ies_brightness"], True)
        plain = assembly.light_spec(component(), "props", None, [])
        for key in ("ies", "ies_path", "ies_brightness"):
            self.assertNotIn(key, plain["values"])
        shaped = assembly.light_spec(component("pendant"), "props", None, [])
        self.assertIs(shaped["values"]["ies_brightness"], False)


class WriteTests(unittest.TestCase):
    # The template gets the profile's texture, and the brightness from lumens unless the profile's is asked for.
    def test_write_sets_the_texture(self):
        texture = object()
        template = Template()
        with mock.patch.object(ies_profiles.ue, "load", lambda path: texture if path.endswith("IES_pendant") else None):
            ies_profiles.write(template, {"ies": "pendant", "ies_path": ies_profiles.asset_path("pendant"), "ies_brightness": False})
        self.assertIs(template.props["ies_texture"], texture)
        self.assertIs(template.props["use_ies_brightness"], False)
        self.assertEqual(template.props["ies_brightness_scale"], 1.0)

    # A profile that is not in the project leaves the light as it is, with a warning.
    def test_missing_profile_warns(self):
        template = Template()
        warnings = []
        with mock.patch.object(ies_profiles.ue, "load", lambda path: None), \
                mock.patch.object(ies_profiles.ue, "warn", warnings.append):
            ies_profiles.write(template, {"ies": "gone"})
        self.assertNotIn("ies_texture", template.props)
        self.assertEqual(len(warnings), 1)
        self.assertIn("gone", warnings[0])

    # A light that no longer has a profile loses the old one; one that never had one is not touched.
    def test_no_profile_clears_an_old_one(self):
        template = Template(ies_texture=object(), use_ies_brightness=True)
        ies_profiles.write(template, {"light": "point"})
        self.assertIsNone(template.props["ies_texture"])
        self.assertIs(template.props["use_ies_brightness"], False)
        untouched = Template()
        ies_profiles.write(untouched, {"light": "point"})
        self.assertEqual(untouched.props, {})

    # write_light passes the profile on.
    def test_write_light_sets_the_profile(self):
        texture = object()
        template = Template()
        template.set_light_color = lambda color, update: None
        values = {"light": "spot", "lumens": 800.0, "radius": 400.0, "shadows": True, "color": [1.0, 1.0, 1.0], "outer": 30.0,
                  "inner": 15.0, "ies": "downlight_wide", "ies_path": ies_profiles.asset_path("downlight_wide"), "ies_brightness": True}
        with mock.patch.object(ies_profiles.ue, "load", lambda path: texture):
            components.write_light(template, values)
        self.assertIs(template.props["ies_texture"], texture)
        self.assertIs(template.props["use_ies_brightness"], True)


class ImportTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp(prefix="plynth-ies-")

    def tearDown(self):
        shutil.rmtree(self.folder, ignore_errors=True)

    # Makes a file in the send's IES folder.
    def profile(self, name):
        os.makedirs(os.path.join(self.folder, "IES"), exist_ok=True)
        with open(os.path.join(self.folder, "IES", name), "w", encoding="utf-8") as handle:
            handle.write("IESNA:LM-63-2002\nTILT=NONE\n")

    # Only .ies files count, sorted, and a send without the folder has none.
    def test_names_in(self):
        self.assertEqual(ies_profiles.names_in(os.path.join(self.folder, "IES")), [])
        self.profile("pendant.ies")
        self.profile("downlight_wide.ies")
        self.profile("notes.txt")
        self.assertEqual(ies_profiles.names_in(os.path.join(self.folder, "IES")), ["downlight_wide", "pendant"])

    # Each profile is imported into the shared folder; one that does not import is left out with a warning.
    def test_import_all(self):
        self.profile("pendant.ies")
        self.profile("broken.ies")
        calls = []
        warnings = []

        # Imports the pendant and fails the broken one.
        def run_task(filename, folder, name, options=None, factory=None):
            calls.append((filename, folder, name))
            if "broken" in filename:
                raise RuntimeError("not a profile")
            return [folder + "/" + name]

        with mock.patch.object(ies_profiles.importing, "run_task", run_task), \
                mock.patch.object(ies_profiles.ue, "make_folder", lambda path: None), \
                mock.patch.object(ies_profiles.ue, "exists", lambda path: False), \
                mock.patch.object(ies_profiles.ue, "warn", warnings.append):
            made = ies_profiles.import_all(Ctx(self.folder.replace("\\", "/")))
        self.assertEqual(made, {"pendant": "/Game/Plynth/IES/IES_pendant"})
        self.assertEqual([c[2] for c in calls], ["IES_broken", "IES_pendant"])
        self.assertEqual(calls[1][1], "/Game/Plynth/IES")
        self.assertEqual(len(warnings), 1)
        self.assertIn("broken", warnings[0])


if __name__ == "__main__":
    unittest.main()
