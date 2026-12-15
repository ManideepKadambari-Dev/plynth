import math
import os

import numpy as np
from mathutils import Matrix

from . import scene
from .mount_rules import (APPLY_CONFIDENCE, EXPECTED, FACES, KINDS, decide, face_vector, measure, mount_turns,  # noqa: F401
                          turned)
from .jobs import WorkerError

MATERIAL_GLOW_WORDS = ("emit", "emission", "emissive", "bulb", "glow", "lightning")


# Says whether a material glows: an Emission node or a Principled BSDF with emission strength above 0 and a colour
# that is not black or comes from a map, or a name that says so.
def glowing(material):
    if material is None:
        return False
    name = material.name.lower()
    if any(word in name for word in MATERIAL_GLOW_WORDS):
        return True
    if not material.use_nodes or material.node_tree is None:
        return False
    for node in material.node_tree.nodes:
        if node.type == "EMISSION":
            colour, strength = node.inputs.get("Color"), node.inputs.get("Strength")
        elif node.type == "BSDF_PRINCIPLED":
            colour, strength = node.inputs.get("Emission Color"), node.inputs.get("Emission Strength")
        else:
            continue
        if colour is None or strength is None:
            continue
        if not strength.is_linked and float(strength.default_value) <= 0.0:
            continue
        if colour.is_linked or max(tuple(colour.default_value)[:3]) > 0.01:
            return True
    return False


# Returns the triangles of the mesh objects in world space as an array (count, 3, 3) and whether each one glows.
def triangles_of(objects):
    corners, glows = [], []
    for obj in scene.mesh_objects(objects):
        mesh = obj.data
        mesh.calc_loop_triangles()
        count = len(mesh.loop_triangles)
        if count == 0:
            continue
        points = np.empty(len(mesh.vertices) * 3, dtype=np.float64)
        mesh.vertices.foreach_get("co", points)
        points = points.reshape(-1, 3)
        matrix = np.array(obj.matrix_world, dtype=np.float64)
        points = points @ matrix[:3, :3].T + matrix[:3, 3]
        index = np.empty(count * 3, dtype=np.int64)
        mesh.loop_triangles.foreach_get("vertices", index)
        slots = np.empty(count, dtype=np.int64)
        mesh.loop_triangles.foreach_get("material_index", slots)
        slot_glow = np.array([glowing(slot.material) for slot in obj.material_slots] or [False], dtype=bool)
        corners.append(points[index.reshape(-1, 3)])
        glows.append(slot_glow[np.clip(slots, 0, len(slot_glow) - 1)])
    if not corners:
        return None, None
    return np.concatenate(corners), np.concatenate(glows)


# The rotation matrix of quarter turns about X, then Y, then Z, as the cleanup job's user_transform turns.
def turn_matrix(turn_x, turn_y, turn_z):
    about_x = Matrix.Rotation(math.radians(turn_x), 4, "X")
    about_y = Matrix.Rotation(math.radians(turn_y), 4, "Y")
    about_z = Matrix.Rotation(math.radians(turn_z), 4, "Z")
    return about_z @ about_y @ about_x


# Finds the mounting face of the model in the scene for a kind from the words. Returns the mount entry of the result.
def find(objects, kind):
    tris, glow = triangles_of(objects)
    found = {"kind": kind, "face": None, "confidence": 0.0, "turns": [0, 0, 0], "applied": [0, 0, 0],
             "reason": "The model has no geometry to check.", "preview_file": None}
    if tris is None:
        return found
    data = measure(tris, glow)
    return decide(data, kind)


# Turns the mesh data of the model by quarter turns, and the kept collision with it.
def apply_turns(ctx, turns):
    from .cleanup import keep_collision
    change = turn_matrix(*turns)
    for obj in scene.mesh_objects(scene.scene_objects()):
        obj.data.transform(change)
        obj.data.update()
    keep_collision.move(ctx, change)


# Says whether a found mount may be applied at import.
def may_apply(found, request):
    return (bool(request.get("apply")) and request.get("kind", "unknown") != "unknown"
            and found["face"] is not None and found["confidence"] >= APPLY_CONFIDENCE and any(found["turns"]))


# Renders a thumbnail of the model turned as the mount proposes, without changing it. Returns the file name, or None
# when the render failed.
def render_preview(found, file, spec):
    from . import thumbnail
    objects = scene.mesh_objects(scene.scene_objects())
    change = turn_matrix(*found["turns"])
    kept = [obj.matrix_world.copy() for obj in objects]
    try:
        for obj in objects:
            obj.matrix_world = change @ obj.matrix_world
        thumbnail.render_thumbnail(file, dict(spec, render=True))
        return os.path.basename(file)
    except WorkerError:
        return None
    finally:
        for obj, matrix in zip(objects, kept):
            obj.matrix_world = matrix


# Checks the mount param of a job. A wrong field is a bad_job.
def check_request(request, allow_apply):
    if request is None:
        return
    if not isinstance(request, dict) or request.get("kind") not in KINDS:
        raise WorkerError("bad_job", "mount must give a kind of unknown, ceiling, wall or stand.")
    if "apply" in request and (not allow_apply or not isinstance(request["apply"], bool)):
        raise WorkerError("bad_job", "mount apply must be true or false, and only for cleanup_asset.")
    if "preview_file" in request and (not isinstance(request["preview_file"], str) or not request["preview_file"]):
        raise WorkerError("bad_job", "mount preview_file must be a path.")
