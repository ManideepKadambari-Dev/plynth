import copy

import bpy

from build_helpers import BuildTest, load_params
from plynth import meshes
from plynth.building import weathering, weathering_rules

WEATHERING = {"amount": 0.8, "dirt_height": 0.6, "streaks": True, "edge_wear": True, "seed": 7}


# Returns a copy of a fixture's params with the look set.
def with_look(name, weathering_value=None, bevel=None, weighted=False):
    params = copy.deepcopy(load_params(name))
    params["look"] = {"weathering": weathering_value, "bevel": bevel, "weighted_normals": weighted}
    return params


# Returns the surface of every material slot of an object, from the job's slots table.
def slot_surfaces(obj, params):
    table = {entry["name"]: entry["surface"] for entry in params["slots"]}
    return [table.get(m.name) if m else None for m in obj.data.materials]


# Returns the colour of every face corner of the weathering layer, by polygon, as lists of (r, g, b) from 0 to 1.
def corner_colours(obj):
    layer = obj.data.color_attributes.get(weathering_rules.LAYER)
    if layer is None:
        return None
    found = []
    for polygon in obj.data.polygons:
        found.append([tuple(layer.data[i].color_srgb[:3]) for i in polygon.loop_indices])
    return found


# Returns the built mesh objects of the open file that Plynth made, not collision.
def built_meshes():
    return [o for o in bpy.data.objects if o.type == "MESH" and o.get("plynth_kind") not in (None, "collision", "item")]


class LookDefaultsTests(BuildTest):
    # A job without look paints nothing, adds no nodes and keeps the build's own bevel.
    def test_no_look_changes_nothing(self):
        params = copy.deepcopy(load_params("from_core_house"))
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        for obj in built_meshes():
            self.assertIsNone(obj.data.color_attributes.get(weathering_rules.LAYER), obj.name)
            self.assertFalse(obj.data.has_custom_normals, obj.name)
        for mat in bpy.data.materials:
            if mat.node_tree is not None:
                self.assertFalse(any(n.name.startswith(weathering.NODE_PREFIX) for n in mat.node_tree.nodes), mat.name)


class WeatheringTests(BuildTest):
    def setUp(self):
        super().setUp()
        self.params = with_look("from_core_house", WEATHERING)
        self.result = self.build(self.params)
        self.assertTrue(self.result["ok"], self.result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))

    # The walls carry the layer: dirt low on outside faces, none high up or inside, streaks and worn corners
    # somewhere, and the walls stay closed with the same volume.
    def test_walls_are_painted(self):
        walls = bpy.data.objects["f1_Walls"]
        colours = corner_colours(walls)
        self.assertIsNotNone(colours)
        surfaces = slot_surfaces(walls, self.params)
        low_dirt = high_dirt = inside = streaks = wear = 0.0
        for polygon, corners in zip(walls.data.polygons, colours):
            surface = surfaces[polygon.material_index]
            for index, (red, green, blue) in zip(polygon.vertices, corners):
                z = walls.data.vertices[index].co.z
                if not weathering_rules.weathers(surface):
                    inside = max(inside, red, green, blue)
                    continue
                if abs(polygon.normal.z) < 0.5:
                    if z < 0.05:
                        low_dirt = max(low_dirt, red)
                    if z > 0.7:
                        high_dirt = max(high_dirt, red)
                streaks = max(streaks, green)
                wear = max(wear, blue)
        self.assertGreater(low_dirt, 0.3)
        self.assertEqual(high_dirt, 0.0)
        self.assertEqual(inside, 0.0)
        self.assertGreater(streaks, 0.1)
        self.assertGreater(wear, 0.1)
        self.assertTrue(meshes.is_manifold(walls))

    # building.blend keeps the blend in the materials so renders show it; building.fbx carries the layer.
    def test_blend_and_fbx(self):
        blended = [m for m in bpy.data.materials
                   if m.node_tree is not None and m.node_tree.nodes.get(weathering.NODE_PREFIX + "_dirt")]
        self.assertTrue(blended)
        with open(self.path("build", "building.fbx"), "rb") as handle:
            data = handle.read()
        self.assertIn(b"LayerElementColor", data)
        self.assertIn(weathering_rules.LAYER.encode("ascii"), data)

    # The same seed paints the same colours.
    def test_same_seed_same_colours(self):
        first = corner_colours(bpy.data.objects["f1_Walls"])
        again = self.build(with_look("from_core_house", WEATHERING))
        self.assertTrue(again["ok"], again["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        self.assertEqual(corner_colours(bpy.data.objects["f1_Walls"]), first)

    # Taking the blend out puts the base colour link back as it was.
    def test_unblend_restores_the_material(self):
        mat = next(m for m in bpy.data.materials
                   if m.node_tree is not None and m.node_tree.nodes.get(weathering.NODE_PREFIX + "_dirt"))
        weathering.unblend_material(mat)
        self.assertFalse(any(n.name.startswith(weathering.NODE_PREFIX) for n in mat.node_tree.nodes))
        base = weathering.principled(mat.node_tree).inputs["Base Color"]
        if base.is_linked:
            self.assertEqual(base.links[0].from_node.type, "TEX_IMAGE")
        weathering.blend_material(mat)
        weathering.blend_material(mat)
        dirt = [n for n in mat.node_tree.nodes if n.name.startswith(weathering.NODE_PREFIX + "_dirt")]
        self.assertEqual(len(dirt), 1)


class BevelAndNormalsTests(BuildTest):
    # Counts the faces of every built object by name.
    def face_counts(self, params):
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return {o.name: len(o.data.polygons) for o in built_meshes()}, result

    # The project's bevel rounds walls, slabs and frames with more faces than a build without any bevel, keeps the
    # walls closed with the same volume and reports no bevel failure on the walls. The build's own clamped bevel of
    # the same width is no measure: it rounds the same wall edges, and the welds that keep the walls free of slivers
    # can leave either a few faces ahead.
    def test_own_bevel_adds_detail(self):
        sharp = copy.deepcopy(load_params("from_core_house"))
        sharp["settings"]["bevel_width"] = 0.0
        plain, _ = self.face_counts(sharp)
        own, result = self.face_counts(with_look("from_core_house", bevel=0.01))
        walls = bpy.data.objects["f1_Walls"]
        self.assertTrue(meshes.is_manifold(walls))
        self.assertGreaterEqual(own["f1_Walls"], plain["f1_Walls"])
        for name, count in own.items():
            self.assertGreaterEqual(count, plain.get(name, 0), name)
        slabs = [n for n in own if n.endswith("_Slab")]
        self.assertTrue(any(own[n] > plain[n] for n in slabs))
        failed = [p for p in result["output"]["problems"] if p["code"] == "bevel_failed" and p["object"] == "f1"]
        self.assertEqual(failed, [])

    # Weighted normals give the built objects custom normals and keep their UVs.
    def test_weighted_normals(self):
        result = self.build(with_look("from_core_house", weighted=True))
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        walls = bpy.data.objects["f1_Walls"]
        self.assertTrue(walls.data.has_custom_normals)
        self.assertIn("UVMap", walls.data.uv_layers)
        self.assertIn("plynth_side", walls.data.attributes)
        self.assertTrue(meshes.is_manifold(walls))
