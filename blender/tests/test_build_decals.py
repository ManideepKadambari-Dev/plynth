import copy
import os
import unittest

import bpy

import helpers
from build_helpers import BuildTest, load_params

OBJECT = "f1_dc1_Decal"
SAMPLES = os.path.join(helpers.REPO_FOLDER, "samples", "decals")
WIDTH, HEIGHT = 0.5, 1.2
CENTRE = (2.0, 0.1 + 0.003, 1.4)


# Returns the library entry of a sample decal: its colour and opacity maps and its tile size.
def sample_entry(decal_id, tile=(0.5, 1.2)):
    folder = os.path.join(SAMPLES, decal_id).replace("\\", "/")
    maps = {name: None for name in ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")}
    maps["base_color"] = "%s/%s_basecolor.png" % (folder, decal_id)
    maps["opacity"] = "%s/%s_opacity.png" % (folder, decal_id)
    for channel in ("normal", "roughness"):
        path = "%s/%s_%s.png" % (folder, decal_id, channel)
        if os.path.isfile(path):
            maps[channel] = path
    return {"id": decal_id, "tile_size": {"width": tile[0], "height": tile[1]}, "maps": maps}


# The quad of a wall decal on the outside of the top wall, corners from the bottom left as a viewer on the outside sees
# them (the viewer's right is world minus x there).
def decal_part(slot="Decal"):
    x, y, z = CENTRE
    corners = [[x + WIDTH / 2, y, z - HEIGHT / 2], [x - WIDTH / 2, y, z - HEIGHT / 2], [x - WIDTH / 2, y, z + HEIGHT / 2],
               [x + WIDTH / 2, y, z + HEIGHT / 2]]
    return {"object": OBJECT, "plynth_kind": "decal", "plynth_id": "dc1", "bevel": False, "uv": "world", "prisms": [],
            "faces": [{"outline": corners, "holes": [], "slot": slot}], "sweeps": [], "collision": [], "hulls": []}


# Returns the square room job with one decal part, a library material for it unless picture is false, and the plan entry.
def decal_params(picture=True):
    params = copy.deepcopy(load_params("square_room"))
    params["plan"] = {"version": 15, "floors": [{"id": "f1", "decals": [
        {"id": "dc1", "decal": "decal_wall_crack", "surface": "wall", "wall": "w1", "side": "right", "x": 2.0, "y": 0.0,
         "z": 1.4, "width": WIDTH, "height": HEIGHT, "rotation": 0.0}]}]}
    params["materials"] = [sample_entry("decal_wall_crack")] if picture else []
    params["slots"] = params["slots"] + [{"name": "Decal", "material": "decal_wall_crack" if picture else None,
                                          "surface": "Wall_Outside"}]
    params["floors"][0]["parts"] = [decal_part()]
    return params


class BuildDecalsTests(BuildTest):
    # A decal with a picture stays on the wall as one quad with UVs over the whole picture and an opacity material.
    def test_decal_gets_its_picture(self):
        result = self.build(decal_params())
        self.assertTrue(result["ok"], result.get("error"))
        obj = bpy.data.objects[OBJECT]
        self.assertEqual(obj["plynth_kind"], "decal")
        self.assertEqual(len(obj.data.polygons), 1)
        uvs = {}
        for loop in obj.data.loops:
            vertex = obj.data.vertices[loop.vertex_index].co
            uvs[(round(vertex.x, 3), round(vertex.z, 3))] = tuple(round(c, 3) for c in obj.data.uv_layers["UVMap"].data[loop.index].uv)
        x, _, z = CENTRE
        self.assertEqual(uvs[(round(x + WIDTH / 2, 3), round(z - HEIGHT / 2, 3))], (0.0, 0.0))
        self.assertEqual(uvs[(round(x - WIDTH / 2, 3), round(z + HEIGHT / 2, 3))], (1.0, 1.0))
        self.assertEqual(result["output"]["problems"], [])

    # The normal and roughness pictures of a decal reach its material, so a crack reads as a groove under light.
    def test_decal_uses_its_normal_and_roughness(self):
        result = self.build(decal_params())
        self.assertTrue(result["ok"], result.get("error"))
        obj = bpy.data.objects[OBJECT]
        images = set()
        for material in obj.data.materials:
            for node in material.node_tree.nodes:
                if node.type == "TEX_IMAGE" and node.image is not None:
                    images.add(os.path.basename(node.image.filepath))
        self.assertIn("decal_wall_crack_normal.png", images)
        self.assertIn("decal_wall_crack_roughness.png", images)
        self.assertIn("decal_wall_crack_opacity.png", images)
        self.assertTrue(any(node.type == "NORMAL_MAP" for material in obj.data.materials for node in material.node_tree.nodes))

    # A decal whose picture is not in the library is taken out with a warning, not left as an opaque patch.
    def test_missing_picture_is_dropped(self):
        result = self.build(decal_params(picture=False))
        self.assertTrue(result["ok"], result.get("error"))
        self.assertNotIn(OBJECT, bpy.data.objects)
        self.assertIn("decal_picture_missing", [p["code"] for p in result["output"]["problems"]])


if __name__ == "__main__":
    unittest.main()
