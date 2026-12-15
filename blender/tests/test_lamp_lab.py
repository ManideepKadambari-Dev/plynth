"""Issue 296: the lamp lab's lamps and small made up lamp parts through the cleanup job, which must find each lamp's
mounting face (issue 293) and the pieces of its bulbs (issue 294), and a small night render of each lab lamp on a
ceiling, a wall or a floor, whose bulb must stand out bright. With PLYNTH_RENDER_FOLDER set the night pictures are
kept there to look at.
"""
import json
import math
import os
import shutil
import statistics
import unittest

import bpy
from mathutils import Vector

import lamp_shapes
from cleanup_helpers import CleanupTest
from helpers import REPO_FOLDER
from plynth import scene, thumbnail
from plynth.building.assets import make_glow
from plynth.building.lights import spot_light

MODELS = os.path.join(REPO_FOLDER, "samples", "models")
LAB_FILE = os.path.join(REPO_FOLDER, "samples", "projects", "lamp-lab", "lamps.json")
RENDER_FOLDER_NAME = "PLYNTH_RENDER_FOLDER"
BULB = "Bulb"
# What core's kMountApplyConfidence is: the import turns a lamp only when it is at least this sure.
APPLY_CONFIDENCE = 0.6
# The night scene: a room 2.8 m high, dark sky, the bulb glowing and a small light at it, the picture darkened so the
# lit room does not burn to white while the glowing bulb still does.
ROOM_HEIGHT = 2.8
ROOM_HALF = 2.0
GLOW = {"colour": (1.0, 0.9, 0.8), "strength": 8.0}
LIGHT_WATTS = 1.0
EXPOSURE = -2.0
PICTURE_SIZE = 256
FIELD_OF_VIEW = 40.0
# The bulb's middle must be nearly white and clearly brighter than a ring round it.
BULB_BRIGHT = 0.9
RING_SHARE = 0.85


# Reads the lamp lab's expectations.
def lab_lamps():
    with open(LAB_FILE, "r", encoding="utf-8") as handle:
        return json.load(handle)["lamps"]


# Returns the pieces of the bulb material in a cleanup output, or an empty list.
def bulb_pieces(output):
    for entry in output.get("pieces") or []:
        if entry["material"] == BULB or entry["material"].startswith(BULB + "."):
            return entry["pieces"]
    return []


# Adds a flat grey four cornered face to the scene.
def add_face(name, corners, material):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([tuple(c) for c in corners], [], [(0, 1, 2, 3)])
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Builds the room round a lamp at the origin by how it is fixed: a ceiling at its top, a wall at its back or a floor at
# its bottom, with the other two surfaces a room's height or depth away.
def build_room(kind, low, high):
    grey = bpy.data.materials.new("Room")
    grey.diffuse_color = (0.5, 0.5, 0.5, 1.0)
    h = ROOM_HALF
    if kind == "ceiling":
        top, bottom, back = high.z, high.z - ROOM_HEIGHT, h
    elif kind == "wall":
        top, bottom, back = low.z + 1.2, low.z - 1.6, high.y
    else:
        top, bottom, back = low.z + ROOM_HEIGHT, low.z, high.y + 0.8
    add_face("Ceiling", [(-h, back - 2 * h, top), (h, back - 2 * h, top), (h, back, top), (-h, back, top)], grey)
    add_face("Floor", [(-h, back - 2 * h, bottom), (-h, back, bottom), (h, back, bottom), (h, back - 2 * h, bottom)], grey)
    add_face("Wall", [(-h, back, bottom), (-h, back, top), (h, back, top), (h, back, bottom)], grey)


# Returns the light Plynth makes at a bulb piece: a rect light over a flat piece shining out of its flat side, else a
# point light at its middle.
def bulb_light(piece, number):
    sizes = piece["size"]
    order = sorted(range(3), key=lambda axis: -sizes[axis])
    thin = order[2]
    light = {"id": "lamp", "position": piece["centre"], "power": LIGHT_WATTS, "colour": GLOW["colour"],
             "type": "point", "facing": (0.0, 0.0, -1.0), "angle": 60.0}
    if sizes[thin] < 0.25 * sizes[order[1]]:
        facing = [0.0, 0.0, 0.0]
        facing[thin] = -1.0 if thin == 2 else (1.0 if piece["centre"][thin] > 0.0 else -1.0)
        light.update({"type": "rect", "facing": tuple(facing), "width": max(sizes[order[0]], 0.01),
                      "height": max(sizes[order[1]], 0.01)})
    obj = spot_light(light, "Lamp_%02d" % number)
    bpy.context.scene.collection.objects.link(obj)


# Reads a picture's brightness (0 to 1) at each pixel, as rows from the bottom.
def brightness(path):
    image = bpy.data.images.load(path)
    try:
        width, height = image.size
        values = list(image.pixels)
    finally:
        bpy.data.images.remove(image)
    rows = []
    for y in range(height):
        start = y * width * 4
        rows.append([0.2126 * values[start + x * 4] + 0.7152 * values[start + x * 4 + 1] + 0.0722 * values[start + x * 4 + 2]
                     for x in range(width)])
    return rows


# Measures the middle of a picture whose camera looks at a bulb: the median brightness of a disc on the bulb and of a
# ring round it. radius is the bulb's half size seen from the camera, in pixels.
def bulb_contrast(rows, radius):
    height, width = len(rows), len(rows[0])
    cx, cy = (width - 1) / 2.0, (height - 1) / 2.0
    inner = max(1.5, 0.5 * radius)
    ring_from = max(2.0 * radius, inner + 3.0)
    ring_to = ring_from * 1.5 + 3.0
    disc, ring = [], []
    for y in range(height):
        for x in range(width):
            d = math.hypot(x - cx, y - cy)
            if d <= inner:
                disc.append(rows[y][x])
            elif ring_from <= d <= ring_to:
                ring.append(rows[y][x])
    return statistics.median(disc), statistics.median(ring)


class LampLabTests(CleanupTest):
    # Copies a sample lamp folder and cleans it with the mount request, and returns the result.
    def clean_lamp(self, asset, kind, apply):
        target = self.path("in", asset)
        shutil.copytree(os.path.join(MODELS, asset), target)
        return self.cleanup(os.path.join(target, asset + ".obj"), "obj", asset_id=asset,
                            mount={"kind": kind, "apply": apply})

    # Writes a made up mesh as an OBJ file, cleans it with the mount request and returns the result.
    def clean_mesh(self, name, mesh, kind, apply=False):
        folder = self.path("in", name)
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(folder, name + ".mtl"), "w", encoding="utf-8") as handle:
            handle.write(lamp_shapes.mtl_text(mesh))
        with open(os.path.join(folder, name + ".obj"), "w", encoding="utf-8") as handle:
            handle.write(lamp_shapes.obj_text(mesh, name + ".mtl"))
        return self.cleanup(os.path.join(folder, name + ".obj"), "obj", asset_id=name, mount={"kind": kind, "apply": apply})

    # Checks a cleanup result and gives its output.
    def output_of(self, result):
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertIn("mount", result["output"])
        return result["output"]

    # The mount check finds the face each lab lamp is fixed by in its file, and the turns it proposes put that face where
    # the lamp's kind needs it. Without apply it turns nothing.
    def test_lab_lamps_stored_faces(self):
        for lamp in lab_lamps():
            with self.subTest(lamp=lamp["item"]):
                self.setUp()
                mount = self.output_of(self.clean_lamp(lamp["asset"], lamp["kind"], False))["mount"]
                self.assertEqual(mount["kind"], lamp["kind"])
                self.assertEqual(mount["face"], lamp["stored_face"], mount["reason"])
                self.assertEqual(lamp_shapes.turned_face(mount["face"], mount["turns"]),
                                 lamp_shapes.EXPECTED_FACE[lamp["kind"]])
                self.assertEqual(mount["applied"], [0, 0, 0])

    # With apply the two lamps stored the wrong way round are turned at import, and come out with their bulbs where
    # their upright twins have them.
    def test_lab_lamps_turned_at_import(self):
        for lamp in lab_lamps():
            if lamp["stored_face"] == lamp_shapes.EXPECTED_FACE[lamp["kind"]]:
                continue
            with self.subTest(lamp=lamp["item"]):
                self.setUp()
                output = self.output_of(self.clean_lamp(lamp["asset"], lamp["kind"], True))
                mount = output["mount"]
                self.assertGreaterEqual(mount["confidence"], APPLY_CONFIDENCE)
                self.assertNotEqual(mount["applied"], [0, 0, 0])
                self.assertEqual(mount["face"], lamp_shapes.EXPECTED_FACE[lamp["kind"]])
                self.assertEqual(mount["turns"], [0, 0, 0])
                found = bulb_pieces(output)
                self.assertEqual(len(found), len(lamp["asset_bulbs"]))
                for piece, wanted in zip(found, lamp["asset_bulbs"]):
                    for axis in range(3):
                        self.assertAlmostEqual(piece["centre"][axis], wanted["centre"][axis], delta=0.01)

    # Each lab lamp's bulb material is measured as the separate bulbs the lab expects, of their sizes.
    def test_lab_lamps_bulb_pieces(self):
        for lamp in lab_lamps():
            with self.subTest(lamp=lamp["item"]):
                self.setUp()
                found = bulb_pieces(self.output_of(self.clean_lamp(lamp["asset"], lamp["kind"], True)))
                self.assertEqual(len(found), len(lamp["asset_bulbs"]))
                for piece, wanted in zip(found, lamp["asset_bulbs"]):
                    self.assertEqual(sorted(round(v, 3) for v in piece["size"]),
                                     sorted(round(v, 3) for v in wanted["size"]))

    # The mount check on made up parts: a pendant's canopy plate at the end of its stem, the same upside down, a wall
    # light's back plate, the same with its plate down, a downlight's trim, a tube's batten, a light hung by three cables
    # and the same upside down, and a wall spot stored with its base disc down.
    def test_made_up_mounts(self):
        cases = [
            ("stem_with_plate", lamp_shapes.stem_with_plate(), "ceiling", "top"),
            ("stem_upside_down", lamp_shapes.upside_down(lamp_shapes.stem_with_plate()), "ceiling", "bottom"),
            ("wall_plate", lamp_shapes.wall_plate(), "wall", "back"),
            ("wall_plate_down", lamp_shapes.back_down(lamp_shapes.wall_plate()), "wall", "bottom"),
            ("flat_panel", lamp_shapes.flat_panel(), "ceiling", "top"),
            ("long_bar", lamp_shapes.long_bar(), "ceiling", "top"),
            ("triple_pendant", lamp_shapes.triple_pendant(), "ceiling", "top"),
            ("triple_upside_down", lamp_shapes.upside_down(lamp_shapes.triple_pendant()), "ceiling", "bottom"),
            ("wall_spot", lamp_shapes.wall_spot(), "wall", "bottom"),
        ]
        for name, mesh, kind, face in cases:
            with self.subTest(shape=name):
                self.setUp()
                mount = self.output_of(self.clean_mesh(name, mesh, kind))["mount"]
                self.assertEqual(mount["face"], face, mount["reason"])

    # A lone round bulb has no face to be fixed by, so the import never turns it.
    def test_round_bulb_is_not_turned(self):
        mount = self.output_of(self.clean_mesh("sphere_bulb", lamp_shapes.sphere_bulb(), "ceiling", True))["mount"]
        self.assertEqual(mount["applied"], [0, 0, 0])
        self.assertTrue(mount["face"] is None or mount["confidence"] < APPLY_CONFIDENCE)

    # The bulbs of made up parts are measured as their separate pieces.
    def test_made_up_bulb_pieces(self):
        cases = [("sphere_bulb", lamp_shapes.sphere_bulb(), 1), ("long_bar", lamp_shapes.long_bar(), 1),
                 ("flat_panel", lamp_shapes.flat_panel(), 1), ("three_bulbs", lamp_shapes.three_bulbs(), 3)]
        for name, mesh, count in cases:
            with self.subTest(shape=name):
                self.setUp()
                self.assertEqual(len(bulb_pieces(self.output_of(self.clean_mesh(name, mesh, "ceiling")))), count)

    # Renders a lab lamp at night in a room fixed the way it is meant to be, looking at its first bulb from the lab's
    # camera place, and returns the picture's path, the median brightness on the bulb and round it.
    def night_picture(self, lamp):
        output = self.output_of(self.clean_lamp(lamp["asset"], lamp["kind"], True))
        bulbs = bulb_pieces(output)
        self.assertTrue(bulbs)
        objects = self.open_asset()
        low, high = scene.world_bounds(scene.mesh_objects(objects))
        build_room(lamp["kind"], low, high)
        for mat in bpy.data.materials:
            if (mat.name == BULB or mat.name.startswith(BULB + ".")) and mat.use_nodes:
                make_glow(mat, GLOW)
        for number, piece in enumerate(bulbs):
            bulb_light(piece, number)
        world = bpy.data.worlds.new("Night")
        world.color = (0.0, 0.0, 0.0)
        bpy.context.scene.world = world
        # The lab's camera is in plan axes, whose y runs down the plan: the asset's front, Blender's minus y.
        offset = Vector((lamp["camera"][0], -lamp["camera"][1], lamp["camera"][2]))
        target = Vector(bulbs[0]["centre"])
        camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
        camera.data.angle = math.radians(FIELD_OF_VIEW)
        camera.location = target + offset
        camera.rotation_euler = (-offset).to_track_quat("-Z", "Y").to_euler()
        bpy.context.scene.collection.objects.link(camera)
        bpy.context.scene.camera = camera
        folder = os.environ.get(RENDER_FOLDER_NAME) or self.path("pictures")
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, "lamp_lab_%s_night.png" % lamp["item"])
        thumbnail.configure_output(PICTURE_SIZE, path)
        bpy.context.scene.view_settings.exposure = EXPOSURE
        thumbnail.render_with_eevee()
        sizes = sorted(bulbs[0]["size"])
        seen = (sizes[1] / 2.0) / offset.length / math.tan(math.radians(FIELD_OF_VIEW) / 2.0) * (PICTURE_SIZE / 2.0)
        on, around = bulb_contrast(brightness(path), seen)
        return path, on, around

    # At night every lab lamp's bulb glows near white and brighter than what is round it.
    def test_night_pictures(self):
        for lamp in lab_lamps():
            with self.subTest(lamp=lamp["item"]):
                self.setUp()
                path, on, around = self.night_picture(lamp)
                self.assertTrue(os.path.isfile(path))
                self.assertGreaterEqual(on, BULB_BRIGHT, "%s: bulb %.2f" % (path, on))
                self.assertLessEqual(around, RING_SHARE * on, "%s: bulb %.2f, round it %.2f" % (path, on, around))


if __name__ == "__main__":
    unittest.main()
