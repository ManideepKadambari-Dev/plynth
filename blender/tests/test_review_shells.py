import math
import unittest
from unittest import mock

import bmesh
import bpy
from mathutils import Vector

from plynth.building import shells
from test_build_shells import DOOR, SHELL, WINDOW, ShellBase


# Returns, for every edge of an inset ring, the smallest distance from a point of the original ring to that edge's line.
def edge_gaps(ring, inset):
    gaps = []
    count = len(ring)
    for i in range(count):
        a, b = inset[i], inset[(i + 1) % count]
        length = math.hypot(b[0] - a[0], b[1] - a[1])
        gaps.append(min(abs((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])) / length for p in ring))
    return gaps


class InsetRingTests(unittest.TestCase):
    # Every edge of a rectangle moves in by the same distance, however long it is.
    def test_rectangle_moves_every_edge_the_same(self):
        ring = [(-0.4, 0.0), (0.4, 0.0), (0.4, 1.0), (-0.4, 1.0)]
        inset = shells.inset_ring(ring, 0.01)
        xs = sorted(p[0] for p in inset)
        ys = sorted(p[1] for p in inset)
        self.assertAlmostEqual(xs[0], -0.39, places=6)
        self.assertAlmostEqual(xs[-1], 0.39, places=6)
        self.assertAlmostEqual(ys[0], 0.01, places=6)
        self.assertAlmostEqual(ys[-1], 0.99, places=6)

    # The same holds for a ring running clockwise and for a tall narrow one: the old scale about the middle left
    # 0.4 of the gap at the sides of this one and 1.0 at its ends.
    def test_narrow_ring_and_either_winding(self):
        ring = [(-0.1, 0.0), (0.1, 0.0), (0.1, 2.0), (-0.1, 2.0)]
        for points in (ring, ring[::-1]):
            inset = shells.inset_ring(points, 0.01)
            for gap in edge_gaps(points, inset):
                self.assertAlmostEqual(gap, 0.01, places=6)

    # A ring with an arch still gets a constant gap on its straight edges.
    def test_arch_keeps_its_straight_sides(self):
        ring = [(-0.5, 0.0), (0.5, 0.0), (0.5, 1.5)]
        ring += [(0.5 * math.cos(math.pi * k / 12), 1.5 + 0.5 * math.sin(math.pi * k / 12)) for k in range(1, 12)]
        ring += [(-0.5, 1.5)]
        inset = shells.inset_ring(ring, 0.01)
        self.assertEqual(len(inset), len(ring))
        self.assertAlmostEqual(inset[0][0], -0.49, places=6)
        self.assertAlmostEqual(inset[1][0], 0.49, places=6)
        self.assertAlmostEqual(inset[0][1], 0.01, places=6)

    # A ring too small to inset comes back as it was.
    def test_tiny_ring_is_unchanged(self):
        ring = [(0.0, 0.0), (0.01, 0.0), (0.01, 0.01), (0.0, 0.01)]
        self.assertEqual(shells.inset_ring(ring, 0.02), ring)


class PaneTests(ShellBase):
    # A pane whose surface runs along the opening's direction (a normal square to it) used to divide by zero.
    def test_pane_on_a_surface_along_its_direction_is_built(self):
        recipe = {"centre": [0.0, 0.0], "base": 0.0}
        opening = {"direction": [1.0, 0.0], "sill": 1.0, "width": 0.8, "height": 1.0,
                   "outline": [[-0.4, 0.0], [0.4, 0.0], [0.4, 1.0], [-0.4, 1.0]]}
        bm = bmesh.new()
        try:
            shells.add_pane(bm, recipe, opening, (Vector((3.0, 0.0, 1.5)), Vector((0.0, 0.0, 1.0))))
            self.assertGreater(len(bm.faces), 8)
            for vert in bm.verts:
                self.assertTrue(all(math.isfinite(c) and abs(c) < 1000.0 for c in vert.co))
        finally:
            bm.free()

    # The glass of a window leaves the same small gap to its frame at the sides: the pane's outline, seen along the
    # opening, lies inside the opening's outline by about the gap (and never outside it).
    def test_glass_keeps_an_even_gap(self):
        obj = self.make("dome", [DOOR, WINDOW])
        glass = [p for p in obj.data.polygons if obj.data.materials[p.material_index].name == "Shell_Glass"]
        self.assertGreater(len(glass), 4)
        direction = Vector((WINDOW["direction"][0], WINDOW["direction"][1], 0.0))
        lateral = Vector((-direction.y, direction.x, 0.0))
        centre = Vector((5.0, -12.0, 0.0))
        us, vs = [], []
        for polygon in glass:
            for index in polygon.vertices:
                offset = obj.data.vertices[index].co - centre
                us.append(offset.dot(lateral))
                vs.append(offset.z - WINDOW["sill"])
        half = WINDOW["width"] / 2
        self.assertLess(max(us), half - 0.005)
        self.assertGreater(min(us), -half + 0.005)
        self.assertAlmostEqual(half - max(us), 0.01, delta=0.004)
        self.assertAlmostEqual(half + min(us), 0.01, delta=0.004)
        self.assertLess(max(vs), WINDOW["height"])
        self.assertGreater(min(vs), 0.0)


class FailedShellTests(ShellBase):
    # A shell that fails part way leaves no object, mesh or temporary material behind.
    def test_failure_cleans_up(self):
        def boom(*args, **kwargs):
            raise RuntimeError("stop here")

        with mock.patch.object(shells, "finish", boom):
            from test_build_shells import shell_params
            self.build(shell_params("dome", [DOOR, WINDOW]))
        self.assertNotIn(SHELL, bpy.data.objects)
        self.assertNotIn(SHELL, bpy.data.meshes)
        self.assertEqual([m.name for m in bpy.data.materials if m.name.startswith("plynth_shell_")], [])


class DomeUvTests(ShellBase):
    # No edge of a face of the dome or cone is sheared: its UV length is within a third of its real length, also
    # round the back of the dome where the angle wraps from pi to minus pi.
    def check_edges(self, shell_type, **kwargs):
        obj = self.make(shell_type, [], **kwargs)
        layer = obj.data.uv_layers.active
        checked = near_pi = 0
        for polygon in obj.data.polygons:
            if obj.data.materials[polygon.material_index].name not in ("Shell_Outer", "Shell_Inner"):
                continue
            if len(polygon.vertices) != 4:
                continue
            dx, dy = polygon.center.x - 5.0, polygon.center.y + 12.0
            if math.hypot(dx, dy) < 1.5:
                continue
            uvs = [Vector(layer.data[i].uv) for i in polygon.loop_indices]
            points = [obj.data.vertices[i].co for i in polygon.vertices]
            for k in range(4):
                real = (points[(k + 1) % 4] - points[k]).length
                flat = (uvs[(k + 1) % 4] - uvs[k]).length
                if real < 0.05:
                    continue
                self.assertGreater(flat / real, 0.66, "edge %d of %s" % (k, polygon.index))
                self.assertLess(flat / real, 1.5, "edge %d of %s" % (k, polygon.index))
            checked += 1
            if abs(math.atan2(dy, dx)) > 2.8:
                near_pi += 1
        self.assertGreater(checked, 40)
        self.assertGreater(near_pi, 4)

    def test_dome_faces_are_not_sheared(self):
        self.check_edges("dome")

    def test_cone_faces_are_not_sheared(self):
        self.check_edges("cone", rise=5.0)


if __name__ == "__main__":
    unittest.main()
