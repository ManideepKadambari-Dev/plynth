"""Tests of the FBX reader of the file checks in plain Python, with no Blender: python -I test_fbx_read.py"""
import importlib.util
import os
import shutil
import struct
import tempfile
import unittest
import zlib

# The reader needs numpy, which Blender's own Python has.
try:
    import numpy  # noqa: F401
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporters", "fbx_read.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("fbx_read", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fbx_read = load_module()


# Packs one value of a part: an int is L, a float D, bytes S, a ("d" or "i", numbers, packed) tuple a list.
def value(item):
    if isinstance(item, tuple):
        kind, numbers, packed = item
        form = "<%d%s" % (len(numbers), "d" if kind == "d" else "i")
        data = struct.pack(form, *numbers)
        if packed:
            data = zlib.compress(data)
        return kind.encode() + struct.pack("<III", len(numbers), 1 if packed else 0, len(data)) + data
    if isinstance(item, bool):
        return b"C" + struct.pack("<?", item)
    if isinstance(item, int):
        return b"L" + struct.pack("<q", item)
    if isinstance(item, float):
        return b"D" + struct.pack("<d", item)
    return b"S" + struct.pack("<I", len(item)) + item


# Packs one part with its values and inner parts at a place in the file, wide for version 7500 and later.
def node(start, name, props, children, wide):
    head = 25 if wide else 13
    body = b"".join(value(p) for p in props)
    inner = b""
    offset = start + head + len(name) + len(body)
    for child in children:
        packed = child(offset)
        inner += packed
        offset += len(packed)
    if children:
        inner += b"\x00" * head
    end = start + head + len(name) + len(body) + len(inner)
    form = "<QQQB" if wide else "<IIIB"
    return struct.pack(form, end, len(props), len(body), len(name)) + name.encode() + body + inner


# A part to be packed later, once its place in the file is known.
def part(name, props=(), children=(), wide=False):
    return lambda start: node(start, name, list(props), [c(wide) for c in children], wide)


# One property line of a Properties70.
def prop(name, kind, *values):
    return lambda wide: part("P", [name.encode(), kind.encode(), b"", b"A"] + list(values), wide=wide)


# A Properties70 part holding the property lines.
def table(*lines):
    return lambda wide: part("Properties70", children=lines, wide=wide)


# A part with plain values and inner parts given as functions of wide.
def plain(name, props=(), children=()):
    return lambda wide: part(name, props, children, wide=wide)


# Writes an FBX file of the parts and returns its path.
def write_fbx(path, parts, version=7400, wide=False):
    data = b"Kaydara FBX Binary  \x00\x1a\x00" + struct.pack("<I", version)
    for item in parts:
        data += item(wide)(len(data))
    data += b"\x00" * (25 if wide else 13) + b"\xfa\xbc" * 8
    with open(path, "wb") as handle:
        handle.write(data)
    return path


# The global settings Blender writes for Plynth's files: Y up, -Z forward, units of one centimetre.
def settings(up=1):
    return plain("GlobalSettings", children=[table(
        prop("UpAxis", "int", up), prop("UpAxisSign", "int", 1), prop("FrontAxis", "int", 2),
        prop("FrontAxisSign", "int", 1), prop("CoordAxis", "int", 0), prop("CoordAxisSign", "int", 1),
        prop("UnitScaleFactor", "double", 1.0))])


# A unit cube's mesh: eight points from 0 to 1 and six four cornered faces.
def cube(geometry_id, packed=True):
    points = [float(c) for x in (0, 1) for y in (0, 1) for z in (0, 1) for c in (x, y, z)]
    faces = [0, 1, 3, -3, 4, 6, 7, -6, 0, 4, 5, -2, 2, 3, 7, -7, 0, 2, 6, -5, 1, 5, 7, -4]
    return plain("Geometry", [geometry_id, b"Box\x00\x01Geometry", b"Mesh"], [
        plain("Vertices", [("d", points, packed)]),
        plain("PolygonVertexIndex", [("i", faces, packed)]),
        plain("LayerElementNormal", [0], [plain("Normals", [("d", [0.0] * 72, packed)])])])


# A Model part of a kind with its place, turn and size and plynth properties.
def model(model_id, name, kind, place=(0.0, 0.0, 0.0), turn=(0.0, 0.0, 0.0), size=(1.0, 1.0, 1.0), extra=()):
    lines = [prop("Lcl Translation", "Lcl Translation", *place), prop("Lcl Rotation", "Lcl Rotation", *turn),
             prop("Lcl Scaling", "Lcl Scaling", *size), prop("plynth_kind", "KString", b"walls"),
             prop("plynth_id", "KString", b"f1")] + list(extra)
    return plain("Model", [model_id, name.encode() + b"\x00\x01Model", kind.encode()],
                 [plain("Version", [232]), table(*lines)])


# The Connections part of child and parent ids.
def links(*pairs):
    return plain("Connections", children=[plain("C", [b"OO", child, parent]) for child, parent in pairs])


class FbxReadTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp(prefix="plynth-fbx-read-")
        self.addCleanup(shutil.rmtree, self.folder, True)

    # Writes a file of the parts into the test folder and returns its path.
    def write(self, parts, **kwargs):
        return write_fbx(os.path.join(self.folder, "test.fbx"), parts, **kwargs)

    # A mesh placed at 100 FBX units with size 100 reads back in Blender's axes and metres: FBX (x, y, z) is
    # Blender (x, -z, y) and 100 units are one metre. A child mesh of an empty adds the empty's place, a light is
    # listed with no bounds, and the skipped parts (normals, the material) are passed over.
    def test_objects(self):
        for wide, version in ((False, 7400), (True, 7500)):
            with self.subTest(version=version):
                path = self.write([
                    plain("FBXHeaderExtension", children=[plain("FBXHeaderVersion", [1003])]),
                    settings(),
                    plain("Objects", children=[
                        cube(10), model(20, "SM_Walls", "Mesh", place=(100.0, 200.0, 300.0), size=(100.0,) * 3),
                        cube(11), model(21, "Child", "Mesh", place=(1.0, 0.0, 0.0)),
                        model(22, "Holder", "Null", place=(0.0, 100.0, 0.0), size=(100.0,) * 3),
                        model(23, "Lamp", "Light"),
                        plain("Material", [30, b"Paint\x00\x01Material", b""])]),
                    links((10, 20), (20, 0), (11, 21), (21, 22), (22, 0), (23, 0), (30, 20))],
                    version=version, wide=wide)
                found = fbx_read.inspect(path)
                self.assertIsNotNone(found)
                self.assertEqual([e["name"] for e in found], ["SM_Walls", "Child", "Lamp"])
                walls = found[0]
                self.assertEqual((walls["kind"], walls["id"], walls["triangles"], walls["points"]),
                                 ("walls", "f1", 12, 8))
                for got, want in zip(walls["min"] + walls["max"], [1.0, -4.0, 2.0, 2.0, -3.0, 3.0]):
                    self.assertAlmostEqual(got, want, places=9)
                child = found[1]
                for got, want in zip(child["min"] + child["max"], [1.0, -1.0, 1.0, 2.0, 0.0, 2.0]):
                    self.assertAlmostEqual(got, want, places=9)
                self.assertTrue(found[2]["light"])
                self.assertIsNone(found[2]["min"])

    # A turn of 90 degrees about the FBX Y axis (Blender's up) turns the cube round the up axis.
    def test_turn(self):
        path = self.write([settings(), plain("Objects", children=[
            cube(10, packed=False), model(20, "Turned", "Mesh", turn=(0.0, 90.0, 0.0), size=(100.0,) * 3)]),
            links((10, 20), (20, 0))])
        found = fbx_read.inspect(path)
        for got, want in zip(found[0]["min"] + found[0]["max"], [0.0, 0.0, 0.0, 1.0, 1.0, 1.0]):
            self.assertAlmostEqual(got, want, places=9)

    # Anything the reader does not follow gives None, so the file is imported the old way: a text file, other
    # axes, a pivot, a mesh object without a mesh and an object of another type.
    def test_unreadable(self):
        path = os.path.join(self.folder, "text.fbx")
        with open(path, "w") as handle:
            handle.write("; FBX 7.4.0 project file\n")
        self.assertIsNone(fbx_read.inspect(path))
        self.assertIsNone(fbx_read.inspect(os.path.join(self.folder, "missing.fbx")))
        cases = {
            "axes": [settings(up=2), plain("Objects", children=[cube(10), model(20, "A", "Mesh")]),
                     links((10, 20), (20, 0))],
            "pivot": [settings(), plain("Objects", children=[cube(10), model(
                20, "A", "Mesh", extra=[prop("RotationPivot", "Vector3D", 1.0, 0.0, 0.0)])]), links((10, 20), (20, 0))],
            "no mesh": [settings(), plain("Objects", children=[model(20, "A", "Mesh")]), links((20, 0))],
            "camera": [settings(), plain("Objects", children=[model(20, "A", "Camera")]), links((20, 0))],
        }
        for name, parts in cases.items():
            with self.subTest(case=name):
                self.assertIsNone(fbx_read.inspect(self.write(parts)))


if __name__ == "__main__":
    unittest.main()
