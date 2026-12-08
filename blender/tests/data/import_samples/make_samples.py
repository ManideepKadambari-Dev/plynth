"""Draws the import test samples, one per source, each using several extra channels.

Run inside Blender: blender -b --python make_samples.py -- <output folder>
Everything is drawn here from numbers, so no sample is a stored or downloaded file.
"""
import json
import os
import sys
import zipfile

import bpy
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
BLENDER_FOLDER = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
if BLENDER_FOLDER not in sys.path:
    sys.path.insert(0, BLENDER_FOLDER)

from plynth.materials import srgb_to_linear, write_png  # noqa: E402

SIZE = 32
# What each source carries, as the channels its material must keep after the import.
CHANNELS = {
    "gltf": ("base_color", "emission", "transmission", "sheen", "coat", "occlusion"),
    "fbx": ("base_color", "emission", "specular"),
    "obj": ("base_color", "emission", "height", "sheen", "coat", "transmission"),
    "blend": ("base_color", "emission", "height", "subsurface", "coat"),
    "blenderkit": ("base_color", "emission", "transmission", "sheen"),
    "megascans": ("base_color", "normal", "roughness", "height", "subsurface", "specular", "emission"),
    "fab_model": ("base_color", "normal", "roughness", "emission", "coat"),
    "texture_set": ("base_color", "normal", "roughness", "emission", "height", "sheen", "coat"),
    "deep_set": ("base_color", "normal", "roughness", "height", "occlusion"),
}
# The lowest and highest height the EXR height map of the deep set holds, outside 0 to 1 on purpose.
DEEP_HEIGHT = (-0.5, 1.5)


# Draws one map as rows of RGB bytes. Each channel has its own pattern so a wrong link shows.
def drawn(channel, seed=1):
    x = np.arange(SIZE)[None, :].repeat(SIZE, axis=0)
    y = np.arange(SIZE)[:, None].repeat(SIZE, axis=1)
    if channel == "base_color":
        rgb = np.stack([160 + 60 * np.sin(x / 5.0), 110 + 20 * np.cos(y / 4.0), np.full((SIZE, SIZE), 70)], axis=2)
    elif channel == "normal":
        rgb = np.stack([np.full((SIZE, SIZE), 128), 100 + y * 2, np.full((SIZE, SIZE), 230)], axis=2)
    elif channel == "emission":
        glow = ((x // 8 + y // 8) % 2) * 255
        rgb = np.stack([glow, glow * 0.6, np.zeros((SIZE, SIZE))], axis=2)
    elif channel == "specular_tint" or channel == "sheen_tint":
        rgb = np.stack([np.full((SIZE, SIZE), 200), np.full((SIZE, SIZE), 220), np.full((SIZE, SIZE), 255)], axis=2)
    else:
        level = (x * 255 // SIZE) if seed % 2 else (y * 255 // SIZE)
        rgb = np.repeat(level[:, :, None], 3, axis=2)
    return np.clip(rgb, 0, 255).astype(np.uint8)


# Writes the maps of the given channels into a folder as <prefix>_<channel>.png and returns {channel: path}.
def write_maps(folder, prefix, channels):
    os.makedirs(folder, exist_ok=True)
    paths = {}
    for index, channel in enumerate(channels):
        paths[channel] = os.path.join(folder, "%s_%s.png" % (prefix, channel)).replace("\\", "/")
        write_png(paths[channel], drawn(channel, index + 1))
    return paths


# Makes a Principled material fed by the image files in maps (channel to path). Returns the material.
def make_material(name, maps, emission_strength=2.0, ior=1.45, height_scale=0.02):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    tree.nodes.clear()
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    shader = tree.nodes.new("ShaderNodeBsdfPrincipled")
    tree.links.new(shader.outputs["BSDF"], output.inputs["Surface"])
    sockets = {"base_color": "Base Color", "emission": "Emission Color", "roughness": "Roughness",
               "specular": "Specular IOR Level", "transmission": "Transmission Weight",
               "subsurface": "Subsurface Weight", "sheen": "Sheen Weight", "coat": "Coat Weight"}
    for channel, path in maps.items():
        image = bpy.data.images.load(path, check_existing=True)
        image.colorspace_settings.name = "sRGB" if channel in ("base_color", "emission") else "Non-Color"
        node = tree.nodes.new("ShaderNodeTexImage")
        node.image = image
        if channel in sockets:
            tree.links.new(node.outputs["Color"], shader.inputs[sockets[channel]])
        elif channel == "normal":
            normal = tree.nodes.new("ShaderNodeNormalMap")
            tree.links.new(node.outputs["Color"], normal.inputs["Color"])
            tree.links.new(normal.outputs["Normal"], shader.inputs["Normal"])
        elif channel == "height":
            displacement = tree.nodes.new("ShaderNodeDisplacement")
            displacement.inputs["Scale"].default_value = height_scale
            tree.links.new(node.outputs["Color"], displacement.inputs["Height"])
            tree.links.new(displacement.outputs["Displacement"], output.inputs["Displacement"])
    shader.inputs["Emission Strength"].default_value = emission_strength if "emission" in maps else 0.0
    shader.inputs["IOR"].default_value = ior
    if "transmission" in maps:
        shader.inputs["Roughness"].default_value = 0.1
    return material


# Puts one plane with the material in the current scene, 1 m wide. The caller clears the scene first, so the
# material it made stays alive.
def scene_with(material, name="Sample"):
    bpy.ops.mesh.primitive_plane_add(size=1.0)
    plane = bpy.context.active_object
    plane.name = name
    plane.data.name = name
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.subdivide(number_cuts=2)
    bpy.ops.object.mode_set(mode="OBJECT")
    plane.data.materials.append(material)
    return plane


# Makes one scene file with a material built from drawn maps: returns nothing, the caller saves or exports.
def build(name, channels, folder, **kwargs):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    maps = write_maps(os.path.join(folder, "textures"), name, channels)
    material = make_material(name + "_Material", maps, **kwargs)
    scene_with(material, name)
    return maps


# Feeds an occlusion map to the glTF exporter through the node group it reads occlusion from.
def add_gltf_occlusion(material, path):
    group = bpy.data.node_groups.get("glTF Material Output")
    if group is None:
        group = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
        group.interface.new_socket(name="Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
    tree = material.node_tree
    node = tree.nodes.new("ShaderNodeGroup")
    node.node_tree = group
    image = bpy.data.images.load(path, check_existing=True)
    image.colorspace_settings.name = "Non-Color"
    texture = tree.nodes.new("ShaderNodeTexImage")
    texture.image = image
    separate = tree.nodes.new("ShaderNodeSeparateColor")
    tree.links.new(texture.outputs["Color"], separate.inputs["Color"])
    tree.links.new(separate.outputs["Red"], node.inputs["Occlusion"])


# Writes a glTF with emission, transmission, sheen, coat and an occlusion map, its images packed in the GLB.
def make_gltf(folder):
    build("gltf_sample", ("base_color", "emission"), folder)
    occlusion = write_maps(os.path.join(folder, "textures"), "gltf_sample", ("occlusion",))["occlusion"]
    add_gltf_occlusion(bpy.data.materials["gltf_sample_Material"], occlusion)
    shader = bpy.data.materials["gltf_sample_Material"].node_tree.nodes["Principled BSDF"]
    shader.inputs["Transmission Weight"].default_value = 0.4
    shader.inputs["Sheen Weight"].default_value = 0.5
    shader.inputs["Coat Weight"].default_value = 0.6
    path = os.path.join(folder, "gltf_sample.glb").replace("\\", "/")
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", export_image_format="AUTO")
    return path


# Writes an FBX with emission and specular, with its textures copied beside it.
def make_fbx(folder):
    build("fbx_sample", ("base_color", "emission", "specular"), folder)
    path = os.path.join(folder, "fbx_sample.fbx").replace("\\", "/")
    bpy.ops.export_scene.fbx(filepath=path, path_mode="COPY", embed_textures=False)
    return path


# Writes an OBJ and MTL by hand: Ke and map_Ke, disp, Ps, Pc, Pcr, Ni, Tf and d.
def make_obj(folder):
    maps = write_maps(os.path.join(folder, "textures"), "obj_sample", ("base_color", "emission", "height"))
    base = os.path.relpath(maps["base_color"], folder).replace("\\", "/")
    glow = os.path.relpath(maps["emission"], folder).replace("\\", "/")
    height = os.path.relpath(maps["height"], folder).replace("\\", "/")
    mtl = "\n".join([
        "newmtl Velvet", "Kd 0.6 0.4 0.3", "Ke 1 0.5 0", "Ps 0.8", "Pc 0.5", "Pcr 0.1", "Ni 1.45", "d 1",
        "map_Kd %s" % base, "map_Ke %s" % glow, "disp -mm 0 1 %s" % height, "",
        "newmtl Pane", "Kd 0.8 0.9 1.0", "Ni 1.5", "d 0.3", "Tf 1 1 1", "map_Kd %s" % base, ""])
    obj = "\n".join([
        "mtllib obj_sample.mtl", "o Sample", "v -0.5 -0.5 0", "v 0.5 -0.5 0", "v 0.5 0.5 0", "v -0.5 0.5 0",
        "v 0.6 -0.5 0", "v 1.6 -0.5 0", "v 1.6 0.5 0", "v 0.6 0.5 0",
        "vt 0 0", "vt 1 0", "vt 1 1", "vt 0 1", "vn 0 0 1",
        "usemtl Velvet", "f 1/1/1 2/2/1 3/3/1 4/4/1", "usemtl Pane", "f 5/1/1 6/2/1 7/3/1 8/4/1", ""])
    with open(os.path.join(folder, "obj_sample.mtl"), "w", encoding="utf-8") as handle:
        handle.write(mtl)
    path = os.path.join(folder, "obj_sample.obj").replace("\\", "/")
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(obj)
    return path


# Saves a .blend with a material that uses emission, height, subsurface and coat.
def make_blend(folder, name="blend_sample"):
    maps = build(name, ("base_color", "emission", "height", "subsurface", "coat"), folder)
    path = os.path.join(folder, name + ".blend").replace("\\", "/")
    bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)
    return path, maps


# Saves the .blend a BlenderKit download would hold: glass with emission and sheen, pictures packed.
def make_blenderkit(folder):
    maps = write_maps(os.path.join(folder, "textures"), "bk_sample", ("base_color", "emission", "transmission", "sheen"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    material = make_material("bk_sample_Material", maps)
    scene_with(material, "bk_sample")
    bpy.ops.file.pack_all()
    path = os.path.join(folder, "bk_sample.blend").replace("\\", "/")
    bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)
    return path


# Writes a zip as {entry name: bytes or a file path}.
def write_zip(path, entries):
    with zipfile.ZipFile(path, "w") as archive:
        for entry in sorted(entries):
            info = zipfile.ZipInfo(entry, (1980, 1, 1, 0, 0, 0))
            value = entries[entry]
            if isinstance(value, str):
                with open(value, "rb") as handle:
                    value = handle.read()
            archive.writestr(info, value)


# Writes a Megascans style material zip: a leaf with height, translucency, specular and emissive maps, and
# the JSON that names it a plant. A Translucency map must become subsurface for it.
def make_megascans(folder):
    names = ("BaseColor", "Normal", "Roughness", "Displacement", "Translucency", "Specular", "Emissive")
    channel_of = {"BaseColor": "base_color", "Normal": "normal", "Roughness": "roughness", "Displacement": "height",
                  "Translucency": "subsurface", "Specular": "specular", "Emissive": "emission"}
    maps = write_maps(os.path.join(folder, "megascans"), "leaf", [channel_of[n] for n in names])
    entries = {"Leaf/T_Leaf_%s_2K.png" % name: maps[channel_of[name]] for name in names}
    entries["Leaf/Leaf.json"] = json.dumps({"semanticTags": {"name": "Leaf", "asset_type": "surface",
                                                              "tags": ["plant", "foliage"]},
                                            "physicalSize": "1x1 m"}).encode("utf-8")
    path = os.path.join(folder, "megascans_leaf.zip").replace("\\", "/")
    write_zip(path, entries)
    return path, entries


# Writes a Fab model zip: a glTF of one plane named Lamp with texture files named by channel.
def make_fab_model(folder):
    maps = write_maps(os.path.join(folder, "fab"), "T_Lamp", ("base_color", "normal", "roughness", "emission", "coat"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    material = bpy.data.materials.new("Lamp")
    material.use_nodes = True
    scene_with(material, "Lamp")
    model = os.path.join(folder, "fab", "Lamp.glb").replace("\\", "/")
    bpy.ops.export_scene.gltf(filepath=model, export_format="GLB")
    suffix = {"base_color": "BaseColor", "normal": "Normal", "roughness": "Roughness", "emission": "Emissive",
              "coat": "ClearCoat"}
    entries = {"Lamp/Lamp.glb": model}
    for channel, path in maps.items():
        entries["Lamp/Textures/T_Lamp_%s.png" % suffix[channel]] = path
    zip_path = os.path.join(folder, "fab_lamp.zip").replace("\\", "/")
    write_zip(zip_path, entries)
    return zip_path, entries


# Writes a folder of loose textures named by channel, for the texture set source.
def make_texture_set(folder):
    maps = write_maps(os.path.join(folder, "texture_set"), "Cloth",
                      ("base_color", "normal", "roughness", "emission", "height", "sheen", "coat"))
    renamed = {"base_color": "BaseColor", "normal": "Normal", "roughness": "Roughness", "emission": "Emissive",
               "height": "Height", "sheen": "Sheen", "coat": "Clearcoat"}
    target = os.path.join(folder, "cloth_set")
    os.makedirs(target, exist_ok=True)
    for channel, path in maps.items():
        os.replace(path, os.path.join(target, "Cloth_%s_2K.png" % renamed[channel]))
    return target.replace("\\", "/")


# Writes linear float pixels as an OpenEXR file through Blender, as they are. rgb is (height, width, 3), top row
# first. The image is data, because Blender 5.2 saves a colour image through an sRGB conversion, which would turn
# the linear values into sRGB ones and a height of -0.5 into -6.46.
def write_exr(path, rgb):
    height, width = rgb.shape[:2]
    image = bpy.data.images.new(os.path.basename(path), width, height, alpha=True, float_buffer=True, is_data=True)
    rgba = np.concatenate([np.asarray(rgb, dtype=np.float32), np.ones((height, width, 1), dtype=np.float32)], axis=2)
    image.pixels.foreach_set(np.flipud(rgba).ravel())
    image.filepath_raw = path
    image.file_format = "OPEN_EXR"
    image.save()
    bpy.data.images.remove(image)


# Draws a smooth 16 bit map whose steps are finer than 8 bits can hold: (height, width, 3) uint16.
def drawn_deep(channel):
    x = np.arange(SIZE)[None, :].repeat(SIZE, axis=0).astype(np.float64)
    y = np.arange(SIZE)[:, None].repeat(SIZE, axis=1).astype(np.float64)
    if channel == "normal":
        rgb = np.stack([0.5 + 0.004 * np.sin(x / 3.0), 0.5 + 0.004 * np.cos(y / 3.0), np.full((SIZE, SIZE), 0.98)],
                       axis=2)
    else:
        level = 0.3 + 0.003 * (x + y * SIZE) / SIZE
        rgb = np.repeat(level[:, :, None], 3, axis=2)
    return np.clip(np.rint(rgb * 65535.0), 0, 65535).astype(np.uint16)


# Writes a folder set with deep sources: an EXR base colour holding linear values, 16 bit PNG normal and
# roughness maps, an EXR height from DEEP_HEIGHT and an 8 bit occlusion map. Returns the folder.
def make_deep_set(folder):
    target = os.path.join(folder, "deep_set")
    os.makedirs(target, exist_ok=True)
    srgb = drawn("base_color") / 255.0
    write_exr(os.path.join(target, "Wood_Diff_4K.exr"), srgb_to_linear(srgb))
    write_png(os.path.join(target, "Wood_Normal_GL_4K.png"), drawn_deep("normal"))
    write_png(os.path.join(target, "Wood_Roughness_4K.png"), drawn_deep("roughness"))
    x = np.arange(SIZE)[None, :].repeat(SIZE, axis=0) / (SIZE - 1.0)
    low, high = DEEP_HEIGHT
    write_exr(os.path.join(target, "Wood_Displacement_4K.exr"), np.repeat((low + (high - low) * x)[:, :, None], 3, axis=2))
    write_png(os.path.join(target, "Wood_AO_4K.png"), drawn("occlusion", 2))
    return target.replace("\\", "/")


# Makes every sample under the folder and returns {source: path}.
def make_all(folder):
    folder = os.path.abspath(folder)
    os.makedirs(folder, exist_ok=True)
    found = {}
    found["gltf"] = make_gltf(os.path.join(folder, "gltf"))
    found["fbx"] = make_fbx(os.path.join(folder, "fbx"))
    found["obj"] = make_obj(os.path.join(folder, "obj"))
    found["blend"] = make_blend(os.path.join(folder, "blend"))[0]
    found["blenderkit"] = make_blenderkit(os.path.join(folder, "blenderkit"))
    found["megascans"] = make_megascans(os.path.join(folder, "megascans"))[0]
    found["fab_model"] = make_fab_model(os.path.join(folder, "fab_model"))[0]
    found["texture_set"] = make_texture_set(os.path.join(folder, "texture_set"))
    found["deep_set"] = make_deep_set(os.path.join(folder, "deep_set"))
    return found


if __name__ == "__main__":
    out = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else "import_samples_out"
    print(json.dumps(make_all(out), indent=2))
