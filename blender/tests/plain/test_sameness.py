"""Tests of the sameness kit's parts that need no Blender: python -I test_sameness.py"""
import importlib.util
import json
import os
import struct
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
FILE = os.path.normpath(os.path.join(HERE, "..", "sameness.py"))
SPEC = importlib.util.spec_from_file_location("sameness", FILE)
sameness = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(sameness)


# Returns the bytes of a PNG made of rows that are already filtered, compressed at a level.
def png_bytes(width, height, depth, colour, filtered_rows, level=6, extra_chunks=()):
    def chunk(kind, body):
        block = kind + body
        return struct.pack(">I", len(body)) + block + struct.pack(">I", zlib.crc32(block) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, depth, colour, 0, 0, 0)
    middle = b"".join(chunk(kind, body) for kind, body in extra_chunks)
    data = zlib.compress(b"".join(filtered_rows), level)
    return sameness.PNG_SIGNATURE + chunk(b"IHDR", header) + middle + chunk(b"IDAT", data) + chunk(b"IEND", b"")


# Filters one row of bytes with the Sub filter for pixels of step bytes.
def sub_row(row, step):
    out = bytearray([1])
    for i, value in enumerate(row):
        out.append((value - (row[i - step] if i >= step else 0)) & 0xFF)
    return bytes(out)


# Filters one row with the Up filter against the row above.
def up_row(row, above):
    return bytes([2]) + bytes((value - above[i]) & 0xFF for i, value in enumerate(row))


class JsonSameTests(unittest.TestCase):
    # Equal values give no differences, and the dropped keys are left out at every depth.
    def test_equal_and_dropped(self):
        a = {"ok": True, "elapsed_ms": 10, "steps": [{"step": "open", "ms": 4}], "job_id": "x-1"}
        b = {"ok": True, "elapsed_ms": 99, "steps": [{"step": "open", "ms": 7}], "job_id": "x-2"}
        self.assertEqual(sameness.json_same(a, b), [])

    # Each difference is named with its path.
    def test_differences(self):
        a = {"files": [{"file": "A.fbx", "objects": 4}], "only_a": 1, "n": 1}
        b = {"files": [{"file": "A.fbx", "objects": 5}, {"file": "B.fbx"}], "n": 1.0}
        found = sameness.json_same(a, b)
        self.assertIn("$.files: 1 entries against 2", found)
        self.assertIn("$.files[0].objects: 4 against 5", found)
        self.assertIn("$.only_a: only in the first", found)
        self.assertIn("$.n: 1 against 1.0", found)

    # Paths of JSON files are read, and a caller's own drop list replaces the default one.
    def test_files_and_own_drop(self):
        with tempfile.TemporaryDirectory() as folder:
            first = os.path.join(folder, "a.json")
            second = os.path.join(folder, "b.json")
            with open(first, "w", encoding="utf-8") as handle:
                json.dump({"id": "a", "value": 2}, handle)
            with open(second, "w", encoding="utf-8") as handle:
                json.dump({"id": "b", "value": 2}, handle)
            self.assertEqual(sameness.json_same(first, second, drop=("id",)), [])
            self.assertEqual(sameness.json_same(first, second), ["$.id: 'a' against 'b'"])


class PngTests(unittest.TestCase):
    # The same pixels written with other filters and compression give the same pixel print and other bytes.
    def test_filters_do_not_change_pixels(self):
        rows = [bytes([10, 20, 30, 40, 50, 60]), bytes([11, 22, 33, 44, 55, 66])]
        plain = [b"\x00" + row for row in rows]
        filtered = [sub_row(rows[0], 3), up_row(rows[1], rows[0])]
        with tempfile.TemporaryDirectory() as folder:
            first = os.path.join(folder, "a.png")
            second = os.path.join(folder, "b.png")
            with open(first, "wb") as handle:
                handle.write(png_bytes(2, 2, 8, 2, plain, level=1))
            with open(second, "wb") as handle:
                handle.write(png_bytes(2, 2, 8, 2, filtered, level=9))
            self.assertEqual(sameness.png_pixels(first), (2, 2, 3, 8, b"".join(rows)))
            self.assertEqual(sameness.png_pixels(second)[4], b"".join(rows))
            one, two = sameness.file_prints(first), sameness.file_prints(second)
            self.assertEqual(one["pixels"], two["pixels"])
            self.assertNotEqual(one["bytes"], two["bytes"])

    # A 16 bit grey picture with the Average and Paeth filters decodes to its rows.
    def test_sixteen_bit_grey_average_and_paeth(self):
        rows = [bytes([1, 2, 3, 4]), bytes([5, 6, 7, 8])]
        first = bytes([3]) + bytes((v - ((rows[0][i - 2] if i >= 2 else 0) >> 1)) & 0xFF for i, v in enumerate(rows[0]))
        second = bytearray([4])
        for i, v in enumerate(rows[1]):
            left = rows[1][i - 2] if i >= 2 else 0
            corner = rows[0][i - 2] if i >= 2 else 0
            second.append((v - sameness._paeth(left, rows[0][i], corner)) & 0xFF)
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "grey.png")
            with open(path, "wb") as handle:
                handle.write(png_bytes(2, 2, 16, 0, [first, bytes(second)]))
            self.assertEqual(sameness.png_pixels(path), (2, 2, 1, 16, b"".join(rows)))

    # A palette picture's print holds its palette, so another palette gives another print.
    def test_palette_counts(self):
        rows = [b"\x00" + bytes([0x01])]
        with tempfile.TemporaryDirectory() as folder:
            red = os.path.join(folder, "red.png")
            blue = os.path.join(folder, "blue.png")
            with open(red, "wb") as handle:
                handle.write(png_bytes(1, 1, 8, 3, rows, extra_chunks=[(b"PLTE", b"\x00\x00\x00\xff\x00\x00")]))
            with open(blue, "wb") as handle:
                handle.write(png_bytes(1, 1, 8, 3, rows, extra_chunks=[(b"PLTE", b"\x00\x00\x00\x00\x00\xff")]))
            self.assertNotEqual(sameness.file_prints(red)["pixels"], sameness.file_prints(blue)["pixels"])

    # A file that is not a PNG is refused.
    def test_not_png(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "a.png")
            with open(path, "wb") as handle:
                handle.write(b"text")
            with self.assertRaises(ValueError):
                sameness.png_pixels(path)


class FilePrintTests(unittest.TestCase):
    # A folder gives the prints of every file below it by relative path; other files print by their bytes.
    def test_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            os.makedirs(os.path.join(folder, "Textures"))
            with open(os.path.join(folder, "report.json"), "w", encoding="utf-8") as handle:
                handle.write("{}")
            with open(os.path.join(folder, "Textures", "a.png"), "wb") as handle:
                handle.write(png_bytes(1, 1, 8, 0, [b"\x00\x07"]))
            prints = sameness.file_prints(folder)
            self.assertEqual(sorted(prints), ["Textures/a.png", "report.json"])
            self.assertEqual(set(prints["report.json"]), {"bytes"})
            self.assertEqual(set(prints["Textures/a.png"]), {"pixels", "bytes"})


if __name__ == "__main__":
    unittest.main()
