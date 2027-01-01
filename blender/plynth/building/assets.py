import os

import bpy

from . import material_names
from .loose_parts import mesh_needs_viewer_fix
from .. import meshes


# Makes a material glow with its colour at its strength (a lamp asset's glow of the job, issue 291): the emission of its
# principled shader, so the bulb, tube or diffuser of the asset looks lit in the 3D view and renders, and the export
# carries the glow to the engine.
def make_glow(mat, glow):
    shader = next((node for node in mat.node_tree.nodes if node.type == "BSDF_PRINCIPLED"), None)
    if shader is None:
        return
    colour = glow["colour"]
    shader.inputs["Emission Color"].default_value = (float(colour[0]), float(colour[1]), float(colour[2]), 1.0)
    shader.inputs["Emission Strength"].default_value = float(glow["strength"])


# The name each appended asset material has in its own blend file, by the material's pointer. Blender adds .001 to a
# name the scene already has, so the name in the scene can differ from the asset's own; the asset's own name is what
# the library lists the material's maps under, and X and X.001 are two materials of their own (issue 284).
SOURCE_NAMES = {}


# Notes the asset's own name of every material just appended and drops the materials no object uses, which were only
# appended to learn their names.
def note_source_names(names, appended):
    for name, mat in zip(names, appended):
        if mat is None:
            continue
        if mat.users == 0:
            bpy.data.materials.remove(mat)
            continue
        SOURCE_NAMES[mat.as_pointer()] = name


# Returns the name a material has in its asset's own blend file, or its name in the scene when it came from no asset.
def source_name(mat):
    return SOURCE_NAMES.get(mat.as_pointer(), mat.name)


# Returns the name of the job's list a material stands for: its asset's own name when the list has it, else that name
# without Blender's number, for a list made before names kept their number. None when the list has neither.
def listed_name(mat, wanted):
    return material_names.listed(source_name(mat), wanted)


# Appends the collection of one asset from its blend file and makes its meshes safe for the 3D view, which an
# asset imported before that cleanup may still need. A mesh that is already safe is only checked with bulk reads,
# not copied into a bmesh. Returns the collection and an empty reason, or None and
# the reason.
def load_asset(asset):
    path = asset["blend_file"]
    if not os.path.isfile(path):
        return None, "%s does not exist." % os.path.basename(path)
    try:
        with bpy.data.libraries.load(path, link=False, relative=False) as (source, target):
            if asset["collection"] not in source.collections:
                return None, "it has no collection named %s." % asset["collection"]
            target.collections = [asset["collection"]]
            names = list(source.materials)
            # A copy: Blender puts the loaded materials into the list it was given, in place of the names.
            target.materials = list(names)
    except Exception as error:
        return None, str(error)
    collection = target.collections[0]
    if collection is None:
        return None, "the collection could not be appended."
    note_source_names(names, target.materials)
    done = set()
    for obj in collection.all_objects:
        if obj.type == "MESH" and obj.data.name not in done:
            done.add(obj.data.name)
            if mesh_needs_viewer_fix(obj.data):
                meshes.make_viewer_safe(obj.data)
    return collection, ""
