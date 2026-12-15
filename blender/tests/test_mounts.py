"""The mount check of issue 293: finding the face a lamp is fixed by from plain geometry, the turns that put it in
place, and the cleanup and thumbnail jobs that run it. Every model is made by fixtures/mount_fixtures.py."""
import os
import sys

import bpy

from cleanup_helpers import CleanupTest
from plynth import mounts, scene

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures"))
import import_fixtures  # noqa: E402
import lamp_shapes  # noqa: E402
import mount_fixtures as fixtures  # noqa: E402


# Adds a made up lamp mesh to the scene as one object, each face with its material, so Bulb glows by its name.
def add_shape(name, shape):
    obj = import_fixtures.add_mesh(name, shape.points, [ids for ids, _ in shape.faces])
    names = shape.materials()
    for material in names:
        obj.data.materials.append(bpy.data.materials.new(material))
    for polygon, (_, material) in zip(obj.data.polygons, shape.faces):
        polygon.material_index = names.index(material)
    return obj


class MountRuleTests(CleanupTest):
    # Builds one fixture in an empty scene and runs the check for a kind.
    def check(self, kind_of_model, kind):
        import_fixtures.reset()
        fixtures.KINDS[kind_of_model]()
        return mounts.find(scene.scene_objects(), kind)

    # A pendant stored with its rose at the bottom is fixed by its bottom and turns half about Y.
    def test_upside_down_pendant(self):
        found = self.check("pendant_upside_down", "ceiling")
        self.assertEqual(found["face"], "bottom")
        self.assertEqual(found["turns"], [0, 180, 0])
        self.assertGreaterEqual(found["confidence"], mounts.APPLY_CONFIDENCE)
        self.assertIn("stem", found["reason"])

    # The same pendant the right way up needs no turn.
    def test_pendant_the_right_way_up(self):
        found = self.check("pendant", "ceiling")
        self.assertEqual(found["face"], "top")
        self.assertEqual(found["turns"], [0, 0, 0])

    # Without words, a glowing model with a stem is still found as a pendant, but less sure.
    def test_pendant_without_words(self):
        found = self.check("pendant_upside_down", "unknown")
        self.assertEqual(found["kind"], "ceiling")
        self.assertEqual(found["face"], "bottom")
        sure = self.check("pendant_upside_down", "ceiling")["confidence"]
        self.assertLess(found["confidence"], sure)

    # A light hung by three cables from a plain canopy bar to three glowing cups hangs by the bar, the end of the cables
    # furthest from the glow. Stored with the bar down, as the real led_triple_pendant is, it turns half about Y.
    def test_canopy_bar_and_glowing_cups(self):
        for shape, face, turns in ((lamp_shapes.canopy_pendant(), "top", [0, 0, 0]),
                                   (lamp_shapes.upside_down(lamp_shapes.canopy_pendant()), "bottom", [0, 180, 0])):
            with self.subTest(face=face):
                import_fixtures.reset()
                add_shape("lamp", shape)
                found = mounts.find(scene.scene_objects(), "ceiling")
                self.assertEqual(found["face"], face, found["reason"])
                self.assertEqual(found["turns"], turns)
                if any(turns):
                    self.assertGreaterEqual(found["confidence"], mounts.APPLY_CONFIDENCE)

    # A wall light is fixed by its largest flat face that does not glow, here its front, and turns about Z.
    def test_wall_light_back_plate(self):
        found = self.check("wall_light", "wall")
        self.assertEqual(found["face"], "front")
        self.assertEqual(found["turns"], [0, 0, 180])
        self.assertGreaterEqual(found["confidence"], mounts.APPLY_CONFIDENCE)

    # A floor lamp on its head stands on its wide base, which is at the top.
    def test_floor_lamp_base(self):
        found = self.check("floor_lamp_head_down", "stand")
        self.assertEqual(found["face"], "top")
        self.assertEqual(found["turns"], [0, 180, 0])

    # A stool on thin legs that does not glow is not taken for a pendant when no words say so.
    def test_stool_is_left_alone(self):
        found = self.check("stool", "unknown")
        self.assertIsNone(found["face"])
        self.assertEqual(found["turns"], [0, 0, 0])

    # The turns follow the same rule as core: wall items keep their top up, the others their front.
    def test_turn_rule(self):
        self.assertEqual(mounts.mount_turns("left", "wall"), [0, 0, 270])
        self.assertEqual(mounts.mount_turns("bottom", "wall"), [90, 0, 0])
        self.assertEqual(mounts.mount_turns("top", "stand"), [0, 180, 0])
        self.assertEqual(mounts.mount_turns("back", "unknown"), [0, 0, 0])
        for kind, target in mounts.EXPECTED.items():
            for face in mounts.FACES:
                turns = mounts.mount_turns(face, kind)
                self.assertEqual(mounts.turned(mounts.face_vector(face), turns), mounts.face_vector(target))

    # An Emission node or a glowing Principled BSDF counts as glowing; a plain one does not.
    def test_glowing_materials(self):
        import_fixtures.reset()
        self.assertTrue(mounts.glowing(fixtures.glow_material("A")))
        plain, principled = import_fixtures.new_material("B")
        self.assertFalse(mounts.glowing(plain))
        principled.inputs["Emission Strength"].default_value = 2.0
        principled.inputs["Emission Color"].default_value = (1.0, 0.8, 0.5, 1.0)
        self.assertTrue(mounts.glowing(plain))
        self.assertTrue(mounts.glowing(bpy.data.materials.new("lamp-emit")))
        self.assertFalse(mounts.glowing(None))


class MountJobTests(CleanupTest):
    # Writes a fixture and cleans it with a mount request.
    def clean(self, kind_of_model, mount):
        source = self.path("in", kind_of_model, "model.blend")
        fixtures.make(kind_of_model, source)
        result = self.cleanup(source, "blend", asset_id="lamp", mount=mount)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result

    # A sure ceiling lamp is turned before the pivot: the rose ends at the top and the box keeps its size.
    def test_cleanup_turns_a_sure_pendant(self):
        result = self.clean("pendant_upside_down", {"kind": "ceiling", "apply": True})
        mount = result["output"]["mount"]
        self.assertEqual(mount["face"], "top")
        self.assertEqual(mount["applied"], [0, 180, 0])
        self.assertEqual(mount["turns"], [0, 0, 0])
        self.assertAlmostEqual(result["output"]["size"]["height"], fixtures.PENDANT_HEIGHT, places=3)
        rose = next(obj for obj in self.open_asset() if obj.name.startswith("lamp") and len(obj.data.vertices) and
                    max(v.co.z for v in obj.data.vertices) > fixtures.PENDANT_HEIGHT - 1e-4 and
                    max(abs(v.co.x) for v in obj.data.vertices) < 0.07)
        self.assertLess(min(v.co.z for v in rose.data.vertices), fixtures.PENDANT_HEIGHT)

    # Without apply nothing is turned, the proposal is kept and its picture is rendered when asked for.
    def test_cleanup_only_proposes(self):
        preview = self.path("item", "mount_preview.png")
        result = self.clean("pendant_upside_down", {"kind": "ceiling", "apply": False, "preview_file": preview})
        mount = result["output"]["mount"]
        self.assertEqual(mount["face"], "bottom")
        self.assertEqual(mount["applied"], [0, 0, 0])
        self.assertEqual(mount["turns"], [0, 180, 0])
        self.assertEqual(mount["preview_file"], "mount_preview.png")
        self.assertTrue(os.path.isfile(preview))

    # A job without a mount request writes no mount.
    def test_no_request_no_mount(self):
        source = self.path("in", "pendant", "model.blend")
        fixtures.make("pendant", source)
        result = self.cleanup(source, "blend", asset_id="lamp")
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("mount", result["output"])

    # A bad mount request is a bad_job.
    def test_bad_request(self):
        source = self.path("in", "pendant", "model.blend")
        fixtures.make("pendant", source)
        result = self.cleanup(source, "blend", asset_id="lamp", mount={"kind": "floor"})
        self.assertEqual(result["error"]["code"], "bad_job")

    # The thumbnail job runs the check on a saved asset without changing it.
    def test_thumbnail_job_checks_a_saved_asset(self):
        self.clean("wall_light", {"kind": "wall", "apply": False})
        blend = self.path("item", "asset.blend")
        before = os.path.getmtime(blend)
        result = self.run_task("render_thumbnail", {
            "blend_file": blend, "output_file": self.path("check", "thumb.png"), "measure": False, "fbx_file": None,
            "thumbnail": {"render": False, "size": 64, "background": [0.0, 0.0, 0.0]},
            "mount": {"kind": "wall"}})
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertEqual(result["output"]["mount"]["face"], "front")
        self.assertIsNone(result["output"]["mount"]["preview_file"])
        self.assertEqual(os.path.getmtime(blend), before)
