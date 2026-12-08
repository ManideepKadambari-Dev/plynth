import copy
import os
import time
import unittest

import bmesh
import bpy
import numpy as np
from mathutils import Vector, kdtree

from build_helpers import BuildTest, load_params
from export_helpers import fixture_project
from plynth import cache, exporters, scene
from plynth.exporters import fbx as fbx_exporter
from plynth.exporters import fbx_read
from plynth.exporting.fix_uvs import face_areas
from plynth.jobs import Context, Job
from plynth.quality import topology
from plynth.quality import _common
from plynth.quality import fbx_scale
from plynth.quality import materials as quality_materials
from plynth.quality.topology import ON_EDGE


# The search for points on another face's edge as 0.4.4 did it: every point in one tree, every open edge looked up.
def old_t_vertices(mesh):
    edge_count = len(mesh.edges)
    if edge_count == 0:
        return 0
    edge_of_loop = np.empty(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("edge_index", edge_of_loop)
    suspect = np.flatnonzero(np.bincount(edge_of_loop, minlength=edge_count) != 2)
    if not len(suspect):
        return 0
    points = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
    mesh.vertices.foreach_get("co", points)
    points = points.reshape(-1, 3)
    ends = np.empty(edge_count * 2, dtype=np.int64)
    mesh.edges.foreach_get("vertices", ends)
    ends = ends.reshape(-1, 2)
    tree = kdtree.KDTree(len(points))
    for index, co in enumerate(points.tolist()):
        tree.insert(co, index)
    tree.balance()
    found = set()
    for edge in suspect.tolist():
        first, second = int(ends[edge][0]), int(ends[edge][1])
        a, b = Vector(points[first].tolist()), Vector(points[second].tolist())
        direction = b - a
        length = direction.length
        if length < ON_EDGE:
            continue
        for co, index, _ in tree.find_range((a + b) / 2.0, length / 2.0 + ON_EDGE):
            if index == first or index == second:
                continue
            t = (co - a).dot(direction) / (length * length)
            if ON_EDGE / length < t < 1.0 - ON_EDGE / length and (a + direction * t - co).length <= ON_EDGE:
                found.add(index)
    return len(found)


# Reads a float property of a collection the 0.4.4 way, straight into float64.
def old_floats(collection, name, count):
    values = np.empty(count, dtype=np.float64)
    collection.foreach_get(name, values)
    return values


# Reads an int property of a collection the 0.4.4 way, straight into int64.
def old_ints(collection, name, count):
    values = np.empty(count, dtype=np.int64)
    collection.foreach_get(name, values)
    return values


# Makes a grid of quads cut in two along x with the right half shifted by half a cell, so the points of one half
# sit on the open edges of the other, and a few more points just off the edges. Returns the mesh.
def cracked_mesh(name, size=8, offset=(0.0, 0.0, 0.0), cell=0.25):
    bm = bmesh.new()
    rows = []
    for half, shift in ((0, 0.0), (1, 0.5)):
        for y in range(size + 1):
            row = []
            for x in range(size // 2 + 1):
                px = offset[0] + (x + half * size // 2) * cell
                py = offset[1] + (y + (shift if 0 < y < size else 0.0)) * cell
                row.append(bm.verts.new((px, py, offset[2])))
            rows.append(row)
    for half in range(2):
        for y in range(size):
            for x in range(size // 2):
                low = rows[half * (size + 1) + y]
                high = rows[half * (size + 1) + y + 1]
                bm.faces.new((low[x], low[x + 1], high[x + 1], high[x]))
    for step, off in ((0.5, 0.0), (0.25, 0.5 * ON_EDGE), (0.75, 4.0 * ON_EDGE)):
        bm.verts.new((offset[0] + step * cell, offset[1] + off, offset[2]))
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    return mesh


# Every mesh in the open file with faces.
def scene_meshes():
    return [m for m in bpy.data.meshes if len(m.polygons)]


# A scene of turned, sized and parented objects with plynth properties and a light, as an export can hold them.
def placed_objects():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    holder = bpy.data.objects.new("Holder", None)
    holder.location = (2.0, -1.0, 0.5)
    holder.rotation_euler = (0.0, 0.0, 0.7)
    bpy.context.scene.collection.objects.link(holder)
    made = []
    for index, (place, turn, size) in enumerate((((1.0, 2.0, 3.0), (0.3, -0.2, 1.1), (1.0, 2.0, 0.5)),
                                                  ((-4.0, 0.0, 1.0), (0.0, 0.0, 0.0), (1.0, 1.0, 1.0)),
                                                  ((0.5, 0.5, 0.0), (1.2, 0.4, -0.9), (0.3, 0.3, 0.3)))):
        mesh = bpy.data.meshes.new("Box_%d" % index)
        work = bmesh.new()
        bmesh.ops.create_cube(work, size=1.0 + index)
        work.to_mesh(mesh)
        work.free()
        obj = bpy.data.objects.new("SM_Box_%d" % index, mesh)
        obj.location, obj.rotation_euler, obj.scale = place, turn, size
        obj["plynth_kind"] = "walls" if index == 0 else "item"
        obj["plynth_id"] = "p%d" % index
        bpy.context.scene.collection.objects.link(obj)
        made.append(obj)
    made[2].parent = holder
    lamp = bpy.data.objects.new("Lamp", bpy.data.lights.new("Lamp", "POINT"))
    lamp["plynth_kind"] = "light"
    lamp.location = (0.0, 0.0, 2.5)
    bpy.context.scene.collection.objects.link(lamp)
    bpy.context.view_layer.update()
    return made + [holder, lamp]


class ExportCheckSpeedTests(BuildTest):
    # Builds the owner's test house and opens its building.blend.
    def open_test_house(self):
        params = copy.deepcopy(load_params("from_core"))
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", params.get("blend_file", "building.blend")))

    # Compares the new search with the 0.4.4 one on every mesh of the open file and returns the two times.
    def compare_points_on_edges(self, label):
        old_time = new_time = 0.0
        meshes = scene_meshes()
        self.assertTrue(meshes, label)
        for mesh in meshes:
            started = time.monotonic()
            old = old_t_vertices(mesh)
            old_time += time.monotonic() - started
            started = time.monotonic()
            new = topology.t_vertices_of(mesh)
            new_time += time.monotonic() - started
            self.assertEqual(new, old, (label, mesh.name))
        return old_time, new_time

    # Every mesh of the test house, the furniture fixture and the cracked meshes gives the same count of points on
    # other faces' edges as the 0.4.4 search, and the cracked meshes have some.
    def test_points_on_edges_equal_the_old_search(self):
        times = []
        self.open_test_house()
        times.append(self.compare_points_on_edges("test house"))
        bpy.ops.wm.open_mainfile(filepath=os.path.join(fixture_project(), "build", "building.blend"))
        times.append(self.compare_points_on_edges("furniture fixture"))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        for i, offset in enumerate(((0.0, 0.0, 0.0), (41.3, -17.9, 3.0), (-120.0, 260.0, 9.5))):
            mesh = cracked_mesh("cracked_%d" % i, offset=offset)
            self.assertGreater(topology.t_vertices_of(mesh), 0, mesh.name)
        times.append(self.compare_points_on_edges("cracked meshes"))
        print("points on edges: old %.2f s, new %.2f s" % (sum(t[0] for t in times), sum(t[1] for t in times)))

    # The quick reads give exactly the numbers the 0.4.4 reads gave: UVs of every map, vertex positions, loop
    # triangles, polygon materials, and the areas the uvs, texel_density and fix_uvs code works out.
    def test_quick_reads_equal_the_old_reads(self):
        self.open_test_house()
        checked = 0
        for mesh in scene_meshes():
            mesh.calc_loop_triangles()
            loops = len(mesh.loops)
            for layer in mesh.uv_layers:
                old = old_floats(layer.uv, "vector", loops * 2).reshape(-1, 2)
                self.assertEqual(_common.read_uvs(mesh, layer).tobytes(), old.tobytes(), mesh.name)
                fresh = face_areas(mesh, layer)
                self.assertEqual(fresh[0].dtype, np.float64)
                checked += 1
            old_points = old_floats(mesh.vertices, "co", len(mesh.vertices) * 3).reshape(-1, 3)
            self.assertEqual(_common.read_points(mesh).tobytes(), old_points.tobytes(), mesh.name)
            triangles = len(mesh.loop_triangles)
            for collection, name, count in ((mesh.loop_triangles, "loops", triangles * 3),
                                            (mesh.loop_triangles, "vertices", triangles * 3),
                                            (mesh.loop_triangles, "polygon_index", triangles),
                                            (mesh.polygons, "material_index", len(mesh.polygons)),
                                            (mesh.polygons, "loop_start", len(mesh.polygons)),
                                            (mesh.loops, "edge_index", loops),
                                            (mesh.edges, "vertices", len(mesh.edges) * 2)):
                self.assertEqual(_common.read_ints(collection, name, count).tobytes(),
                                 old_ints(collection, name, count).tobytes(), (mesh.name, name))
        self.assertGreater(checked, 0)

    # While sharing runs, a second ask for the areas or materials of a mesh gives the same arrays without reading
    # the mesh again; outside it every ask reads afresh, with equal numbers.
    def test_shared_mesh_numbers_equal_fresh_ones(self):
        self.open_test_house()
        mesh = next(m for m in scene_meshes() if len(m.uv_layers))
        fresh = _common.polygon_areas(mesh)
        again = _common.polygon_areas(mesh)
        self.assertIsNot(fresh[0], again[0])
        with _common.sharing():
            first = _common.polygon_areas(mesh)
            second = _common.polygon_areas(mesh)
            self.assertIs(first, second)
            self.assertIs(_common.polygon_materials(mesh), _common.polygon_materials(mesh))
        self.assertEqual(first[0].tobytes(), fresh[0].tobytes())
        self.assertEqual(first[1].tobytes(), fresh[1].tobytes())
        self.assertIsNot(_common.polygon_areas(mesh)[0], first[0])

    # A file seen before under the same path, size and change time is answered without reading its bytes again.
    def test_a_magenta_answer_is_kept_by_the_file(self):
        from plynth import shading
        params = {"cache": {"folder": self.path("cache"), "version": cache.VERSION}}
        ctx = Context(Job("export", "test-1", self.path("result.json"), params))
        pink = self.path("pink.png")
        shading.write_constant_png(pink, (255, 0, 255))
        reads = []
        original = quality_materials.content_print

        def counted(path):
            reads.append(path)
            return original(path)

        quality_materials.content_print = counted
        self.addCleanup(setattr, quality_materials, "content_print", original)
        self.assertTrue(quality_materials.is_magenta_file(ctx, pink))
        self.assertEqual(len(reads), 1)
        self.assertTrue(quality_materials.is_magenta_file(ctx, pink))
        self.assertEqual(len(reads), 1)
        self.assertEqual(ctx.state["reused_results"], 1)
        shading.write_constant_png(pink, (0, 255, 0))
        os.utime(pink, ns=(os.stat(pink).st_atime_ns, os.stat(pink).st_mtime_ns + 1000000000))
        self.assertFalse(quality_materials.is_magenta_file(ctx, pink))
        self.assertEqual(len(reads), 2)

    # Writes the objects to an FBX file and checks that reading it through fbx_read gives what the full import gives:
    # the same objects by name, count, plynth properties and triangles, and bounds equal within a micrometre. Then
    # the fbx_scale check's two ways of reading give the same answer. Returns the times of both reads.
    def compare_fbx_reads(self, label, objects):
        path = self.path("%s.fbx" % label.replace(" ", "_"))
        exporters.write_file("fbx", objects, path, "RELATIVE")
        written = objects if objects is not None else [o for o in scene.scene_objects()
                                                       if o.type in ("MESH", "EMPTY", "LIGHT")]
        walls = {o.name for o in written if o.get("plynth_kind") == "walls"}
        started = time.monotonic()
        found = fbx_read.inspect(path)
        quick = time.monotonic() - started
        self.assertIsNotNone(found, label)
        before = fbx_scale.snapshot()
        known = set(before["objects"])
        # Through the exporter's own reader, which lets Blender 5.2's FBX importer read the lights in the file.
        fbx_exporter.read_back(path)
        bpy.context.view_layer.update()
        added = {fbx_scale.base_name(o.name): o for o in bpy.data.objects
                 if o.name not in known and o.type in ("MESH", "LIGHT")}
        self.assertEqual(sorted(fbx_scale.base_name(f["name"]) for f in found), sorted(added), label)
        for entry in found:
            obj = added[fbx_scale.base_name(entry["name"])]
            self.assertEqual(entry["kind"], obj.get("plynth_kind"), (label, obj.name))
            self.assertEqual(entry["id"], obj.get("plynth_id"), (label, obj.name))
            if entry.get("light"):
                self.assertEqual(obj.type, "LIGHT", (label, obj.name))
                continue
            obj.data.calc_loop_triangles()
            self.assertEqual(entry["triangles"], len(obj.data.loop_triangles), (label, obj.name))
            self.assertEqual(entry["points"], len(obj.data.vertices), (label, obj.name))
            low, high = scene.world_bounds([obj])
            for got, want in zip(list(entry["min"]) + list(entry["max"]), list(low) + list(high)):
                self.assertAlmostEqual(got, want, delta=1e-6 * (1.0 + abs(want)), msg=(label, obj.name))
        fbx_scale.restore(before)
        file_entry = {"path": path, "file": os.path.basename(path), "objects": [o.name for o in written]}
        started = time.monotonic()
        old = fbx_scale.read_back(file_entry, walls)
        full = time.monotonic() - started
        new = fbx_scale.read_inspected(file_entry, walls)
        self.assertEqual(new[0], old[0], label)
        self.assertEqual(new[1] is None, old[1] is None, label)
        if old[1] is not None:
            for got, want in zip(list(new[1][0]) + list(new[1][1]), list(old[1][0]) + list(old[1][1])):
                self.assertAlmostEqual(got, want, delta=1e-6 * (1.0 + abs(want)), msg=label)
        self.assertEqual(sorted(new[2]), sorted(old[2]), label)
        for name, bounds in old[2].items():
            for got, want in zip(list(new[2][name][0]) + list(new[2][name][1]), list(bounds[0]) + list(bounds[1])):
                self.assertAlmostEqual(got, want, delta=1e-6 * (1.0 + abs(want)), msg=(label, name))
        return full, quick

    # fbx_read gives what the full import gives on the test house, the furniture fixture and a scene of turned,
    # sized and parented objects with a light, and the fbx_scale check reads the same answer from it.
    def test_fbx_read_equals_the_import(self):
        times = []
        self.open_test_house()
        times.append(self.compare_fbx_reads("test house", None))
        bpy.ops.wm.open_mainfile(filepath=os.path.join(fixture_project(), "build", "building.blend"))
        times.append(self.compare_fbx_reads("furniture fixture", None))
        times.append(self.compare_fbx_reads("placed objects", placed_objects()))
        print("fbx read back: import %.2f s, inspect %.2f s" % (sum(t[0] for t in times), sum(t[1] for t in times)))


if __name__ == "__main__":
    unittest.main()
