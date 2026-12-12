import copy
import hashlib
import types
import unittest

import bmesh
import bpy
import numpy as np

import export_helpers
from build_helpers import BuildTest, load_params
from export_helpers import ExportTest, fixture_project
from plynth import registry
from plynth.exporting import Step, fix_uvs
from plynth.quality._common import polygon_areas
from plynth.quality.uvs import EMPTY_UV_AREA, MIN_FACE_AREA

FILLS = ("glass_wall", "fixed_window", "sliding_door", "window", "door")


# Returns the SHA 256 of a file.
def digest(path):
    with open(path, "rb") as handle:
        return hashlib.sha256(handle.read()).hexdigest()


# Makes a mesh object of a cube of the given size with no UV map, linked into the scene.
def cube_object(name, size=2.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=size)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Gives a mesh a UV map with every corner of every face on its own corner of the unit square, and returns it.
def unit_map(mesh, name):
    layer = mesh.uv_layers.new(name=name)
    corners = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
    for polygon in mesh.polygons:
        for k, loop in enumerate(polygon.loop_indices):
            layer.uv[loop].vector = corners[k % 4]
    return layer


# Puts every corner of one face on the same UV point, so the face has no UV area in that map.
def flatten_face(layer, polygon):
    for loop in polygon.loop_indices:
        layer.uv[loop].vector = (0.5, 0.5)


# Returns the UV area of every face of a mesh in one map.
def uv_areas(mesh, name):
    areas, _ = fix_uvs.face_areas(mesh, mesh.uv_layers[name])
    return areas


# Returns a stand in for an export context that holds the given meshes.
def context(meshes):
    return types.SimpleNamespace(state={"meshes": list(meshes)}, params={})


class FixUvStepTests(unittest.TestCase):
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)

    # A mesh without a UV map gets one projected in metres: each face of a 2 m cube spans 2 UV units.
    def test_map_made_in_metres(self):
        obj = cube_object("Railing")
        ctx = context([obj])
        fix_uvs.run(ctx)
        mesh = obj.data
        self.assertEqual([layer.name for layer in mesh.uv_layers], ["UVMap"])
        areas = uv_areas(mesh, "UVMap")
        self.assertTrue(np.allclose(areas, 4.0), areas)
        self.assertEqual(ctx.state["fixed_uvs"], [{"object": "Railing", "made": True, "faces": 6}])

    # A face with no UV area gets a projected one, and every other face keeps its UVs.
    def test_empty_face_projected(self):
        obj = cube_object("Door")
        layer = unit_map(obj.data, "UVMap")
        flatten_face(layer, obj.data.polygons[2])
        before = [tuple(layer.uv[i].vector) for i in range(len(obj.data.loops))]
        ctx = context([obj])
        fix_uvs.run(ctx)
        areas = uv_areas(obj.data, "UVMap")
        self.assertGreater(areas[2], EMPTY_UV_AREA)
        self.assertAlmostEqual(areas[2], 4.0, places=5)
        layer = obj.data.uv_layers["UVMap"]
        for polygon in obj.data.polygons:
            if polygon.index == 2:
                continue
            for loop in polygon.loop_indices:
                self.assertEqual(tuple(layer.uv[loop].vector), before[loop])
        self.assertEqual(ctx.state["fixed_uvs"], [{"object": "Door", "made": False, "faces": 1}])

    # A face that has no area in the shown map but has some in another map, as when parts with maps of other names
    # were joined, takes the UVs of that other map.
    def test_empty_face_borrows_other_map(self):
        obj = cube_object("Glass_door")
        shown = unit_map(obj.data, "UVMap")
        other = unit_map(obj.data, "UVChannel_1")
        polygon = obj.data.polygons[4]
        for loop in polygon.loop_indices:
            other.uv[loop].vector = (other.uv[loop].vector[0] * 0.25 + 0.5, other.uv[loop].vector[1] * 0.25)
        flatten_face(shown, polygon)
        fix_uvs.run(context([obj]))
        shown = obj.data.uv_layers["UVMap"]
        other = obj.data.uv_layers["UVChannel_1"]
        for loop in polygon.loop_indices:
            self.assertEqual(tuple(shown.uv[loop].vector), tuple(other.uv[loop].vector))

    # A face with no area of its own is left alone, and a mesh with usable UVs is not touched at all.
    def test_nothing_needed(self):
        obj = cube_object("Wall")
        unit_map(obj.data, "UVMap")
        mesh = obj.data
        ctx = context([obj])
        fix_uvs.run(ctx)
        self.assertIs(obj.data, mesh)
        self.assertEqual(ctx.state["fixed_uvs"], [])

    # A mesh shared with another object is copied before it changes, so the other object and the source keep
    # their UVs as they were.
    def test_shared_mesh_copied(self):
        obj = cube_object("Asset_copy")
        layer = unit_map(obj.data, "UVMap")
        flatten_face(layer, obj.data.polygons[0])
        source = obj.data
        twin = bpy.data.objects.new("Asset_source", source)
        bpy.context.scene.collection.objects.link(twin)
        fix_uvs.run(context([obj]))
        self.assertIsNot(obj.data, source)
        self.assertIs(twin.data, source)
        self.assertLess(uv_areas(source, "UVMap")[0], EMPTY_UV_AREA)
        self.assertGreater(uv_areas(obj.data, "UVMap")[0], EMPTY_UV_AREA)


class FixUvExportTests(ExportTest):
    # Registers an export step that runs just before fix_uvs and changes the scene, removed when the test ends.
    def inject(self, fault):
        registry.EXPORT_STEPS._entries.pop("fault_uvs", None)
        registry.EXPORT_STEPS.register("fault_uvs", Step(fix_uvs.ORDER - 1, "Making a fault", fault))
        self.addCleanup(registry.EXPORT_STEPS._entries.pop, "fault_uvs", None)

    # A furniture item whose asset came without UVs, and a wall with a face of no UV area, export with usable UVs and
    # the asset's file is the same afterwards. The uvs check finds no empty UVs. The new map is projected in metres in
    # the sofa's own frame, so opposite faces share space and the check warns about that overlap on the sofas only.
    def test_asset_without_uvs(self):
        fixture_project(clean=True)
        asset_file = export_helpers._clean_fixture["builder"].path("library", "sofa", "asset.blend")
        before = digest(asset_file)
        stripped = []

        def fault(ctx):
            for obj in ctx.state["meshes"]:
                if obj.get("plynth_asset") == "sofa":
                    while obj.data.uv_layers:
                        obj.data.uv_layers.remove(obj.data.uv_layers[0])
                    stripped.append(obj.name)
                elif obj.get("plynth_kind") == "wall" or obj.name.endswith("Walls"):
                    flatten_face(obj.data.uv_layers[0], obj.data.polygons[0])

        self.inject(fault)
        result = self.export(clean=True)
        self.assertTrue(result["ok"], result["error"])
        self.assertTrue(stripped)
        checks = {c["id"]: c for c in result["output"]["checks"]}
        uvs = checks["uvs"]
        self.assertIn(uvs["status"], ("pass", "warning"), uvs)
        for found in uvs.get("findings") or []:
            self.assertIn(found["plan_id"], [item_id for item_id, *_ in export_helpers.SOFAS], uvs)
            self.assertIn("overlap", found["message"], uvs)
        self.assertEqual(digest(asset_file), before)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=self.path("export", ".staging", "Square.fbx"))
        for obj in [o for o in bpy.data.objects if o.type == "MESH"]:
            if obj.name.startswith("UCX_"):
                continue
            self.assertTrue(len(obj.data.uv_layers), obj.name)
            areas = polygon_areas(obj.data)
            if areas is not None:
                empty = int(np.count_nonzero((areas[0] < EMPTY_UV_AREA) & (areas[1] > MIN_FACE_AREA)))
                self.assertEqual(empty, 0, obj.name)


class FillUvTests(BuildTest):
    # Every glass pane and frame Plynth builds for a door or window has UVs with area on every face, for each fill
    # the owner's test project uses.
    def test_fill_uvs(self):
        params = copy.deepcopy(load_params("from_core"))
        number = 0
        for floor in params["floors"]:
            for opening in floor.get("openings", []):
                if opening.get("type") in ("door", "window"):
                    opening["fill"] = FILLS[number % len(FILLS)]
                    number += 1
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", params.get("blend_file", "building.blend")))
        fills = [o for o in bpy.data.objects if o.type == "MESH" and o.get("plynth_kind") in ("door", "window")]
        self.assertTrue(fills)
        glass = 0
        for obj in fills:
            areas = polygon_areas(obj.data)
            self.assertIsNotNone(areas, obj.name)
            empty = int(np.count_nonzero((areas[0] < EMPTY_UV_AREA) & (areas[1] > MIN_FACE_AREA)))
            self.assertEqual(empty, 0, obj.name)
            glass += sum(1 for m in obj.data.materials if m is not None and "Glass" in m.name)
        self.assertGreater(glass, 0)


if __name__ == "__main__":
    unittest.main()
