import os
import re

import bpy
from mathutils import Matrix

from .. import registry, shading
from ..building import assets as build_assets
from ..building import collision as build_collision
from ..building.material_names import override_of
from ..exporters import fbx  # noqa: F401
from ..exporting import pascal, sanitize, split_meshes, texture_budget, textures
from ..exporting.hidden_faces import is_translucent
from ..exporting import prepare, profiles as profiles_package
from ..jobs import WorkerError, progress
from ..registry import EXPORT_PROFILES, TASKS
from .. import exporters

TEXTURES_FOLDER = "Textures"
DEFAULT_PREFIX = "T_"
GLASS_WORD = "Glass"
HULL_PREFIX = "UCX_"
STEPS = (("scene", "Opening the asset"), ("textures", "Writing the textures"), ("mesh", "Writing the mesh"))


# Checks the params of the job. A missing or wrong field is a bad_job.
def check_params(params):
    profile_id = params.get("profile")
    if not isinstance(profile_id, str) or EXPORT_PROFILES.get(profile_id) is None:
        raise WorkerError("bad_job", "The job has no known export profile (%s)." % profile_id)
    for key in ("output_folder", "id"):
        if not isinstance(params.get(key), str) or not params[key]:
            raise WorkerError("bad_job", "The job has no %s." % key)
    if params.get("kind") not in ("asset", "material"):
        raise WorkerError("bad_job", "The job kind is not asset or material.")
    if not isinstance(params.get("texture_budget"), dict):
        raise WorkerError("bad_job", "The job has no texture budget.")
    if not isinstance(params.get("pack_orm"), bool):
        raise WorkerError("bad_job", "The job has no pack_orm switch.")
    if params["kind"] == "asset":
        for key in ("blend_file", "collection", "mesh_name"):
            if not isinstance(params.get(key), str) or not params[key]:
                raise WorkerError("bad_job", "The job has no %s." % key)
        if not isinstance(params.get("materials"), list):
            raise WorkerError("bad_job", "The job has no materials list.")
        variant = params.get("variant")
        if not isinstance(variant, dict) or not isinstance(variant.get("hidden_parts"), list) \
                or not isinstance(variant.get("materials"), dict):
            raise WorkerError("bad_job", "The job has no variant.")
        if not isinstance(params.get("glows", []), list):
            raise WorkerError("bad_job", "The job's glows are not a list.")
    elif not isinstance(params.get("maps"), dict):
        raise WorkerError("bad_job", "The job has no maps.")


# Returns a name without the number Blender adds to a repeated name.
def plain_name(name):
    return re.sub(r"\.\d{3}$", "", name)


# Takes every object out of the scene, so only the asset is exported, and drops the meshes and materials nothing uses
# any more, so a material of this export gets the slot name it is given and not one with .001 added.
def clear_scene():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for mesh in [m for m in bpy.data.meshes if m.users == 0]:
        bpy.data.meshes.remove(mesh)
    for mat in [m for m in bpy.data.materials if m.users == 0]:
        bpy.data.materials.remove(mat)
    build_assets.SOURCE_NAMES.clear()


# Makes a material from maps. A map that cannot be read is a bad_job with a sentence, since a library item must
# never be exported with a lost channel.
def made_material(name, maps, uv_map):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    try:
        shading.apply_maps(mat, {k: (v.replace("\\", "/") if v else None) for k, v in maps.items() if k != "surface"},
                           uv_map, maps.get("surface"))
    except shading.MapError as error:
        raise WorkerError("export_failed", "The material %s could not be loaded: %s" % (name, error))
    return mat


# Appends the asset, gives each of its materials the maps of the job under the slot name <Asset>_<Material>, puts the
# library materials of the variant on their slots and joins the meshes at the asset's own origin without the hidden
# parts. Returns the object, the materials plan (name to its info) and the names of the translucent materials: those the
# export's shared rule (hidden_faces.is_translucent, with no job list) calls glass once their maps are on, which is the
# rule a building's export uses on a placed copy of the asset, so the glass is cut off here and kept there as one.
def asset_object(params, collection_target):
    asset_id = params["id"]
    loaded, why = build_assets.load_asset({"id": asset_id, "blend_file": params["blend_file"],
                                           "collection": params["collection"]})
    if loaded is None:
        raise WorkerError("import_failed", "The asset %s could not be loaded: %s" % (asset_id, why))
    base = pascal(asset_id) or sanitize(asset_id)
    variant = params["variant"]
    overrides = variant["materials"]
    hidden = {plain_name(part) for part in variant["hidden_parts"]}

    made = {}
    plan = {}
    translucent = set()
    by_name = {entry["name"]: entry for entry in params["materials"]}
    # Issue 290: the bulb of a lamp glows in the mesh file too, as it does in the build.
    glows = {plain_name(glow["slot"]): glow for glow in params.get("glows", [])}
    used = sorted({m for obj in loaded.all_objects if obj.type == "MESH" for m in obj.data.materials if m is not None},
                  key=lambda m: m.name)
    # Each material is known by its asset's own name, number and all, so X and X.001 keep their own slots and maps
    # (issue 284), whatever name the scene gave it.
    names = {mat: build_assets.source_name(mat) for mat in used}
    # The engine reads the first UV map for every material, so a material that names another one has it moved there.
    build_assets.first_uv_maps(loaded.all_objects, {
        mat.name: (by_name.get(build_assets.listed_name(mat, by_name)) or {}).get("uv_map") or None for mat in used})
    for mat in used:
        name = names[mat]
        if override_of(overrides, name) is not None:
            continue
        listed = build_assets.listed_name(mat, by_name)
        if listed is None:
            continue
        entry = by_name[listed]
        final = "%s_%s" % (base, sanitize(name))
        mat.name = final
        shading_maps = {k: (v.replace("\\", "/") if v else None) for k, v in entry["maps"].items()}
        try:
            shading.apply_maps(mat, shading_maps, None, entry.get("surface"))
        except shading.MapError as error:
            raise WorkerError("export_failed", "The material %s of %s could not be loaded: %s" % (name, asset_id, error))
        glow = glows.get(name) or glows.get(plain_name(name))
        if glow:
            build_assets.make_glow(mat, glow)
        made[name] = mat
        plan[mat.name] = {"material": mat, "entry": {"asset": asset_id, "material": None}, "base": None}
        if is_translucent(mat, ()):
            translucent.add(mat.name)
    for slot, library in overrides.items():
        final = "%s_%s" % (base, sanitize(slot))
        mat = made_material(final, library["maps"], None)
        made[slot] = mat
        plan[final] = {"material": mat, "entry": {"asset": None, "material": library["id"]}, "base": None}
        if is_translucent(mat, ()):
            translucent.add(final)

    shift = Matrix.Translation(-loaded.instance_offset)
    parts = []
    for source in sorted(loaded.all_objects, key=lambda o: o.name):
        if source.type != "MESH" or plain_name(source.name) in hidden:
            continue
        data = source.data.copy()
        matrix = shift @ prepare.world_matrix(source)
        data.transform(matrix)
        if matrix.determinant() < 0:
            data.flip_normals()
        for index, mat in enumerate(data.materials):
            if mat is None:
                continue
            name = names.get(mat, build_assets.source_name(mat))
            slot = override_of(overrides, name)
            replacement = made.get(slot if slot is not None else name)
            if replacement is not None:
                data.materials[index] = replacement
        part = bpy.data.objects.new(source.name, data)
        collection_target.objects.link(part)
        parts.append(part)
    if not parts:
        raise WorkerError("no_geometry", "The asset %s has no mesh left to export." % asset_id)
    joined = parts[0]
    if len(parts) > 1:
        with bpy.context.temp_override(active_object=joined, object=joined, selected_objects=parts,
                                       selected_editable_objects=parts):
            bpy.ops.object.join()
    joined.name = params["mesh_name"]
    joined.data.name = params["mesh_name"]
    return joined, plan, translucent


# Makes the one convex hull of a mesh, named UCX_<mesh>_01, or None when it has no solid hull.
def make_hull(obj, target):
    import numpy as np
    points = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
    obj.data.vertices.foreach_get("co", points)
    name = "%s%s_01" % (HULL_PREFIX, obj.name)
    mesh = build_collision.hull_points_mesh(name, points.reshape(-1, 3))
    if mesh is None:
        return None
    hull = bpy.data.objects.new(name, mesh)
    hull["plynth_kind"] = "collision"
    hull["plynth_collision_for"] = obj.name
    hull.display_type = "WIRE"
    target.objects.link(hull)
    return hull


# Makes the collision an asset's own model file brought for a mesh, named UCX_<mesh>_<NN> from 01. Returns the
# hull objects, or an empty list when the asset brought none, one of them is not a closed solid, or the variant
# hides parts, since the author's hulls stand for the whole asset.
def make_own_hulls(obj, params, target):
    if params["variant"]["hidden_parts"]:
        return []
    stored = build_assets.load_hulls({"blend_file": params["blend_file"], "collection": params["collection"]})
    hulls = []
    for number, shape in enumerate(stored, start=1):
        name = "%s%s_%02d" % (HULL_PREFIX, obj.name, number)
        mesh = build_collision.mesh_from_stored(name, shape)
        if mesh is None:
            for hull in hulls:
                made = hull.data
                bpy.data.objects.remove(hull, do_unlink=True)
                bpy.data.meshes.remove(made)
            return []
        hull = bpy.data.objects.new(name, mesh)
        hull["plynth_kind"] = "collision"
        hull["plynth_collision_for"] = obj.name
        hull.display_type = "WIRE"
        target.objects.link(hull)
        hulls.append(hull)
    return hulls


# Returns the small item flag of a plan entry from the size of the asset.
def small_flag(obj, budget):
    if obj is None:
        return False
    return max(obj.dimensions) <= float(budget.get("small_item_size", 0.5))


# Writes the textures of the plan into Textures/ of the output folder and returns the texture_files entries. Each
# picture gets the same lossless cuts as a plain export (issue 182): one colour pictures written 4 by 4, grey and
# opaque PNGs with fewer channels. With values (the channels the mesh file keeps as numbers, ExporterEntry.values)
# a one colour picture of such a channel also becomes the number on the shader, as the plain export does.
def write_textures(ctx, params, plan, small, values=()):
    budget = params["texture_budget"]
    prefix = params.get("texture_prefix") or DEFAULT_PREFIX
    folder = os.path.join(params["output_folder"], TEXTURES_FOLDER)
    entries, missing = textures.plan_textures(plan, prefix)
    if missing:
        names = sorted({os.path.basename(path) for _, path in missing})
        raise WorkerError("export_failed", "These images of %s are missing: %s." % (params["id"], ", ".join(names)))
    for entry in entries:
        entry["small"] = small
    entries = texture_budget.merge_same_content(entries, texture_budget.content_key)
    if params["pack_orm"]:
        for entry in textures.plan_orm(plan, entries, prefix):
            entry["small"] = small
    textures.fit_names(entries, folder)
    ctx.state["texture_constants"] = []
    try:
        files = textures.write_plan(ctx, entries, folder, budget, True, tuple(values))
    except OSError as error:
        raise WorkerError("export_failed", "The textures could not be copied: %s" % error)
    for entry, value, channels in ctx.state["texture_constants"]:
        textures.put_values(plan, entry, value, channels)
    return sorted(files, key=lambda item: item["file"])


# Exports one library asset as one variant, or one library material, into the output folder.
def run(ctx):
    export_one(ctx, progress)


# Does the work of one library export, telling each step to report. export_library_many runs this for each of its
# entries with its own report.
def export_one(ctx, report):
    registry.discover(profiles_package)
    params = ctx.params
    check_params(params)
    os.makedirs(params["output_folder"], exist_ok=True)
    clear_scene()
    report("scene", 1, len(STEPS), STEPS[0][1])
    ctx.output = {"mesh_file": None, "meshes": [], "texture_files": []}
    if params["kind"] == "material":
        base = pascal(params["id"]) or sanitize(params["id"])
        mat = made_material(base, params["maps"], None)
        plan = {base: {"material": mat, "entry": {"asset": None, "material": params["id"]}, "base": None}}
        report("textures", 2, len(STEPS), STEPS[1][1])
        ctx.output["texture_files"] = write_textures(ctx, params, plan, False)
        return

    target = bpy.data.collections.new("Library")
    bpy.context.scene.collection.children.link(target)
    obj, plan, translucent = asset_object(params, target)
    report("textures", 2, len(STEPS), STEPS[1][1])
    ctx.output["texture_files"] = write_textures(ctx, params, plan, small_flag(obj, params["texture_budget"]),
                                                 registry.EXPORTERS.get("fbx").values)

    report("mesh", 3, len(STEPS), STEPS[2][1])
    main, glass = split_meshes.split_translucent(obj, translucent, "%s_%s" % (params["mesh_name"], GLASS_WORD))
    objects = [o for o in (main, glass) if o is not None]
    written = []
    # The asset's own collision goes with its first mesh; glass split off into a mesh of its own keeps one hull.
    own = make_own_hulls(objects[0], params, target) if objects else []
    for index, mesh_object in enumerate(objects):
        written.append(mesh_object)
        if index == 0 and own:
            written += own
            continue
        hull = make_hull(mesh_object, target)
        if hull is not None:
            written.append(hull)
    file_name = "%s.fbx" % params["mesh_name"]
    try:
        exporters.write_file("fbx", written, os.path.join(params["output_folder"], file_name), "RELATIVE")
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (file_name, error))
    ctx.output["mesh_file"] = file_name
    ctx.output["meshes"] = [split_meshes.mesh_summary(o, translucent) for o in objects]


TASKS.register("export_library", run)
