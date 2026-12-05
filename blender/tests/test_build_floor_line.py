import unittest

import bpy

from build_helpers import BuildTest, load_params
from surface_join_helpers import add_slab_joins

FIXTURE = "two_floors_stair"
BEVEL = 0.02
NEAR_LINE = 0.1
SLANTED = (0.05, 0.95)
OTHER_EDGE_SLOT = "Slab_Edge_Test"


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


class FloorLineTests(BuildTest):
    # Builds the two storey fixture with the project's own bevel and opens building.blend. joins adds the slab's
    # side_faces as core writes them since 0.4.3. The slab's own edge slot is renamed, so a face that keeps it shows.
    def build_open(self, joins):
        params = load_params(FIXTURE)
        params["look"] = {"bevel": BEVEL}
        params["floors"][0]["slab"]["slots"]["edge"] = OTHER_EDGE_SLOT
        if joins:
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

    # A job without side_faces builds as before: the slab's edge faces keep the slab's edge slot.
    def test_old_jobs_keep_the_slab_edge_slot(self):
        self.build_open(False)
        self.assertIn(OTHER_EDGE_SLOT, slab_side_materials())


if __name__ == "__main__":
    unittest.main()
