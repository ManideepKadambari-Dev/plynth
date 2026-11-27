import copy
import unittest

import bmesh
import bpy

from build_helpers import BuildTest, load_params

RAMP_OUTLINE = [[0.6, -2.0], [4.92, -2.0], [4.92, -1.0], [0.6, -1.0]]
RAMP_HEIGHTS = [0.0, 3.2, 3.2, 0.0]
DOWN_OUTLINE = [[6.0, -4.0], [10.0, -4.0], [10.0, -3.0], [6.0, -3.0]]
DOWN_HEIGHTS = [-2.8, 0.0, 0.0, -2.8]
OPEN = []


# Returns a copy of the two floor stair fixture params with the bevel off.
def sharp():
    params = copy.deepcopy(load_params("two_floors_stair"))
    params["settings"]["bevel_width"] = 0.0
    return params


# Returns a stair of the job with one ramp step: the outline, the bottom and one top height per point.
def ramp_stair(stair_id, outline, bottom, heights):
    return {"id": stair_id, "type": "ramp", "to_floor": "f2", "rise": max(heights) - bottom, "riser_count": 1,
            "riser": max(heights) - bottom, "material": None, "slot": "Stair",
            "hole": {"outline": copy.deepcopy(outline), "holes": []},
            "steps": [{"part": "step", "outline": copy.deepcopy(outline), "bottom": bottom, "top": max(heights),
                       "sloped_top": list(heights)}]}


# Returns a stair collision shape with one hull: the outline at the bottom and every raised point at its height.
def ramp_collision(stair_id, outline, bottom, heights):
    hull = [[p[0], p[1], bottom] for p in outline]
    hull += [[p[0], p[1], h] for p, h in zip(outline, heights) if h - bottom > 1e-6]
    return {"target": {"kind": "stair", "id": stair_id}, "pieces": [], "index": 0, "hulls": [hull]}


# Returns the bmesh of an object in the scene. Every one is freed at the end of the test.
def mesh_of(name):
    bm = bmesh.new()
    bm.from_mesh(bpy.data.objects[name].data)
    OPEN.append(bm)
    return bm


# Frees every bmesh the test made.
def free_meshes():
    while OPEN:
        OPEN.pop().free()


# Returns the area a face covers in its UVs.
def uv_area(face, uv):
    points = [loop[uv].uv for loop in face.loops]
    return 0.5 * abs(sum(a.x * b.y - b.x * a.y for a, b in zip(points, points[1:] + points[:1])))


class RampTests(BuildTest):
    # Frees the bmeshes before the scene goes away.
    def setUp(self):
        super().setUp()
        self.addCleanup(free_meshes)

    # Builds the params, checks the build had no problems and opens the built file.
    def build_open(self, params):
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["problems"], [])
        free_meshes()
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return result

    # Builds the fixture with its stair replaced by one ramp and returns the stair mesh.
    def ramp_mesh(self, outline, bottom, heights):
        params = sharp()
        floor = params["floors"][0]
        floor["stairs"] = [ramp_stair("s1", outline, bottom, heights)]
        floor["collision"] = [ramp_collision("s1", outline, bottom, heights)]
        self.build_open(params)
        return mesh_of("f1_s1_Stair")

    # Checks a ramp mesh: closed, outward, one flat top through the given heights, the bottom flat at bottom, the
    # raised corners at their heights and the low ones shared with the bottom, and the wedge's volume.
    def assert_wedge(self, bm, outline, bottom, heights):
        self.assertTrue(all(len(e.link_faces) == 2 for e in bm.edges))
        self.assertTrue(all(e.is_contiguous for e in bm.edges))
        raised = sum(1 for h in heights if h - bottom > 1e-6)
        self.assertEqual(len(bm.verts), len(outline) + raised)
        tops = [f for f in bm.faces if f.normal.z > 1e-6]
        self.assertEqual(len(tops), 1)
        top = tops[0]
        self.assertEqual(len(top.verts), len(outline))
        centre = top.calc_center_median()
        for vert in top.verts:
            self.assertAlmostEqual((vert.co - centre).dot(top.normal), 0.0, places=6)
        for p, h in zip(outline, heights):
            here = [v.co.z for v in bm.verts if abs(v.co.x - p[0]) < 1e-6 and abs(v.co.y - p[1]) < 1e-6]
            self.assertEqual(len(here), 1 if h - bottom <= 1e-6 else 2, p)
            self.assertAlmostEqual(max(here), h, places=5)
            self.assertAlmostEqual(min(here), bottom, places=5)
        bottoms = [f for f in bm.faces if f.normal.z < -1e-6]
        self.assertTrue(bottoms)
        for face in bottoms:
            self.assertAlmostEqual(face.normal.z, -1.0, places=6)
            self.assertTrue(all(abs(v.co.z - bottom) < 1e-6 for v in face.verts))
        sides = [f for f in bm.faces if abs(f.normal.z) <= 1e-6]
        self.assertEqual(len(sides), len(outline) - 1)
        self.assertEqual(sorted(len(f.verts) for f in sides), [3, 3, 4])
        width = outline[1][0] - outline[0][0]
        depth = outline[2][1] - outline[1][1]
        self.assertAlmostEqual(bm.calc_volume(signed=True), width * depth * (max(heights) - bottom) / 2.0, places=5)

    # Checks the UVs of a ramp: world X and Y on the top like the treads, and every other face in metres.
    def assert_ramp_uvs(self, bm):
        uv = bm.loops.layers.uv.get("UVMap")
        self.assertIsNotNone(uv)
        for face in bm.faces:
            if face.normal.z > 1e-6:
                for loop in face.loops:
                    self.assertAlmostEqual(loop[uv].uv.x, loop.vert.co.x, places=4)
                    self.assertAlmostEqual(loop[uv].uv.y, loop.vert.co.y, places=4)
            else:
                self.assertAlmostEqual(uv_area(face, uv), face.calc_area(), places=5)

    # Checks the ramp has one closed collision hull reaching from the bottom to the highest top.
    def assert_collision(self, bottom, heights):
        obj = bpy.data.objects.get("f1_s1_Stair_Collision_00")
        self.assertIsNotNone(obj)
        self.assertEqual((obj["plynth_kind"], obj["plynth_collision_for"]), ("collision", "f1_s1_Stair"))
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        OPEN.append(bm)
        self.assertTrue(all(len(e.link_faces) == 2 for e in bm.edges))
        zs = [v.co.z for v in bm.verts]
        self.assertAlmostEqual(min(zs), bottom, places=4)
        self.assertAlmostEqual(max(zs), max(heights), places=4)
        self.assertNotIn("f1_s1_Stair_Collision_01", bpy.data.objects)

    # A ramp rising from the floor to the floor above is one closed wedge with a flat sloped top and its hull.
    def test_ramp_up(self):
        bm = self.ramp_mesh(RAMP_OUTLINE, 0.0, RAMP_HEIGHTS)
        obj = bpy.data.objects["f1_s1_Stair"]
        self.assertEqual((obj["plynth_kind"], obj["plynth_id"]), ("stair", "s1"))
        self.assertEqual([m.name for m in obj.data.materials], ["Stair"])
        self.assert_wedge(bm, RAMP_OUTLINE, 0.0, RAMP_HEIGHTS)
        self.assert_ramp_uvs(bm)
        self.assert_collision(0.0, RAMP_HEIGHTS)

    # A ramp down to a basement, from below the floor up to it, is the same wedge below zero.
    def test_ramp_down(self):
        bm = self.ramp_mesh(DOWN_OUTLINE, -2.8, DOWN_HEIGHTS)
        self.assert_wedge(bm, DOWN_OUTLINE, -2.8, DOWN_HEIGHTS)
        self.assert_ramp_uvs(bm)
        self.assert_collision(-2.8, DOWN_HEIGHTS)

    # A clockwise outline with its heights in the same order is turned round and builds the same wedge.
    def test_ramp_clockwise(self):
        bm = self.ramp_mesh(RAMP_OUTLINE[::-1], 0.0, RAMP_HEIGHTS[::-1])
        self.assert_wedge(bm, RAMP_OUTLINE, 0.0, RAMP_HEIGHTS)

    # The normal stair beside a ramp builds as before: every step a closed box from its outline, bottom to top.
    def test_normal_steps_unchanged(self):
        params = sharp()
        floor = params["floors"][0]
        steps = copy.deepcopy(floor["stairs"][0]["steps"])
        floor["stairs"].append(ramp_stair("s2", DOWN_OUTLINE, -2.8, DOWN_HEIGHTS))
        result = self.build_open(params)
        self.assertEqual(result["output"]["counts"]["stairs"], 2)
        bm = mesh_of("f1_s1_Stair")
        self.assertTrue(all(len(e.link_faces) == 2 for e in bm.edges))
        self.assertEqual(len(bm.verts), 8 * len(steps))
        self.assertEqual(len(bm.faces), 8 * len(steps))
        expected = sorted(((p[0], p[1], z) for step in steps for z in (step["bottom"], step["top"])
                           for p in step["outline"]), key=lambda c: tuple(round(v, 3) for v in c))
        found = sorted(((v.co.x, v.co.y, v.co.z) for v in bm.verts), key=lambda c: tuple(round(v, 3) for v in c))
        self.assertEqual(len(found), len(expected))
        for got, want in zip(found, expected):
            for a, b in zip(got, want):
                self.assertAlmostEqual(a, b, delta=1e-5)
        self.assertTrue(all(abs(f.normal.z) < 1e-6 or abs(abs(f.normal.z) - 1.0) < 1e-6 for f in bm.faces))
        volume = sum((s["outline"][1][0] - s["outline"][0][0]) * (s["outline"][2][1] - s["outline"][1][1])
                     * (s["top"] - s["bottom"]) for s in steps)
        self.assertAlmostEqual(bm.calc_volume(signed=True), volume, places=4)
        self.assert_wedge(mesh_of("f1_s2_Stair"), DOWN_OUTLINE, -2.8, DOWN_HEIGHTS)

    # A ramp whose top points do not lie on one plane is a stair failure.
    def test_ramp_not_flat(self):
        params = sharp()
        params["floors"][0]["stairs"] = [ramp_stair("s1", RAMP_OUTLINE, 0.0, [0.0, 3.2, 2.0, 0.0])]
        result = self.build(params)
        self.assertEqual([p["code"] for p in result["output"]["problems"]], ["stair_failed"])
        self.assertEqual(result["output"]["counts"]["stairs"], 0)

    # A ramp with a top point below its bottom is a stair failure.
    def test_ramp_below_bottom(self):
        params = sharp()
        params["floors"][0]["stairs"] = [ramp_stair("s1", RAMP_OUTLINE, 0.0, [-0.5, 3.2, 3.2, -0.5])]
        result = self.build(params)
        self.assertEqual([p["code"] for p in result["output"]["problems"]], ["stair_failed"])


if __name__ == "__main__":
    unittest.main()
