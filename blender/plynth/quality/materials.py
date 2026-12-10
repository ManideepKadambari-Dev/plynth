import hashlib
import os

import bpy

from . import QualityCheck, finding, result
from ._common import base_color_source, image_nodes, plan_id, polygon_materials
from .. import cache
from ..materials import MAGENTA_SHARE, file_is_magenta
from ..registry import QUALITY_CHECKS

ORDER = 90


# Returns the findings for the meshes: no materials and faces on an empty slot, one for each object. A face
# whose slot number is past the last slot counts as on an empty slot.
def mesh_findings(meshes):
    findings = []
    for obj in meshes:
        mesh = obj.data
        if not any(m is not None for m in mesh.materials):
            findings.append(finding("%s has no materials." % obj.name, obj.name, plan_id(obj)))
            continue
        empty = {slot for slot, m in enumerate(mesh.materials) if m is None}
        indices = polygon_materials(mesh)
        count = int(sum((indices == slot).sum() for slot in empty)) + int((indices >= len(mesh.materials)).sum())
        if count:
            findings.append(finding("%d face%s of %s sit on an empty material slot." % (
                count, "" if count == 1 else "s", obj.name), obj.name, plan_id(obj)))
    return findings


# Returns the content print of a file: sha1 over its bytes.
def content_print(path):
    digest = hashlib.sha1()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


# Says whether an image file is mostly magenta. The answer depends only on the bytes of the file, so a file with
# the content of one seen in an earlier export is not decoded again, whatever its name or change time. A file whose
# path, size and change time match one seen before is not even read again: its answer is kept under those too.
def is_magenta_file(ctx, path):
    if cache.folder_of(ctx) is None:
        return file_is_magenta(path)
    by_file = ["magenta_file", MAGENTA_SHARE, bpy.app.version_string, cache.file_part(path)]
    stored = cache.lookup(ctx, "magenta", by_file)
    if isinstance(stored, dict) and isinstance(stored.get("magenta"), bool):
        return stored["magenta"]
    try:
        parts = ["magenta", MAGENTA_SHARE, bpy.app.version_string, content_print(path)]
    except OSError:
        return file_is_magenta(path)
    stored = cache.lookup(ctx, "magenta", parts)
    if isinstance(stored, dict) and isinstance(stored.get("magenta"), bool):
        found = stored["magenta"]
    else:
        found = file_is_magenta(path)
        cache.store(ctx, "magenta", parts, {"magenta": found})
    cache.store(ctx, "magenta", by_file, {"magenta": found})
    return found


# Returns the objects that show each material, by the name its findings use (the shared slot of a part slot
# copy), each list in name order.
def users_of(ctx):
    found = {}
    for obj in ctx.state["meshes"]:
        for material in obj.data.materials:
            info = ctx.state["materials"].get(material.name) if material is not None else None
            if info is None:
                continue
            found.setdefault(info.get("base") or material.name, set()).add(obj.name)
    return {name: sorted(objects) for name, objects in found.items()}


# Returns the findings for the materials: the neutral look (with the objects that show it and the fix), a missing
# file, a map that is all magenta and a base color that is not an image, and apart the ones of the neutral look,
# which are only a warning. The copies of a shared slot's material that the part slots show are reported once, under
# the shared slot.
def material_findings(ctx):
    users = users_of(ctx)
    findings = []
    neutral = []
    missing = set()
    magenta = {}
    reported = set()
    for final_name, material in sorted(ctx.state["materials"].items()):
        name = material.get("base") or final_name
        if name in reported:
            continue
        reported.add(name)
        if material.get("generic"):
            continue  # a generic slot of a shared kit piece: the placements bring the material
        entry = material["entry"]
        if entry is not None and entry.get("surface") and not entry.get("asset"):
            shown = users.get(name)
            neutral.append(finding("The slot %s has no material, so it shows the neutral %s look%s. Pick a material "
                                   "for %s." % (name, entry["surface"], " on %s" % ", ".join(shown) if shown else "",
                                                name), name))
            findings.append(neutral[-1])
        for node in image_nodes(material["material"]):
            path = bpy.path.abspath(node.image.filepath) if node.image.filepath else ""
            if path and not os.path.isfile(path) and (name, path) not in missing:
                missing.add((name, path))
                findings.append(finding("The image file %s of %s is missing." % (os.path.basename(path), name), name))
            elif path and os.path.isfile(path) and (name, path) not in missing:
                if path not in magenta:
                    magenta[path] = is_magenta_file(ctx, path)
                if magenta[path]:
                    missing.add((name, path))
                    findings.append(finding("The image file %s of %s is all magenta, the colour Blender gives an image "
                                            "it could not load. Import the asset again." % (
                                                os.path.basename(path), name), name))
        kind, detail = base_color_source(material["material"])
        if kind == "procedural":
            findings.append(finding("The base color of %s is procedural (%s). This material uses nodes Plynth "
                                    "cannot turn into image maps." % (name, detail), name))
        elif kind == "flat":
            findings.append(finding("The base color of %s is a color value, not an image." % name, name))
        elif kind == "empty":
            findings.append(finding("The base color image node of %s has no image." % name, name))
        elif kind == "none":
            findings.append(finding("%s has no Principled shader, so it has no base color." % name, name))
    for name, path in ctx.state.get("texture_missing", []):
        if (name, path) not in missing:
            missing.add((name, path))
            findings.append(finding("The image file %s of %s is missing." % (os.path.basename(path), name), name))
    return findings, neutral


# Returns the names of the objects behind the findings, once each and in name order: the object of a mesh
# finding and every object that shows the material of a material finding.
def failing_objects(ctx, meshes, materials):
    users = users_of(ctx)
    names = {f["object"] for f in meshes if f["object"]}
    for f in materials:
        names.update(users.get(f["object"], []))
    return sorted(names)


# Fails for a mesh without materials, a face on an empty slot, an image file that is missing and a base color that
# is not an image. A slot with the neutral look alone is a warning, as in core's score: the export is fine, it only
# shows no chosen material there. The message names every object behind the findings.
def run(ctx):
    meshes = mesh_findings(ctx.state["meshes"])
    materials, neutral = material_findings(ctx)
    if meshes or materials:
        objects = failing_objects(ctx, meshes, materials)
        ready = len(neutral) == len(materials) and not meshes
        message = ("Some slots show the neutral look. Pick a material for them." if ready
                   else "Some materials or textures are not ready for Unreal.")
        if objects:
            message = "%s Objects: %s." % (message, ", ".join(objects))
        return result("warning" if ready else "fail", message, meshes + materials)
    return result("pass", "Every mesh has real materials with their image files.")


QUALITY_CHECKS.register("materials", QualityCheck(ORDER, "scene", "Materials and textures", run))
