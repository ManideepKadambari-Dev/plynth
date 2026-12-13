import os

import bpy

from . import fab_names
from .. import shading
from ..importers import hints
from ..materials import (detect_normal_convention, image_rank, is_linear_file, map_math, names, packed_channel_held,
                         picture_is_packed, read_image, srgb_to_linear, to_bytes, to_words, write_grey, write_png)

CHANNELS = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")
ALL_CHANNELS = CHANNELS + shading.EXTRA_CHANNELS
GLASS_WORDS = ("glass", "window", "bottle", "lens", "crystal")
DEFAULT_HEIGHT_SCALE = 0.02
DEFAULT_GLASS_IOR = 1.45
DEFAULT_IOR = 1.5
# The channels a packed map may fill: the six every material lists and the height of an ORDp map.
PACKED_CHANNELS = CHANNELS + ("height",)
# Principled inputs a map of the zip may feed when the model's own images leave them empty.
ADDED_SOCKETS = dict(shading.EXTRA_SOCKETS, roughness="Roughness", metallic="Metallic", opacity="Alpha")


# Returns the materials that objects of the scene use, by name.
def scene_materials():
    found = {}
    for obj in bpy.context.scene.objects:
        for slot in obj.material_slots:
            if slot.material is not None:
                found[slot.material.name] = slot.material
    return [found[name] for name in sorted(found)]


# Says whether a material has image textures of its own and every one of them loads.
def keeps_own_images(material):
    if material.node_tree is None:
        return False
    images = [node.image for node in material.node_tree.nodes if node.type == "TEX_IMAGE"]
    return bool(images) and all(image is not None and image.size[0] > 0 for image in images)


# Says whether the picks of a source file are well formed: {material name or "*": {channel: entry}} with known
# channels, and every entry one of the files to unpack, so a pick can never point outside the unpacked zip.
def maps_are_valid(maps, files):
    if not isinstance(maps, dict):
        return False
    listed = set(files)
    for picks in maps.values():
        if not isinstance(picks, dict):
            return False
        for channel, entry in picks.items():
            if channel not in ALL_CHANNELS or not isinstance(entry, str) or entry not in listed:
                return False
    return True


# Sorts the texture files into sets by the material name they carry. Returns {key: set} where a set is
# {"channels": {kind: [files]}, "gloss": [files], "packed": [files], "ignored": [files]}. Files that
# no word of the table fits are left out, and so reach the unused_image warning. With ctx, a name that is three or
# four channel words apart (rock_ao_rough_metal) is looked at: a picture with different colours is a packed map of
# its set, a grey one the single map its last word names, and an ambiguous_map warning says which.
def make_sets(files, ctx=None):
    sets = {}
    for path in files:
        kind, _, _, _ = fab_names.classify(path)
        if kind is None:
            continue
        key = fab_names.set_key(path)
        if ctx is not None and kind not in ("gloss", "packed", "ignored") and names.separated_layout(path):
            packed = picture_is_packed(path)
            layout = names.separated_layout(path)
            ctx.warn("ambiguous_map", names.separated_message(path, layout, packed, kind))
            key = fab_names.packed_set_key(path)
            if packed:
                kind = "packed"
        entry = sets.setdefault(key, {"channels": {}, "gloss": [], "packed": [], "ignored": []})
        if kind in ("gloss", "packed", "ignored"):
            entry[kind].append(path)
        else:
            entry["channels"].setdefault(kind, []).append(path)
    return sets


# Says whether a set holds a map for a channel, a roughness from gloss, or a packed map.
def has_maps(entry):
    return bool(entry["channels"] or entry["gloss"] or entry["packed"])


# Finds the set for a material: the one with its name, or the only set when there is just one.
def set_for(material, sets):
    usable = {key: entry for key, entry in sets.items() if has_maps(entry)}
    key = fab_names.material_key(material.name)
    if key in usable:
        return usable[key]
    if len(usable) == 1:
        return next(iter(usable.values()))
    return None


# Returns (resolution word, pixels, bits, lossless, file size, name) for ranking a file, higher is better.
def size_rank(path):
    pixels, bits, lossless, size = image_rank(path)
    return fab_names.resolution_of(path) or 0, pixels, bits, lossless, size, os.path.basename(path)


# Returns 0 for a file of the wanted LOD (or one with no LOD word when LOD0 is wanted), less the further its LOD
# is from it, so Normal_LOD0 is used on the LOD0 mesh and not Normal_LOD5.
def lod_rank(path, lod=0):
    found = fab_names.lod_of(path)
    return -abs((found if found is not None else 0) - lod)


# Takes the best file of a channel: by word rank, the wanted LOD, the first UDIM tile, then the size rank. Files
# of the same word rank, LOD, tile and resolution word are ambiguous: the best is used and a warning says so.
# Every file of the channel counts as used.
def best_file(ctx, channel, found, used, lod=0):
    used.update(found)

    # The part of the rank that makes two files ambiguous when it is equal.
    def head(path):
        return (fab_names.classify(path)[2], lod_rank(path, lod), names.udim_rank(path))

    ranked = sorted(found, key=lambda path: (head(path), size_rank(path)), reverse=True)
    best = ranked[0]
    if len(ranked) > 1:
        top = head(best) + (fab_names.resolution_of(best),)
        tied = [p for p in ranked[1:] if head(p) + (fab_names.resolution_of(p),) == top]
        if tied:
            ctx.warn("ambiguous_map", "Several images fit %s; used %s." % (channel, os.path.basename(best)))
    return best


# Writes a grey map from a gloss map (one minus its value) into the folder and returns its path. A deeper
# source stays 16 bit.
def write_roughness(path, folder, stem):
    pixels, bits = read_image(path)
    target = os.path.join(folder, "%s_roughness.png" % stem)
    if bits > 8:
        write_grey(target, 1.0 - pixels[:, :, 0].clip(0.0, 1.0), True)
    else:
        plane = to_bytes(pixels[:, :, 0])
        write_grey(target, (255 - plane) / 255.0)
    return target


# Writes Principled's Specular IOR Level from a specular map that holds the reflectance at straight view (F0),
# sRGB in an image and linear in an EXR, into the folder and returns (path, exact). exact is False for a
# coloured or metal specular map the level cannot give.
def write_specular(path, folder, stem, ior=DEFAULT_IOR):
    pixels, _ = read_image(path)
    rgb = pixels[:, :, :3].astype("float64")
    f0 = rgb.clip(0.0, None) if is_linear_file(path) else srgb_to_linear(rgb)
    levels, exact = map_math.specular_levels(f0, ior)
    target = os.path.join(folder, "%s_specular.png" % stem)
    write_grey(target, levels, True)
    return target, exact


# Says what a Megascans translucency map means for a material, by the words of its name and class: glass lets
# light through (transmission), everything else, plants above all, scatters it (subsurface).
def translucency_channel(hint):
    text = (hint or "").lower()
    return "transmission" if any(word in text for word in GLASS_WORDS) else "subsurface"


# Returns the set with its translucency maps moved to subsurface or transmission, unless the set already has
# a map for that channel. The set is not changed.
def resolve_translucency(entry, hint):
    found = entry["channels"].get("translucency")
    if not found:
        return entry
    channels = {k: list(v) for k, v in entry["channels"].items() if k != "translucency"}
    target = translucency_channel(hint)
    channels.setdefault(target, list(found))
    return dict(entry, channels=channels)


# Returns the numbers that go with the extra maps of a material (the keys of core MaterialSurface in files):
# emission at full strength, a height map with a default scale and the method its file name says, glass IOR
# with a transmission map, and a subsurface scale with a radius map. Empty when there are no extra maps.
def surface_for(maps, height_scale=None):
    surface = {}
    if maps.get("emission"):
        surface["emission_strength"] = 1.0
    if maps.get("height"):
        surface["height_scale"] = DEFAULT_HEIGHT_SCALE if height_scale is None else height_scale
        surface["height_midlevel"] = 0.5
        surface["displacement"] = "bump" if "bump" in fab_names.words(maps["height"]) else "both"
    if maps.get("transmission"):
        surface["ior"] = DEFAULT_GLASS_IOR
    if maps.get("subsurface_radius"):
        surface["subsurface_scale"] = 0.01
    return surface


SURFACE_KEYS = {
    "emission": ("emission_strength",), "height": ("height_scale", "height_midlevel", "displacement"),
    "transmission": ("ior",), "subsurface_radius": ("subsurface_scale",), "coat": ("coat_ior",)}
SURFACE_NUMBERS = ("emission_strength", "height_scale", "height_midlevel", "ior", "subsurface_scale", "coat_ior")


# Returns the surface numbers that belong to one extra channel: the defaults of surface_for for the map, with
# any number or displacement mode the user gave in values on top. A specular map takes the IOR the user gave,
# since its level is read for that IOR. None when the channel has none.
def surface_node(channel, path, values=None):
    numbers = surface_for({channel: path})
    for key in SURFACE_NUMBERS + ("displacement",):
        if values and key in values:
            numbers[key] = values[key]
    keys = SURFACE_KEYS.get(channel, ()) + (("ior",) if channel == "specular" else ())
    found = {key: numbers[key] for key in keys if key in numbers}
    return found or None


# Returns the node of a packed plan: the colour index, or for a height its index with the numbers of
# surface_node, so an ORDp map's height keeps its scale.
def packed_node(channel, index, path, values=None):
    numbers = surface_node(channel, path, values) if channel == "height" else None
    return dict(numbers, index=index) if numbers else index


# Writes a DirectX normal map with its green flipped, so it reads as OpenGL, and returns its path. A deeper source
# stays 16 bit.
def write_flipped_normal(path, folder, stem):
    pixels, bits = read_image(path)
    if bits > 8:
        rgb = pixels[:, :, :3].astype("float64").clip(0.0, 1.0)
        rgb[:, :, 1] = 1.0 - rgb[:, :, 1]
        rgb = to_words(rgb)
    else:
        rgb = to_bytes(pixels[:, :, :3])
        rgb[:, :, 1] = 255 - rgb[:, :, 1]
    target = os.path.join(folder, "%s_normal.png" % stem)
    write_png(target, rgb)
    return target


# Writes one channel of a packed map as a grey image and returns its path, 16 bit for a deeper source. With
# inverted the map is one minus the channel, as a roughness from a smoothness is.
def write_packed_channel(path, folder, stem, channel, index, inverted=False):
    pixels, bits = read_image(path)
    target = os.path.join(folder, "%s_%s.png" % (stem, channel))
    plane = pixels[:, :, index]
    write_grey(target, 1.0 - plane.clip(0.0, 1.0) if inverted else plane, bits > 8)
    return target


# Chooses the map file of each channel for one material from its set. Returns {channel: path}; maps made
# by a conversion are written into the folder, a specular map as Principled's level. hint is text about the
# material (its name, its class) that decides what a translucency map means; lod is the LOD of the model's mesh.
# A specular map the level cannot give is noted as not exact for the material.
def maps_from_set(ctx, entry, folder, stem, used, hint="", lod=0):
    chosen = {}
    entry = resolve_translucency(entry, hint)
    for channel in ALL_CHANNELS:
        if channel in entry["channels"]:
            chosen[channel] = best_file(ctx, channel, entry["channels"][channel], used, lod)
    if "roughness" not in chosen and entry["gloss"]:
        chosen["roughness"] = write_roughness(best_file(ctx, "roughness", entry["gloss"], used, lod), folder, stem)
    elif entry["gloss"]:
        used.update(entry["gloss"])
    if entry["packed"]:
        packed = best_file(ctx, "packed", entry["packed"], used, lod)
        for channel, index in names.packed_layout(packed):
            if not packed_channel_held(packed, index):
                ctx.warn("unused_image", "%s has no alpha, so its %s was not read." % (
                    os.path.basename(packed), "smoothness" if channel == "gloss" else channel))
            elif channel == "gloss" and "roughness" not in chosen:
                chosen["roughness"] = write_packed_channel(packed, folder, stem, "roughness", index, True)
            elif channel in PACKED_CHANNELS and channel not in chosen:
                chosen[channel] = write_packed_channel(packed, folder, stem, channel, index)
    if "specular" in chosen:
        ior = DEFAULT_GLASS_IOR if "transmission" in chosen else DEFAULT_IOR
        chosen["specular"], exact = write_specular(chosen["specular"], folder, stem, ior)
        if not exact:
            hints.note_not_exact(ctx, hint, "a coloured or metal specular map")
    used.update(entry["ignored"])
    return chosen


# Returns the channels a material's own node tree already feeds: the Principled inputs that are linked, the
# height behind the output's Displacement and an occlusion the importer noted.
def own_channels(ctx, material):
    shader = hints.principled(material)
    found = set()
    if shader is not None:
        for channel, name in dict(ADDED_SOCKETS, base_color="Base Color", normal="Normal").items():
            socket = shader.inputs.get(name)
            if socket is not None and socket.is_linked:
                found.add(channel)
        coat = shader.inputs.get("Coat Normal")
        if coat is not None and coat.is_linked:
            found.add("coat_normal")
    output = next((n for n in material.node_tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
    if output is not None and output.inputs["Displacement"].is_linked:
        found.add("height")
    if hints.notes(ctx).get(material.name, {}).get("occlusion"):
        found.add("occlusion")
    return found


# Adds maps of the zip to a material that keeps its own images, for the channels those images leave empty (an FBX
# with BaseColor and Normal gets the zip's roughness, metallic or ORM). Returns the channels added.
def add_missing_maps(ctx, material, maps, surface):
    shader = hints.principled(material)
    if shader is None:
        return []
    tree = material.node_tree
    have = own_channels(ctx, material)
    added = []
    y = -1200
    for channel in sorted(maps):
        path = maps[channel]
        if channel in have or channel == "base_color":
            continue
        if channel == "occlusion":
            hints.note_occlusion(ctx, material.name, path=path)
            added.append(channel)
            continue
        colour = "sRGB" if channel in shading.SRGB_CHANNELS else "Non-Color"
        try:
            node = shading.image_node(tree, shading.load_image(path, colour), channel, -900, y)
        except shading.MapError:
            continue
        y -= 280
        if channel in ADDED_SOCKETS:
            tree.links.new(node.outputs["Color"], shader.inputs[ADDED_SOCKETS[channel]])
        elif channel in ("normal", "coat_normal"):
            normal = tree.nodes.new("ShaderNodeNormalMap")
            normal.location = (-600, node.location.y)
            tree.links.new(node.outputs["Color"], normal.inputs["Color"])
            tree.links.new(normal.outputs["Normal"], shader.inputs["Normal" if channel == "normal" else "Coat Normal"])
        elif channel == "height":
            output = next((n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
            if output is None:
                continue
            displacement = tree.nodes.new("ShaderNodeDisplacement")
            displacement.location = (-600, node.location.y)
            displacement.inputs["Scale"].default_value = surface.get("height_scale", DEFAULT_HEIGHT_SCALE)
            displacement.inputs["Midlevel"].default_value = surface.get("height_midlevel", 0.5)
            tree.links.new(node.outputs["Color"], displacement.inputs["Height"])
            tree.links.new(displacement.outputs["Displacement"], output.inputs["Displacement"])
            method = shading.DISPLACEMENT_METHODS.get(surface.get("displacement", "bump"))
            if method and hasattr(material, "displacement_method"):
                material.displacement_method = method
        else:
            continue
        added.append(channel)
    return added


# Returns the file of a channel that best_file would take, without any warning or use mark, or None.
def quiet_best(found, lod=0):
    if not found:
        return None
    return max(found, key=lambda path: (fab_names.classify(path)[2], lod_rank(path, lod), names.udim_rank(path),
                                        size_rank(path)))


# Returns the convention of a normal map: the normal option when it is not auto, then the file's own name, then what
# the height map of the set shows (detect_normal_convention warns how it was read). height may be None.
def normal_convention(ctx, option, path, height):
    if option != "auto":
        return option
    return fab_names.classify(path)[1] or detect_normal_convention(ctx, path, height)


# Turns the normal maps of a material's maps (normal and coat_normal) into OpenGL when the normal option, or
# with auto the map's own name or the set's height map, says it is DirectX. Picked maps go through this too. A coat
# normal map has no height map of its own, so a name that says nothing means OpenGL there.
def convert_normal(ctx, maps, normal_option, folder, stem):
    for channel in ("normal", "coat_normal"):
        if channel not in maps:
            continue
        if channel == "normal":
            convention = normal_convention(ctx, normal_option, maps[channel], maps.get("height"))
        else:
            convention = normal_option
            if convention == "auto":
                convention = fab_names.classify(maps[channel])[1] or "opengl"
        if convention == "directx":
            flipped = write_flipped_normal(maps[channel], folder, stem + ("" if channel == "normal" else "_coat"))
            maps[channel] = flipped


# Returns the maps the user picked for a material, as {channel: path}. A picked file that is not there is
# reported and left out.
def picked_maps(ctx, source, material, root):
    maps = {}
    wanted = dict(source["maps"].get("*", {}))
    wanted.update(source["maps"].get(material.name, {}))
    for channel, entry in wanted.items():
        path = os.path.join(root, *entry.split("/"))
        if os.path.isfile(path):
            maps[channel] = path
        else:
            ctx.warn("missing_texture", "The texture file %s was not found." % os.path.basename(entry))
    return maps


# Builds the materials of the imported model from the unpacked textures. A material whose own images all
# load keeps them unless the user picked maps for it. The others get the set of textures that carries the
# material's name, or the only set. Warns missing_texture, ambiguous_map and unused_image. Returns a list of
# {"material", "source", "channels"} for the result's details.
def apply(ctx, source, root):
    files = [os.path.join(root, *entry.split("/")) for entry in source["textures"] if not fab_names.is_preview(entry)]
    files = [path for path in files if os.path.isfile(path)]
    sets = make_sets(files, ctx)
    folder = os.path.join(ctx.work_folder, "fab_maps")
    used = set()
    report = []
    materials = scene_materials()
    lod = fab_names.lod_of(source.get("model", "")) or 0
    height_scale = metadata_height(source, root)
    for index, material in enumerate(materials):
        picks = picked_maps(ctx, source, material, root)
        entry = set_for(material, sets)
        stem = fab_names.map_stem(index, material.name)
        if keeps_own_images(material) and not picks:
            os.makedirs(folder, exist_ok=True)
            maps = maps_from_set(ctx, entry, folder, stem, used, material.name, lod) if entry else {}
            convert_normal(ctx, maps, source["normal"], folder, stem)
            added = add_missing_maps(ctx, material, maps, surface_for(maps, height_scale))
            report.append({"material": material.name, "source": "model", "channels": sorted(added)})
            continue
        os.makedirs(folder, exist_ok=True)
        maps = maps_from_set(ctx, entry, folder, stem, used, material.name, lod) if entry else {}
        maps.update(picks)
        used.update(picks.values())
        if "base_color" not in maps:
            ctx.warn("missing_texture", "The material %s has no base color texture." % material.name)
            report.append({"material": material.name, "source": "none", "channels": []})
            continue
        convert_normal(ctx, maps, source["normal"], folder, stem)
        try:
            shading.apply_maps(material, maps, surface=surface_for(maps, height_scale) or None)
        except shading.MapError as error:
            ctx.warn("missing_texture", "The material %s could not use its textures: %s" % (material.name, error))
            report.append({"material": material.name, "source": "none", "channels": []})
            continue
        report.append({"material": material.name, "source": "textures", "channels": sorted(maps)})
    known = {material.name for material in materials}
    for name in sorted(key for key in source["maps"] if key != "*" and key not in known):
        ctx.warn("missing_texture", "The model has no material named %s, so its picked textures were not used." % name)
    skipped = ignored_files(sets)
    for path in sorted(p for p in files if p not in used and p not in skipped):
        ctx.warn("unused_image", "%s matched no material and was not used." % os.path.basename(path))
    return report


# Returns the height in metres a Megascans JSON beside the model gives (its meta height), or None.
def metadata_height(source, root):
    entry = source.get("metadata")
    if not isinstance(entry, str) or not entry:
        return None
    from ..materials.sources import fab as fab_source
    return fab_source.read_height(os.path.join(root, *entry.split("/")))


# Returns the files of the sets that only hold maps Plynth does not use.
def ignored_files(sets):
    found = set()
    for entry in sets.values():
        found.update(entry["ignored"])
    return found
