import copy
import json
import os

import bmesh
import bpy
import numpy as np

import helpers
import sameness
import test_build_assets
from build_helpers import BuildTest
from plynth import meshes, shading
from plynth.building import collision
from plynth.building.loose_parts import mesh_needs_viewer_fix
from plynth.jobs import Context, Job
from plynth.materials import write_png
from test_collision_hulls import cylinder_points, noisy_points, sphere_points

PREVIEW_SIZE = 64


# Returns the vertex and face lists of a mesh as plain numbers, for comparing two hulls.
def describe(mesh):
    return ([tuple(v.co) for v in mesh.vertices], [tuple(p.vertices) for p in mesh.polygons]) if mesh else None


# Tells, the slow way through bmesh, whether the viewer cleanup would change the mesh.
def bmesh_would_change(mesh):
    bm = bmesh.new()
    bm.from_mesh(mesh)
    try:
        return (any(not e.link_faces for e in bm.edges) or any(not v.link_faces for v in bm.verts)
                or any(len(f.verts) > 4 for f in bm.faces))
    finally:
        bm.free()


class LibraryHullCacheTests(helpers.TempFolderTest):
    # Returns a context for a project whose job has its own cache and the shared library cache.
    def make_context(self, project, library=True):
        params = {"cache": {"folder": self.path(project, "cache"), "version": 1}}
        if library:
            params["cache"]["library_folder"] = self.path("library", "cache", "build")
        return Context(Job("build", "test-1", self.path("result.json"), params))

    def tearDown(self):
        collision.active_job = None
        super().tearDown()

    # A hull made with no cache, kept by a first project in the library and read back by a second project with an
    # empty project cache are the same mesh; the second one is a reused result.
    def test_cold_and_warm_library_hulls_equal_fresh_ones(self):
        for label, points in (("sphere", sphere_points()), ("cylinder", cylinder_points()), ("noisy", noisy_points())):
            collision.active_job = None
            fresh = collision.hull_points_mesh(label + "_fresh", points)
            first = self.make_context(label + "_first")
            collision.active_job = first
            cold = collision.hull_points_mesh(label + "_cold", points)
            self.assertNotIn("reused_results", first.state, label)
            second = self.make_context(label + "_second")
            collision.active_job = second
            warm = collision.hull_points_mesh(label + "_warm", points)
            self.assertEqual(second.state.get("reused_results"), 1, label)
            self.assertEqual(describe(cold), describe(fresh), label)
            self.assertEqual(describe(warm), describe(fresh), label)
            self.assertEqual(len(warm.edges), len(fresh.edges), label)

    # The points of a mesh read in one bulk read give the same hull as the points read one by one.
    def test_bulk_read_points_give_the_same_hull(self):
        bpy.ops.mesh.primitive_uv_sphere_add(segments=24, ring_count=12, radius=0.7)
        obj = bpy.context.active_object
        corners = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
        obj.data.vertices.foreach_get("co", corners)
        bulk = collision.hull_points_mesh("bulk", corners.reshape(-1, 3))
        single = collision.hull_points_mesh("single", [tuple(v.co) for v in obj.data.vertices])
        self.assertEqual(describe(bulk), describe(single))


class ViewerFixCheckTests(helpers.TempFolderTest):
    # The quick check agrees with bmesh on a clean box, a box with a loose point, one with a loose edge and an ngon.
    def test_agrees_with_bmesh(self):
        bpy.ops.mesh.primitive_cube_add()
        box = bpy.context.active_object.data
        self.assertFalse(mesh_needs_viewer_fix(box))
        self.assertFalse(bmesh_would_change(box))
        bpy.ops.mesh.primitive_circle_add(vertices=8, fill_type="NGON")
        ngon = bpy.context.active_object.data
        self.assertTrue(mesh_needs_viewer_fix(ngon))
        self.assertTrue(bmesh_would_change(ngon))
        loose = box.copy()
        bm = bmesh.new()
        bm.from_mesh(loose)
        bm.verts.new((5.0, 5.0, 5.0))
        bm.to_mesh(loose)
        bm.free()
        self.assertTrue(mesh_needs_viewer_fix(loose))
        self.assertTrue(bmesh_would_change(loose))
        bpy.ops.mesh.primitive_circle_add(vertices=6, fill_type="NOTHING")
        ring = bpy.context.active_object.data
        self.assertTrue(mesh_needs_viewer_fix(ring))
        self.assertTrue(bmesh_would_change(ring))

    # A clean mesh comes out of the cleanup unchanged, so leaving the cleanup out gives the same mesh.
    def test_clean_mesh_is_unchanged_by_the_cleanup(self):
        bpy.ops.mesh.primitive_uv_sphere_add(segments=16, ring_count=8)
        mesh = bpy.context.active_object.data
        before = describe(mesh)
        self.assertFalse(mesh_needs_viewer_fix(mesh))
        meshes.make_viewer_safe(mesh)
        self.assertEqual(describe(mesh), before)


class BuildSpeedSameTests(BuildTest):
    make_asset = test_build_assets.AssetBuildTests.make_asset
    params = test_build_assets.AssetBuildTests.params

    # Builds into its own folder, with no cache or with a project cache and the shared library cache, and returns
    # what the build gave: the scene prints of building.blend, materials.json with the folder taken out, the
    # prints of the preview copies and the result without times and reuse counts.
    def build_into(self, params, name, library):
        params = copy.deepcopy(params)
        params["output_folder"] = self.path(name)
        if library:
            params["cache"] = {"folder": self.path(name, "cache"), "version": 1,
                               "library_folder": self.path("library", "cache", "build")}
        result = self.run_task("build", params, job_id="build-1")
        self.assertTrue(result["ok"], result.get("error"))
        output = result["output"]
        reused = output.pop("reused_results", 0)
        output.pop("steps")
        folder = self.path(name)
        with open(os.path.join(folder, "materials.json"), "r", encoding="utf-8") as handle:
            materials = json.loads(handle.read().replace(folder, "<build>"))
        previews = sameness.file_prints(os.path.join(folder, params["preview_textures_folder"]))
        bpy.ops.wm.open_mainfile(filepath=os.path.join(folder, "building.blend"))
        prints = sameness.scene_prints(bpy.context.scene)
        text = json.dumps(output, sort_keys=True).replace(folder, "<build>")
        return {"scene": prints, "materials": materials, "previews": previews, "output": text}, reused

    # Gives the room's floor and ceiling a library material whose base colour and roughness pictures are larger
    # than the preview size, so the build makes preview copies of them (the sample assets have only small ones).
    def add_large_material(self, params):
        folder = self.path("library", "plaster")
        os.makedirs(folder, exist_ok=True)
        noise = np.random.RandomState(7)
        maps = {"opacity": None, "occlusion": None}
        for channel in ("base_color", "roughness"):
            maps[channel] = os.path.join(folder, channel + ".png").replace("\\", "/")
            write_png(maps[channel], noise.randint(0, 256, (4 * PREVIEW_SIZE, 4 * PREVIEW_SIZE, 3)).astype(np.uint8))
        for channel, rgb in (("normal", (128, 128, 255)), ("metallic", (0, 0, 0))):
            maps[channel] = os.path.join(folder, channel + ".png").replace("\\", "/")
            shading.write_constant_png(maps[channel], rgb)
        params["materials"] = [{"id": "plaster", "tile_size": {"width": 1.0, "height": 1.0}, "maps": maps}]
        for slot in params["slots"]:
            if slot["name"] in ("Living_Floor", "Living_Ceiling"):
                slot["material"] = "plaster"
        for room in params["floors"][0]["rooms"]:
            room["floor_material"] = "plaster"
            room["ceiling_material"] = "plaster"

    # No cache, a cold library cache and a warm one (a new project) give the same building.blend objects,
    # materials file, preview copies and result; the warm build reuses the library's hulls.
    def test_cold_and_warm_library_cache_give_the_same_build(self):
        params = self.params(preview_texture_size=PREVIEW_SIZE)
        self.add_large_material(params)
        plain, _ = self.build_into(params, "plain", library=False)
        cold, _ = self.build_into(params, "cold", library=True)
        warm, reused = self.build_into(params, "warm", library=True)
        self.assertTrue(plain["previews"], "the test makes no preview copies")
        self.assertEqual(cold, plain)
        self.assertEqual(warm, plain)
        self.assertGreater(reused, 0)
        self.assertTrue(os.path.isdir(self.path("library", "cache", "build", collision.LIBRARY_HULL_KIND)))
