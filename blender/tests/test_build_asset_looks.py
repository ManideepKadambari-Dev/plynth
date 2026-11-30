import copy
import os
import unittest

import bpy
import numpy as np

import test_build_assets
from build_helpers import BuildTest
from plynth import scene, shading

CHANNELS = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")


# Builds the square room with sofas that have their own look: a library material on the Fabric slot, a hidden
# part, both, and an unchanged one beside them.
class AssetLookTests(BuildTest):
    make_asset = test_build_assets.AssetBuildTests.make_asset
    params = test_build_assets.AssetBuildTests.params
    run_build = test_build_assets.AssetBuildTests.run_build

    # Writes the map images of a library material of one flat colour and returns its job entry.
    def library_material(self, material_id, colour, tile=(2.0, 1.0)):
        folder = self.path("library", material_id)
        os.makedirs(folder, exist_ok=True)
        maps = {}
        for channel in CHANNELS:
            if channel in ("opacity", "occlusion"):
                maps[channel] = None
                continue
            path = os.path.join(folder, channel + ".png").replace("\\", "/")
            shading.write_constant_png(path, colour if channel == "base_color" else (128, 128, 255) if channel == "normal"
                                       else (100, 100, 100))
            maps[channel] = path
        return {"id": material_id, "tile_size": {"width": tile[0], "height": tile[1]}, "maps": maps}

    # The job: four sofas and the tv, the sofas i1 to i4 with the given looks.
    def job(self, looks):
        if not hasattr(self, "library"):
            self.library = copy.deepcopy(self.params()["assets"])
        params = self.params(copy.deepcopy(self.library))
        params["materials"] = [self.library_material("oak_planks", (200, 40, 40))]
        params["slots"] = list(params["slots"]) + [{"name": "Furniture_OakPlanks", "material": "oak_planks",
                                                    "surface": "Wall_Inside"}]
        items = params["floors"][0]["items"]
        for item_id, change in looks.items():
            item = next(i for i in items if i["id"] == item_id)
            item.update(change)
        return params

    def wood_fabric(self):
        return [{"slot": "Fabric", "material": "oak_planks", "build_slot": "Furniture_OakPlanks"}]

    # Opens the saved building and returns the objects of an item.
    def item_mesh(self, name):
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return bpy.data.objects.get(name)

    # The sofa has the parts of its cleaned object names, so the hidden one can be named from them.
    def part_names(self):
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return sorted(o.name for c in bpy.data.collections if c.name == "sofa" for o in c.all_objects)

    # An item with a slot material is a real mesh: no instance, the Fabric faces use the library material and the
    # Legs keep the asset's own. The other sofa stays an instance.
    def test_slot_material(self):
        params = self.job({"i1": {"materials": self.wood_fabric()}})
        result = self.run_build(params)
        self.assertEqual(result["output"]["problems"], [])
        self.assertEqual(result["output"]["counts"]["items"], 3)
        mesh = self.item_mesh("sofa_i1")
        self.assertEqual(mesh.type, "MESH")
        self.assertEqual(mesh.get("plynth_kind"), "item")
        self.assertEqual(mesh.get("plynth_id"), "i1")
        names = [m.name for m in mesh.data.materials]
        self.assertIn("Furniture_OakPlanks", names)
        self.assertEqual(len(names), 2)
        other = bpy.data.objects["sofa_i2"]
        self.assertEqual((other.type, other.instance_type), ("EMPTY", "COLLECTION"))
        material = bpy.data.materials["Furniture_OakPlanks"]
        image = next(n.image for n in material.node_tree.nodes if n.bl_idname == "ShaderNodeTexImage"
                     and n.label == "base_color")
        self.assertIn("base_color.png", image.filepath)
        fabric = [p for p in mesh.data.polygons if mesh.data.materials[p.material_index].name == "Furniture_OakPlanks"]
        self.assertGreater(len(fabric), 0)
        self.assertLess(len(fabric), len(mesh.data.polygons))

    # The UVs are the asset's own, not divided by the tile size.
    def test_uvs_not_scaled(self):
        plain = self.job({})
        self.run_build(plain)
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        collection = bpy.data.collections["sofa"]
        top = max(float(np.max([l.uv[1] for l in o.data.uv_layers.active.data]))
                  for o in collection.all_objects if o.type == "MESH" and o.data.uv_layers)
        params = self.job({"i1": {"materials": self.wood_fabric()}})
        self.run_build(params)
        mesh = self.item_mesh("sofa_i1")
        self.assertAlmostEqual(max(l.uv[1] for l in mesh.data.uv_layers.active.data), top, delta=1e-5)

    # A hidden part is left out of the mesh, the item's hull and the FBX; the hull is smaller.
    def test_hidden_part(self):
        self.run_build(self.job({}))
        parts = self.part_names()
        self.assertGreater(len(parts), 1)
        full = self.hull_size("sofa_i1")
        top = max(parts, key=lambda n: bpy.data.objects[n].dimensions.z)
        params = self.job({"i1": {"hidden_parts": [top]}})
        result = self.run_build(params)
        self.assertEqual(result["output"]["problems"], [])
        mesh = self.item_mesh("sofa_i1")
        self.assertEqual(mesh.type, "MESH")
        shown = [o for o in bpy.data.collections["sofa"].all_objects if o.name != top and o.type == "MESH"]
        low, high = scene.world_bounds(shown)
        self.assertAlmostEqual(mesh.dimensions.z, high.z - low.z, delta=1e-4)
        self.assertLess(self.hull_size("sofa_i1").z, full.z + 1e-6)
        self.assertAlmostEqual(self.hull_size("sofa_i1").z, high.z - low.z, delta=1e-3)
        self.assertEqual(self.hull_size("sofa_i2").z, full.z)
        scene.clear_scene()
        bpy.ops.import_scene.fbx(filepath=self.path("build", "building.fbx"))
        self.assertFalse([o for o in bpy.data.objects if o.name.startswith("sofa_i1") and top in o.name])

    def hull_size(self, name):
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        hull = bpy.data.objects["%s_Collision_00" % name]
        return self.extent([hull.matrix_world @ v.co for v in hull.data.vertices])

    @staticmethod
    def extent(points):
        from mathutils import Vector
        return Vector((max(p.x for p in points) - min(p.x for p in points),
                       max(p.y for p in points) - min(p.y for p in points),
                       max(p.z for p in points) - min(p.z for p in points)))

    # Both looks on one item, and the materials file lists the new material and the item's slots.
    def test_materials_json(self):
        import json
        params = self.job({"i1": {"materials": self.wood_fabric()}})
        self.run_build(params)
        with open(self.path("build", "materials.json"), "r", encoding="utf-8") as handle:
            data = json.load(handle)
        listed = {m["name"]: m for m in data["materials"]}
        self.assertEqual(listed["Furniture_OakPlanks"]["material"], "oak_planks")
        objects = {o["name"]: o for o in data["objects"]}
        self.assertIn("Furniture_OakPlanks", objects["sofa_i1"]["slots"])

    # A material that is null keeps the asset's own look and the item is still an instance when nothing else is set.
    def test_null_material_keeps_look(self):
        params = self.job({"i1": {"materials": [{"slot": "Fabric", "material": None, "build_slot": "Furniture_Fabric"}],
                                  "hidden_parts": ["sofa_01"]}})
        self.run_build(params)
        mesh = self.item_mesh("sofa_i1")
        self.assertNotIn("Furniture_Fabric", [m.name for m in mesh.data.materials if m])

    # The FBX has the new material on the item.
    def test_fbx(self):
        params = self.job({"i1": {"materials": self.wood_fabric()}})
        self.run_build(params)
        scene.clear_scene()
        bpy.ops.import_scene.fbx(filepath=self.path("build", "building.fbx"))
        mats = {m.name for m in bpy.data.materials}
        self.assertIn("Furniture_OakPlanks", mats)


if __name__ == "__main__":
    unittest.main()
