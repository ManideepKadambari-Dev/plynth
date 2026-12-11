import os

import unreal

from .. import importing, jobfile, master, mesh_settings, texture_settings, ue
from ..context import file_hash
from ..errors import LinkError
from ..registry import step

FAR_FOLDER = "Far"
ROUGHNESS = 0.9


# Returns the asset names of the far version: its mesh, its picture and its material.
def asset_names(entry):
    stem = entry["file"][:-len(".fbx")]
    return "SM_" + stem, "T_" + entry["texture"][:-len(".png")], "M_" + stem


# Brings the far version of the building into Meshes/Far (issue 124): one static mesh, one picture and one simple
# material that shows it. It does not place anything in a level; the Blueprint that holds the building reads the swap
# distance from the job and from ctx.far_proxy. Files that did not change are left as they are. The far mesh gets Nanite
# like every opaque mesh unless the link or the quality target turns it off.
@step("far_proxy", 37, "import_failed", applies=lambda ctx: jobfile.far_proxy(ctx.job) is not None)
def run(ctx):
    entry = jobfile.far_proxy(ctx.job)
    mesh_name, texture_name, material_name = asset_names(entry)
    mesh_file = ctx.source(entry["file"])
    texture_file = ctx.source("Textures/" + entry["texture"])
    for filename in (mesh_file, texture_file):
        if not os.path.isfile(filename):
            raise LinkError("import_failed", "The far version file %s is missing." % filename)
    folder = ctx.meshes_folder + "/" + FAR_FOLDER
    texture, texture_changed = bring_in_texture(ctx, texture_file, texture_name)
    mesh, mesh_changed = bring_in_mesh(ctx, mesh_file, folder, mesh_name)
    material_path = ctx.materials_folder + "/" + material_name
    material = ue.load(material_path)
    if material is None or texture_changed or master.missing_usages(material):
        material = make_material(ctx, material_name, texture)
        mesh_changed = True
    else:
        ctx.claim(material, material_path, "unchanged")
    if mesh_changed:
        try:
            mesh.set_material(0, material)
        except Exception as error:
            ue.warn("the far mesh %s could not be given its material: %s" % (mesh_name, error))
        ctx.touched(mesh, folder + "/" + mesh_name)
    mesh_settings.apply_nanite(ctx, mesh, folder + "/" + mesh_name, mesh_settings.wants_nanite(ctx, mesh, False))
    distance_cm = float(entry["distance"]) * 100.0
    ctx.far_proxy = {"mesh": folder + "/" + mesh_name, "material": ctx.materials_folder + "/" + material_name,
                     "texture": ctx.textures_folder + "/" + texture_name, "distance_cm": distance_cm,
                     "triangles": entry["triangles"]}
    ctx.result.note("The far version %s has %d triangles. Show it beyond %d m and hide the building there."
                    % (mesh_name, entry["triangles"], int(round(float(entry["distance"])))))


# Imports the far picture as a colour texture, unless the file did not change. Returns the texture and whether it
# was imported.
def bring_in_texture(ctx, filename, name):
    path = ctx.textures_folder + "/" + name
    source_hash = file_hash(filename, "far_texture")
    asset = ue.load(path)
    if ctx.unchanged(asset, source_hash):
        ctx.claim(asset, path, "unchanged")
        return asset, False
    action = "created" if asset is None else "updated"
    asset = importing.import_texture(filename, ctx.textures_folder, name)
    texture_settings.apply(asset, "base_color", True)
    ctx.claim(asset, path, action, source_hash)
    return asset, True


# Imports the far mesh as one static mesh, unless the file did not change. Returns the mesh and whether it was
# imported.
def bring_in_mesh(ctx, filename, folder, name):
    path = folder + "/" + name
    source_hash = file_hash(filename, "far_mesh")
    asset = ue.load(path)
    if ctx.unchanged(asset, source_hash):
        ctx.claim(asset, path, "unchanged")
        return asset, False
    action = "created" if asset is None else "updated"
    importing.import_fbx(filename, folder, name, [name])
    asset = ue.load(path)
    ctx.claim(asset, path, action, source_hash)
    return asset, True


# Makes or fills the far material: the picture on the base colour, rough, not metallic, saved with the uses every
# Plynth master has. A far material made before those uses is made again. Returns the material.
def make_material(ctx, name, texture):
    ue.make_folder(ctx.materials_folder)
    path = ctx.materials_folder + "/" + name
    material = ue.load(path)
    action = "updated"
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, ctx.materials_folder, unreal.Material, unreal.MaterialFactoryNew())
        action = "created"
    if material is None:
        raise LinkError("material_failed", "Unreal Engine could not make the material %s." % name)
    library = unreal.MaterialEditingLibrary
    library.delete_all_material_expressions(material)
    master.set_usages(material)
    sample = library.create_material_expression(material, unreal.MaterialExpressionTextureSample, -400, 0)
    sample.set_editor_property("texture", texture)
    rough = library.create_material_expression(material, unreal.MaterialExpressionConstant, -400, 300)
    rough.set_editor_property("r", ROUGHNESS)
    color = ue.enum_value("MaterialProperty", "MP_BASE_COLOR")
    roughness = ue.enum_value("MaterialProperty", "MP_ROUGHNESS")
    if color is None or not library.connect_material_property(sample, "RGB", color):
        raise LinkError("material_failed", "Unreal Engine could not connect the far picture to the material %s." % name)
    if roughness is not None:
        library.connect_material_property(rough, "", roughness)
    library.recompile_material(material)
    ctx.claim(material, path, action, ue.get_tag(texture, ue.TAG_SOURCE) or None)
    return material
