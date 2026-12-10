import math

import bpy

import opening_helpers as oh
import slope_helpers as sh
from build_helpers import BuildTest
from plynth import meshes

CUT_SIDE = 4
RIGHT = (0.0, -1.0)
EAST = (1.0, 0.0)


# Opens the built file and returns the walls object of the floor.
def open_walls(test):
    bpy.ops.wm.open_mainfile(filepath=test.path("build", "building.blend"))
    return bpy.data.objects["f1_Walls"]


# Returns the world points of the vertices of an object.
def world_points(obj):
    return [obj.matrix_world @ v.co for v in obj.data.vertices]


# Returns the mean of a list of numbers.
def mean(values):
    return sum(values) / len(values)


class SlopedWallTests(BuildTest):
    # Builds one job of the floors and checks it went through without problems.
    def build_floors(self, floors):
        params = sh.job(floors)["params"]
        params["settings"]["bevel_width"] = 0.0
        result = self.build(params)
        self.assertTrue(result["ok"], result.get("error"))
        self.assertEqual(result["output"]["problems"], [])
        return result

    # A leaning free wall keeps its volume and its top moves sideways by height times the tangent of the lean.
    def test_leaning_wall_shears_without_changing_volume(self):
        self.build_floors([sh.free_wall_floor("w9", 6.0, 5.0, 0.6, 2.0, 20.0, 0.0, [])])
        walls = open_walls(self)
        self.assertTrue(meshes.is_manifold(walls))
        self.assertAlmostEqual(abs(meshes.volume(walls)), 5.0 * 0.6 * 2.0, delta=1e-4)
        top = [p for p in world_points(walls) if abs(p.z - 2.0) < 1e-6]
        low = [p for p in world_points(walls) if abs(p.z) < 1e-6]
        shift = math.tan(math.radians(20.0)) * 2.0
        self.assertAlmostEqual(mean([p.y for p in top]) - mean([p.y for p in low]), -shift, delta=1e-5)
        self.assertAlmostEqual(min(p.x for p in top), 6.0, delta=1e-6)

    # A battered wall is thinner at the top and both faces are flat planes.
    def test_batter_thins_the_top(self):
        self.build_floors([sh.free_wall_floor("w9", 6.0, 5.0, 0.6, 2.0, 0.0, 0.2, [])])
        walls = open_walls(self)
        self.assertTrue(meshes.is_manifold(walls))
        self.assertAlmostEqual(abs(meshes.volume(walls)), 5.0 * 2.0 * (0.6 - 0.2), delta=1e-4)
        top = [p.y for p in world_points(walls) if abs(p.z - 2.0) < 1e-6]
        self.assertAlmostEqual(max(top) - min(top), 0.6 - 0.4, delta=1e-6)

    # A negative batter flares the wall toward the top.
    def test_negative_batter_flares(self):
        self.build_floors([sh.free_wall_floor("w9", 6.0, 5.0, 0.6, 2.0, 0.0, -0.3, [])])
        walls = open_walls(self)
        self.assertTrue(meshes.is_manifold(walls))
        top = [p.y for p in world_points(walls) if abs(p.z - 2.0) < 1e-6]
        self.assertAlmostEqual(max(top) - min(top), 0.6 + 0.6, delta=1e-6)

    # The window cut and its fill lean with the wall: the reveal and the frame are further toward the wall's right side
    # at the top of the opening than at its sill, by the opening's height times the tangent of the lean.
    def test_window_follows_the_lean(self):
        wall = (15.0, 0.0, 0.6, 2.8)
        window = sh.opening("o1", "w9", "window", "rectangle", oh.rectangle(1.2, 1.2), 1.2, 1.2, 0.9, (8.5, 0.0), EAST,
                            RIGHT, wall)
        self.build_floors([sh.free_wall_floor("w9", 6.0, 5.0, 0.6, 2.8, 15.0, 0.0, [window])])
        walls = open_walls(self)
        self.assertTrue(meshes.is_manifold(walls))
        mesh = walls.data
        side = mesh.attributes["plynth_side"]
        cut = [p for p in mesh.polygons if side.data[p.index].value == CUT_SIDE]
        self.assertGreater(len(cut), 0)
        low, high = [], []
        for polygon in cut:
            for index in polygon.vertices:
                point = walls.matrix_world @ mesh.vertices[index].co
                if abs(point.z - 0.9) < 1e-6:
                    low.append(point.y)
                if abs(point.z - 2.1) < 1e-6:
                    high.append(point.y)
        shift = math.tan(math.radians(15.0)) * 1.2
        self.assertAlmostEqual(mean(high) - mean(low), -shift, delta=1e-4)
        fill = [obj for obj in bpy.data.objects if obj.get("plynth_id") == "o1"]
        self.assertGreater(len(fill), 0)
        for obj in fill:
            points = world_points(obj)
            zs = sorted(p.z for p in points)
            bottom = [p.y for p in points if p.z < zs[0] + 0.02]
            top = [p.y for p in points if p.z > zs[-1] - 0.02]
            self.assertAlmostEqual(mean(top) - mean(bottom), -math.tan(math.radians(15.0)) * (zs[-1] - zs[0]),
                                   delta=0.02)

    # A window and a door in a battered wall are cut right through it: the walls stay one closed solid.
    def test_openings_in_a_battered_wall(self):
        wall = (0.0, 0.2, 0.6, 2.4)
        window = sh.opening("o1", "w9", "window", "rectangle", oh.rectangle(1.2, 1.0), 1.2, 1.0, 1.0, (7.5, 0.0), EAST,
                            RIGHT, wall)
        door = sh.opening("o2", "w9", "door", "rectangle", oh.rectangle(0.9, 2.0), 0.9, 2.0, 0.0, (9.5, 0.0), EAST,
                          RIGHT, wall)
        self.build_floors([sh.free_wall_floor("w9", 6.0, 5.0, 0.6, 2.4, 0.0, 0.2, [window, door])])
        walls = open_walls(self)
        self.assertTrue(meshes.is_manifold(walls))
        full = 5.0 * 2.4 * (0.6 - 0.2)
        self.assertLess(abs(meshes.volume(walls)), full - 0.5)
        self.assertGreater(abs(meshes.volume(walls)), full - 3.5)

    # A room with one wall leaning out stays closed, its ceiling follows the top of the walls and its upright
    # walls keep their shape.
    def test_room_with_a_leaning_wall(self):
        lean = -10.0
        wall = (lean, 0.0, oh.THICKNESS, 3.0)
        window = sh.opening("o1", "w1", "window", "rectangle", oh.rectangle(1.2, 1.2), 1.2, 1.2, 0.9, (2.0, 0.0), EAST,
                            RIGHT, wall)
        self.build_floors([sh.room_floor({"w1": (lean, 0.0)}, [window])])
        walls = open_walls(self)
        self.assertTrue(meshes.is_manifold(walls))
        shift = math.tan(math.radians(-lean)) * 3.0
        top = [p for p in world_points(walls) if abs(p.z - 3.0) < 1e-6]
        self.assertAlmostEqual(max(p.y for p in top), 0.1 + shift, delta=1e-5)
        self.assertAlmostEqual(min(p.y for p in top), -4.1, delta=1e-5)
        ceiling = bpy.data.objects["f1_r1_Ceiling"]
        ceiling_y = [p.y for p in world_points(ceiling)]
        self.assertAlmostEqual(max(ceiling_y), -0.1 + shift, delta=1e-5)
        self.assertAlmostEqual(min(ceiling_y), -3.9, delta=1e-5)

    # A plan with no sloped wall builds the same walls as before: no slope data, upright side faces.
    def test_upright_walls_are_unchanged(self):
        floor = sh.room_floor({}, [])
        self.assertNotIn("slope", floor["wall_solids"][0]["outline"])
        self.build_floors([floor])
        walls = open_walls(self)
        for polygon in walls.data.polygons:
            if abs(polygon.normal.z) < 0.5:
                self.assertAlmostEqual(polygon.normal.z, 0.0, delta=1e-6)
