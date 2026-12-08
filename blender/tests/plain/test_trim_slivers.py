"""Tests of the trim sliver fix in plain Python, with no Blender: python -I test_trim_slivers.py"""
import math
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..")))

from plynth import sweep_mesh, trim_slivers  # noqa: E402

# A cove cornice profile as the large test house has it: a quarter circle of 8 cm hollowed out of a square corner,
# which no split of its points alone can make without slivers at the two tips.
COVE = [(0.0, 0.0)] + [(0.08 - 0.08 * math.sin(math.radians(7.5 * k)), 0.08 - 0.08 * math.cos(math.radians(7.5 * k)))
                       for k in range(13)]


# Places a profile (x across the path, z up) at each point of a straight path along y.
def straight(profile, ys):
    return [[(x, y, z) for x, z in profile] for y in ys]


# Says for each undirected edge how many faces use it.
def edge_uses(faces):
    uses = {}
    for face in faces:
        for i in range(len(face)):
            key = frozenset((face[i], face[(i + 1) % len(face)]))
            uses[key] = uses.get(key, 0) + 1
    return uses


# The volume a closed mesh holds.
def volume(mesh):
    return sweep_mesh.signed_volume(mesh["vertices"], mesh["faces"])


class TrimSliverTests(unittest.TestCase):
    # The cove's end faces split into slivers at both tips. With a point added on the long edge of each, shared
    # with the side face beside it, no face splits into a sliver, every edge still has two faces, the shape holds
    # the same volume and each new point lies on the old edge with its uv on the line between the old uvs.
    def test_cove_end_faces(self):
        mesh = sweep_mesh.sweep_mesh(straight(COVE, [0.0, 1.5]), False)
        self.assertGreater(trim_slivers.slivers(mesh), 0)
        out = trim_slivers.tidy(mesh)
        self.assertEqual(trim_slivers.slivers(out), 0)
        added = len(out["vertices"]) - len(mesh["vertices"])
        self.assertEqual(added, 4)
        self.assertEqual(out["vertices"][:len(mesh["vertices"])], mesh["vertices"])
        self.assertEqual(set(edge_uses(out["faces"]).values()), {2})
        self.assertAlmostEqual(volume(out), volume(mesh), places=12)
        for face, corners in zip(out["faces"], out["uvs"]):
            self.assertEqual(len(face), len(corners))
            for at, index in enumerate(face):
                if index < len(mesh["vertices"]):
                    continue
                before, after = face[at - 1], face[(at + 1) % len(face)]
                p, q, n = (out["vertices"][i] for i in (before, after, index))
                cross = trim_slivers._cross(trim_slivers._sub(n, p), trim_slivers._sub(q, p))
                self.assertLess(trim_slivers._length(cross), 1e-12)
                t = trim_slivers._length(trim_slivers._sub(n, p)) / trim_slivers._length(trim_slivers._sub(q, p))
                uv0, uv1, uv = corners[at - 1], corners[(at + 1) % len(face)], corners[at]
                for k in range(2):
                    self.assertAlmostEqual(uv[k], uv0[k] + (uv1[k] - uv0[k]) * t, places=9)

    # Two rings that nearly meet on one side, as at a sharp turn of a curved guard, leave a side face with no width
    # that splits into slivers either way. The points closer than a tenth of a millimetre become one, which closes
    # that face, keeps the mesh closed and moves nothing by more than that.
    def test_rings_that_nearly_meet(self):
        square = [(0.0, 0.0), (0.005, 0.0), (0.005, 0.005), (0.0, 0.005)]
        rings = straight(square, [0.0, 0.003, 0.5])
        rings[1][0] = (0.0, 0.00004, 0.0)
        rings[1][3] = (0.0, 0.00004, 0.005)
        mesh = sweep_mesh.sweep_mesh(rings, False)
        self.assertGreater(trim_slivers.slivers(mesh), 0)
        out = trim_slivers.tidy(mesh)
        self.assertEqual(trim_slivers.slivers(out), 0)
        self.assertEqual(len(out["vertices"]), len(mesh["vertices"]) - 2)
        self.assertEqual(set(edge_uses(out["faces"]).values()), {2})
        self.assertAlmostEqual(volume(out), volume(mesh), places=9)
        for face, corners in zip(out["faces"], out["uvs"]):
            self.assertEqual(len(face), len(corners))
            self.assertEqual(len(set(face)), len(face))

    # A sweep with no sliver comes back as it was, the same object.
    def test_clean_sweep_unchanged(self):
        mesh = sweep_mesh.sweep_mesh(straight([(0.0, 0.0), (0.02, 0.0), (0.02, 0.1), (0.0, 0.1)], [0.0, 1.0, 2.0]),
                                     False)
        self.assertIs(trim_slivers.tidy(mesh), mesh)

    # Points far apart are never welded, and a face that would be made twice by welding is kept once.
    def test_weld_keeps_far_points(self):
        mesh = {"vertices": [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 1.0, 0.0), (0.0, 1.0, 0.0)],
                "faces": [[0, 1, 2, 3]], "uvs": [[(0, 0), (1, 0), (1, 1), (0, 1)]]}
        self.assertIs(trim_slivers.weld_close(mesh), mesh)
        twice = {"vertices": mesh["vertices"] + [(0.0, 1.00001, 0.0)],
                 "faces": [[0, 1, 2, 3], [0, 1, 2, 4]], "uvs": [[(0, 0)] * 4, [(0, 0)] * 4]}
        welded = trim_slivers.weld_close(twice)
        self.assertEqual(welded["faces"], [[0, 1, 2, 3]])
        self.assertEqual(len(welded["vertices"]), 4)


if __name__ == "__main__":
    unittest.main()
