import math
import unittest

import bmesh

from plynth import meshes
from plynth.building import parts, triangulate

SIDES = 32
HEIGHT = 3.0


# Returns a ring of count points round the origin, anticlockwise.
def circle(radius, count):
    return [(radius * math.cos(2.0 * math.pi * k / count), radius * math.sin(2.0 * math.pi * k / count))
            for k in range(count)]


# Builds a walls bmesh of one ring wall made of two curved halves, "a" and "b", 0.3 m thick round a radius of 3 m,
# with the face values walls.py gives: outside faces side 1, inside faces side 0, tops and bottoms side 3.
def round_room():
    bm = bmesh.new()
    wall_layer = bm.faces.layers.int.new("plynth_wall")
    side_layer = bm.faces.layers.int.new("plynth_side")
    outer = circle(3.15, SIDES)
    inner = list(reversed(circle(2.85, SIDES)))
    for face, kind, edge in meshes.add_prism(bm, [outer, inner], 0.0, HEIGHT):
        if kind == "side":
            ring_edge = edge % SIDES
            face[wall_layer] = 0 if ring_edge < SIDES // 2 else 1
            face[side_layer] = 1 if edge < SIDES else 0
        else:
            face[wall_layer] = -1
            face[side_layer] = 3
    return bm


# Builds a walls bmesh of one straight box wall "s".
def box_room():
    bm = bmesh.new()
    wall_layer = bm.faces.layers.int.new("plynth_wall")
    side_layer = bm.faces.layers.int.new("plynth_side")
    for face, kind, _ in meshes.add_prism(bm, [[(0.0, 0.0), (4.0, 0.0), (4.0, 0.2), (0.0, 0.2)]], 0.0, HEIGHT):
        face[wall_layer] = 0 if kind == "side" else -1
        face[side_layer] = 1 if kind == "side" else 3
    return bm


class CurvedWallShadingTests(unittest.TestCase):
    # The inside and outside of a round wall are smooth across every segment and across the join of its two
    # walls; the edges round the top and bottom stay hard.
    def test_round_wall_is_smooth_with_hard_rims(self):
        bm = round_room()
        try:
            self.assertTrue(triangulate.smooth_curves(bm, ["a", "b"], {"a", "b"}))
            side = bm.faces.layers.int["plynth_side"]
            for face in bm.faces:
                self.assertEqual(face.smooth, face[side] in triangulate.SIDE_FACES)
            for edge in bm.edges:
                sides = {face[side] for face in edge.link_faces}
                if sides <= set(triangulate.SIDE_FACES) and len(sides) == 1:
                    self.assertTrue(edge.smooth)
                elif any(face.smooth for face in edge.link_faces):
                    self.assertFalse(edge.smooth)
        finally:
            bm.free()

    # A plan without curved walls, or walls not named as curved, changes nothing.
    def test_straight_walls_stay_flat(self):
        for bm, names, curved in ((box_room(), ["s"], {"other"}), (box_room(), ["s"], set()),
                                  (round_room(), ["a", "b"], set())):
            try:
                self.assertFalse(triangulate.smooth_curves(bm, names, curved))
                self.assertFalse(any(face.smooth for face in bm.faces))
            finally:
                bm.free()

    # The curved walls of a job's plan are found by their bulge.
    def test_curved_walls_from_plan(self):
        class Ctx:
            params = {"plan": {"floors": [{"id": "f1", "walls": [
                {"id": "w1", "bulge": 0.0}, {"id": "w2", "bulge": -0.2}, {"id": "w3", "bulge": None},
                {"id": "w4", "bulge": 0.0005}]}]}}
        self.assertEqual(triangulate.curved_walls(Ctx()), {"f1": {"w2"}})

    # The faces of a round sweep are smooth along it and round it, and the edges round its end caps stay hard.
    def test_round_sweep_is_smooth_with_hard_caps(self):
        bm = bmesh.new()
        try:
            uv = meshes.uv_layer(bm)
            sections = [[(x, 0.2 * math.cos(a), 0.2 * math.sin(a)) for a in [2.0 * math.pi * k / 16 for k in range(16)]]
                        for x in (0.0, 1.0, 2.0)]
            faces = parts.add_sweep(bm, {"sections": sections, "closed": False}, 0, uv)
            bm.normal_update()
            parts.smooth_round(faces)
            self.assertTrue(all(face.smooth for face in faces))
            caps = [face for face in faces if len(face.verts) == 16]
            self.assertEqual(len(caps), 2)
            for edge in bm.edges:
                self.assertEqual(edge.smooth, not any(face in caps for face in edge.link_faces))
        finally:
            bm.free()


if __name__ == "__main__":
    unittest.main()
