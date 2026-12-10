import json
import math
import os
import unittest

import bpy
import numpy as np
from mathutils import Vector

import helpers
import test_export_from_core as base
from budget_helpers import read_picture

WIDTH, HEIGHT = 640, 480
OUTPUT_ENV = "PLYNTH_LOOK_OUT"
KIT_FILE = "m11_Kit.fbx"
COLOUR_TOLERANCE = 0.01


# Returns the views as (name, camera position, point looked at) for a building with the given bounds: four
# outside views from above, two low views along the ground, one from below, and inside views from the middle of
# the building and from two quarter points looking each way.
def views(low, high, items=()):
    centre = (low + high) / 2.0
    size = high - low
    reach = max(size.x, size.y) * 1.1 + 4.0
    found = []
    for name, sx, sy in (("out_sw", -1, -1), ("out_se", 1, -1), ("out_ne", 1, 1), ("out_nw", -1, 1)):
        found.append((name, centre + Vector((sx * reach, sy * reach, size.z * 1.6 + 2.0)), centre))
    found.append(("low_south", Vector((centre.x, low.y - reach, 0.15)), Vector((centre.x, centre.y, 0.3))))
    found.append(("low_west", Vector((low.x - reach, centre.y, 0.15)), Vector((centre.x, centre.y, 0.3))))
    found.append(("below", centre + Vector((reach * 0.4, reach * 0.4, -3.0)), centre))
    for number, fraction in enumerate(((0.5, 0.5), (0.3, 0.3), (0.7, 0.7), (0.3, 0.7), (0.7, 0.3))):
        eye = Vector((low.x + size.x * fraction[0], low.y + size.y * fraction[1], 1.5))
        for turn in range(4):
            angle = math.radians(90 * turn + 20 * number)
            found.append(("in%d_%d" % (number, turn), eye, eye + Vector((math.cos(angle), math.sin(angle), -0.15))))
    for item, (item_low, item_high) in items:
        middle = (item_low + item_high) / 2.0
        near = max(item_high.x - item_low.x, item_high.y - item_low.y) * 0.5 + 1.2
        for turn in range(4):
            angle = math.radians(90 * turn + 45)
            offset = Vector((math.cos(angle) * near, math.sin(angle) * near, 0.0))
            found.append(("%s_low%d" % (item, turn), Vector((middle.x, middle.y, 0.12)) + offset, middle))
            found.append(("%s_high%d" % (item, turn), Vector((middle.x, middle.y, 1.3)) + offset, middle))
    return found


# Sets Workbench up with flat texture colours, studio light and no smoothing, so two renders of the same
# geometry are the same pixel for pixel, and a face that is seen in one but not the other shows.
def prepare_render():
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x, scene.render.resolution_y = WIDTH, HEIGHT
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.display.render_aa = "OFF"
    shading = scene.display.shading
    shading.light = "STUDIO"
    shading.color_type = "TEXTURE"
    shading.show_backface_culling = False
    shading.show_shadows = False
    shading.show_cavity = False
    scene.view_settings.view_transform = "Standard"
    scene.world = bpy.data.worlds.new("w")
    scene.world.color = (0.2, 0.2, 0.25)
    camera = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
    camera.data.angle = math.radians(90.0)
    camera.data.clip_start = 0.02
    camera.data.clip_end = 500.0
    scene.collection.objects.link(camera)
    scene.camera = camera
    return camera


# Replaces the kit pieces of the scene by their placements from the kit layout, so the pieces meet as they do in
# the building.
def assemble(layout):
    pieces = {o.name: o for o in bpy.data.objects if o.type == "MESH" and not o.name.startswith("UCX_")}
    for placement in layout["placements"]:
        source = pieces[placement["mesh"]]
        copy_object = bpy.data.objects.new(placement["mesh"] + "_p", source.data)
        copy_object.location = placement["location"]
        copy_object.rotation_euler = (0.0, 0.0, math.radians(placement["rotation_z_degrees"]))
        bpy.context.scene.collection.objects.link(copy_object)
    for source in pieces.values():
        bpy.data.objects.remove(source, do_unlink=True)
    for hull in [o for o in bpy.data.objects if o.name.startswith("UCX_")]:
        bpy.data.objects.remove(hull, do_unlink=True)
    bpy.context.view_layer.update()


# Compares two renders pixel by pixel, the first with the hidden faces kept and the second with them removed. A
# pixel that differs is one of: an edge flip (each picture's colour there is a colour of a neighbouring pixel of the
# other, a pixel on the line between two faces going to one side or the other); a stray pixel that only the first
# picture has (its colour is nowhere near the second's, while the second's colour is next to it in the first: the
# faces that lay on each other flicker there, and the removal ends it); or a change (the second picture shows a
# colour the first has nowhere near that pixel, which is what a face that was seen and went would cause).
# Returns (flips, strays, changes).
def compare_pictures(first, second):
    differing = np.argwhere(np.abs(first - second).max(axis=2) > 0.0)
    height, width = first.shape[:2]
    flips = strays = changes = 0
    for y, x in differing.tolist():
        ys = slice(max(y - 1, 0), min(y + 2, height))
        xs = slice(max(x - 1, 0), min(x + 2, width))
        near_second = second[ys, xs].reshape(-1, 4)
        near_first = first[ys, xs].reshape(-1, 4)
        in_second = (np.abs(near_second - first[y, x]).max(axis=1) <= COLOUR_TOLERANCE).any()
        in_first = (np.abs(near_first - second[y, x]).max(axis=1) <= COLOUR_TOLERANCE).any()
        if in_second and in_first:
            flips += 1
        elif in_first:
            strays += 1
        else:
            changes += 1
    return flips, strays, changes


# Imports a file into an empty scene, renders every view into the folder and returns the pictures by view name and
# the bounds of the building.
def render_file(path, folder, prefix, layout=None):
    wanted = None
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    if layout:
        assemble(layout)
    meshes = [o for o in bpy.data.objects if o.type == "MESH" and not o.name.startswith("UCX_")]
    corners = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    low = Vector((min(c.x for c in corners), min(c.y for c in corners), min(c.z for c in corners)))
    high = Vector((max(c.x for c in corners), max(c.y for c in corners), max(c.z for c in corners)))
    camera = prepare_render()
    pictures = {}
    items = []
    for o in meshes:
        if o.name.lower().startswith(("table", "sofa")):
            points = [o.matrix_world @ Vector(c) for c in o.bound_box]
            items.append((o.name.split("_")[0] + o.name[-1:], (Vector((min(c.x for c in points), min(c.y for c in points), 0.0)),
                                                              Vector((max(c.x for c in points), max(c.y for c in points), 0.0)))))
    for name, eye, target in views(low, high, items):
        if wanted and name not in wanted:
            continue
        camera.location = eye
        camera.rotation_euler = (target - eye).to_track_quat("-Z", "Y").to_euler()
        file = os.path.join(folder, "%s_%s.png" % (prefix, name))
        bpy.context.scene.render.filepath = file
        bpy.ops.render.render(write_still=True)
        pictures[name] = read_picture(file)[1]
    return pictures, (low, high)


class HiddenFaceLookTests(helpers.TempFolderTest):
    # Returns the export job of the scratch house with hidden face removal on or off, written into its own folder.
    def job(self, kit, removing, name):
        project, library = base.shared_project() if not kit else _kit_project()
        raw = "from_core_kit_export" if kit else "from_core_export"
        job = base.fill(base.load_job(raw), project, library)
        job["params"]["output_folder"] = self.path(name, ".staging")
        job["params"]["shaping"]["remove_hidden_faces"] = removing
        job["result_file"] = self.path(name, "result.json")
        os.makedirs(self.path(name), exist_ok=True)
        return job

    # Exports the house with hidden faces kept and removed, renders both from every view and compares them pixel
    # for pixel. Fewer triangles are written, and not one pixel of any view changes.
    def compare(self, kit, file_name):
        outputs = {}
        for removing, name in ((False, "kept"), (True, "removed")):
            job = self.job(kit, removing, name)
            result = self.run_task("export", job["params"], job_id="export-1")
            self.assertTrue(result["ok"], result["error"])
            outputs[name] = (result["output"], self.path(name, ".staging", file_name))
        folder = os.environ.get(OUTPUT_ENV) or self.path("pictures")
        os.makedirs(folder, exist_ok=True)
        prefix = "kit" if kit else "house"
        layout = None
        if kit:
            with open(os.path.join(base.DATA_FOLDER, "from_core_kit_layout.json"), "r", encoding="utf-8") as handle:
                layout = json.load(handle)
        kept, bounds = render_file(outputs["kept"][1], folder, prefix + "_kept", layout)
        removed, _ = render_file(outputs["removed"][1], folder, prefix + "_removed", layout)
        saved = outputs["removed"][0]["hidden_triangles_removed"]
        print("%s: %d faces, %d triangles removed" % (prefix, outputs["removed"][0]["hidden_faces_removed"], saved))
        self.assertGreater(saved, 0)
        self.assertEqual(outputs["kept"][0]["hidden_triangles_removed"], 0)
        if not kit:
            self.assertEqual(outputs["kept"][0]["triangles"] - outputs["removed"][0]["triangles"], saved)
        for name, picture in kept.items():
            flips, strays, changed = compare_pictures(picture, removed[name])
            print("view %-10s edge flips: %d, stray pixels gone: %d, new colours: %d" % (name, flips, strays, changed))
            self.assertEqual(changed, 0, "%s: %d pixels show something new" % (name, changed))
            self.assertLessEqual(flips + strays, picture.shape[0] * picture.shape[1] // 5000, name)

    # The whole house: shell, items and stairs.
    def test_house_looks_the_same(self):
        self.compare(False, "m9.fbx")

    # The whole kit put together from its layout: the cut faces between pieces are never seen.
    def test_kit_looks_the_same(self):
        self.compare(True, KIT_FILE)


_kit = {}


# Returns the kit project, built once.
def _kit_project():
    import test_export_kit_from_core as kit_base
    if "folders" not in _kit:
        _kit["folders"] = kit_base.shared_project()
    return _kit["folders"]


if __name__ == "__main__":
    unittest.main()
