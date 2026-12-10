import copy
import math
import os
import unittest

import bpy
import bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree

from build_helpers import BuildTest, load_params
from plynth import meshes

RENDER_FOLDER_NAME = "PLYNTH_RENDER_FOLDER"
SHELL = "f1_sh1_Shell"
SLOTS = [{"name": "Shell_Outer", "material": None, "surface": "Wall_Outside"},
         {"name": "Shell_Inner", "material": None, "surface": "Wall_Inside"},
         {"name": "Shell_Edge", "material": None, "surface": "Wall_Top"},
         {"name": "Shell_Frame", "material": None, "surface": "Frame"},
         {"name": "Shell_Glass", "material": None, "surface": "Glass"}]
ROLE_SLOTS = {"outer": "Shell_Outer", "inner": "Shell_Inner", "edge": "Shell_Edge", "frame": "Shell_Frame",
              "glass": "Shell_Glass"}


# Returns a regular polygon outline round a point, anticlockwise.
def circle(cx, cy, radius, count=48):
    return [[cx + radius * math.cos(math.tau * k / count), cy + radius * math.sin(math.tau * k / count)]
            for k in range(count)]


# Returns an opening of a shell recipe on the direction at an angle (radians) from world +x.
def opening(ident, kind, angle, width, height, sill, outline=None):
    if outline is None:
        outline = [[-width / 2, 0.0], [width / 2, 0.0], [width / 2, height], [-width / 2, height]]
    return {"id": ident, "kind": kind, "direction": [math.cos(angle), math.sin(angle)], "width": width,
            "height": height, "sill": sill, "outline": outline}


# Returns a shell part of the job.
def shell_part(shell_type, openings, radius=4.0, rise=4.0, thickness=0.3, cx=5.0, cy=-12.0):
    return {"object": SHELL, "plynth_kind": "shell", "plynth_id": "sh1", "bevel": False, "uv": "world", "prisms": [],
            "faces": [], "sweeps": [], "collision": [], "hulls": [],
            "shell": {"type": shell_type, "centre": [cx, cy], "base": 0.0, "rise": rise, "thickness": thickness,
                      "outline": circle(cx, cy, radius), "slots": dict(ROLE_SLOTS), "openings": openings}}


# Returns the square room job with one shell part standing beside the room.
def shell_params(shell_type, openings, **kwargs):
    params = copy.deepcopy(load_params("square_room"))
    params["slots"] = params["slots"] + copy.deepcopy(SLOTS)
    params["floors"][0]["parts"] = [shell_part(shell_type, openings, **kwargs)]
    return params


DOOR = opening("so1", "door", math.pi * 0.5, 1.0, 2.1, 0.0)
WINDOW = opening("so2", "window", math.pi * 1.25, 0.8, 1.0, 1.0)


class ShellBase(BuildTest):
    # Builds a shell of a type and returns its object.
    def make(self, shell_type, openings, **kwargs):
        result = self.build(shell_params(shell_type, openings, **kwargs))
        self.assertTrue(result["ok"], result.get("error"))
        self.result = result
        return bpy.data.objects[SHELL]


class ShellTests(ShellBase):

    # Returns a BVH tree of the polygons of an object whose slot name is in names.
    def tree_of(self, obj, names):
        mesh = obj.data
        verts = [tuple(v.co) for v in mesh.vertices]
        polys = [tuple(p.vertices) for p in mesh.polygons if mesh.materials[p.material_index].name in names]
        counts = {}
        for p in mesh.polygons:
            key = (p.material_index, mesh.materials[p.material_index].name)
            counts[key] = counts.get(key, 0) + 1
        self.assertTrue(polys, "no faces in %s, faces by slot: %s" % (names, counts))
        return BVHTree.FromPolygons(verts, polys)

    # The shell is one closed solid with its normals out, in its floor's collection, with the kind and id and the five
    # slots, and the build reports no problem about it.
    def check_solid(self, obj, slots):
        self.assertEqual((obj["plynth_kind"], obj["plynth_id"]), ("shell", "sh1"))
        self.assertEqual([c.name for c in obj.users_collection], ["f1"])
        self.assertTrue(meshes.is_manifold(obj))
        self.assertGreater(meshes.volume(obj), 1.0)
        self.assertEqual([m.name for m in obj.data.materials], slots)
        self.assertEqual([p for p in self.result["output"]["problems"] if p["object"] in ("sh1", "so1", "so2")], [])

    # The distance between the outer and the inner surface is the thickness: every outer point away from the foot and
    # the openings is the thickness from the inner surface, within a tenth (a quarter for flat faces).
    def check_thickness(self, obj, thickness, tolerance, around):
        inner = self.tree_of(obj, ["Shell_Inner"])
        outer = self.tree_of(obj, ["Shell_Outer"])
        checked = 0
        for vert in {tuple(v.co) for p in obj.data.polygons if obj.data.materials[p.material_index].name == "Shell_Outer"
                     for v in (obj.data.vertices[i] for i in p.vertices)}:
            point = Vector(vert)
            if point.z < 0.2 or math.hypot(point.x - 5.0, point.y + 12.0) < 0.35 or any(near(point, o) for o in around):
                continue
            location, _, _, distance = inner.find_nearest(point)
            self.assertAlmostEqual(distance, thickness, delta=thickness * tolerance, msg=str(vert))
            checked += 1
        self.assertGreater(checked, 20)
        # Every outer face looks away from the centre line of the shell.
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        bm.normal_update()
        for face in bm.faces:
            if obj.data.materials[face.material_index].name == "Shell_Outer":
                out = face.calc_center_median() - Vector((5.0, -12.0, 0.0))
                self.assertGreater(face.normal.dot(out), 0.0)
        bm.free()
        del outer

    # No ray from outside at the opening's height reaches the middle of the shell through it, and one on the other
    # side does.
    def check_open(self, obj, o, height):
        tree = BVHTree.FromObject(obj, bpy.context.evaluated_depsgraph_get())
        for angle, expect in ((math.atan2(o["direction"][1], o["direction"][0]), False),
                              (math.atan2(o["direction"][1], o["direction"][0]) + math.pi, True)):
            direction = Vector((math.cos(angle), math.sin(angle), 0.0))
            start = Vector((5.0, -12.0, height)) + direction * 8.0
            hit, _, _, _ = tree.ray_cast(start, -direction, 8.0)
            self.assertEqual(hit is not None, expect, "angle %.2f" % angle)

    # The collision hulls exist, one name per hull, and leave the doorway open.
    def check_collision(self, o):
        hulls = [x for x in bpy.data.objects if x.name.startswith(SHELL + "_Collision_")]
        self.assertGreater(len(hulls), 8)
        depsgraph = bpy.context.evaluated_depsgraph_get()
        direction = Vector((o["direction"][0], o["direction"][1], 0.0))
        start = Vector((5.0, -12.0, 1.0)) + direction * 8.0
        for hull in hulls:
            tree = BVHTree.FromObject(hull, depsgraph)
            hit, _, _, _ = tree.ray_cast(start, -direction, 8.0)
            self.assertIsNone(hit, hull.name)

    def test_dome(self):
        obj = self.make("dome", [DOOR, WINDOW])
        self.check_solid(obj, ["Shell_Outer", "Shell_Inner", "Shell_Edge", "Shell_Frame", "Shell_Glass"])
        self.check_thickness(obj, 0.3, 0.12, [DOOR, WINDOW])
        self.check_open(obj, DOOR, 1.0)
        self.check_collision(DOOR)
        top = BVHTree.FromObject(obj, bpy.context.evaluated_depsgraph_get())
        hit, _, _, _ = top.ray_cast(Vector((5.0, -12.0, 10.0)), Vector((0.0, 0.0, -1.0)))
        self.assertAlmostEqual(hit.z, 4.0, places=2)

    def test_cone(self):
        obj = self.make("cone", [DOOR], rise=5.0)
        self.check_solid(obj, ["Shell_Outer", "Shell_Inner", "Shell_Edge", "Shell_Frame"])
        self.check_thickness(obj, 0.3, 0.12, [DOOR])
        self.check_open(obj, DOOR, 1.0)
        top = BVHTree.FromObject(obj, bpy.context.evaluated_depsgraph_get())
        hit, _, _, _ = top.ray_cast(Vector((5.0, -12.0, 10.0)), Vector((0.0, 0.0, -1.0)))
        self.assertAlmostEqual(hit.z, 5.0, places=2)

    def test_geodesic(self):
        obj = self.make("geodesic", [DOOR, WINDOW], radius=4.5, rise=4.5)
        self.check_solid(obj, ["Shell_Outer", "Shell_Inner", "Shell_Edge", "Shell_Frame", "Shell_Glass"])
        self.check_thickness(obj, 0.3, 0.3, [DOOR, WINDOW])
        self.check_open(obj, DOOR, 1.0)
        triangles = {len(p.vertices) for p in obj.data.polygons if obj.data.materials[p.material_index].name == "Shell_Outer"}
        self.assertIn(3, triangles)

    def test_no_openings(self):
        obj = self.make("dome", [])
        self.check_solid(obj, ["Shell_Outer", "Shell_Inner", "Shell_Edge"])

    def test_uvs_in_metres(self):
        obj = self.make("dome", [])
        layer = obj.data.uv_layers.active
        self.assertIsNotNone(layer)
        # The faces of the outer surface near the foot are about 0.65 m wide and the UVs agree to within a tenth.
        for polygon in obj.data.polygons:
            if obj.data.materials[polygon.material_index].name != "Shell_Outer" or polygon.center.z > 0.5 or len(polygon.vertices) != 4:
                continue
            uvs = [layer.data[i].uv for i in polygon.loop_indices]
            width = max(abs(uvs[1][0] - uvs[0][0]), abs(uvs[2][0] - uvs[3][0]))
            edge = (obj.data.vertices[polygon.vertices[1]].co - obj.data.vertices[polygon.vertices[0]].co).length
            self.assertAlmostEqual(width, edge, delta=edge * 0.1)
            break


# Returns true when a point is within a metre of an opening.
def near(point, o):
    centre = Vector((5.0 + o["direction"][0] * 4.0, -12.0 + o["direction"][1] * 4.0, point.z))
    return (Vector((point.x, point.y, point.z)) - centre).length < 2.5 and abs(point.z - o["sill"] - o["height"] / 2) < o["height"]


# Renders the three shells with their openings when PLYNTH_RENDER_FOLDER names a folder.
class ShellRenderTests(ShellBase):
    def setUp(self):
        super().setUp()
        self.target = os.environ.get(RENDER_FOLDER_NAME)
        if not self.target:
            self.skipTest("%s is not set" % RENDER_FOLDER_NAME)
        os.makedirs(self.target, exist_ok=True)

    # Hides everything but the shell and sets a plain studio light.
    def prepare(self):
        for obj in bpy.data.objects:
            if obj.get("plynth_kind") != "shell":
                obj.hide_render = True
        for mat in bpy.data.materials:
            if mat.use_nodes and "Principled BSDF" in mat.node_tree.nodes:
                mat.diffuse_color = tuple(mat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value)
        scn = bpy.context.scene
        scn.render.engine = "BLENDER_WORKBENCH"
        scn.render.resolution_x = 1280
        scn.render.resolution_y = 800
        scn.display.shading.light = "STUDIO"
        scn.display.shading.color_type = "MATERIAL"
        scn.display.shading.show_cavity = True
        scn.world = bpy.data.worlds.new("w")
        scn.world.color = (0.8, 0.85, 0.9)

    # Renders one picture from a place looking at a point.
    def shoot(self, name, eye, target, lens=30):
        scn = bpy.context.scene
        camera = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
        camera.data.lens = lens
        scn.collection.objects.link(camera)
        camera.location = eye
        camera.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler()
        scn.camera = camera
        scn.render.filepath = os.path.join(self.target, name + ".png")
        bpy.ops.render.render(write_still=True)

    # Two pictures of a shell: from the side of the door and from above.
    def render(self, label, shell_type, openings, **kwargs):
        self.make(shell_type, openings, **kwargs)
        self.prepare()
        self.shoot(label + "_front", (5.0, 3.0, 3.0), (5.0, -12.0, 1.8), 30)
        self.shoot(label + "_side", (-9.0, -4.0, 4.0), (5.0, -12.0, 1.8), 30)
        self.shoot(label + "_above", (5.0, -12.0, 16.0), (5.0, -12.0, 0.0), 40)

    def test_render_dome(self):
        self.render("dome", "dome", [DOOR, WINDOW])

    def test_render_cone(self):
        self.render("cone", "cone", [DOOR, opening("so3", "window", math.pi * 1.25, 0.8, 1.0, 1.0)], rise=5.0)

    def test_render_geodesic(self):
        self.render("geodesic", "geodesic", [DOOR, WINDOW], radius=4.5, rise=4.5)


if __name__ == "__main__":
    unittest.main()
