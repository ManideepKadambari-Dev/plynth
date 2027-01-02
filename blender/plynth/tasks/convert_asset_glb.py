import hashlib
import json
import os
import re
import shutil
import struct
import time
import zlib

import bpy
import numpy as np
from mathutils import Matrix, Vector

from .. import materials, registry, scene as scene_tools, shading
from ..building import assets as build_assets
from ..cleanup import keep_collision, material_maps, realize_instances
from ..exporters import glb as glb_exporter
from ..exporting.hidden_faces import is_translucent
from ..imagehead import header_size
from ..importers import usd as usd_importer
from ..jobs import Context, WorkerError, progress
from ..materials import bakers
from ..materials.sources import blend
from ..registry import TASKS

GLB_NAME = "asset.glb"
MANIFEST_NAME = "asset-glb.json"
TEXTURES_FOLDER = "textures"
FORMAT = "plynth-asset-glb"
VERSION = 1
CONVERTER_VERSION = 4
STEPS = (("scene", "Opening the asset"), ("materials", "Making the materials"), ("mesh", "Writing the GLB"))
GLB_MAGIC = 0x46546C67
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942
FLOAT = 5126
ARRAY_BUFFER = 34962
KEEP_SUFFIXES = (".png", ".jpg", ".jpeg")
USD_SUFFIXES = (".usd", ".usda", ".usdc", ".usdz")
# The glTF material slot a picture is used in, as the role the manifest names it.
SLOT_ROLES = (("pbrMetallicRoughness", "baseColorTexture", "base_color"),
              ("pbrMetallicRoughness", "metallicRoughnessTexture", "metallic_roughness"),
              (None, "normalTexture", "normal"), (None, "occlusionTexture", "occlusion"),
              (None, "emissiveTexture", "emission"))
SRGB_ROLES = ("base_color", "emission", "specular_tint", "sheen_tint")
# The channels the library keeps a map of that a glTF material has no slot of its own for: opacity and the extra
# channels, without emission, which has one. Their pictures are named in the material's plynth_textures.
ADDED_ROLES = ("opacity",) + tuple(channel for channel in shading.EXTRA_CHANNELS if channel != "emission")
# The opacity an opacity map of one colour must reach to count as fully opaque.
OPAQUE_LEVEL = 0.999
# The level a cut-out is cut at when its model file names none, as glTF's own default.
CUT_LEVEL = 0.5


# Checks the params of the job. A missing or wrong field is a bad_job.
def check_params(params):
    for key in ("asset_id", "asset_folder", "source_file", "output_folder"):
        if not isinstance(params.get(key), str) or not params[key]:
            raise WorkerError("bad_job", "The job has no %s." % key)
    source = params["source_file"]
    if not source.lower().endswith(".blend") and not source.lower().endswith(USD_SUFFIXES):
        raise WorkerError("bad_job", "The source file must be a .blend or a USD file.")
    if source.lower().endswith(".blend") and (not isinstance(params.get("collection"), str)
                                              or not params["collection"]):
        raise WorkerError("bad_job", "The job has no collection.")
    if not isinstance(params.get("materials", []), list):
        raise WorkerError("bad_job", "The job's materials are not a list.")
    if not isinstance(params.get("glows", []), list):
        raise WorkerError("bad_job", "The job's glows are not a list.")


# Returns a name without the number Blender adds to a repeated name.
def plain_name(name):
    return re.sub(r"\.\d{3}$", "", name)


# Returns the first 16 hex digits of the SHA-256 of the given bytes or file.
def short_hash(data=None, path=None):
    digest = hashlib.sha256()
    if path is not None:
        with open(path, "rb") as handle:
            for block in iter(lambda: handle.read(1 << 20), b""):
                digest.update(block)
    else:
        digest.update(data)
    return digest.hexdigest()[:16]


# Takes everything out of the session, so only the asset is converted.
def clear_session():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for collection in list(bpy.data.collections):
        bpy.data.collections.remove(collection)
    for block in (bpy.data.meshes, bpy.data.materials, bpy.data.images, bpy.data.node_groups):
        for item in list(block):
            block.remove(item)
    build_assets.SOURCE_NAMES.clear()


# Brings the asset into the scene: a collection of a .blend, or every object of a USD file. Returns the offset of
# the asset's own origin.
def open_source(ctx, params):
    source = params["source_file"]
    if not os.path.isfile(source):
        raise WorkerError("import_failed", "The file %s does not exist." % source)
    if source.lower().endswith(USD_SUFFIXES):
        try:
            usd_importer.load(ctx, source)
        except Exception as error:
            raise WorkerError("import_failed", "%s cannot be opened: %s" % (os.path.basename(source), error))
        return Vector((0.0, 0.0, 0.0))
    loaded, why = build_assets.load_asset({"id": params["asset_id"], "blend_file": source,
                                           "collection": params["collection"]})
    if loaded is None:
        raise WorkerError("import_failed", "The asset %s could not be loaded: %s" % (params["asset_id"], why))
    bpy.context.scene.collection.children.link(loaded)
    return loaded.instance_offset.copy()


# Returns the collision shapes the asset's own model file brought, which the cleanup keeps in asset.blend in the
# collection <asset id>_collision: the corner points of each in the asset's own frame, in name order. Empty for an asset
# without them and for a source that is not a blend file. Nothing of them stays loaded.
def own_hulls(params, offset):
    source = params["source_file"]
    if source.lower().endswith(USD_SUFFIXES):
        return []
    name = keep_collision.collection_name(params["collection"])
    try:
        with bpy.data.libraries.load(source, link=False, relative=False) as (found, target):
            if name not in found.collections:
                return []
            target.collections = [name]
    except Exception:
        return []
    holder = target.collections[0]
    if holder is None:
        return []
    shapes = [obj for obj in sorted(holder.all_objects, key=lambda o: o.name) if obj.type == "MESH"]
    hulls = []
    # Only meshes named as the cleanup names them count, so a collection a user gave the same name is not taken.
    if all(obj.name.startswith(name + "_") for obj in shapes):
        # An object that is in no scene has no matrix worked out yet, so its own one is used.
        for obj in shapes:
            points = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
            obj.data.vertices.foreach_get("co", points)
            matrix = np.array(Matrix.Translation(-offset) @ obj.matrix_basis, dtype=np.float64)
            hulls.append(points.reshape(-1, 3) @ matrix[:3, :3].T + matrix[:3, 3])
    for obj in list(holder.all_objects):
        mesh = obj.data if obj.type == "MESH" else None
        bpy.data.objects.remove(obj, do_unlink=True)
        if mesh is not None and mesh.users == 0:
            bpy.data.meshes.remove(mesh)
    bpy.data.collections.remove(holder)
    return [hull for hull in hulls if len(hull) >= 4]


# Puts collision shapes into a glTF document as point lists, named in the plynth_hulls of its first mesh, where the GLB
# reader finds them. Every part lies in the asset's own frame, so the first mesh's frame is the frame of the shapes.
# Returns the binary chunk with their points added.
def add_hulls(document, blob, hulls):
    if not hulls or not document.get("meshes"):
        return blob
    out = bytearray(blob)
    numbers = []
    for hull in hulls:
        # glTF has Y up: its x, y, z are the asset's x, z, -y.
        points = np.stack([hull[:, 0], hull[:, 2], -hull[:, 1]], axis=1).astype("<f4")
        out.extend(b"\0" * (-len(out) % 4))
        data = points.tobytes()
        views = document.setdefault("bufferViews", [])
        views.append({"buffer": 0, "byteOffset": len(out), "byteLength": len(data), "target": ARRAY_BUFFER})
        accessors = document.setdefault("accessors", [])
        accessors.append({"bufferView": len(views) - 1, "componentType": FLOAT, "count": len(points), "type": "VEC3",
                          "min": [float(v) for v in points.min(axis=0)], "max": [float(v) for v in points.max(axis=0)]})
        numbers.append(len(accessors) - 1)
        out.extend(data)
    buffers = document.setdefault("buffers", [{}])
    buffers[0]["byteLength"] = len(out)
    document["meshes"][0].setdefault("extras", {})["plynth_hulls"] = numbers
    return bytes(out)


# Makes every instance real, then returns one (name, mesh, materials) per mesh object that renders, with the mesh
# in the asset's own frame (modifiers applied, the asset's origin at zero). The source objects are removed.
def flatten(ctx, offset):
    realize_instances.run(ctx)
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    shift = Matrix.Translation(-offset)
    found = []
    for source in sorted(scene_tools.mesh_objects(scene_tools.scene_objects()), key=lambda o: o.name):
        if source.hide_render:
            continue
        if source.modifiers:
            mesh = bpy.data.meshes.new_from_object(source.evaluated_get(depsgraph))
        else:
            mesh = source.data.copy()
        matrix = shift @ source.matrix_world
        mesh.transform(matrix)
        if matrix.determinant() < 0:
            mesh.flip_normals()
        if len(mesh.polygons) == 0:
            bpy.data.meshes.remove(mesh)
            continue
        found.append((plain_name(source.name), mesh))
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for collection in list(bpy.data.collections):
        bpy.data.collections.remove(collection)
    if not found:
        raise WorkerError("no_geometry", "The asset %s has no mesh to convert." % ctx.params["asset_id"])
    return found


# Puts one object for each part in the scene and returns them, named as the parts are.
def make_parts(found):
    target = bpy.context.scene.collection
    parts = []
    for name, mesh in found:
        obj = bpy.data.objects.new(name, mesh)
        target.objects.link(obj)
        parts.append(obj)
    return parts


# Returns the materials the parts use, sorted by name.
def used_materials(parts):
    return sorted({m for obj in parts for m in obj.data.materials if m is not None}, key=lambda m: m.name)


# Returns an absolute path for a map of the job: absolute ones as they are, others from the asset folder.
def map_path(folder, path):
    path = path.replace("\\", "/")
    return path if os.path.isabs(path) else os.path.join(folder, *path.split("/"))


# Returns what the library says of a material beyond what the glTF exporter writes: its maps by channel as absolute
# paths, whether it is glass, and what its model file said about its sides and alpha.
def material_look(maps, entry=None, glass=False):
    entry = entry or {}
    return {"maps": dict(maps), "glass": bool(glass or maps.get("transmission")),
            "two_sided": bool(entry.get("two_sided")), "alpha_mode": entry.get("alpha_mode"),
            "alpha_cutoff": entry.get("alpha_cutoff")}


# Gives every material of the parts its look: the maps the library lists for it, or maps baked from its nodes at the
# size of its source images, which a procedural material has none. Returns the look of each by material name.
def make_materials(ctx, parts):
    params = ctx.params
    folder = params["asset_folder"]
    by_name = {entry["name"]: entry for entry in params.get("materials", [])}
    glows = {plain_name(glow["slot"]): glow for glow in params.get("glows", [])}
    pending = []
    looks = {}
    for mat in used_materials(parts):
        name = build_assets.source_name(mat)
        listed = build_assets.listed_name(mat, by_name)
        glow = glows.get(plain_name(name))
        if listed is not None and any(by_name[listed]["maps"].values()):
            entry = by_name[listed]
            maps = {k: map_path(folder, v) for k, v in entry["maps"].items() if v}
            try:
                shading.apply_maps(mat, maps, None, entry.get("surface"))
            except shading.MapError as error:
                raise WorkerError("export_failed", "The material %s of %s could not be loaded: %s" % (
                    name, params["asset_id"], error))
            looks[mat.name] = material_look(maps, entry)
        elif mat.node_tree is not None:
            pending.append(mat)
        if glow and mat.node_tree is not None:
            build_assets.make_glow(mat, glow)
    if pending:
        looks.update(bake_materials(ctx, pending))
    return looks


# Bakes the materials that have no maps into maps, over the model's surface when they need it, at full source size.
# A material that cannot be baked keeps its nodes and is named in a material_not_baked warning. Returns the look of
# each baked material by name.
def bake_materials(ctx, pending):
    registry.discover(bakers)
    inner = Context(ctx.job)
    inner.warnings = ctx.warnings
    inner.params = {"output_folder": ctx.params["output_folder"], "surface_bake": True, "bake_size": 0,
                    "normal": "auto", "source": {"format": "blend"}, "missing_images": "neutral",
                    "search_folders": [ctx.params["asset_folder"]]}
    restore = material_maps.remember_scene()
    used = set()
    made = []
    try:
        for mat in pending:
            glass = blend.glass_of(mat.node_tree) if mat.use_nodes else None
            key = material_maps.unique_key(mat.name, used)
            try:
                made.append((mat, glass, material_maps.make_material_maps(inner, mat, key, glass)))
            except (WorkerError, ValueError, OSError) as error:
                ctx.warn("material_not_baked", "%s could not be baked to maps: %s" % (
                    mat.name, getattr(error, "message", error)))
    finally:
        restore()
    material_maps.first_uv_map(inner)
    looks = {}
    for mat, glass, maps in made:
        extra = inner.state.get("map_extras", {}).get(mat.name, {})
        try:
            material_maps.rebuild_material(ctx.params["output_folder"], mat, maps, None, extra.get("surface"))
            if glass is not None:
                material_maps.keep_glass(mat, glass)
        except (shading.MapError, ValueError, OSError) as error:
            raise WorkerError("save_failed", "The maps of %s could not be used: %s" % (mat.name, error))
        paths = {channel: material_maps.absolute(ctx.params["output_folder"], entry)
                 for channel, entry in maps.items() if entry["file"]}
        looks[mat.name] = material_look(paths, None, glass is not None)
    return looks


# Returns every image file the scene's materials read, as absolute paths.
def image_files():
    found = {}
    for image in bpy.data.images:
        if image.source == "FILE" and image.users > 0 and image.filepath:
            path = os.path.abspath(bpy.path.abspath(image.filepath))
            if os.path.isfile(path):
                found[path] = image
    return found


# Lets go of the pixels Blender holds for its pictures. Five 8K maps take 5 GB, and the files are read again when needed.
def free_pixels():
    for image in bpy.data.images:
        if image.source == "FILE" and image.packed_file is None and not image.is_dirty:
            image.buffers_free()


# Reads a GLB into its JSON document and its binary chunk.
def read_glb(path):
    with open(path, "rb") as handle:
        data = handle.read()
    magic, _version, length = struct.unpack_from("<III", data, 0)
    if magic != GLB_MAGIC or length > len(data):
        raise WorkerError("export_failed", "The glTF exporter wrote a file that is not a GLB.")
    document, blob, offset = None, b"", 12
    while offset + 8 <= length:
        size, kind = struct.unpack_from("<II", data, offset)
        chunk = data[offset + 8:offset + 8 + size]
        if kind == JSON_CHUNK:
            document = json.loads(chunk.decode("utf-8"))
        elif kind == BIN_CHUNK:
            blob = chunk
        offset += 8 + size
    if document is None:
        raise WorkerError("export_failed", "The GLB has no JSON chunk.")
    return document, blob


# Writes a GLB from a document and a binary chunk.
def write_glb(path, document, blob):
    text = json.dumps(document, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    blob += b"\0" * (-len(blob) % 4)
    total = 12 + 8 + len(text) + (8 + len(blob) if blob else 0)
    with open(path, "wb") as handle:
        handle.write(struct.pack("<III", GLB_MAGIC, 2, total))
        handle.write(struct.pack("<II", len(text), JSON_CHUNK) + text)
        if blob:
            handle.write(struct.pack("<II", len(blob), BIN_CHUNK) + blob)


# Returns the role each image of a glTF document is used as, by image index.
def image_roles(document):
    textures = document.get("textures", [])
    roles = {}
    for material in document.get("materials", []):
        for holder, key, role in SLOT_ROLES:
            slot = (material.get(holder, {}) if holder else material).get(key)
            if slot is not None and 0 <= slot.get("index", -1) < len(textures):
                source = textures[slot["index"]].get("source")
                if source is not None:
                    roles.setdefault(source, role)
    return roles


# Returns (width, height, bits) of PNG or JPEG bytes.
def picture_info(data, path):
    if data[:8] == b"\x89PNG\r\n\x1a\n" and data[12:16] == b"IHDR":
        return int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big"), 16 if data[24] == 16 else 8
    size = header_size(path)
    if size is None:
        raise WorkerError("export_failed", "A picture of the asset could not be read back.")
    return size[0], size[1], 8


# Returns True when PNG bytes have an alpha channel. A JPEG never has one.
def has_alpha(data):
    return data[:8] == b"\x89PNG\r\n\x1a\n" and len(data) > 25 and data[25] in (4, 6)


# Returns the source picture when the exporter's copy of it has fewer pixels or bits than the file, so the file is
# kept as it is, else None. A copy with an alpha channel the file lacks is the exporter's mix of colour and opacity,
# not a smaller copy, so it is kept.
def lost_quality(origin, data):
    if origin is None:
        return None
    try:
        source = open(origin, "rb").read()
        kept = picture_info(source, origin)
        written = picture_info(data, origin)
    except (OSError, WorkerError):
        return None
    if has_alpha(data) and not has_alpha(source):
        return None
    return origin if written[0] < kept[0] or written[1] < kept[1] or written[2] < kept[2] else None


# Returns the source pictures by the name the exporter gives each copy: the image's own name without its ending, else
# the file name without its ending. A name more than one picture has is left out: the library keeps each material's
# maps in its own folder under the same file names, so such a name says nothing about which one the exporter copied.
def pictures_by_stem(sources):
    found = {}
    for path, image in sources.items():
        names = set([os.path.splitext(os.path.basename(path))[0].lower()])
        own = getattr(image, "name", None)
        if isinstance(own, str) and own:
            names.add(os.path.splitext(own)[0].lower())
        for name in names:
            found.setdefault(name, set()).add(path)
    return dict((name, next(iter(same))) for name, same in found.items() if len(same) == 1)


# Takes the pictures out of the GLB into files and points the document at them. A picture that is a file already
# keeps its bytes exactly, in the place it has under the asset folder; any other picture is written from the GLB. The
# binary chunk is rebuilt without the pictures. mixes names, by image number, the base colour map and the opacity map
# the exporter mixed into that picture (picture_mixes): the picture is made again from the two files, or is the base
# colour file itself when the opacity map shows nothing. warn(code, message) takes what could not be made exact. Returns
# the manifest's texture entries, the rebuilt binary chunk and the entries by image number.
def move_pictures(document, blob, sources, asset_folder, output, mixes=None, warn=None):
    views = document.get("bufferViews", [])
    images = document.get("images", [])
    roles = image_roles(document)
    by_hash = {}
    kept = [path for path in sources if path.lower().endswith(KEEP_SUFFIXES)]
    by_stem = pictures_by_stem(dict((path, sources[path]) for path in kept))
    for path in kept:
        by_hash.setdefault(short_hash(path=path), path)
    entries = []
    by_image = {}
    dropped = set()
    used_names = set()
    for index, image in enumerate(images):
        if "bufferView" not in image:
            continue
        view = views[image["bufferView"]]
        data = blob[view.get("byteOffset", 0):view.get("byteOffset", 0) + view["byteLength"]]
        origin = by_hash.get(short_hash(data))
        mix = (mixes or {}).get(index) if origin is None else None
        if mix is not None and mix[1] is None:
            origin = mix[0]
        elif origin is None and mix is None:
            origin = lost_quality(by_stem.get(os.path.splitext(image.get("name", ""))[0].lower()), data)
        extension = ".jpg" if image.get("mimeType") == "image/jpeg" else ".png"
        if origin is not None:
            if short_hash(path=origin) != short_hash(data):
                data = open(origin, "rb").read()
            relative = destination(origin, asset_folder, output, used_names)
            target = os.path.join(output, *relative.split("/"))
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if os.path.abspath(origin) != os.path.abspath(target):
                shutil.copyfile(origin, target)
        else:
            stem = re.sub(r"[^A-Za-z0-9_.-]+", "_", os.path.splitext(image.get("name") or "image_%d" % index)[0])
            relative = unique("%s/%s%s" % (TEXTURES_FOLDER, stem or "image", extension), used_names)
            target = os.path.join(output, *relative.split("/"))
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if mix is not None and remix(mix, target, image.get("name") or "a picture", warn):
                with open(target, "rb") as handle:
                    data = handle.read(32)
            else:
                with open(target, "wb") as handle:
                    handle.write(data)
        width, height, bits = picture_info(data, target)
        role = roles.get(index, "base_color")
        by_image[index] = {"hash": short_hash(path=target), "file": relative, "role": role,
                           "colour_space": "srgb" if role in SRGB_ROLES else "linear", "bits": bits, "width": width,
                           "height": height}
        entries.append(by_image[index])
        image["uri"] = relative
        image.pop("bufferView")
        image.pop("mimeType", None)
        dropped.add(view_key(view))
    return entries, rebuild_blob(document, blob, dropped), by_image


# Writes the mix of a base colour map and an opacity map at the path in place of the exporter's. Returns False, after a
# material_not_exact warning, when it cannot be made, and the exporter's picture is then kept.
def remix(mix, path, name, warn):
    try:
        mix_pictures(mix[0], mix[1], path)
        return True
    except (OSError, ValueError, RuntimeError, MemoryError) as error:
        if warn is not None:
            warn("material_not_exact", "The colours of %s may be darker than its base colour map: %s" % (name, error))
        return False


# Returns the pictures the exporter mixed from a base colour map and an opacity map, by image number, as the two
# files (issue 342). The exporter writes the colours of such a picture as linear values into a file every reader
# takes as sRGB, so leaves, glass and every other material with an opacity map came out far too dark. The opacity file
# is None when the map is one colour at full opacity, which leaves nothing to mix in.
def picture_mixes(document, looks):
    textures = document.get("textures", [])
    found = {}
    for material in document.get("materials", []):
        look = looks.get(material.get("name"))
        slot = material.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        if look is None or slot is None or not 0 <= slot.get("index", -1) < len(textures):
            continue
        base, opacity = look["maps"].get("base_color"), look["maps"].get("opacity")
        source = textures[slot["index"]].get("source")
        if source is None or not base or not opacity or not os.path.isfile(base) or not os.path.isfile(opacity):
            continue
        shown = alpha_of(look, flat_value(opacity))[0] != "OPAQUE"
        found.setdefault(source, (base, opacity if shown else None))
    return found


# Turns the floats of a picture, as materials.read_image gives them, into the whole numbers its file stores: 16 bit
# when deep, 8 bit otherwise. The floats are changed in place, so a large picture is not held twice.
def whole_numbers(values, deep):
    np.clip(values, 0.0, 1.0, out=values)
    np.multiply(values, 65535.0 if deep else 255.0, out=values)
    np.rint(values, out=values)
    return values.astype(np.uint16 if deep else np.uint8)


# Returns a picture at a larger size, each pixel repeated, or the picture itself when it has that size already.
def spread(pixels, width, height):
    if pixels.shape[0] == height and pixels.shape[1] == width:
        return pixels
    rows = (np.arange(height) * pixels.shape[0]) // height
    columns = (np.arange(width) * pixels.shape[1]) // width
    return pixels[rows][:, columns]


# Writes a PNG at the path that has the colours of a base colour map exactly as its file stores them and the red of an
# opacity map as its alpha. It is as large as the larger of the two and 16 bit when either file is, so nothing of
# either is lost; the smaller one has its pixels repeated. Raises ValueError for a file that cannot be read.
def mix_pictures(base, opacity, path):
    colour, colour_bits = materials.read_image(base)
    alpha, alpha_bits = materials.read_image(opacity)
    deep = max(colour_bits, alpha_bits) > 8
    alpha = whole_numbers(alpha[:, :, 0], deep)
    colour = whole_numbers(colour, deep)
    height, width = max(colour.shape[0], alpha.shape[0]), max(colour.shape[1], alpha.shape[1])
    mixed = np.array(spread(colour, width, height))
    mixed[:, :, 3] = spread(alpha, width, height)
    materials.write_png(path, mixed)


# Returns the red of a small PNG of one flat colour as a number from 0 to 1, or None for any other picture: a larger
# one, one with more than one colour, a JPEG or a file that cannot be read. The library writes the map of a plain
# value as such a PNG.
def flat_value(path):
    try:
        with open(path, "rb") as handle:
            data = handle.read(1 << 16)
    except OSError:
        return None
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR" or len(data) < 33:
        return None
    width, height = int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big")
    depth, kind, interlace = data[24], data[25], data[28]
    channels = {0: 1, 2: 3, 4: 2, 6: 4}.get(kind)
    if channels is None or depth not in (8, 16) or interlace or not 0 < width <= 8 or not 0 < height <= 8:
        return None
    packed, offset = b"", 8
    while offset + 8 <= len(data):
        size = int.from_bytes(data[offset:offset + 4], "big")
        if data[offset + 4:offset + 8] == b"IDAT":
            packed += data[offset + 8:offset + 8 + size]
        offset += 12 + size
    try:
        raw = zlib.decompress(packed)
    except zlib.error:
        return None
    step = channels * depth // 8
    stride = width * step
    if len(raw) < height * (stride + 1):
        return None
    before = bytearray(stride)
    first = None
    for row in range(height):
        start = row * (stride + 1)
        line = bytearray(raw[start + 1:start + 1 + stride])
        unfilter(raw[start], line, before, step)
        for x in range(width):
            pixel = bytes(line[x * step:(x + 1) * step])
            if first is None:
                first = pixel
            elif pixel != first:
                return None
        before = line
    red = int.from_bytes(first[:depth // 8], "big")
    return red / float((1 << depth) - 1)


# Undoes the filter of one PNG row in place. before is the row above, step the bytes of one pixel.
def unfilter(kind, line, before, step):
    for i in range(len(line)):
        left = line[i - step] if i >= step else 0
        up = before[i]
        corner = before[i - step] if i >= step else 0
        if kind == 1:
            add = left
        elif kind == 2:
            add = up
        elif kind == 3:
            add = (left + up) // 2
        elif kind == 4:
            guess = left + up - corner
            near = (abs(guess - left), abs(guess - up), abs(guess - corner))
            add = (left, up, corner)[near.index(min(near))]
        else:
            add = 0
        line[i] = (line[i] + add) & 0xFF


# Returns how a material with an opacity map is shown, as glTF names it, and the level a cut-out is cut at (None for
# the others). flat is the value of an opacity map of one colour, None for a map with detail. Glass and a material
# its model file calls blended are faded ("BLEND"). Any other opacity map is a cut-out ("MASK"), cut at the level the
# model file names or at CUT_LEVEL: a thin card seen from both sides, such as leaves, lace or a fence. One colour all
# over has nothing to cut: fully opaque is plain opaque ("OPAQUE") and an even part opacity can only be faded.
def alpha_of(look, flat):
    if flat is not None and not look["glass"]:
        return ("OPAQUE", None) if flat >= OPAQUE_LEVEL else ("BLEND", None)
    if look["glass"] or look.get("alpha_mode") == "blend":
        return "BLEND", None
    cutoff = look.get("alpha_cutoff") if look.get("alpha_mode") == "mask" else None
    return "MASK", CUT_LEVEL if cutoff is None else float(cutoff)


# Returns the texture entries of the glTF slots of one material, each with the role it has in that material. A
# picture that is both the metallic roughness and the occlusion picture is the packed one ("orm").
def slot_textures(document, material, by_image):
    textures = document.get("textures", [])
    found = {}
    for holder, key, role in SLOT_ROLES:
        slot = (material.get(holder, {}) if holder else material).get(key)
        if slot is None or not 0 <= slot.get("index", -1) < len(textures):
            continue
        source = textures[slot["index"]].get("source")
        if source in by_image:
            found[role] = source
    if "occlusion" in found and found.get("metallic_roughness") == found["occlusion"]:
        del found["metallic_roughness"]
        found["orm"] = found.pop("occlusion")
    entries = []
    for role, source in found.items():
        entry = dict(by_image[source])
        entry["role"] = role
        entry["colour_space"] = "srgb" if role in SRGB_ROLES else "linear"
        entries.append(entry)
    return entries


# Returns the entry of a library map that joins a material under a role, and puts the file under the output's
# textures when it is not there yet, with its bytes as they are.
def added_texture(path, role, asset_folder, output, used):
    relative = destination(path, asset_folder, output, used)
    target = os.path.join(output, *relative.split("/"))
    if os.path.abspath(path) != os.path.abspath(target) and not os.path.isfile(target):
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copyfile(path, target)
    with open(target, "rb") as handle:
        head = handle.read(32)
    width, height, bits = picture_info(head, target)
    return {"hash": short_hash(path=target), "file": relative, "role": role,
            "colour_space": "srgb" if role in SRGB_ROLES else "linear", "bits": bits, "width": width, "height": height}


# Writes into each material of the document what the library knows and the glTF exporter leaves out or gets wrong
# (issue 342). The exporter folds the opacity into the base colour picture, calls every such material blended and
# cannot carry the maps of the extra channels as the library keeps them, so an engine got leaves that were faded
# instead of cut out, glass without its opacity and no specular, transmission, sheen or coat at all. Each material
# the library has a look for gets its alpha mode by alpha_of (glass without an opacity map is faded too, by its
# transmission), both sides for glass, a cut-out and a material whose model file says so, and plynth_textures: the pictures of its glTF slots, then the opacity map and the extra maps as
# the library keeps them, by role. Plynth reads plynth_textures in place of the slots. Returns the entries added.
def stamp_materials(document, looks, by_image, asset_folder, output):
    used = set(image["uri"].lower() for image in document.get("images", []) if "uri" in image)
    added = {}
    for material in document.get("materials", []):
        look = looks.get(material.get("name"))
        if look is None:
            continue
        entries = slot_textures(document, material, by_image)
        opacity = look["maps"].get("opacity")
        if opacity:
            mode, cutoff = alpha_of(look, flat_value(opacity))
            material.pop("alphaMode", None)
            material.pop("alphaCutoff", None)
            if mode != "OPAQUE":
                material["alphaMode"] = mode
            else:
                opacity = None
            if mode == "MASK":
                material["alphaCutoff"] = cutoff
            if mode == "MASK" or (look["glass"] and mode == "BLEND"):
                material["doubleSided"] = True
        elif look["glass"]:
            material["alphaMode"] = "BLEND"
            material.pop("alphaCutoff", None)
            material["doubleSided"] = True
        if look["two_sided"]:
            material["doubleSided"] = True
        for role in ADDED_ROLES:
            path = opacity if role == "opacity" else look["maps"].get(role)
            if not path or not os.path.isfile(path):
                continue
            entry = added_texture(path, role, asset_folder, output, used)
            entries.append(entry)
            added.setdefault((entry["file"], role), entry)
        material.setdefault("extras", {})["plynth_textures"] = entries
    return list(added.values())


# Returns a key that names a buffer view by where its bytes are.
def view_key(view):
    return (view.get("byteOffset", 0), view["byteLength"])


# Returns a name not used yet, adding _2, _3 and so on before the ending.
def unique(relative, used):
    stem, ending = os.path.splitext(relative)
    name, number = relative, 2
    while name.lower() in used:
        name = "%s_%d%s" % (stem, number, ending)
        number += 1
    used.add(name.lower())
    return name


# Returns the path a picture file has in the asset: where it is when it is under the asset folder's textures, else
# directly in textures/.
def destination(path, asset_folder, output, used):
    for base in (asset_folder, output):
        relative = os.path.relpath(os.path.abspath(path), os.path.abspath(base)).replace("\\", "/")
        if not relative.startswith("..") and relative.split("/")[0] == TEXTURES_FOLDER:
            used.add(relative.lower())
            return relative
    return unique("%s/%s" % (TEXTURES_FOLDER, os.path.basename(path)), used)


# Rebuilds the binary chunk without the dropped buffer views and renumbers what points at them.
def rebuild_blob(document, blob, dropped):
    views = document.get("bufferViews", [])
    kept, remap, out = [], {}, bytearray()
    for index, view in enumerate(views):
        if view_key(view) in dropped and not used_by_accessor(document, index):
            continue
        offset = view.get("byteOffset", 0)
        out.extend(b"\0" * (-len(out) % 4))
        copy = dict(view)
        copy["byteOffset"] = len(out)
        out.extend(blob[offset:offset + view["byteLength"]])
        remap[index] = len(kept)
        kept.append(copy)
    for accessor in document.get("accessors", []):
        if "bufferView" in accessor:
            accessor["bufferView"] = remap[accessor["bufferView"]]
        sparse = accessor.get("sparse")
        if sparse:
            sparse["indices"]["bufferView"] = remap[sparse["indices"]["bufferView"]]
            sparse["values"]["bufferView"] = remap[sparse["values"]["bufferView"]]
    document["bufferViews"] = kept
    if not kept:
        document.pop("bufferViews")
        document.pop("buffers", None)
    elif document.get("buffers"):
        document["buffers"][0]["byteLength"] = len(out)
    return bytes(out)


# Says whether an accessor reads a buffer view.
def used_by_accessor(document, index):
    for accessor in document.get("accessors", []):
        if accessor.get("bufferView") == index:
            return True
        sparse = accessor.get("sparse")
        if sparse and index in (sparse["indices"]["bufferView"], sparse["values"]["bufferView"]):
            return True
    return False


# Returns the manifest entry of one part: counts, its slots, whether it is translucent and a hash of its data.
def part_entry(obj):
    mesh = obj.data
    mesh.calc_loop_triangles()
    count = len(mesh.vertices)
    positions = np.empty(count * 3, dtype=np.float32)
    mesh.vertices.foreach_get("co", positions)
    triangles = np.empty(len(mesh.loop_triangles) * 3, dtype=np.uint32)
    mesh.loop_triangles.foreach_get("vertices", triangles)
    digest = hashlib.sha1()
    digest.update(struct.pack("<II", count, len(triangles)))
    digest.update(positions.tobytes())
    digest.update(triangles.tobytes())
    slots = [plain_name(m.name) for m in mesh.materials if m is not None]
    return {"name": obj.name, "triangles": len(mesh.loop_triangles), "vertices": count,
            "translucent": any(is_translucent(m, ()) for m in mesh.materials if m is not None),
            "slots": list(dict.fromkeys(slots)), "hash": digest.hexdigest()}, positions.reshape(-1, 3)


# Returns the key of the asset's content: its GLB and every file under textures/.
def content_key(output):
    digest = hashlib.sha256()
    files = [GLB_NAME]
    for base, _folders, names in os.walk(os.path.join(output, TEXTURES_FOLDER)):
        files.extend(os.path.relpath(os.path.join(base, n), output).replace("\\", "/") for n in names)
    for name in sorted(files):
        digest.update(name.encode("utf-8") + b"\0")
        with open(os.path.join(output, *name.split("/")), "rb") as handle:
            for block in iter(lambda: handle.read(1 << 20), b""):
                digest.update(block)
    return digest.hexdigest()[:16]


# Converts one library asset to asset.glb, textures/ and asset-glb.json in the output folder. Never writes or deletes
# anything in the asset folder.
def run(ctx):
    check_params(ctx.params)
    params = ctx.params
    output = params["output_folder"]
    started = time.monotonic()
    os.makedirs(output, exist_ok=True)
    progress(STEPS[0][0], 1, len(STEPS), STEPS[0][1])
    clear_session()
    offset = open_source(ctx, params)
    hulls = own_hulls(params, offset)
    found = flatten(ctx, offset)
    parts = make_parts(found)

    progress(STEPS[1][0], 2, len(STEPS), STEPS[1][1])
    looks = make_materials(ctx, parts)
    sources = image_files()

    progress(STEPS[2][0], 3, len(STEPS), STEPS[2][1])
    raw = os.path.join(output, "_raw.glb")
    glb_exporter.export(parts, raw, "RELATIVE")
    free_pixels()
    document, blob = read_glb(raw)
    os.remove(raw)
    asset_folder = os.path.abspath(params["asset_folder"])
    textures, blob, by_image = move_pictures(document, blob, sources, asset_folder, output,
                                             picture_mixes(document, looks), ctx.warn)
    listed = set((entry["file"], entry["role"]) for entry in textures)
    textures += [entry for entry in stamp_materials(document, looks, by_image, asset_folder, output)
                 if (entry["file"], entry["role"]) not in listed]
    blob = add_hulls(document, blob, hulls)
    write_glb(os.path.join(output, GLB_NAME), document, blob)

    meshes, low, high = [], np.full(3, np.inf), np.full(3, -np.inf)
    for obj in parts:
        entry, points = part_entry(obj)
        meshes.append(entry)
        low, high = np.minimum(low, points.min(axis=0)), np.maximum(high, points.max(axis=0))
    textures.sort(key=lambda t: t["file"])
    source = params["source_file"]
    relative = os.path.relpath(source, params["asset_folder"]).replace("\\", "/")
    manifest = {"format": FORMAT, "version": VERSION, "converter_version": CONVERTER_VERSION,
                "converter": "usd" if source.lower().endswith(USD_SUFFIXES) else "blend",
                "source_file": os.path.basename(source) if relative.startswith("..") else relative,
                "source_hash": short_hash(path=source), "key": content_key(output), "meshes": meshes,
                "textures": textures, "bounds": {"min": [float(v) for v in low], "max": [float(v) for v in high]}}
    with open(os.path.join(output, MANIFEST_NAME), "w", encoding="utf-8") as handle:
        json.dump(manifest, handle, indent=2)
    ctx.output = {"glb_file": GLB_NAME, "manifest_file": MANIFEST_NAME, "manifest": manifest}
    print("Converted %s in %.2f s" % (params["asset_id"], time.monotonic() - started))


TASKS.register("convert_asset_glb", run)
