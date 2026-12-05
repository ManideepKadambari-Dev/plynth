import unittest

import bpy

from build_helpers import BuildTest, load_params
from plynth.building import weathering_rules
from surface_join_helpers import add_slab_joins, add_wall_u

FIXTURE = "two_floors_stair"
BEVEL = 0.02
NEAR_LINE = 0.1
SLANTED = (0.05, 0.95)
OTHER_EDGE_SLOT = "Slab_Edge_Test"
# Edge wear only: no dirt or streaks, so every cut a weathered build adds comes from the wear bands.
WEAR_ONLY = {"amount": 1.0, "dirt_height": 0.0, "streaks": False, "edge_wear": True, "seed": 3}


# Returns the floor lines of a job: the bottom and top of every slab that has polygons.
def floor_lines(params):
    lines = []
    for floor in params["floors"]:
        slab = floor["slab"]
        if slab["polygons"]:
            lines += [slab["bottom"], slab["top"]]
    return lines


# Returns (object, face index) for every face of the walls and slabs near a floor line that leans between upright and
# flat: the faces a rounded horizontal edge leaves.
def rounded_faces_at(lines):
    found = []
    for obj in bpy.data.objects:
        if obj.type != "MESH" or obj.get("plynth_kind") not in ("walls", "slab"):
            continue
        world = obj.matrix_world
        for polygon in obj.data.polygons:
            normal = (world.to_3x3() @ polygon.normal).normalized()
            centre = world @ polygon.center
            if SLANTED[0] < abs(normal.z) < SLANTED[1] and any(abs(centre.z - z) < NEAR_LINE for z in lines):
                found.append((obj.name, polygon.index))
    return found


# Returns the material names of the slab's upright faces.
def slab_side_materials():
    names = set()
    for obj in bpy.data.objects:
        if obj.type == "MESH" and obj.get("plynth_kind") == "slab":
            for polygon in obj.data.polygons:
                if abs(polygon.normal.z) < 1e-3:
                    names.add(obj.data.materials[polygon.material_index].name)
    return names


# Returns the UV of every corner of the upright outside faces of the walls and slabs, by world point and facing, as
# {key: [(object, uv)]}. The key rounds the point to 0.1 mm.
def outside_uvs():
    found = {}
    for obj in bpy.data.objects:
        if obj.type != "MESH" or obj.get("plynth_kind") not in ("walls", "slab"):
            continue
        mesh = obj.data
        layer = mesh.uv_layers.active
        world = obj.matrix_world
        for polygon in mesh.polygons:
            normal = (world.to_3x3() @ polygon.normal).normalized()
            if abs(normal.z) > 1e-3:
                continue
            for loop_index in polygon.loop_indices:
                co = world @ mesh.vertices[mesh.loops[loop_index].vertex_index].co
                key = (round(co.x, 4), round(co.y, 4), round(co.z, 4), round(normal.x, 3), round(normal.y, 3))
                found.setdefault(key, []).append((obj.name, tuple(layer.data[loop_index].uv)))
    return found


class FloorLineTests(BuildTest):
    # Builds the two storey fixture with the project's own bevel and opens building.blend. joins adds the slab's
    # side_faces as core writes them since 0.4.3. The slab's own edge slot is renamed, so a face that keeps it shows.
    def build_open(self, joins, look=None):
        params = load_params(FIXTURE)
        params["look"] = look or {"bevel": BEVEL}
        params["floors"][0]["slab"]["slots"]["edge"] = OTHER_EDGE_SLOT
        if joins:
            add_wall_u(params)
            add_slab_joins(params)
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return params

    # No edge is rounded along the floor line, on the walls or on the slab, so no groove runs round the outside.
    def test_no_rounded_edge_at_the_floor_line(self):
        params = self.build_open(True)
        self.assertTrue(floor_lines(params))
        self.assertEqual(rounded_faces_at(floor_lines(params)), [])

    # The slab's edge faces that lie in the plane of the walls take the wall's slot.
    def test_flush_slab_faces_take_the_wall_slot(self):
        params = self.build_open(True)
        wall_slot = params["floors"][0]["wall_solids"][0]["outline"]["edges"][0]["slot"]
        names = slab_side_materials()
        self.assertIn(wall_slot, names)
        self.assertNotIn(OTHER_EDGE_SLOT, names)

    # Where the ground floor walls, the slab edge and the upper walls meet, their UVs are the same, so the texture
    # runs on across the floor line with no seam.
    def test_uvs_run_on_across_the_floor_line(self):
        params = self.build_open(True)
        lines = floor_lines(params)
        shared = 0
        for key, entries in outside_uvs().items():
            if not any(abs(key[2] - z) < 1e-4 for z in lines):
                continue
            objects = {name for name, _ in entries}
            if len(objects) < 2:
                continue
            shared += 1
            first = entries[0][1]
            for name, uv in entries[1:]:
                self.assertAlmostEqual(uv[0], first[0], places=4, msg="%s at %s" % (name, key))
                self.assertAlmostEqual(uv[1], first[1], places=4, msg="%s at %s" % (name, key))
        self.assertGreater(shared, 0)

    # A job without side_faces builds as before: the slab's edge faces keep the slab's edge slot.
    def test_old_jobs_keep_the_slab_edge_slot(self):
        self.build_open(False)
        self.assertIn(OTHER_EDGE_SLOT, slab_side_materials())

    # Edge wear leaves the floor line alone: no wear band is cut a band's width above or below it on the walls or
    # the slab, while the real outside corners of the walls still wear.
    def test_no_edge_wear_along_the_floor_line(self):
        params = self.build_open(True, {"weathering": WEAR_ONLY})
        band = weathering_rules.EDGE_BAND
        lines = floor_lines(params)
        self.assertTrue(lines)
        bands = [z + step for z in lines for step in (-band, band)]
        wear = 0.0
        for obj in bpy.data.objects:
            if obj.type != "MESH" or obj.get("plynth_kind") not in ("walls", "slab"):
                continue
            world = obj.matrix_world
            for vert in obj.data.vertices:
                z = (world @ vert.co).z
                self.assertFalse(any(abs(z - level) < 1e-4 for level in bands), "%s at %.4f" % (obj.name, z))
            layer = obj.data.color_attributes.get(weathering_rules.LAYER)
            if obj.get("plynth_kind") == "walls" and layer is not None:
                wear = max([wear] + [item.color_srgb[2] for item in layer.data])
        self.assertGreater(wear, 0.1)


if __name__ == "__main__":
    unittest.main()
