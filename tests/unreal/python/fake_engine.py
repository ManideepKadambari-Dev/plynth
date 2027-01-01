import contextlib
import json
import os
import sys
import tempfile
from unittest import mock

import fake_unreal

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

UNREAL = fake_unreal.install()

from plynth_unreal import ue, usage  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402


class Obj:
    # An object with editor properties.
    def __init__(self, **props):
        self.props = dict(props)

    # Returns a property, or raises when it does not exist, as the engine does.
    def get_editor_property(self, name):
        return self.props[name]

    # Sets a property.
    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


class Asset(Obj):
    # An asset at a package path with metadata tags.
    def __init__(self, path, **props):
        super().__init__(**props)
        self.path = path
        self.tags = {}

    # Returns the object path.
    def get_path_name(self):
        return self.path + "." + self.get_name()

    # Returns the asset name.
    def get_name(self):
        return self.path.rsplit("/", 1)[-1]


class MaterialInterface(Asset):
    # Base of materials and instances.
    pass


class Material(MaterialInterface):
    # A parent material with its default static switches.
    def __init__(self, path):
        super().__init__(path)
        self.switches = {}


class MaterialInstanceConstant(MaterialInterface):
    # A material instance with its own overrides.
    def __init__(self, path):
        super().__init__(path, parent=None, scalar_parameter_values=[], vector_parameter_values=[],
                         texture_parameter_values=[],
                         base_property_overrides=Obj(override_two_sided=False, two_sided=False,
                                                     override_opacity_mask_clip_value=False,
                                                     opacity_mask_clip_value=0.3333))
        self.switches = {}


class Texture(Asset):
    # A texture asset.
    pass


class Color:
    # A linear color.
    def __init__(self, red=0.0, green=0.0, blue=0.0, alpha=1.0):
        self.r, self.g, self.b, self.a = red, green, blue, alpha


class Slot(Obj):
    # One material slot of a static mesh.
    pass


class StaticMesh(Asset):
    # A static mesh with named material slots.
    def __init__(self, path, slot_names):
        super().__init__(path, static_materials=[
            Slot(material_slot_name=name, imported_material_slot_name=name, material_interface=None)
            for name in slot_names])

    # Puts a material on a slot.
    def set_material(self, index, material):
        self.props["static_materials"][index].props["material_interface"] = material


def effective_switch(instance, name):
    if isinstance(instance, MaterialInstanceConstant):
        if name in instance.switches:
            return instance.switches[name]
        return effective_switch(instance.props["parent"], name) if instance.props["parent"] else False
    return instance.switches.get(name, False)


def put_override(instance, prop, name, value):
    items = instance.props[prop]
    for item in items:
        if item.props["parameter_info"].props["name"] == name:
            item.props["parameter_value"] = value
            return True
    items.append(Obj(parameter_info=Obj(name=name), parameter_value=value))
    return True


class Library:
    # The material editing calls the module uses, working on the stand-in instances.
    @staticmethod
    def set_material_instance_parent(instance, parent):
        instance.props["parent"] = parent

    @staticmethod
    def clear_all_material_instance_parameters(instance):
        instance.props["scalar_parameter_values"] = []
        instance.props["vector_parameter_values"] = []
        instance.props["texture_parameter_values"] = []
        instance.switches = {}

    @staticmethod
    def set_material_instance_static_switch_parameter_value(instance, name, value):
        instance.switches[name] = bool(value)
        return True

    @staticmethod
    def set_material_instance_scalar_parameter_value(instance, name, value):
        return put_override(instance, "scalar_parameter_values", name, value)

    @staticmethod
    def set_material_instance_vector_parameter_value(instance, name, value):
        return put_override(instance, "vector_parameter_values", name, value)

    @staticmethod
    def set_material_instance_texture_parameter_value(instance, name, value):
        return put_override(instance, "texture_parameter_values", name, value)

    @staticmethod
    def update_material_instance(instance):
        pass

    @staticmethod
    def get_material_instance_static_switch_parameter_value(instance, name):
        return effective_switch(instance, name)

    @staticmethod
    def get_material_default_static_switch_parameter_value(material, name):
        return material.switches.get(name, False)


class Store:
    # Every asset of the pretend project by package path, with the calls that act on it.
    def __init__(self):
        self.assets = {}
        self.warnings = []
        self.created = []
        self.users = {}  # package path to the packages that use it, as the asset registry would say

    # Adds an asset and returns it.
    def add(self, asset):
        self.assets[asset.path] = asset
        return asset

    # Returns the assets under a folder.
    def list_folder(self, path, recursive=True):
        found = []
        for item in self.assets:
            if not item.startswith(path + "/"):
                continue
            if recursive or "/" not in item[len(path) + 1:]:
                found.append(item)
        return sorted(found)

    # Makes an asset of a class in a folder, as the asset tools do.
    def create_asset(self, name, folder, cls, factory):
        asset = cls(folder + "/" + name)
        self.created.append(asset.path)
        return self.add(asset)

    # Removes an asset.
    def delete(self, path):
        self.assets.pop(path, None)
        return True


def kind_of(asset):
    if isinstance(asset, StaticMesh):
        return "static_mesh"
    if isinstance(asset, MaterialInstanceConstant):
        return "material_instance"
    if isinstance(asset, Material):
        return "material"
    if isinstance(asset, Texture):
        return "texture"
    return "file"


class FakeAssetTools:
    # The asset tools of a store.
    def __init__(self, store):
        self.store = store

    # Makes an asset.
    def create_asset(self, name, folder, cls, factory):
        return self.store.create_asset(name, folder, cls, factory)


@contextlib.contextmanager
def engine(store):
    """Puts the stand-in classes on the module and the store behind the ue calls for the length of a test."""
    names = {"MaterialInterface": MaterialInterface, "Material": Material, "MaterialInstanceConstant":
             MaterialInstanceConstant, "Texture": Texture, "StaticMesh": StaticMesh, "LinearColor": Color,
             "MaterialEditingLibrary": Library,
             "AssetToolsHelpers": type("Helpers", (), {"get_asset_tools": staticmethod(lambda: FakeAssetTools(store))})}
    saved = dict((name, UNREAL.__dict__.get(name)) for name in names)
    for name, value in names.items():
        setattr(UNREAL, name, value)
    patches = [
        mock.patch.object(ue, "load", lambda path: store.assets.get(path)),
        mock.patch.object(ue, "exists", lambda path: path in store.assets),
        mock.patch.object(ue, "make_folder", lambda path: None),
        mock.patch.object(ue, "list_folder", store.list_folder),
        mock.patch.object(ue, "delete", store.delete),
        mock.patch.object(ue, "delete_folder_if_empty", lambda path: None),
        mock.patch.object(ue, "get_tag", lambda asset, tag: asset.tags.get(tag, "")),
        mock.patch.object(ue, "set_tag", lambda asset, tag, value: asset.tags.__setitem__(tag, value)),
        mock.patch.object(ue, "kind_of", kind_of),
        mock.patch.object(ue, "warn", lambda message: store.warnings.append(message)),
        mock.patch.object(ue, "log", lambda message: None),
        mock.patch.object(usage, "referencers", lambda path: list(store.users.get(path, []))),
        mock.patch.object(usage, "open_level", lambda: "/Game/Untitled"),
    ]
    for patch in patches:
        patch.start()
    try:
        yield store
    finally:
        for patch in reversed(patches):
            patch.stop()
        for name, value in saved.items():
            if value is None:
                UNREAL.__dict__.pop(name, None)
            else:
                setattr(UNREAL, name, value)
        # The parents tests expect the recording library back.
        UNREAL.MaterialEditingLibrary = fake_unreal.MaterialEditingLibrary
        UNREAL.LinearColor = fake_unreal.LinearColor


# Returns a material entry of the materials file with Plynth's defaults, changed by the keyword arguments.
def material(key, blend="opaque", klass="wood", **changes):
    entry = {
        "key": key, "material": key.lower(), "asset": None, "surface": None, "name": key, "class": klass,
        "blend": blend, "two_sided": False,
        "textures": {"base_color": None, "normal": None, "roughness": None, "metallic": None, "opacity": None,
                     "occlusion": None},
        "values": {"base_color": [0.8, 0.8, 0.8], "roughness": 0.5, "metallic": 0.0, "opacity": 1.0},
        "settings": {"mapping": "uv", "tiling": [1.0, 1.0], "offset": [0.0, 0.0], "rotation": 0.0,
                     "world_tile_size": [1.0, 1.0], "tint": [1.0, 1.0, 1.0], "roughness_scale": 1.0,
                     "metallic_scale": 1.0, "normal_strength": 1.0, "occlusion_strength": 1.0, "emissive": None},
    }
    for name, value in changes.items():
        if name in ("textures", "values", "settings"):
            entry[name].update(value)
        else:
            entry[name] = value
    return entry


# Returns a materials file document for entries and slots, as a list of (slot, key) pairs.
def document(materials, slots):
    return {"format": "plynth-export-materials", "version": 1, "building": "House", "classes": [],
            "materials": materials,
            "slots": [{"slot": slot, "material": key, "base": slot, "part": None} for slot, key in slots]}


# Returns a job of version 4 with a source folder that exists, for the given overrides.
def job(source_folder, **changes):
    value = {
        "format": "plynth-unreal-job", "version": 4, "action": "send", "job_id": "link-0123abcd", "plynth_version": "0.3.0",
        "building": "House", "project_folder": "C:/Plynth/House", "content_path": "/Game/Plynth/House",
        "source_folder": source_folder, "pack_materials": True, "send": {"shell": True, "openings": True, "props": True},
        "blueprint": {"name": "BP_House", "route": "blueprint", "upgrade_old": True,
                      "classes": {"door": None, "window": None, "light": None}},
        "assembly_file": None, "world": {"spatially_loaded": True, "hlod_layer": None}, "library": None, "parts": None,
        "meshes": [{"group": "walls", "file": "House.fbx", "actor": "House",
                    "assets": [{"asset": "SM_House", "translucent": False}]}],
        "instances": None,
        "kit": None, "materials_file": "House_materials.json", "data_files": [],
        "level": {"place_actors": False, "tag": "Plynth:House"}, "checks": None,
        "result_file": os.path.join(source_folder, "result.json"),
    }
    value.update(changes)
    return value


# Returns a context for a job, the document read as the materials step does, and a fresh result.
def context(source_folder, doc=None, **changes):
    from plynth_unreal import materials_file

    ctx = Context(job(source_folder, **changes), Result("link-0123abcd"))
    if doc is not None:
        ctx.doc = doc
        ctx.texture_list = materials_file.texture_list(doc)
        ctx.texture_assets = dict((item["file"], item["asset"]) for item in ctx.texture_list)
        ctx.slot_keys = dict((slot["slot"].lower(), slot["material"]) for slot in doc["slots"])
    return ctx


# Makes a temporary folder and removes it when the with block ends.
@contextlib.contextmanager
def temp_folder():
    with tempfile.TemporaryDirectory() as folder:
        yield folder.replace("\\", "/")


# Writes a document as a file in a folder.
def write_json(folder, name, value):
    path = folder + "/" + name
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(value, handle)
    return path
