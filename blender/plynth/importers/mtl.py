import os

import bpy
from bpy_extras.image_utils import load_image

from . import hints
from ..materials import map_math, read_pixels

LUMINANCE = (0.2126, 0.7152, 0.0722)
DEFAULT_HEIGHT_SCALE = 0.02
# Blender's OBJ import gives a material with no Ks a specular level of 0, which no file asked for. Principled's own
# default stands in for it.
DEFAULT_SPECULAR = 0.5
# How many values each texture option takes, so the file name is what is left.
OPTION_ARGS = {"-blendu": 1, "-blendv": 1, "-cc": 1, "-clamp": 1, "-imfchan": 1, "-mm": 2, "-o": 3, "-s": 3, "-t": 3,
               "-texres": 1, "-bm": 1, "-type": 1}
SRGB_MAPS = ("map_ke",)
SCALARS = {"ni": 1, "d": 1, "tr": 1, "ps": 1, "pc": 1, "pcr": 1, "aniso": 1}
VECTORS = ("ke", "tf", "ks")
MAPS = ("map_ke", "map_pr", "map_pm", "map_ps", "map_pc", "map_pcr", "disp", "map_disp")


# Returns the file name a texture statement names, leaving out its options (-bm 1.0 file.png gives file.png).
def texture_name(tokens):
    position = 0
    while position < len(tokens) and tokens[position].startswith("-"):
        position += 1 + OPTION_ARGS.get(tokens[position].lower(), 0)
    return " ".join(tokens[position:])


# Reads the text of an MTL file into {material name: {key: number, tuple of numbers or file name}}. Keys are
# lower case. Only the statements the importer needs are kept; lines it does not know are skipped.
def parse(text):
    materials = {}
    current = None
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        tokens = line.split()
        key = tokens[0].lower()
        if key == "newmtl":
            current = materials.setdefault(" ".join(tokens[1:]), {})
        elif current is None:
            continue
        elif key in SCALARS or key in VECTORS:
            try:
                numbers = [float(t) for t in tokens[1:4 if key in VECTORS else 2]]
            except ValueError:
                continue
            if key in VECTORS and len(numbers) == 1:
                numbers = numbers * 3
            if numbers:
                current[key] = tuple(numbers) if key in VECTORS else numbers[0]
        elif key in MAPS or key in ("map_bump", "bump"):
            name = texture_name(tokens[1:])
            if name:
                current["disp" if key == "map_disp" else key] = name
    return materials


# Returns the MTL file names an OBJ file asks for, in order. One mtllib line can name several files apart
# by spaces; a name with spaces is kept whole when a file of that whole name is there.
def library_names(obj_path):
    folder = os.path.dirname(os.path.abspath(obj_path))
    found = []
    with open(obj_path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            tokens = line.strip().split(None, 1)
            if len(tokens) != 2 or tokens[0].lower() != "mtllib":
                continue
            rest = tokens[1].strip()
            if os.path.isfile(os.path.join(folder, rest.replace("\\", "/"))):
                names = [rest]
            else:
                names = rest.split()
            found.extend(name for name in names if name not in found)
    return found


# Loads an image, as a missing placeholder when the file is not there, so the import checks still see it.
def load_texture(path, color_space):
    image = load_image(path, place_holder=True, check_existing=True)
    if image is None:
        image = bpy.data.images.new(os.path.basename(path), 4, 4)
        image.filepath = path
        image.source = "FILE"
    image.colorspace_settings.name = color_space
    return image


# Feeds a socket with an image through a new image node, unless something already feeds it.
def feed(tree, socket, path, color_space, y):
    if socket.is_linked:
        return None
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = load_texture(path, color_space)
    node.location = (-600, y)
    tree.links.new(node.outputs["Color"], socket)
    return node


# Adds a displacement of the height in an image to the material's output, unless something feeds it already.
def add_height(material, path, y, method):
    tree = material.node_tree
    output = next((n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
    if output is None or output.inputs["Displacement"].is_linked:
        return
    image = tree.nodes.new("ShaderNodeTexImage")
    image.image = load_texture(path, "Non-Color")
    image.location = (-600, y)
    displacement = tree.nodes.new("ShaderNodeDisplacement")
    displacement.location = (300, y)
    displacement.inputs["Scale"].default_value = DEFAULT_HEIGHT_SCALE
    tree.links.new(image.outputs["Color"], displacement.inputs["Height"])
    tree.links.new(displacement.outputs["Displacement"], output.inputs["Displacement"])
    if hasattr(material, "displacement_method"):
        material.displacement_method = method


# Uses the image of a bump statement by what it holds: a normal map feeds the Normal input, a grey height feeds
# a bump on the output when no disp statement gave a height. Blender's own import reads every bump image as a
# normal map, so that link is taken away again for a height.
def apply_bump(material, path, has_height, y):
    try:
        pixels = read_pixels(path)
    except ValueError:
        return
    tree = material.node_tree
    normal = hints.principled(material).inputs["Normal"]
    behind = hints.image_behind(normal)
    same = behind is not None and os.path.normcase(os.path.abspath(behind)) == os.path.normcase(os.path.abspath(path))
    if map_math.looks_like_normal(pixels[:, :, :3]):
        if not normal.is_linked:
            node = tree.nodes.new("ShaderNodeTexImage")
            node.image = load_texture(path, "Non-Color")
            node.location = (-900, y)
            mapping = tree.nodes.new("ShaderNodeNormalMap")
            mapping.location = (-600, y)
            tree.links.new(node.outputs["Color"], mapping.inputs["Color"])
            tree.links.new(mapping.outputs["Normal"], normal)
        return
    if same:
        for link in list(normal.links):
            tree.links.remove(link)
    if not has_height:
        add_height(material, path, y, "BUMP")


# Gives a Principled material the values and maps its MTL entry has and Blender's own import left out. A
# socket that already holds something is not touched.
def apply_entry(ctx, material, entry, folders):
    shader = hints.principled(material)
    if shader is None:
        return
    tree = material.node_tree
    inputs = shader.inputs
    y = -900

    def free(name, default):
        socket = inputs[name]
        return not socket.is_linked and abs(socket.default_value - default) < 1e-6

    if "ni" in entry and 1.0 <= entry["ni"] <= 3.0:
        inputs["IOR"].default_value = entry["ni"]
    lit = "ke" in entry and any(c > 0 for c in entry["ke"]) and not inputs["Emission Color"].is_linked
    if lit:
        inputs["Emission Color"].default_value = (*entry["ke"], 1.0)
    if "ks" not in entry and not inputs["Specular IOR Level"].is_linked:
        inputs["Specular IOR Level"].default_value = DEFAULT_SPECULAR
    # Blender 5.2 scales Pc down to a quarter and sets full transmission for d below 1 on its own, so the file's
    # values replace both.
    for key, name, default in (("ps", "Sheen Weight", 0.0), ("pc", "Coat Weight", 0.0), ("pcr", "Coat Roughness", 0.03)):
        if key in entry and (free(name, default) or (key == "pc" and not inputs[name].is_linked)):
            inputs[name].default_value = min(max(entry[key], 0.0), 1.0)
    if entry.get("aniso", 0.0) > 0.0:
        hints.note_not_exact(ctx, material.name, "anisotropy")
    if "tf" in entry and entry.get("d", 1.0) < 1.0 and not inputs["Transmission Weight"].is_linked:
        passes = sum(c * w for c, w in zip(entry["tf"], LUMINANCE))
        weight = min(max(passes * (1.0 - entry["d"]), 0.0), 1.0)
        if weight > 0.0:
            inputs["Transmission Weight"].default_value = weight
            inputs["Alpha"].default_value = 1.0
    for key, name, space in (("map_ke", "Emission Color", "sRGB"), ("map_pr", "Roughness", "Non-Color"),
                             ("map_pm", "Metallic", "Non-Color"), ("map_ps", "Sheen Weight", "Non-Color"),
                             ("map_pc", "Coat Weight", "Non-Color"), ("map_pcr", "Coat Roughness", "Non-Color")):
        if key in entry:
            feed(tree, inputs[name], hints.find_texture(entry[key], folders), space, y)
            y -= 280
    if "disp" in entry:
        add_height(material, hints.find_texture(entry["disp"], folders), y, "BOTH")
        y -= 280
    bump = entry.get("map_bump") or entry.get("bump")
    if bump:
        apply_bump(material, hints.find_texture(bump, folders), "disp" in entry, y)
    hints.fix_emission_strength(material, lit)


# Reads every MTL file of an OBJ and applies each entry to the material of the same name.
def apply(ctx, obj_path):
    folder = os.path.dirname(os.path.abspath(obj_path))
    folders = [folder] + [f for f in ctx.state.get("search_folders", []) if f != folder]
    for name in library_names(obj_path):
        mtl_path = os.path.join(folder, name.replace("\\", "/"))
        if not os.path.isfile(mtl_path):
            ctx.warn("missing_texture", "The material file %s was not found." % os.path.basename(name))
            continue
        with open(mtl_path, "r", encoding="utf-8", errors="replace") as handle:
            entries = parse(handle.read())
        mtl_folders = [os.path.dirname(mtl_path)] + [f for f in folders if f != os.path.dirname(mtl_path)]
        for material_name, entry in entries.items():
            material = bpy.data.materials.get(material_name)
            if material is not None:
                apply_entry(ctx, material, entry, mtl_folders)
