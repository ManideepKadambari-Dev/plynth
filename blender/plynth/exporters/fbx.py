import contextlib
import datetime
import hashlib
import importlib

import bpy

from . import ExporterEntry, fbx_read
from ..registry import EXPORTERS


# Exports objects (or the whole scene when None) to an FBX file with the one Plynth profile: metres, Y up,
# meshes, empties and lights only, modifiers applied, face smoothing. embed puts the textures inside the file, which
# Blender's FBX writer does only with the path mode COPY; the file names inside stay relative either way.
def export(objects, filepath, path_mode, embed=False):
    if embed:
        path_mode = "COPY"
    options = dict(
        filepath=filepath,
        use_selection=False,
        object_types={"MESH", "EMPTY", "LIGHT"},
        apply_unit_scale=True,
        apply_scale_options="FBX_SCALE_NONE",
        global_scale=1.0,
        axis_forward="-Z",
        axis_up="Y",
        use_space_transform=True,
        bake_space_transform=False,
        mesh_smooth_type="FACE",
        use_mesh_modifiers=True,
        add_leaf_bones=False,
        bake_anim=False,
        embed_textures=bool(embed),
        use_custom_props=True,
        path_mode=path_mode,
    )
    if objects is not None:
        options["use_selection"] = True
        for obj in bpy.context.scene.collection.all_objects:
            obj.select_set(False)
        for obj in objects:
            obj.select_set(True)
    with relative_texture_names(path_mode), blank_native_file(), stable_output():
        bpy.ops.export_scene.fbx(**options)


# While active, the FBX exporter writes the relative texture path in both the absolute and the relative file
# name fields. Its absolute field would otherwise name the folder the file was written into, which is a
# staging folder that is renamed afterwards. When the path mode is not RELATIVE or COPY (used for textures inside
# the file) or this Blender has no such function to wrap, nothing is changed and a line is printed.
@contextlib.contextmanager
def relative_texture_names(path_mode="RELATIVE"):
    module = None
    if path_mode in ("RELATIVE", "COPY"):
        try:
            package = bpy.types.EXPORT_SCENE_OT_fbx.__module__
            module = importlib.import_module(package + ".export_fbx_bin")
            original = module._gen_vid_path
        except (AttributeError, ImportError):
            module = None
            print("fbx export: texture path wrapper not available in this Blender, exporting without it")
    if module is None:
        yield
        return

    def relative_only(img, scene_data):
        _, relative = original(img, scene_data)
        return relative, relative

    module._gen_vid_path = relative_only
    try:
        yield
    finally:
        module._gen_vid_path = original


# While active, the FBX header's "ApplicationNativeFile" field is written empty instead of holding the path of
# the scratch .blend file, so the exported file does not reveal local folders. When this Blender has no such
# function to wrap, nothing is changed and a line is printed.
@contextlib.contextmanager
def blank_native_file():
    module = None
    try:
        package = bpy.types.EXPORT_SCENE_OT_fbx.__module__
        module = importlib.import_module(package + ".export_fbx_bin")
        original = module.elem_props_compound
    except (AttributeError, ImportError):
        module = None
        print("fbx export: header path wrapper not available in this Blender, exporting without it")
    if module is None:
        yield
        return

    def blanking(elem, name, *args, **kwargs):
        compound = original(elem, name, *args, **kwargs)

        def set_property(prop_type, prop_name, value, *rest, **more):
            if prop_name == b"ApplicationNativeFile":
                value = ""
            return compound(prop_type, prop_name, value, *rest, **more)

        return set_property

    module.elem_props_compound = blanking
    try:
        yield
    finally:
        module.elem_props_compound = original


# The creation time the header carries in place of the time of the export.
FIXED_TIME = datetime.datetime(2000, 1, 1)


# While active, the same objects always give the same bytes (issue 241, an unchanged file is copied from the last export
# and must equal what a new write would give): the header carries a fixed creation time instead of the time of the
# export, each node's id comes from a hash of its key that does not change from one run to the next (Python's own hash of
# a text differs in every process), and the ids handed out earlier are forgotten so a file does not depend on the files
# written before it. Nothing else in the file changes. When this Blender has no such function to wrap, nothing is changed
# and a line is printed.
@contextlib.contextmanager
def stable_output():
    try:
        package = bpy.types.EXPORT_SCENE_OT_fbx.__module__
        binary = importlib.import_module(package + ".export_fbx_bin")
        utils = importlib.import_module(package + ".fbx_utils")
        original_header = binary.fbx_header_elements
        original_uuid = utils._key_to_uuid
        utils.UUID, utils._keys_to_uuids, utils._uuids_to_keys
    except (AttributeError, ImportError):
        print("fbx export: stable output wrapper not available in this Blender, exporting without it")
        yield
        return

    def fixed_header(root, scene_data, time=None):
        return original_header(root, scene_data, FIXED_TIME)

    def stable_uuid(uuids, key):
        if isinstance(key, int) and 0 <= key < 2 ** 63:
            return original_uuid(uuids, key)
        found = int.from_bytes(hashlib.sha1(repr(key).encode("utf-8")).digest()[:8], "big") % (2 ** 63)
        if found > int(1e9) and (found % int(1e9)) not in uuids:
            found = found % int(1e9)
        step = 1 if found < 2 ** 62 else -1
        while found in uuids:
            found += step
        return utils.UUID(found)

    utils._keys_to_uuids.clear()
    utils._uuids_to_keys.clear()
    binary.fbx_header_elements = fixed_header
    utils._key_to_uuid = stable_uuid
    try:
        yield
    finally:
        binary.fbx_header_elements = original_header
        utils._key_to_uuid = original_uuid
        utils._keys_to_uuids.clear()
        utils._uuids_to_keys.clear()


# Returns the classes of the property groups render engine add-ons attach to lights.
def light_setting_groups():
    names = {p.fixed_type.identifier for p in bpy.types.Light.bl_rna.properties if p.type == "POINTER"}
    return [c for c in bpy.types.PropertyGroup.__subclasses__() if c.bl_rna.identifier in names]


# Gives each light property group that lacks cast_shadow a stand in for it, because the FBX importer of Blender
# 5.2 still sets it and a file with lights could not be read back otherwise. Returns the groups it was added to.
def add_light_stand_ins():
    added = [c for c in light_setting_groups() if "cast_shadow" not in c.bl_rna.properties]
    for group in added:
        group.cast_shadow = bpy.props.BoolProperty()
    return added


# Imports a written FBX file into the scene, with the light stand ins in place while it reads.
def read_back(filepath):
    stand_ins = add_light_stand_ins()
    try:
        bpy.ops.import_scene.fbx(filepath=filepath)
    finally:
        for group in stand_ins:
            del group.cast_shadow


# FBX keeps the opacity of a material as a number (Opacity and TransparencyFactor), so a one colour opacity picture
# becomes that number; base colour, roughness and metallic stay pictures (issues 182 and 185).
EXPORTERS.register("fbx", ExporterEntry(".fbx", export, fbx_read.inspect, ("opacity",), read_back))
