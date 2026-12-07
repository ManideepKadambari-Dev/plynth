import math

import bmesh
import bpy

from build_helpers import BuildTest, load_params
from plynth import meshes
from plynth.building import clean_faces
from plynth.quality import topology
from test_build_steps import face_stats, plain_params, wrap_step

# A 4 by 3 metre wall face in the XZ plane, cut into triangles with an extra point in the middle of its bottom edge
# and one in the middle of the face, as a boolean leaves it.
FACE_POINTS = [(0.0, 0.0), (2.0, 0.0), (4.0, 0.0), (4.0, 3.0), (0.0, 3.0), (2.0, 1.5)]
FACE_TRIANGLES = [(0, 1, 5), (1, 2, 5), (2, 3, 5), (3, 4, 5), (4, 0, 5)]


# Makes an object from triangles of FACE_POINTS in the plane y = 0, the part past x = 2 turned by bend degrees, with
# UVs in metres (shifted on the last three triangles with uv_jump), and per triangle a material and a plynth_wall
# value from materials and walls.
def flat_object(name, materials=None, walls=None, bend=0.0, uv_jump=False):
    bm = bmesh.new()
    uv = meshes.uv_layer(bm)
    wall_layer = bm.faces.layers.int.new("plynth_wall")
    verts = []
    for x, z in FACE_POINTS:
        y = math.tan(math.radians(bend)) * max(0.0, x - 2.0)
        verts.append(bm.verts.new((x, y, z)))
    for index, triangle in enumerate(FACE_TRIANGLES):
        face = bm.faces.new([verts[i] for i in triangle])
        face.material_index = materials[index] if materials else 0
        face[wall_layer] = walls[index] if walls else 0
        for loop in face.loops:
            shift = 10.0 if uv_jump and index >= 2 else 0.0
            loop[uv].uv = (loop.vert.co.x + shift, loop.vert.co.z)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    for slot in range(max(materials or [0]) + 1):
        mesh.materials.append(bpy.data.materials.new("%s_%d" % (name, slot)))
    return obj


# Returns the total face area of a mesh.
def area_of(obj):
    return sum(polygon.area for polygon in obj.data.polygons)


class CleanFacesTests(BuildTest):
    # Triangles of one plane with one material and running UVs become one face with only its four corners: the
    # point on the bottom edge and the one inside are dropped, and the area is the same.
    def test_merges_one_plane_and_drops_points(self):
        obj = flat_object("plane")
        self.assertTrue(clean_faces.clean_object(obj, triangulate=False))
        self.assertEqual(len(obj.data.polygons), 1)
        self.assertEqual(len(obj.data.vertices), 4)
        self.assertAlmostEqual(area_of(obj), 12.0, places=6)

    # Triangulated, the clean face is two triangles, and neither is a sliver.
    def test_triangulates_without_slivers(self):
        obj = flat_object("plane_tris")
        self.assertTrue(clean_faces.clean_object(obj))
        obj.data.calc_loop_triangles()
        self.assertEqual(len(obj.data.loop_triangles), 2)
        self.assertEqual(topology.slivers_of(obj.data), 0)
        self.assertAlmostEqual(area_of(obj), 12.0, places=6)

    # Faces of another material, another wall or with a UV jump between them are never merged across.
    def test_keeps_different_faces_apart(self):
        cases = {
            "material": flat_object("two_materials", materials=[0, 0, 1, 1, 1]),
            "wall": flat_object("two_walls", walls=[0, 0, 1, 1, 1]),
            "uv": flat_object("uv_jump", uv_jump=True),
        }
        for name, obj in cases.items():
            with self.subTest(kind=name):
                clean_faces.clean_object(obj, triangulate=False)
                self.assertGreaterEqual(len(obj.data.polygons), 2)
                self.assertAlmostEqual(area_of(obj), 12.0, places=6)

    # A triangle with no area, its tip on the long edge of the triangle beside it, is unfolded by turning that edge:
    # both triangles then have area and the total is the same.
    def test_unfolds_a_flat_triangle(self):
        bm = bmesh.new()
        try:
            a, b, v, c = (bm.verts.new(p) for p in ((0.0, 0.0, 0.0), (4.0, 0.0, 0.0), (2.0, 0.0, 0.0), (2.0, 3.0, 0.0)))
            bm.faces.new([b, a, v])
            bm.faces.new([a, b, c])
            bm.normal_update()
            self.assertEqual(clean_faces.unfold_slivers(bm), 1)
            for face in bm.faces:
                self.assertGreater(face.calc_area(), 1.0)
                points = [vert.co for vert in face.verts]
                self.assertLessEqual(clean_faces.thinness(*points), clean_faces.SLIVER_RATIO)
            self.assertAlmostEqual(sum(face.calc_area() for face in bm.faces), 6.0, places=9)
        finally:
            bm.free()

    # A sliver whose neighbour has another material is left as it is.
    def test_keeps_a_sliver_across_materials(self):
        bm = bmesh.new()
        try:
            a, b, v, c = (bm.verts.new(p) for p in ((0.0, 0.0, 0.0), (4.0, 0.0, 0.0), (2.0, 0.0, 0.0), (2.0, 3.0, 0.0)))
            bm.faces.new([b, a, v]).material_index = 1
            bm.faces.new([a, b, c])
            bm.normal_update()
            self.assertEqual(clean_faces.unfold_slivers(bm), 0)
        finally:
            bm.free()

    # A face bent by one degree is a shape and stays as it was.
    def test_keeps_a_bend(self):
        obj = flat_object("bent", bend=1.0)
        corners = sorted(tuple(round(c, 6) for c in v.co) for v in obj.data.vertices)
        clean_faces.clean_object(obj, triangulate=False)
        after = sorted(tuple(round(c, 6) for c in v.co) for v in obj.data.vertices)
        self.assertTrue(set(after) <= set(corners))
        self.assertGreaterEqual(len(obj.data.polygons), 2)
        bent = [p for p in obj.data.polygons if abs(p.normal.y) > 1e-3]
        self.assertTrue(bent)


class CleanBuildTests(BuildTest):
    # In a built wall with openings, at a T junction and round corners, the clean keeps every side, room and
    # material with its area and the volume and has no more faces. The walls, slabs, floors, ceilings and roofs of
    # the door and the from_core fixtures end with no sliver triangle.
    def test_walls_keep_their_shape(self):
        seen = []

        def wrapper(real):
            def run(ctx):
                walls = list(ctx.state["walls_objects"].values())
                before = [(face_stats(w), meshes.volume(w), len(w.data.polygons)) for w in walls]
                real(ctx)
                after = [(face_stats(w), meshes.volume(w), len(w.data.polygons)) for w in walls]
                seen.append((before, after))
            return run

        wrap_step(self, "clean_faces", wrapper)
        for name in ("door", "round_arch_window", "from_core"):
            with self.subTest(fixture=name):
                self.setUp()
                seen.clear()
                result = self.build(plain_params(name))
                self.assertTrue(result["ok"], result["error"])
                self.assertEqual(len(seen), 1)
                for (stats, volume, faces), (stats_after, volume_after, faces_after) in zip(*seen[0]):
                    self.assertLessEqual(faces_after, faces)
                    self.assertAlmostEqual(volume_after, volume, delta=abs(volume) * 1e-6 + 1e-9)
                    for key in ("side", "room", "material"):
                        self.assertEqual(set(stats[key]), set(stats_after[key]), key)
                        for tag, area in stats[key].items():
                            self.assertAlmostEqual(stats_after[key][tag], area, delta=area * 1e-6 + 1e-9)
                if name == "round_arch_window":
                    continue
                bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
                for obj in bpy.data.objects:
                    if obj.type == "MESH" and obj.get("plynth_kind") in ("walls", "slab", "floor", "ceiling", "roof"):
                        self.assertEqual(topology.slivers_of(obj.data), 0, obj.name)

    # The build lists the clean step between the openings and the bevel.
    def test_step_order(self):
        result = self.build(load_params("square_room"))
        self.assertTrue(result["ok"], result["error"])
        steps = [s["step"] for s in result["output"]["steps"]]
        self.assertLess(steps.index("openings"), steps.index("clean_faces"))
        self.assertLess(steps.index("clean_faces"), steps.index("bevel"))


class TopologyCheckTests(BuildTest):
    # A long thin triangle is a sliver and a fat one is not.
    def test_finds_slivers(self):
        bm = bmesh.new()
        a, b, c = bm.verts.new((0.0, 0.0, 0.0)), bm.verts.new((5.0, 0.0, 0.0)), bm.verts.new((2.5, 0.00001, 0.0))
        bm.faces.new([a, b, c])
        d = bm.verts.new((0.0, 2.0, 0.0))
        bm.faces.new([a, d, b])
        mesh = bpy.data.meshes.new("sliver")
        bm.to_mesh(mesh)
        bm.free()
        self.assertEqual(topology.slivers_of(mesh), 1)

    # A point of one face that sits on the open edge of the face beside it is found; a closed mesh has none.
    def test_finds_points_on_open_edges(self):
        bm = bmesh.new()
        p = [bm.verts.new(co) for co in ((0, 0, 0), (2, 0, 0), (2, 1, 0), (0, 1, 0), (1, 0, 0), (1, -1, 0),
                                          (0, -1, 0), (2, -1, 0))]
        bm.faces.new([p[0], p[1], p[2], p[3]])
        bm.faces.new([p[6], p[5], p[4], p[0]])
        bm.faces.new([p[5], p[7], p[1], p[4]])
        mesh = bpy.data.meshes.new("crack")
        bm.to_mesh(mesh)
        bm.free()
        self.assertEqual(topology.t_vertices_of(mesh), 1)
        cube = bpy.data.meshes.new("cube")
        bm = bmesh.new()
        bmesh.ops.create_cube(bm, size=1.0)
        bm.to_mesh(cube)
        bm.free()
        self.assertEqual(topology.t_vertices_of(cube), 0)

    # The count read from the mesh arrays equals the count the bmesh version gave, on a grid with cracks, holes,
    # loose edges and loose points.
    def test_point_count_matches_the_bmesh_count(self):
        from mathutils import kdtree

        def reference(mesh):
            bm = bmesh.new()
            try:
                bm.from_mesh(mesh)
                suspect = [edge for edge in bm.edges if len(edge.link_faces) != 2]
                if not suspect:
                    return 0
                bm.verts.ensure_lookup_table()
                tree = kdtree.KDTree(len(bm.verts))
                for vert in bm.verts:
                    tree.insert(vert.co, vert.index)
                tree.balance()
                found = set()
                for edge in suspect:
                    a, b = edge.verts[0].co, edge.verts[1].co
                    direction = b - a
                    length = direction.length
                    if length < topology.ON_EDGE:
                        continue
                    for co, index, _ in tree.find_range((a + b) / 2.0, length / 2.0 + topology.ON_EDGE):
                        if bm.verts[index] in edge.verts:
                            continue
                        t = (co - a).dot(direction) / (length * length)
                        if (topology.ON_EDGE / length < t < 1.0 - topology.ON_EDGE / length and
                                (a + direction * t - co).length <= topology.ON_EDGE):
                            found.add(index)
                return len(found)
            finally:
                bm.free()

        bm = bmesh.new()
        grid = {}
        for x in range(7):
            for y in range(7):
                grid[(x, y)] = bm.verts.new((x * 0.7, y * 0.7, 0.0))
        for x in range(6):
            for y in range(6):
                if (x + y) % 5 == 4:
                    continue
                corners = [grid[(x, y)], grid[(x + 1, y)], grid[(x + 1, y + 1)], grid[(x, y + 1)]]
                if (x * 3 + y) % 4 == 0:
                    middle = bm.verts.new(((x + 0.5) * 0.7, y * 0.7, 0.0))
                    corners = [corners[0], middle, corners[1], corners[2], corners[3]]
                bm.faces.new(corners)
        bm.edges.new((bm.verts.new((9.0, 9.0, 0.0)), bm.verts.new((9.0, 10.0, 0.0))))
        bm.verts.new((20.0, 0.0, 0.0))
        mesh = bpy.data.meshes.new("grid_cracks")
        bm.to_mesh(mesh)
        bm.free()
        expected = reference(mesh)
        self.assertGreater(expected, 0)
        self.assertEqual(topology.t_vertices_of(mesh), expected)
        self.assertEqual(topology.t_vertices_of(bpy.data.meshes.new("nothing")), 0)
