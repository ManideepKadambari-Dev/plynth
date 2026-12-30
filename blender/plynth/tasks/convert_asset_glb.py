import hashlib
import json
import os
import re
import shutil
import struct
import time

import bpy
import numpy as np
from mathutils import Matrix, Vector

from .. import registry, scene as scene_tools, shading
from ..building import assets as build_assets
from ..cleanup import material_maps, realize_instances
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
CONVERTER_VERSION = 2
STEPS = (("scene", "Opening the asset"), ("materials", "Making the materials"), ("mesh", "Writing the GLB"))
GLB_MAGIC = 0x46546C67
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942
KEEP_SUFFIXES = (".png", ".jpg", ".jpeg")
USD_SUFFIXES = (".usd", ".usda", ".usdc", ".usdz")
# The glTF material slot a picture is used in, as the role the manifest names it.
SLOT_ROLES = (("pbrMetallicRoughness", "baseColorTexture", "base_color"),
              ("pbrMetallicRoughness", "metallicRoughnessTexture", "metallic_roughness"),
              (None, "normalTexture", "normal"), (None, "occlusionTexture", "occlusion"),
              (None, "emissiveTexture", "emission"))
SRGB_ROLES = ("base_color", "emission")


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


# Gives every material of the parts its look: the maps the library lists for it, or maps baked from its nodes at the
# size of its source images, which a procedural material has none.
def make_materials(ctx, parts):
    params = ctx.params
    folder = params["asset_folder"]
    by_name = {entry["name"]: entry for entry in params.get("materials", [])}
    glows = {plain_name(glow["slot"]): glow for glow in params.get("glows", [])}
    pending = []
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
        elif mat.node_tree is not None:
            pending.append(mat)
        if glow and mat.node_tree is not None:
            build_assets.make_glow(mat, glow)
    if pending:
        bake_materials(ctx, pending)


# Bakes the materials that have no maps into maps, over the model's surface when they need it, at full source size.
# A material that cannot be baked keeps its nodes and is named in a material_not_baked warning.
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
    for mat, glass, maps in made:
        extra = inner.state.get("map_extras", {}).get(mat.name, {})
        try:
            material_maps.rebuild_material(ctx.params["output_folder"], mat, maps, None, extra.get("surface"))
            if glass is not None:
                material_maps.keep_glass(mat, glass)
        except (shading.MapError, ValueError, OSError) as error:
            raise WorkerError("save_failed", "The maps of %s could not be used: %s" % (mat.name, error))


# Returns every image file the scene's materials read, as absolute paths.
def image_files():
    found = {}
    for image in bpy.data.images:
        if image.source == "FILE" and image.users > 0 and image.filepath:
            path = os.path.abspath(bpy.path.abspath(image.filepath))
            if os.path.isfile(path):
                found[path] = image
    return found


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
# binary chunk is rebuilt without the pictures. Returns the manifest's texture entries.
def move_pictures(document, blob, sources, asset_folder, output):
    views = document.get("bufferViews", [])
    images = document.get("images", [])
    roles = image_roles(document)
    by_hash = {}
    kept = [path for path in sources if path.lower().endswith(KEEP_SUFFIXES)]
    by_stem = pictures_by_stem(dict((path, sources[path]) for path in kept))
    for path in kept:
        by_hash.setdefault(short_hash(path=path), path)
    entries = []
    dropped = set()
    used_names = set()
    for index, image in enumerate(images):
        if "bufferView" not in image:
            continue
        view = views[image["bufferView"]]
        data = blob[view.get("byteOffset", 0):view.get("byteOffset", 0) + view["byteLength"]]
        origin = by_hash.get(short_hash(data))
        if origin is None:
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
            with open(target, "wb") as handle:
                handle.write(data)
        width, height, bits = picture_info(data, target)
        role = roles.get(index, "base_color")
        entries.append({"hash": short_hash(path=target), "file": relative, "role": role,
                        "colour_space": "srgb" if role in SRGB_ROLES else "linear", "bits": bits, "width": width,
                        "height": height})
        image["uri"] = relative
        image.pop("bufferView")
        image.pop("mimeType", None)
        dropped.add(view_key(view))
    return entries, rebuild_blob(document, blob, dropped)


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
    found = flatten(ctx, offset)
    parts = make_parts(found)

    progress(STEPS[1][0], 2, len(STEPS), STEPS[1][1])
    make_materials(ctx, parts)
    sources = image_files()

    progress(STEPS[2][0], 3, len(STEPS), STEPS[2][1])
    raw = os.path.join(output, "_raw.glb")
    glb_exporter.export(parts, raw, "RELATIVE")
    document, blob = read_glb(raw)
    os.remove(raw)
    textures, blob = move_pictures(document, blob, sources, os.path.abspath(params["asset_folder"]), output)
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
