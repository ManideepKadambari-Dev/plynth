import math
import os

import bpy
from mathutils import Vector

from .. import scene as scene_tools
from ..jobs import WorkerError, progress
from ..registry import TASKS
from .. import thumbnail

SUN_NAME = "plynth_view_sun"
CAMERA_NAME = "plynth_view_camera"
SKY_COLOUR = (0.62, 0.68, 0.76)
SKY_STRENGTH = 1.0
SUN_STRENGTH = 3.0
SUN_ROTATION_DEGREES = (50.0, 0.0, 35.0)
SAMPLES = 16


# Checks the params of the job. A missing or wrong field is a bad_job.
def check_params(params):
    for key in ("glb_file", "output_folder"):
        if not isinstance(params.get(key), str) or not params[key]:
            raise WorkerError("bad_job", "The job has no %s." % key)
    size = params.get("size")
    if isinstance(size, bool) or not isinstance(size, int) or not 16 <= size <= 8192:
        raise WorkerError("bad_job", "The size must be a whole number from 16 to 8192.")
    cameras = params.get("cameras")
    if not isinstance(cameras, list) or not cameras:
        raise WorkerError("bad_job", "The job has no cameras.")
    names = set()
    for camera in cameras:
        if not isinstance(camera, dict) or not isinstance(camera.get("name"), str) or not camera["name"]:
            raise WorkerError("bad_job", "A camera has no name.")
        if camera["name"] in names or any(c in camera["name"] for c in "/\\:"):
            raise WorkerError("bad_job", "The camera name %s is repeated or not a file name." % camera["name"])
        names.add(camera["name"])
        for key in ("position", "target"):
            value = camera.get(key)
            if not isinstance(value, list) or len(value) != 3 or not all(
                    isinstance(v, (int, float)) and not isinstance(v, bool) for v in value):
                raise WorkerError("bad_job", "The camera %s has no %s of three numbers." % (camera["name"], key))
        fov = camera.get("fov_degrees", 50.0)
        if isinstance(fov, bool) or not isinstance(fov, (int, float)) or not 5.0 <= fov <= 170.0:
            raise WorkerError("bad_job", "The camera %s has a field of view outside 5 to 170 degrees." % camera["name"])


# Takes everything out of the session.
def clear_session():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for block in (bpy.data.meshes, bpy.data.materials, bpy.data.images, bpy.data.cameras, bpy.data.lights,
                  bpy.data.collections):
        for item in list(block):
            block.remove(item)


# Imports the GLB into the scene. Blender's glTF importer turns glTF's Y up into Z up, the axes of Plynth.
def import_glb(path):
    if not os.path.isfile(path):
        raise WorkerError("import_failed", "The file %s does not exist." % path)
    try:
        bpy.ops.import_scene.gltf(filepath=path)
    except Exception as error:
        raise WorkerError("import_failed", "%s cannot be read: %s" % (os.path.basename(path), error))
    if not scene_tools.mesh_objects(scene_tools.scene_objects()):
        raise WorkerError("no_geometry", "The file holds no geometry.")


# Gives the scene the one fixed light: a sun at a fixed angle over a plain sky of one colour.
def build_light():
    scene = bpy.context.scene
    data = bpy.data.lights.new(SUN_NAME, "SUN")
    data.energy = SUN_STRENGTH
    data.color = (1.0, 1.0, 1.0)
    sun = bpy.data.objects.new(SUN_NAME, data)
    sun.rotation_euler = tuple(math.radians(v) for v in SUN_ROTATION_DEGREES)
    scene.collection.objects.link(sun)
    world = bpy.data.worlds.new("plynth_view_world")
    world.use_nodes = True
    node = world.node_tree.nodes.get("Background")
    node.inputs["Color"].default_value = (*(thumbnail.to_linear(c) for c in SKY_COLOUR), 1.0)
    node.inputs["Strength"].default_value = SKY_STRENGTH
    scene.world = world


# Makes the one camera of the scene stand at a place and look at a target with a field of view across the picture.
def place_camera(spec):
    scene = bpy.context.scene
    camera = bpy.data.objects.get(CAMERA_NAME)
    if camera is None:
        data = bpy.data.cameras.new(CAMERA_NAME)
        data.sensor_fit = "HORIZONTAL"
        camera = bpy.data.objects.new(CAMERA_NAME, data)
        scene.collection.objects.link(camera)
    data = camera.data
    data.lens_unit = "FOV"
    data.angle = math.radians(float(spec.get("fov_degrees", 50.0)))
    position = Vector([float(v) for v in spec["position"]])
    target = Vector([float(v) for v in spec["target"]])
    distance = max((target - position).length, 1e-3)
    data.clip_start = max(distance * 0.001, 0.01)
    data.clip_end = max(distance * 20.0, 1000.0)
    camera.location = position
    camera.rotation_euler = (target - position).to_track_quat("-Z", "Y").to_euler()
    scene.camera = camera
    bpy.context.view_layer.update()


# Renders one picture per camera of the job to <output_folder>/<name>.png with Eevee, the same light for each.
# Returns the list of pictures written.
def run(ctx):
    check_params(ctx.params)
    params = ctx.params
    os.makedirs(params["output_folder"], exist_ok=True)
    clear_session()
    import_glb(params["glb_file"])
    build_light()
    scene = bpy.context.scene
    size = params["size"]
    pictures = []
    cameras = params["cameras"]
    for index, spec in enumerate(cameras, start=1):
        progress(spec["name"], index, len(cameras), "Rendering %s" % spec["name"])
        place_camera(spec)
        target = os.path.join(params["output_folder"], spec["name"] + ".png")
        temporary = target + ".part"
        thumbnail.configure_output(size, temporary)
        if os.path.exists(temporary):
            os.remove(temporary)
        thumbnail.render_with_eevee()
        if not os.path.isfile(temporary):
            raise WorkerError("render_failed", "The Eevee render of %s wrote no picture." % spec["name"])
        os.replace(temporary, target)
        pictures.append({"camera": spec["name"], "file": spec["name"] + ".png"})
    ctx.output = {"pictures": pictures, "engine": "eevee", "size": size}


TASKS.register("render_glb_views", run)
