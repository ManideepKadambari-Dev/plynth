"""Tests that the quick check for the viewer cleanup says yes exactly when the cleanup would change a mesh, in plain
Python with no Blender: python -I test_loose_parts.py"""
import importlib.util
import os
import random
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
SPEC = importlib.util.spec_from_file_location(
    "loose_parts", os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "building", "loose_parts.py")))
loose_parts = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(loose_parts)


# Tells, the way the bmesh cleanup sees it, whether it would change the mesh: an edge with no face, a point with
# no face, or a face of more than four corners.
def cleanup_would_change(vertex_count, edges, faces):
    face_edges = set()
    face_points = set()
    for face in faces:
        for i, point in enumerate(face):
            face_points.add(point)
            face_edges.add(frozenset((point, face[(i + 1) % len(face)])))
    loose_edges = [edge for edge in edges if frozenset(edge) not in face_edges]
    loose_points = [p for p in range(vertex_count) if p not in face_points]
    big = [face for face in faces if len(face) > 4]
    return bool(loose_edges or loose_points or big)


# Returns a random mesh: points, faces of three to six corners, every face edge and sometimes extra loose edges
# and points.
def random_mesh(rng):
    points = rng.randrange(3, 30)
    faces = []
    for _ in range(rng.randrange(0, 12)):
        size = rng.choice((3, 3, 4, 4, 4, 5, 6)) if rng.random() < 0.3 else rng.choice((3, 4))
        if size > points:
            continue
        faces.append(rng.sample(range(points), size))
    edges = []
    seen = {}
    for face in faces:
        for i, point in enumerate(face):
            key = frozenset((point, face[(i + 1) % len(face)]))
            if key not in seen:
                seen[key] = len(edges)
                edges.append(tuple(key))
    if rng.random() < 0.2:
        a, b = rng.sample(range(points), 2)
        if frozenset((a, b)) not in seen:
            seen[frozenset((a, b))] = len(edges)
            edges.append((a, b))
    if rng.random() < 0.5:
        used = {p for face in faces for p in face}
        points = max(used) + 1 if used and rng.random() < 0.8 else points
    return points, edges, faces, seen


# Returns the counts the quick check reads from a mesh, as Blender lays them out.
def counts(points, edges, faces, seen):
    loop_totals = np.array([len(face) for face in faces], dtype=np.int32)
    corner_verts = np.array([p for face in faces for p in face], dtype=np.int32)
    corner_edges = np.array([seen[frozenset((p, face[(i + 1) % len(face)]))] for face in faces
                             for i, p in enumerate(face)], dtype=np.int32)
    return points, len(edges), loop_totals, corner_verts, corner_edges


class LoosePartsTests(unittest.TestCase):
    # On many random meshes the quick check agrees with the cleanup's own view, and both answers occur.
    def test_agrees_with_the_cleanup(self):
        rng = random.Random(174)
        answers = set()
        for _ in range(20000):
            points, edges, faces, seen = random_mesh(rng)
            expected = cleanup_would_change(points, edges, faces)
            self.assertEqual(loose_parts.needs_viewer_fix(*counts(points, edges, faces, seen)), expected)
            answers.add(expected)
        self.assertEqual(answers, {True, False})

    # A closed box of quads needs nothing; a loose edge, a loose point or a five corner face each need the cleanup.
    def test_cases(self):
        quads = [[0, 1, 2, 3], [4, 7, 6, 5], [0, 4, 5, 1], [1, 5, 6, 2], [2, 6, 7, 3], [3, 7, 4, 0]]
        edges, seen = [], {}
        for face in quads:
            for i, p in enumerate(face):
                key = frozenset((p, face[(i + 1) % 4]))
                if key not in seen:
                    seen[key] = len(edges)
                    edges.append(tuple(key))
        self.assertFalse(loose_parts.needs_viewer_fix(*counts(8, edges, quads, seen)))
        self.assertTrue(loose_parts.needs_viewer_fix(*counts(9, edges, quads, seen)))
        self.assertTrue(loose_parts.needs_viewer_fix(*counts(8, edges + [(0, 6)], quads, seen)))
        five = [[0, 1, 2, 3, 4]]
        ring = {frozenset((i, (i + 1) % 5)): i for i in range(5)}
        self.assertTrue(loose_parts.needs_viewer_fix(*counts(5, [tuple(k) for k in ring], five, ring)))
        self.assertFalse(loose_parts.needs_viewer_fix(0, 0, np.empty(0, np.int32), np.empty(0, np.int32),
                                                      np.empty(0, np.int32)))


if __name__ == "__main__":
    unittest.main()
