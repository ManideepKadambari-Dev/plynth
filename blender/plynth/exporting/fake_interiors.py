import json
import os
import shutil

import bpy
import numpy as np
from mathutils import Vector

from . import Step, sanitize
from . import fake_interior_rules as rules
from .opening_pieces import export_stem
from .texture_budget import write_png
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS
from ..thumbnail import select_eevee, try_set

ORDER = 12
SAMPLES = 32
# Watts of the light that stands in for daylight through the window, per square metre of the window wall, and of
# the lamp under the ceiling, per square metre of floor. Looked at on the furnished fixture and the house.
FILL_POWER = 18.0
TOP_POWER = 6.0
# The view transform that keeps bright walls from burning out to flat white.
VIEW_TRANSFORMS = ("AgX", "Filmic", "Standard")
SCRATCH = ".interiors"


# Returns the floor box of every room of the building: its id, the low and high corners of its floor object and
# the height of its ceiling object, or None when it has none.
def room_boxes():
    floors = {}
    ceilings = {}
    for obj in bpy.context.scene.objects:
        kind = obj.get("plynth_kind")
        if obj.type != "MESH" or kind not in ("floor", "ceiling") or not obj.get("plynth_id"):
            continue
        corners = [obj.matrix_world @ Vector(corner) for corner in obj.bound_box]
        low = [min(c[i] for c in corners) for i in range(3)]
        high = [max(c[i] for c in corners) for i in range(3)]
        key = "%s/%s" % (obj.users_collection[0].name if obj.users_collection else "", obj["plynth_id"])
        if kind == "floor":
            floors[key] = {"id": str(obj["plynth_id"]), "min": [low[0], low[1], high[2]], "max": high}
        else:
            ceilings[key] = low[2]
    rooms = []
    for key, room in floors.items():
        room["ceiling"] = ceilings.get(key)
        rooms.append(room)
    return rooms


# Puts a camera and two lights for the one point view of a room and returns them, so they can be removed again.
def stage(view):
    scene = bpy.context.scene
    data = bpy.data.cameras.new("PlynthInteriorCamera")
    data.lens_unit = "FOV"
    data.sensor_fit = "HORIZONTAL"
    data.angle = view["fov"]
    data.clip_start = view["distance"] + 0.01
    data.clip_end = view["distance"] + view["depth"] * 2.0 + 10.0
    camera = bpy.data.objects.new("PlynthInteriorCamera", data)
    scene.collection.objects.link(camera)
    camera.location = view["camera"]
    camera.rotation_euler = Vector(view["direction"]).to_track_quat("-Z", "Y").to_euler()
    scene.camera = camera
    made = [camera]
    inside = Vector(view["camera"]) + Vector(view["direction"]) * (view["distance"] + 0.3)
    fill = bpy.data.lights.new("PlynthInteriorFill", "AREA")
    fill.shape = "RECTANGLE"
    fill.size = max(0.5, view["width"] * 0.8)
    fill.size_y = max(0.5, view["height"] * 0.8)
    fill.energy = FILL_POWER * view["width"] * view["height"]
    light = bpy.data.objects.new("PlynthInteriorFill", fill)
    scene.collection.objects.link(light)
    light.location = inside
    light.rotation_euler = Vector(view["direction"]).to_track_quat("-Z", "Y").to_euler()
    made.append(light)
    top = bpy.data.lights.new("PlynthInteriorTop", "POINT")
    top.energy = TOP_POWER * view["width"] * view["depth"]
    try_set(top, "shadow_soft_size", 0.5)
    lamp = bpy.data.objects.new("PlynthInteriorTop", top)
    scene.collection.objects.link(lamp)
    lamp.location = Vector(view["camera"]) + Vector(view["direction"]) * (view["distance"] + view["depth"] / 2.0) + \
        Vector((0.0, 0.0, view["height"] / 2.0 - 0.3))
    made.append(lamp)
    return made


# Removes what stage put in the scene.
def unstage(made):
    for obj in made:
        data = obj.data
        bpy.data.objects.remove(obj, do_unlink=True)
        if isinstance(data, bpy.types.Camera):
            bpy.data.cameras.remove(data)
        elif isinstance(data, bpy.types.Light):
            bpy.data.lights.remove(data)


# Renders the one point view of a room to a PNG file with Eevee and returns its pixels (height, width, 3) from the
# top row down, values from 0 to 1.
def render_room(view, path, cell):
    scene = bpy.context.scene
    render = scene.render
    render.resolution_x, render.resolution_y = rules.render_size(view, cell)
    render.resolution_percentage = 100
    render.film_transparent = False
    render.filepath = path
    render.use_file_extension = False
    render.image_settings.file_format = "PNG"
    render.image_settings.color_mode = "RGB"
    render.image_settings.color_depth = "8"
    for name in VIEW_TRANSFORMS:
        try:
            scene.view_settings.view_transform = name
            break
        except TypeError:
            continue
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0.0
    try_set(scene.eevee, "taa_render_samples", SAMPLES)
    made = stage(view)
    hidden = [obj for obj in scene.objects if obj.get("plynth_kind") == "collision" and not obj.hide_render]
    for obj in hidden:
        obj.hide_render = True
    try:
        bpy.ops.render.render(write_still=True)
    except RuntimeError as error:
        raise WorkerError("render_failed", "A room picture could not be rendered: %s" % error)
    finally:
        for obj in hidden:
            obj.hide_render = False
        unstage(made)
    return read_picture(path)


# Reads a picture file into (height, width, 3) values from 0 to 1, top row first.
def read_picture(path):
    image = bpy.data.images.load(path, check_existing=False)
    try:
        width, height = int(image.size[0]), int(image.size[1])
        pixels = np.zeros(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(pixels)
        return pixels.reshape(height, width, 4)[::-1, :, :3]
    finally:
        bpy.data.images.remove(image)


# Returns the pictures of a folder of the library, at most MAX_ROOMS in name order.
def folder_pictures(folder):
    if not os.path.isdir(folder):
        raise WorkerError("bad_job", "The room pictures folder %s does not exist." % folder)
    names = sorted(name for name in os.listdir(folder) if name.lower().endswith(rules.PICTURE_ENDINGS))
    if not names:
        raise WorkerError("bad_job", "The room pictures folder %s has no PNG or JPEG pictures." % folder)
    return [os.path.join(folder, name) for name in names[:rules.MAX_ROOMS]]


# Makes the fake interiors (issue 257), with shaping.fake_interiors set: a one point picture of each of the largest
# rooms of the building, rendered from outside its long wall with that wall left out, or the pictures of a library
# folder, put side by side in one atlas T_<Stem>_Interiors.png in the textures folder, and <Stem>_interiors.json next
# to the other files saying how the engine reads it. Runs on the building as it was built, before any export step
# joins or moves its objects, and leaves the scene as it found it.
def run(ctx):
    wanted = (ctx.params.get("shaping") or {}).get("fake_interiors")
    if not wanted or not ctx.params.get("write", True):
        return
    cell = int(wanted.get("cell") or rules.CELL)
    stem = sanitize(export_stem(ctx.params))
    output = ctx.params["output_folder"]
    textures = os.path.join(output, ctx.params.get("textures_folder", "Textures"))
    scratch = os.path.join(output, SCRATCH)
    os.makedirs(textures, exist_ok=True)
    os.makedirs(scratch, exist_ok=True)
    pictures = []
    views = []
    cells = []
    try:
        if wanted.get("source") == "folder":
            for path in folder_pictures(wanted.get("folder") or ""):
                cells.append(rules.to_cell(read_picture(path), cell))
                pictures.append({"source": "folder", "file": os.path.basename(path)})
        else:
            if not select_eevee():
                raise WorkerError("render_failed", "Eevee is not available in this Blender.")
            for room in rules.pick_rooms(room_boxes()):
                view = rules.view_of(room)
                path = os.path.join(scratch, "room_%s.png" % sanitize(room["id"]))
                cells.append(rules.to_cell(render_room(view, path, cell), cell))
                views.append(view)
                pictures.append({"source": "room", "room": room["id"]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    if not cells:
        ctx.state["interiors_report"] = {"rooms": 0, "atlas": None}
        return
    name = "T_%s_Interiors.png" % stem
    picture = np.clip(np.round(rules.atlas(cells, cell) * 255.0), 0, 255).astype(np.uint8)
    write_png(os.path.join(textures, name), picture)
    atlas_file = "%s/%s" % (ctx.params.get("textures_folder", "Textures"), name)
    doc = rules.interiors_doc(atlas_file, len(cells), rules.room_size(views), pictures)
    with open(os.path.join(output, "%s_interiors.json" % stem), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(doc, handle, indent=2)
    ctx.state["interiors_report"] = {"rooms": len(cells), "atlas": atlas_file, "columns": doc["columns"],
                                     "rows": doc["rows"], "room_size": doc["room_size"],
                                     "file": "%s_interiors.json" % stem}


EXPORT_STEPS.register("fake_interiors", Step(ORDER, "Rendering the room pictures behind the windows", run))
