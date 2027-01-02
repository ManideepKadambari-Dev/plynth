import os

import unreal

from .. import importing, instance_plan, jobfile, link_bundle, master, mesh_settings, night, parameters, texture_settings, ue
from ..context import file_hash
from ..errors import LinkError
from ..registry import step

ROUGHNESS = 0.9
# The window glow of the far version (issue 221): a second picture beside the far picture, named from it, holds the lit
# value of each window in red and the window glass in green. The material glows lit windows at night only.
GLOW_SUFFIX = "_Glow.png"
PICTURE_SUFFIX = "_BaseColor.png"
GLOW_TAG = "PlynthFarGlow"
GLOW_VERSION = "far-glow-5"
# The room cells of the master use the copy's place the same way (master.py copy_seed); a far copy shifts its lit
# values by it so a street of copies is lit differently.
# When the far version carries the room switch (its component's custom primitive data, as the building's glass:
# PlynthRoomKnown, the four room words, then PlynthRoomLamps, the rooms with lights at the send), its windows glow as
# much as the share of those rooms that are lit now (every window of a room, the others by the lit share), so turning
# rooms off dims the building far away as a whole. The far version's windows are not switched room by room: its bake
# does not place every window in the room the building glass does, so a room's windows would stay lit far away. The
# glow picture's blue holds each window's room index, which says which windows belong to a room.
GLOW_CODE = """
float3 seed = frac(Place * 0.00731);
float shift = frac(dot(seed.yz, float2(7.31, 3.77)));
float lit = frac(Mask.r + shift) < Share ? 1.0 : 0.0;
float dim = 1.0;
if (Known > 0.5 && Lamps > 0.5 && Mask.b * 255.0 >= 0.5) {
    uint on = countbits((uint)B0) + countbits((uint)B1) + countbits((uint)B2) + countbits((uint)B3);
    lit = 1.0;
    dim = saturate((float)on / Lamps);
}
return float3(%s) * (Mask.g * lit * dim * saturate(Night));
"""
# The room switch's inputs of the far glow and their custom primitive data index: the flag, the four room words, then
# the number of rooms with lights.
ROOM_DATA = (("Known", parameters.ROOM_KNOWN_INDEX),) + tuple(
    ("B%d" % index, parameters.ROOM_BITS_INDEX + index) for index in range(parameters.ROOM_WORDS)) + (
    ("Lamps", parameters.ROOM_LAMPS_INDEX),)
# At night the window glass of the far picture, baked by day, turns to the dark colour of the glass twin, so a lit
# window shows only its warm glow and an unlit one reads dark, as the twin nearer by shows them. By day it is the picture.
DARK_GLASS_CODE = """
return lerp(Base, float3(%s), Mask.g * saturate(Night));
"""


# Returns the asset names of the far version, all from the name of its picture: House_Far_BaseColor.png gives the mesh
# SM_House_Far, which is the name the mesh has in the link bundle, its picture and its material.
def asset_names(entry):
    stem = entry["texture"][:-len(PICTURE_SUFFIX)]
    return "SM_" + stem, "T_" + entry["texture"][:-len(".png")], "M_" + stem


# Returns the file name of the glow picture that goes with a far picture: House_Far_BaseColor.png gives
# House_Far_Glow.png. The export names it the same way.
def glow_file_name(texture):
    stem = texture[:-len(".png")]
    if stem.endswith("_BaseColor"):
        stem = stem[:-len("_BaseColor")]
    return stem + GLOW_SUFFIX


# Brings in the far version of the building (issue 124): one static mesh, which the Plynth Link plugin builds from the
# link bundle into Meshes beside the building's own, one picture and one simple material that shows it. It does not place anything in a level; the Blueprint that holds the building reads the swap
# distance from the job and from ctx.far_proxy. Files that did not change are left as they are. The far mesh gets Nanite
# like every opaque mesh unless the link or the quality target turns it off.
@step("far_proxy", 37, "import_failed", applies=lambda ctx: jobfile.far_proxy(ctx.job) is not None)
def run(ctx):
    entry = jobfile.far_proxy(ctx.job)
    mesh_name, texture_name, material_name = asset_names(entry)
    texture_file = ctx.source("Textures/" + entry["texture"])
    if not os.path.isfile(texture_file):
        raise LinkError("import_failed", "The far version file %s is missing." % texture_file)
    mesh_path = ctx.mesh_path(mesh_name)
    texture = bring_in_texture(ctx, texture_file, texture_name)
    glow = bring_in_glow(ctx, entry)
    mesh, mesh_changed = bring_in_mesh(ctx, mesh_name)
    material_path = ctx.materials_folder + "/" + material_name
    material = ue.load(material_path)
    wanted_tag = GLOW_VERSION if glow is not None else ""
    if (material is None or master.missing_usages(material) or ue.get_tag(material, GLOW_TAG) != wanted_tag
            or not shows(material, [texture, glow])):
        material = make_material(ctx, material_name, texture, glow)
        mesh_changed = True
    else:
        ctx.claim(material, material_path, "unchanged")
    if mesh_changed:
        try:
            mesh.set_material(0, material)
        except Exception as error:
            ue.warn("the far mesh %s could not be given its material: %s" % (mesh_name, error))
        ctx.touched(mesh, mesh_path)
    mesh_settings.apply_nanite(ctx, mesh, mesh_path, mesh_settings.wants_nanite(ctx, mesh, False))
    distance_cm = float(entry["distance"]) * 100.0
    ctx.far_owned = set([ctx.textures_folder + "/" + texture_name, material_path])
    if glow is not None:
        ctx.far_owned.add(ue.package_path(glow.get_path_name()))
    ctx.far_proxy = {"mesh": mesh_path, "material": ctx.materials_folder + "/" + material_name,
                     "texture": ctx.textures_folder + "/" + texture_name, "distance_cm": distance_cm,
                     "triangles": entry["triangles"]}
    ctx.result.note("The far version %s has %d triangles. The building's Blueprint shows it from %d m on, where the "
                    "building's own parts stop drawing, with no shadow, distance field, Lumen light or ray tracing."
                    % (mesh_name, entry["triangles"], int(round(float(entry["distance"])))))


# Says whether the far material shows these pictures the way they are read now. A picture that only got new content keeps
# its asset, so the material shows it already; making the material again compiles its shaders, which takes seconds.
def shows(material, textures):
    library = unreal.MaterialEditingLibrary
    nodes = [node for node in (ue.try_call(library, "get_material_expressions", material) or [])
             if ue.try_get(node, "texture") is not None]
    wanted = [texture for texture in textures if texture is not None]
    if len(nodes) != len(wanted):
        return False
    for texture in wanted:
        virtual = bool(ue.try_get(texture, "virtual_texture_streaming"))
        if not any(ue.try_get(node, "texture") == texture
                   and ("VIRTUAL" in str(ue.try_get(node, "sampler_type")).upper()) == virtual for node in nodes):
            return False
    return True


# Imports the far picture as a colour texture, unless the file did not change. Returns the texture.
def bring_in_texture(ctx, filename, name):
    path = ctx.textures_folder + "/" + name
    source_hash = file_hash(filename, "far_texture")
    asset = ue.load(path)
    if ctx.unchanged(asset, source_hash):
        ctx.claim(asset, path, "unchanged")
        return asset
    action = "created" if asset is None else "updated"
    asset = importing.import_texture(filename, ctx.textures_folder, name)
    texture_settings.apply(asset, "base_color", True)
    ctx.claim(asset, path, action, source_hash)
    return asset


# Imports the glow picture of the far version when the export wrote one, as a linear mask. Returns the texture, or None
# when there is none.
def bring_in_glow(ctx, entry):
    name = glow_file_name(entry["texture"])
    filename = ctx.source("Textures/" + name)
    if not os.path.isfile(filename):
        return None
    asset_name = "T_" + name[:-len(".png")]
    path = ctx.textures_folder + "/" + asset_name
    source_hash = file_hash(filename, "far_glow")
    asset = ue.load(path)
    if ctx.unchanged(asset, source_hash):
        ctx.claim(asset, path, "unchanged")
        return asset
    action = "created" if asset is None else "updated"
    asset = importing.import_texture(filename, ctx.textures_folder, asset_name)
    texture_settings.apply(asset, "roughness", False)
    ctx.claim(asset, path, action, source_hash)
    return asset


# Has the plugin build the far mesh from the link bundle, which it leaves alone when nothing changed. Returns the mesh
# and whether it was built.
def bring_in_mesh(ctx, name):
    path = ctx.mesh_path(name)
    existed = ue.load(path) is not None
    link_bundle.prepare(ctx, [name])
    state = link_bundle.mesh_state(ctx, name)
    asset = ue.load(path)
    if state is None or asset is None:
        raise LinkError("import_failed", "The Plynth Link plugin did not build the far version %s from the link bundle. "
                        "The editor's output log names the reason." % name)
    built = state == "built"
    action = ("updated" if existed else "created") if built else "unchanged"
    ctx.claim(asset, path, action, link_bundle.mesh_hash(ctx, name) if built else None)
    return asset, built


# Makes or fills the far material: the picture on the base colour, rough, not metallic, saved with the uses every
# Plynth master has. A far material made before those uses is made again. With a glow picture the lit windows also glow
# at night. Returns the material.
def make_material(ctx, name, texture, glow=None):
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
    lit = glow_at_night(ctx, material, glow, sample) if glow is not None else False
    library.recompile_material(material)
    ue.set_tag(material, GLOW_TAG, GLOW_VERSION if lit else "")
    ctx.claim(material, path, action, ue.get_tag(texture, ue.TAG_SOURCE) or None)
    return material


# Gives the material the glow of the lit windows: the glow picture says which pixels are window glass and each
# window's lit value, a window is lit when its value (shifted by the copy's place) is under LitShare, and the glow
# shows only as much as NightAmount. The window glass of the picture (base) darkens as much (DARK_GLASS_CODE). At a
# night amount of 0 the emissive colour is 0 and the base colour the picture, so the day look does not change.
# Returns False, leaving the material as it was, when there is no night collection or a link could not be made.
def glow_at_night(ctx, material, glow, base):
    collection = night.ensure_mpc(ctx)
    if collection is None:
        ctx.result.note("The far version has window glow, but this project has no night collection, so it keeps its "
                        "day look at night.")
        return False
    library = unreal.MaterialEditingLibrary
    color = parameters.default_of("NightWindowColor")
    strength = parameters.default_of("NightWindowStrength")
    text = GLOW_CODE % ", ".join("%.4f" % (float(c) * float(strength)) for c in color[:3])
    sample = library.create_material_expression(material, unreal.MaterialExpressionTextureSample, -700, 600)
    place = library.create_material_expression(material, unreal.MaterialExpressionActorPositionWS, -700, 800)
    amount = library.create_material_expression(material, unreal.MaterialExpressionCollectionParameter, -700, 1000)
    share = library.create_material_expression(material, unreal.MaterialExpressionCollectionParameter, -700, 1100)
    made = library.create_material_expression(material, unreal.MaterialExpressionCustom, -300, 700)
    if None in (sample, place, amount, share, made):
        return False
    sample.set_editor_property("texture", glow)
    ue.try_set(sample, "sampler_type", ue.enum_value("MaterialSamplerType", "SAMPLERTYPE_MASKS"))
    for node, parameter in ((amount, night.NIGHT_AMOUNT), (share, night.LIT_SHARE)):
        if not (ue.try_set(node, "collection", collection) and ue.try_set(node, "parameter_name", parameter)):
            return False
    made.set_editor_property("code", text)
    made.set_editor_property("description", "Plynth far glow")
    made.set_editor_property("output_type", ue.enum_value("CustomMaterialOutputType", "CMOT_FLOAT3"))
    names = ("Mask", "Place", "Night", "Share") + tuple(name for name, _ in ROOM_DATA)
    made.set_editor_property("inputs", [master.custom_input(name) for name in names])
    sources = [(sample, "RGB", "Mask"), (place, "", "Place"), (amount, "", "Night"), (share, "", "Share")]
    for row, (name, index) in enumerate(ROOM_DATA):
        data = library.create_material_expression(material, unreal.MaterialExpressionScalarParameter,
                                                  -700, 1200 + 100 * row)
        if data is None or not (ue.try_set(data, "parameter_name", "PlynthRoom" + name) and
                                ue.try_set(data, "use_custom_primitive_data", True) and
                                ue.try_set(data, "primitive_data_index", index)):
            return False
        sources.append((data, "", name))
    for source, output, name in sources:
        if not library.connect_material_expressions(source, output, made, name):
            return False
    glow_property = ue.enum_value("MaterialProperty", "MP_EMISSIVE_COLOR")
    if glow_property is None or not library.connect_material_property(made, "", glow_property):
        return False
    return dark_glass_at_night(material, base, sample, amount)


# Makes the base colour the picture by day and the glass twin's dark glass on the window pixels at night. Returns False
# when a link could not be made.
def dark_glass_at_night(material, base, mask, amount):
    library = unreal.MaterialEditingLibrary
    shade = [round(instance_plan.FAR_GLASS_SCALE + part, 4) for part in instance_plan.FAR_GLASS_SHADE]
    made = library.create_material_expression(material, unreal.MaterialExpressionCustom, -300, 300)
    if made is None:
        return False
    made.set_editor_property("code", DARK_GLASS_CODE % ", ".join("%.4f" % part for part in shade))
    made.set_editor_property("description", "Plynth far glass at night")
    made.set_editor_property("output_type", ue.enum_value("CustomMaterialOutputType", "CMOT_FLOAT3"))
    made.set_editor_property("inputs", [master.custom_input(name) for name in ("Base", "Mask", "Night")])
    for source, output, name in ((base, "RGB", "Base"), (mask, "RGB", "Mask"), (amount, "", "Night")):
        if not library.connect_material_expressions(source, output, made, name):
            return False
    color = ue.enum_value("MaterialProperty", "MP_BASE_COLOR")
    return color is not None and library.connect_material_property(made, "", color)
