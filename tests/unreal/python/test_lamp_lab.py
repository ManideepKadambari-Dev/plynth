import json
import os
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal", "tests", "PlynthLinkTest", "Content",
                                "Python"))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import plynth_lamp_lab as lab  # noqa: E402
from plynth_unreal import screenshot, ue  # noqa: E402

LAMPS_FILE = os.path.join(HERE, "..", "..", "..", "samples", "projects", "lamp-lab", "lamps.json")


# Packs one PNG chunk.
def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


# Writes an 8 bit PNG of the given rows of pixels, each row with its own filter, and returns its path.
def write_png(folder, rows, filters, channels=3):
    height, width = len(rows), len(rows[0])
    raw = bytearray()
    previous = bytearray(width * channels)
    for row, kind in zip(rows, filters):
        plain = bytearray(v for pixel in row for v in (pixel + (255,) if channels == 4 else pixel))
        raw.append(kind)
        raw += filtered(kind, plain, previous, channels)
        previous = plain
    header = struct.pack(">IIBBBBB", width, height, 8, 2 if channels == 3 else 6, 0, 0, 0)
    path = os.path.join(folder, "picture.png")
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw)))
                     + chunk(b"IEND", b""))
    return path


# Applies a PNG filter to one row, as an encoder does.
def filtered(kind, row, previous, step):
    out = bytearray(len(row))
    for i in range(len(row)):
        left = row[i - step] if i >= step else 0
        up = previous[i]
        corner = previous[i - step] if i >= step else 0
        if kind == 0:
            guess = 0
        elif kind == 1:
            guess = left
        elif kind == 2:
            guess = up
        elif kind == 3:
            guess = (left + up) // 2
        else:
            p = left + up - corner
            a, b, c = abs(p - left), abs(p - up), abs(p - corner)
            guess = left if a <= b and a <= c else (up if b <= c else corner)
        out[i] = (row[i] - guess) & 0xFF
    return out


# What a glowing bulb measures: bright at night, bright by its glow alone, dark with its glow off.
GLOWING = (255.0, 250.0, 15.0)


# A box round a middle point with a half size, in centimetres.
def box(centre, half):
    return ([c - half for c in centre], [c + half for c in centre])


class PngTests(unittest.TestCase):
    # Rows written with each of the five PNG filters read back as they were, for RGB and RGBA.
    def test_every_filter(self):
        rows = [[((x * 37 + y * 11) % 256, (x * 5) % 256, (y * 70) % 256) for x in range(6)] for y in range(5)]
        for channels in (3, 4):
            with tempfile.TemporaryDirectory() as folder:
                path = write_png(folder, rows, [0, 1, 2, 3, 4], channels)
                width, height, read = lab.read_png(path)
                self.assertEqual((width, height), (6, 5))
                self.assertEqual(read, rows)

    # A file that is not a PNG is refused.
    def test_not_png(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "picture.png")
            with open(path, "wb") as handle:
                handle.write(b"not a picture")
            with self.assertRaises(ValueError):
                lab.read_png(path)


class MeasureTests(unittest.TestCase):
    # A point straight ahead shows in the middle of the picture, one to the camera's right (Unreal's y when looking
    # along x) right of it, one above it higher up, and one behind the camera nowhere.
    def test_project(self):
        eye, target = (0.0, 0.0, 0.0), (100.0, 0.0, 0.0)
        focal = 640.0 / lab.math.tan(lab.math.radians(lab.FIELD_OF_VIEW) / 2.0)
        x, y = lab.project((100.0, 0.0, 0.0), eye, target)
        self.assertAlmostEqual(x, 639.5)
        self.assertAlmostEqual(y, 359.5)
        x, y = lab.project((100.0, 10.0, 0.0), eye, target)
        self.assertAlmostEqual(x, 639.5 + 0.1 * focal)
        x, y = lab.project((100.0, 0.0, 10.0), eye, target)
        self.assertAlmostEqual(y, 359.5 - 0.1 * focal)
        self.assertIsNone(lab.project((-10.0, 0.0, 0.0), eye, target))

    # A camera looking up from below at an angle, as the lab's do, sees its target in the middle, and a bulb beside
    # the target to the side it is on.
    def test_project_looking_up(self):
        target = (465.0, 220.0, 238.0)
        eye = (465.0, 340.0, 148.0)
        x, y = lab.project(target, eye, target)
        self.assertAlmostEqual(x, 639.5)
        self.assertAlmostEqual(y, 359.5)
        # Looking along minus y, the camera's right is plus x.
        x, _ = lab.project((440.0, 220.0, 238.0), eye, target)
        self.assertLess(x, 639.5 - 100.0)
        _, y = lab.project((465.0, 220.0, 250.0), eye, target)
        self.assertLess(y, 359.5)

    # A bulb off the middle of the picture is measured where it shows, not at the middle: a picture with a bright
    # square where the bulb's box shows and a dark middle reads bright for the bulb.
    def test_bulb_measured_where_it_shows(self):
        width, height, view = 64, 36, 40.0
        eye, target = (0.0, 0.0, 0.0), (100.0, 0.0, 0.0)
        bulb = box((100.0, 20.0, 5.0), 3.0)
        middle, across, down = lab.projected_box(bulb, eye, target, width, height, view)
        rows = [[(250, 250, 250) if abs(x - middle[0]) <= across / 2.0 and abs(y - middle[1]) <= down / 2.0
                 else (10, 10, 10) for x in range(width)] for y in range(height)]
        self.assertLess(lab.disc_brightness(width, height, rows, ((width - 1) / 2.0, (height - 1) / 2.0), 1.5), 50.0)
        self.assertGreater(lab.bulb_brightness(width, height, rows, bulb, eye, target, view), lab.BULB_BRIGHT)

    # A bulb outside the picture or behind the camera has no measure.
    def test_bulb_not_in_picture(self):
        rows = [[(250, 250, 250)] * 64 for _ in range(36)]
        eye, target = (0.0, 0.0, 0.0), (100.0, 0.0, 0.0)
        self.assertIsNone(lab.bulb_brightness(64, 36, rows, box((100.0, 300.0, 0.0), 3.0), eye, target))
        self.assertIsNone(lab.bulb_brightness(64, 36, rows, box((-100.0, 0.0, 0.0), 3.0), eye, target))

    # A glowing bulb beside a wall its light makes as bright passes: the wall round it does not count, its glow does.
    def test_bulb_by_a_lit_wall(self):
        self.assertIsNone(lab.bulb_fault(255.0, 255.0, 20.0))

    # A bulb that is bright only because light falls on it fails: dim by its glow alone, or as bright with it off.
    def test_bulb_without_glow(self):
        self.assertIn("glow alone", lab.bulb_fault(255.0, 40.0, 30.0))
        self.assertIn("glow off", lab.bulb_fault(255.0, 255.0, 200.0))

    # A bulb dim at night or out of a picture fails.
    def test_dim_or_unseen_bulb(self):
        self.assertIn("dim at night", lab.bulb_fault(90.0, 255.0, 10.0))
        self.assertEqual(lab.bulb_fault(None, 255.0, 10.0), "not in the picture")


class BulbBoxTests(unittest.TestCase):
    # Triangles that touch are one bulb, triangles apart are separate bulbs.
    def test_boxes(self):
        first = [(0.0, 0.0, 0.0), (4.0, 0.0, 0.0), (0.0, 4.0, 4.0)]
        second = [(4.0, 0.0, 0.0), (8.0, 0.0, 0.0), (8.0, 4.0, 4.0)]
        apart = [(30.0, 0.0, 0.0), (34.0, 0.0, 0.0), (30.0, 4.0, 4.0)]
        boxes = lab.bulb_boxes([first, second, apart])
        self.assertEqual(len(boxes), 2)
        self.assertEqual(sorted(b[1][0] - b[0][0] for b in boxes), [4.0, 8.0])

    # A point counts as inside a box within the margin.
    def test_inside(self):
        b = box((0.0, 0.0, 0.0), 4.0)
        self.assertTrue(lab.inside((5.5, 0.0, 0.0), b))
        self.assertFalse(lab.inside((6.5, 0.0, 0.0), b))


class PlaceLampTests(unittest.TestCase):
    LAMP = {"item": "three", "bulbs": [{"centre": [4.65, 2.2, 2.38], "size": [0.08, 0.08, 0.08]},
                                       {"centre": [4.9, 2.2, 2.38], "size": [0.08, 0.08, 0.08]},
                                       {"centre": [5.15, 2.2, 2.38], "size": [0.08, 0.08, 0.08]}],
            "camera": [0.0, 1.2, -0.9]}

    # Three bulbs in place, each with its light, pass.
    def test_every_bulb_has_its_light(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0)),
                  ("far", (100.0, 100.0, 250.0))]
        placed = lab.place_lamp(self.LAMP, boxes, lights)
        self.assertEqual(placed["held"], [["a"], ["b"], ["c"]])
        self.assertEqual(placed["outside"], [])
        entry = lab.lamp_entry(placed, {}, [GLOWING] * 3)
        self.assertTrue(entry["passed"], entry["note"])
        self.assertEqual([bulb["centre"][0] for bulb in entry["measured"]], [465.0, 490.0, 515.0])

    # One light for three bulbs, sitting above them on the bar: two bulbs are dark and the light is outside.
    def test_one_light_on_the_bar(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [("bar", (490.0, 220.0, 251.0))])
        entry = lab.lamp_entry(placed, {}, [GLOWING] * 3)
        self.assertFalse(entry["passed"])
        self.assertEqual(entry["without_light"], 3)
        self.assertEqual(entry["lights_outside"], ["bar"])

    # A pendant hanging upside down has its bulb far from where the lab expects it.
    def test_bulb_not_where_expected(self):
        boxes = [box((465.0, 220.0, 275.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [])
        entry = lab.lamp_entry(placed, {}, [None] * 3)
        self.assertEqual(entry["missing"], 3)
        self.assertFalse(entry["passed"])

    # One bulb that does not glow fails the lamp even when everything is in place, and the note names it.
    def test_one_bulb_without_glow(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0))]
        placed = lab.place_lamp(self.LAMP, boxes, lights)
        entry = lab.lamp_entry(placed, {}, [GLOWING, (240.0, 30.0, 20.0), GLOWING])
        self.assertFalse(entry["passed"])
        self.assertIn("bulb 2", entry["note"])
        self.assertEqual([bulb["note"] == "ok" for bulb in entry["measured"]], [True, False, True])

    # One box for the whole lamp, as when the bulb slot's triangles take in the bar too, stands for one bulb only and
    # is too big to be a bulb, so the lamp fails instead of three bulbs sharing it.
    def test_one_box_for_three_bulbs(self):
        whole = ([460.0, 214.0, 234.0], [520.0, 226.0, 280.0])
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0))]
        placed = lab.place_lamp(self.LAMP, [whole], lights)
        self.assertEqual(sum(1 for found in placed["found"] if found is not None), 1)
        entry = lab.lamp_entry(placed, {}, [GLOWING] * 3)
        self.assertFalse(entry["passed"])
        self.assertEqual(entry["missing"], 2)
        self.assertEqual(entry["too_big"], 1)

    # Each found bulb goes to the expected bulb nearest it, even when another expected bulb comes first in the list.
    def test_nearest_bulb_wins(self):
        boxes = [box((490.0, 220.0, 238.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [])
        self.assertEqual([found is not None for found in placed["found"]], [False, True, False])

    # A box a little bigger than the lab's bulb is still the bulb; one much bigger is not.
    def test_too_big(self):
        size = [0.08, 0.08, 0.08]
        self.assertFalse(lab.too_big(box((0.0, 0.0, 0.0), 5.0), size))
        self.assertTrue(lab.too_big(box((0.0, 0.0, 0.0), 8.0), size))
        self.assertFalse(lab.too_big(([0.0, 0.0, 0.0], [3.0, 116.0, 3.0]), [1.16, 0.03, 0.03]))

    # Every lamp of the lab can be placed from its own file.
    def test_lab_file(self):
        with open(LAMPS_FILE, encoding="utf-8") as handle:
            lamps = json.load(handle)["lamps"]
        for lamp in lamps:
            boxes = [([(c - h / 2.0) * lab.CM for c, h in zip(bulb["centre"], bulb["size"])],
                      [(c + h / 2.0) * lab.CM for c, h in zip(bulb["centre"], bulb["size"])]) for bulb in lamp["bulbs"]]
            lights = [(str(i), tuple(v * lab.CM for v in bulb["centre"])) for i, bulb in enumerate(lamp["bulbs"])]
            placed = lab.place_lamp(lamp, boxes, lights)
            entry = lab.lamp_entry(placed, {}, [GLOWING] * len(lamp["bulbs"]))
            self.assertTrue(entry["passed"], "%s: %s" % (lamp["item"], entry["note"]))


# One material slot of a stand-in mesh: its name, its imported name and the material on it.
def slot(name, imported, material):
    return unreal.Plain(material_slot_name=name, imported_material_slot_name=imported,
                        material_interface=unreal.Plain(name=material))


# One triangle spanning a box of the sample chandelier, given in metres, as centimetres.
def triangle_of(x, y, z):
    return [(x[0] * 100.0, y[0] * 100.0, z[0] * 100.0), (x[1] * 100.0, y[0] * 100.0, z[0] * 100.0),
            (x[1] * 100.0, y[1] * 100.0, z[1] * 100.0)]


# The sample chandelier's metal and its three bulbs (samples/models/make_sample_models.py CHANDELIER_BOXES).
METAL = [triangle_of(x, y, z) for x, y, z in [((0.24, 0.36), (0.00, 0.12), (0.57, 0.60)),
                                              ((0.29, 0.31), (0.05, 0.07), (0.30, 0.57)),
                                              ((0.00, 0.60), (0.04, 0.08), (0.28, 0.30)),
                                              ((0.03, 0.07), (0.04, 0.08), (0.22, 0.28)),
                                              ((0.28, 0.32), (0.04, 0.08), (0.22, 0.28)),
                                              ((0.53, 0.57), (0.04, 0.08), (0.22, 0.28))]]
BULBS = [triangle_of(x, (0.02, 0.10), (0.14, 0.22)) for x in [(0.01, 0.09), (0.26, 0.34), (0.51, 0.59)]]


class Vertex:
    # Holds the number of one source vertex.
    def __init__(self, number):
        self.id_value = number


class Description:
    # A source mesh of polygon groups, each a slot name (or None for a mesh that cannot tell) and its triangles.
    def __init__(self, groups, named=True):
        self.groups = groups
        self.points = []
        self.triangles = []
        for _, triangles in groups:
            for triangle in triangles:
                self.triangles.append([len(self.points) + k for k in range(3)])
                self.points.extend(triangle)
        if not named:
            self.get_polygon_group_material_slot_name = None

    # Returns how many polygon groups there are.
    def get_polygon_group_count(self):
        return len(self.groups)

    # True for a group that exists.
    def is_polygon_group_valid(self, group_id):
        return group_id.values["id_value"] < len(self.groups)

    # Returns the slot name a group carries.
    def get_polygon_group_material_slot_name(self, group_id):
        return self.groups[group_id.values["id_value"]][0]

    # Returns a group's polygons, one triangle each.
    def get_polygon_group_polygons(self, group_id):
        first = sum(len(t) for _, t in self.groups[:group_id.values["id_value"]])
        return list(range(first, first + len(self.groups[group_id.values["id_value"]][1])))

    # Returns the triangles of a polygon.
    def get_polygon_triangles(self, polygon):
        return [polygon]

    # Returns the corners of a triangle.
    def get_triangle_vertices(self, triangle):
        return [Vertex(number) for number in self.triangles[triangle]]

    # Returns where a vertex is.
    def get_vertex_position(self, vertex):
        return unreal.Vector(*self.points[vertex.id_value])


class Mesh:
    # A static mesh with its slots, the slot each drawn section uses, and its source groups. The drawn sections hold
    # the same triangles as the groups, in order.
    def __init__(self, slots, sections, description):
        self.slots, self.sections, self.description = slots, sections, description

    # Returns a property of the mesh.
    def get_editor_property(self, name):
        return {"static_materials": self.slots}[name]

    # Returns how many sections a level of detail draws.
    def get_num_sections(self, lod):
        return len(self.sections)

    # Returns the source of a level of detail.
    def get_static_mesh_description(self, lod):
        return self.description


class Tools:
    # Returns the slot a section of the stand-in mesh draws with.
    @staticmethod
    def get_lod_material_slot(mesh, lod, section):
        return mesh.sections[section]


class Sections:
    # Returns the vertices and indices of one drawn section of the stand-in mesh.
    @staticmethod
    def get_section_from_static_mesh(mesh, lod, section):
        triangles = mesh.description.groups[section][1]
        vertices = [unreal.Vector(*corner) for triangle in triangles for corner in triangle]
        return vertices, list(range(len(vertices)))


class Places:
    # Returns a point moved by a transform, here none at all.
    @staticmethod
    def transform_location(transform, point):
        return point


class Component:
    # One mesh component of an actor.
    def __init__(self, mesh):
        self.mesh = mesh

    # Returns a property of the component.
    def get_editor_property(self, name):
        return {"static_mesh": self.mesh}[name]

    # Returns where the component is.
    def get_world_transform(self):
        return unreal.Transform()


class Actor:
    # An actor holding one mesh component.
    def __init__(self, mesh):
        self.component = Component(mesh)

    # Returns the actor's mesh components.
    def get_components_by_class(self, kind):
        return [self.component]


# The sample chandelier as the library brings it: the metal slot first with a material named after the lamp, which
# holds the word bulb, then the bulb slot. The drawn sections and the source groups list the bulb first.
def chandelier(groups=None, named=True):
    slots = [slot("Metal", "Metal", "MI_LampThreeBulb_Metal_1a2b3c"), slot("Bulb", "Bulb", "MI_LampThreeBulb_Bulb_4d5e6f")]
    groups = groups or [("Bulb", BULBS), ("Metal", METAL)]
    return Mesh(slots, [1, 0], Description(groups, named))


class SlotLookupTests(unittest.TestCase):
    # Puts the stand-in engine tools in place for each test and takes them away after.
    def setUp(self):
        self.tools = ue.mesh_tools
        ue.mesh_tools = lambda: Tools
        unreal.ProceduralMeshLibrary = Sections
        unreal.MathLibrary = Places

    def tearDown(self):
        ue.mesh_tools = self.tools
        del unreal.ProceduralMeshLibrary
        del unreal.MathLibrary

    # A slot is found by its own name only: the metal's material named after the three bulb lamp does not make it a
    # bulb, and the case, a copy's number and an empty slot name with an imported name are all allowed.
    def test_named_slots(self):
        self.assertEqual(screenshot.named_slots(chandelier(), ["bulb"]), [1])
        mesh = Mesh([slot("LampThreeBulb_Metal", "LampThreeBulb_Metal", "M"), slot("BULB_001", "BULB.001", "M"),
                     slot("None", "Bulb", "M"), slot("Bulbs", "Bulbs", "MI_Bulb")], [], None)
        self.assertEqual(screenshot.named_slots(mesh, ["Bulb"]), [1, 2])

    # The source triangles of the bulb slot are the bulbs only, though the sections list the slots in another order
    # than the mesh does.

    # A library mesh SM_<Asset> names its slots <Asset>_<material>; only the slot whose own part is Bulb counts.
    def test_named_slots_of_a_library_mesh(self):
        mesh = chandelier()
        mesh.get_name = lambda: "SM_LampThreeBulb"
        for slot, name in zip(mesh.slots, ["LampThreeBulb_Metal", "LampThreeBulb_Bulb"]):
            slot.material_slot_name = slot.imported_material_slot_name = name
        self.assertEqual(screenshot.named_slots(mesh, ["Bulb"]), [1])
    def test_source_triangles_follow_the_sections(self):
        mesh = chandelier()
        self.assertEqual(screenshot.source_triangles(mesh, [1]), BULBS)
        self.assertEqual(screenshot.source_triangles(mesh, [0]), METAL)

    # A mesh whose source cannot name its groups' slots is read by the sections' order, as before.
    def test_source_triangles_without_group_names(self):
        self.assertEqual(screenshot.source_triangles(chandelier(named=False), [1]), BULBS)

    # When a group's own slot name names another slot than its section draws with, the source is not trusted and the
    # drawn sections are read instead, which hold the bulbs.
    def test_source_and_sections_disagree(self):
        mesh = chandelier(groups=[("Metal", BULBS), ("Bulb", METAL)])
        self.assertEqual(screenshot.source_triangles(mesh, [1]), [])
        self.assertEqual(screenshot.section_triangles(mesh, [1]), BULBS)

    # The lamp lab finds the three bulbs of the chandelier as three bulb sized boxes and turns only the bulb slot's
    # glow off.
    def test_three_bulbs_found(self):
        actor = Actor(chandelier())
        triangles, used = lab.bulb_triangles([actor], ["bulb"], screenshot)
        boxes = lab.bulb_boxes(triangles)
        self.assertEqual(len(boxes), 3)
        for found in boxes:
            self.assertFalse(lab.too_big(found, [0.08, 0.08, 0.08]))
        self.assertEqual(used, [(actor.component, 1)])


if __name__ == "__main__":
    unittest.main()
