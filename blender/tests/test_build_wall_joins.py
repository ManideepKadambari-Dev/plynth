import copy
import unittest

import bmesh
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

from build_helpers import BuildTest
from low_wall_helpers import FULL, floor, room, solid, tag, tagged_ring
from opening_helpers import SETTINGS, job, ring
from plynth import meshes
from test_build_openings import solid_report

MIDDLE = 2.4
PLANE = 1e-5
SHARE = 1e-4
PUSH = 1e-4


# Returns a box solid between two corners, as an anticlockwise ring of one wall.
def box(x0, y0, x1, y1, height, wall):
    points = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
    return solid(height, ring(points, [tag(wall, "right") for _ in points]))


# Returns the T: a 3 m wall along the front of a room with a 2.4 m wall running back from the middle of its inner
# face. The tall ring has no corner where the low wall touches it, so the low wall's end lies inside a face.
def t_junction():
    tall = solid(FULL, tagged_ring([(-0.1, -0.1), (6.1, -0.1), (6.1, 4.1), (-0.1, 4.1)],
                                   lambda p, q: tag("w1", "right")),
                 [tagged_ring([(0.1, 0.1), (0.1, 3.9), (5.9, 3.9), (5.9, 0.1)], lambda p, q: tag("w1", "left", "r1"))])
    middle = solid(MIDDLE, ring([(2.9, 0.1), (3.1, 0.1), (3.1, 2.5), (2.9, 2.5)],
                                [tag("w5"), tag("w5", "right", "r1"), tag("w5"), tag("w5", "left", "r1")]))
    inside = [(0.1, 0.1), (5.9, 0.1), (5.9, 3.9), (0.1, 3.9)]
    return job([floor([tall, middle], [], [room(inside, 5.8 * 3.8)])])


# Returns the L: a 3 m wall and a 2.4 m wall that leans on the end of its back face.
def l_corner():
    return job([floor([box(0.0, 0.0, 4.0, 0.2, FULL, "w1"), box(3.8, 0.2, 4.0, 3.0, MIDDLE, "w2")], [], [])])


# Returns two walls of different heights that meet end to end in one line.
def end_to_end():
    return job([floor([box(0.0, 0.0, 4.0, 0.2, FULL, "w1"), box(4.0, 0.0, 4.2, 3.0, MIDDLE, "w2")], [], [])])


# Returns every job by name.
def join_jobs():
    return {"t_junction": t_junction(), "l_corner": l_corner(), "end_to_end": end_to_end()}


# Returns the faces that stand upright, with the plane distance along their normal and their corners in order.
def upright_faces(obj):
    result = []
    for polygon in obj.data.polygons:
        normal = polygon.normal
        if abs(normal.z) > 1e-6:
            continue
        points = [obj.data.vertices[i].co.copy() for i in polygon.vertices]
        result.append((normal.copy(), normal.dot(points[0]), points))
    return result


# Returns the area faces a and b share when they lie in one plane and look in opposite directions, from their
# corners as seen in the plane of a.
def shared_area(a, b):
    normal_a, distance_a, points_a = a
    normal_b, distance_b, points_b = b
    if normal_a.dot(normal_b) > -1.0 + PLANE:
        return 0.0
    if abs(distance_a - normal_a.dot(points_b[0])) > PLANE:
        return 0.0
    along = Vector((-normal_a.y, normal_a.x, 0.0))

    # Returns the lowest and highest s and z of the corners.
    def span(points):
        s = [p.dot(along) for p in points]
        z = [p.z for p in points]
        return min(s), max(s), min(z), max(z)

    sa, sb = span(points_a), span(points_b)
    width = min(sa[1], sb[1]) - max(sa[0], sb[0])
    height = min(sa[3], sb[3]) - max(sa[2], sb[2])
    return width * height if width > 0.0 and height > 0.0 else 0.0


# Returns how many faces of a mesh look into the solid: a ray from just outside the face along its normal that
# meets the mesh an odd number of times starts inside.
def inward_faces(obj):
    mesh = obj.data
    tree = BVHTree.FromPolygons([v.co.copy() for v in mesh.vertices], [p.vertices[:] for p in mesh.polygons])
    inward = 0
    for polygon in mesh.polygons:
        point = polygon.center + polygon.normal * PUSH
        hits = 0
        while True:
            location, _, _, _ = tree.ray_cast(point, polygon.normal)
            if location is None:
                break
            hits += 1
            point = location + polygon.normal * PUSH
        if hits % 2 == 1:
            inward += 1
    return inward


class WallJoinTests(BuildTest):
    # Builds a job with the bevel off and returns the walls object of the saved building.
    def build_walls(self, data):
        params = copy.deepcopy(data["params"])
        params["settings"] = dict(SETTINGS, bevel_width=0.0)
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertEqual(result["output"]["problems"], [])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return bpy.data.objects["f1_Walls"]

    # Returns the face area shared by pairs of upright faces in one plane, in all.
    def overlap_total(self, walls):
        faces = upright_faces(walls)
        total = 0.0
        for i, a in enumerate(faces):
            for b in faces[i + 1:]:
                total += shared_area(a, b)
        return total

    # The jobs have two solids of their own that touch.
    def test_jobs_have_two_solids(self):
        for name, data in join_jobs().items():
            self.assertEqual(len(data["params"]["floors"][0]["wall_solids"]), 2, name)

    # Walls that meet leave no face lying on a face of the same plane, and the mesh is one closed solid.
    def test_no_faces_on_each_other(self):
        for name, data in join_jobs().items():
            with self.subTest(name=name):
                walls = self.build_walls(data)
                self.assertLess(self.overlap_total(walls), SHARE, name)
                self.assertTrue(meshes.is_manifold(walls), name)
                self.assertEqual(len(solid_report(walls)[0]), 1, name)

    # Every face looks out of the solid and the mesh holds the volume of both walls without the part they share.
    def test_normals_point_out(self):
        for name, data in join_jobs().items():
            with self.subTest(name=name):
                floor_data = data["params"]["floors"][0]
                walls = self.build_walls(data)
                volumes, flipped = solid_report(walls)
                self.assertEqual(flipped, 0, name)
                self.assertTrue(all(v > 0.0 for v in volumes), name)
                self.assertEqual(inward_faces(walls), 0, name)
                expected = 0.0
                for item in floor_data["wall_solids"]:
                    area = abs(meshes.polygon_area([tuple(p) for p in item["outline"]["points"]]))
                    area -= sum(abs(meshes.polygon_area([tuple(p) for p in h["points"]])) for h in item["holes"])
                    expected += area * item["height"]
                self.assertAlmostEqual(meshes.volume(walls), expected, delta=expected * 1e-4, msg=name)

    # The joined faces keep their wall, so the wall of a piece of a cut face is still the wall it belongs to.
    def test_joined_faces_keep_their_wall(self):
        walls = self.build_walls(l_corner())
        names = list(walls["plynth_walls"])
        values = [a.value for a in walls.data.attributes["plynth_wall"].data]
        for polygon in walls.data.polygons:
            if abs(polygon.normal.z) > 1e-6:
                continue
            wall = names[values[polygon.index]]
            self.assertEqual(wall, "w2" if polygon.center.y > 0.2 + 1e-6 else "w1")

    # The check finds the problem it looks for: two solids built apart share the area where they touch.
    def test_check_sees_unjoined_walls(self):
        bm = bmesh.new()
        first = meshes.add_prism(bm, [[(0.0, 0.0), (4.0, 0.0), (4.0, 0.2), (0.0, 0.2)]], 0.0, 3.0)
        second = meshes.add_prism(bm, [[(3.8, 0.2), (4.0, 0.2), (4.0, 3.0), (3.8, 3.0)]], 0.0, MIDDLE)
        self.assertTrue(first and second)
        mesh = bpy.data.meshes.new("apart")
        bm.to_mesh(mesh)
        bm.free()
        obj = bpy.data.objects.new("apart", mesh)
        bpy.context.scene.collection.objects.link(obj)
        self.assertGreater(self.overlap_total(obj), SHARE)


if __name__ == "__main__":
    unittest.main()
