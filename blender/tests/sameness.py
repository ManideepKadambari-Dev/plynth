"""Prints of scenes, files and JSON for the before and after comparisons of speed work: equal prints mean equal
output. The JSON compare and the PNG decoder need no Blender; scene_prints and the model and picture parts of
file_prints import bpy when they are called."""
import hashlib
import json
import os
import struct
import zlib

DEFAULT_DROP = ("elapsed_ms", "job_id", "started_at", "ms")
MODEL_EXTENSIONS = (".fbx", ".glb", ".gltf")
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}


# Returns the differences between two JSON values as "path: what" lines, empty when they are the same. Keys named
# in drop are left out at every depth. a and b may be parsed values or paths of JSON files.
def json_same(a, b, drop=DEFAULT_DROP):
    differences = []
    _compare(_load_json(a), _load_json(b), "$", set(drop), differences)
    return differences


# Reads a JSON file when value is a path, otherwise gives value back.
def _load_json(value):
    if isinstance(value, (str, os.PathLike)) and os.path.isfile(value):
        with open(value, "r", encoding="utf-8") as handle:
            return json.load(handle)
    return value


# Adds the differences between a and b below path to out.
def _compare(a, b, path, drop, out):
    if isinstance(a, dict) and isinstance(b, dict):
        keys = [k for k in a if k not in drop] + [k for k in b if k not in drop and k not in a]
        for key in keys:
            if key not in a:
                out.append("%s.%s: only in the second" % (path, key))
            elif key not in b:
                out.append("%s.%s: only in the first" % (path, key))
            else:
                _compare(a[key], b[key], "%s.%s" % (path, key), drop, out)
        return
    if isinstance(a, list) and isinstance(b, list):
        if len(a) != len(b):
            out.append("%s: %d entries against %d" % (path, len(a), len(b)))
        for index, (left, right) in enumerate(zip(a, b)):
            _compare(left, right, "%s[%d]" % (path, index), drop, out)
        return
    if type(a) is not type(b) or a != b:
        out.append("%s: %r against %r" % (path, a, b))


# Decodes a PNG file without Blender. Returns (width, height, channels, bit depth, pixel bytes), the pixel bytes
# being every row with its filter undone, followed by the palette and transparency chunks when there are any.
# Raises ValueError for a file that is not a PNG this reader handles (interlaced pictures are not).
def png_pixels(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if not data.startswith(PNG_SIGNATURE):
        raise ValueError("not a PNG file: %s" % path)
    position = len(PNG_SIGNATURE)
    header = None
    compressed = []
    extra = b""
    while position + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[position:position + 8])
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed.append(body)
        elif kind in (b"PLTE", b"tRNS"):
            extra += kind + body
        elif kind == b"IEND":
            break
    if header is None:
        raise ValueError("no header in %s" % path)
    width, height, depth, colour, _, _, interlace = header
    if interlace:
        raise ValueError("interlaced PNG files are not read: %s" % path)
    channels = PNG_CHANNELS.get(colour)
    if channels is None:
        raise ValueError("unknown colour type %d in %s" % (colour, path))
    raw = zlib.decompress(b"".join(compressed))
    return width, height, channels, depth, _unfilter(raw, width, height, channels, depth) + extra


# Undoes the PNG filter of every row and returns the rows joined.
def _unfilter(raw, width, height, channels, depth):
    step = max(1, channels * depth // 8)
    stride = (width * channels * depth + 7) // 8
    rows = []
    previous = bytearray(stride)
    position = 0
    for _ in range(height):
        kind = raw[position]
        row = bytearray(raw[position + 1:position + 1 + stride])
        position += 1 + stride
        for i in range(stride):
            left = row[i - step] if i >= step else 0
            up = previous[i]
            corner = previous[i - step] if i >= step else 0
            if kind == 1:
                row[i] = (row[i] + left) & 0xFF
            elif kind == 2:
                row[i] = (row[i] + up) & 0xFF
            elif kind == 3:
                row[i] = (row[i] + ((left + up) >> 1)) & 0xFF
            elif kind == 4:
                row[i] = (row[i] + _paeth(left, up, corner)) & 0xFF
            elif kind != 0:
                raise ValueError("unknown PNG filter %d" % kind)
        rows.append(bytes(row))
        previous = row
    return b"".join(rows)


# The Paeth predictor of the PNG format.
def _paeth(left, up, corner):
    guess = left + up - corner
    to_left, to_up, to_corner = abs(guess - left), abs(guess - up), abs(guess - corner)
    if to_left <= to_up and to_left <= to_corner:
        return left
    if to_up <= to_corner:
        return up
    return corner


# Returns the sha1 of bytes as hex.
def _sha1(data):
    return hashlib.sha1(data).hexdigest()


# Returns the prints of a file, or of every file below a folder by its path relative to that folder. A PNG gives
# {"pixels", "bytes"}; another picture {"pixels", "bytes"} decoded through Blender; an FBX, GLB or glTF file the
# scene_prints of the file read back into an empty scene (this clears the open Blender file); anything else
# {"bytes"}.
def file_prints(path):
    if os.path.isdir(path):
        prints = {}
        for folder, _, files in os.walk(path):
            for name in sorted(files):
                full = os.path.join(folder, name)
                prints[os.path.relpath(full, path).replace("\\", "/")] = file_prints(full)
        return dict(sorted(prints.items()))
    with open(path, "rb") as handle:
        whole = _sha1(handle.read())
    extension = os.path.splitext(path)[1].lower()
    if extension == ".png":
        width, height, channels, depth, pixels = png_pixels(path)
        shape = struct.pack(">IIII", width, height, channels, depth)
        return {"pixels": _sha1(shape + pixels), "bytes": whole}
    if extension in (".jpg", ".jpeg", ".tga", ".tif", ".tiff", ".exr", ".hdr", ".bmp", ".webp"):
        return {"pixels": _blender_pixels(path), "bytes": whole}
    if extension in MODEL_EXTENSIONS:
        return {"objects": _model_prints(path), "bytes": whole}
    return {"bytes": whole}


# Returns the sha1 of a picture's pixels as Blender decodes them, as float32 values.
def _blender_pixels(path):
    import bpy

    image = bpy.data.images.load(path, check_existing=False)
    try:
        size = tuple(image.size)
        values = list(image.pixels)
        return _sha1(struct.pack(">II", *size) + struct.pack("<%df" % len(values), *values))
    finally:
        bpy.data.images.remove(image)


# Reads a model file into an empty scene and returns its scene_prints.
def _model_prints(path):
    import bpy

    bpy.ops.wm.read_homefile(use_empty=True)
    extension = os.path.splitext(path)[1].lower()
    if extension == ".fbx":
        bpy.ops.import_scene.fbx(filepath=path)
    else:
        bpy.ops.import_scene.gltf(filepath=path)
    return scene_prints(bpy.context.scene)


# Returns one sha1 per mesh object of a scene, by object name, over its name, plynth_kind, world vertices as
# float32 bits, faces, every UV and colour layer, its slots and the values of each slot's material.
def scene_prints(scene):
    import bpy

    depsgraph = bpy.context.evaluated_depsgraph_get()
    prints = {}
    for obj in sorted(scene.objects, key=lambda o: o.name):
        if obj.type != "MESH":
            continue
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        try:
            digest = hashlib.sha1()
            digest.update(obj.name.encode("utf-8"))
            digest.update(str(obj.get("plynth_kind", "")).encode("utf-8"))
            matrix = obj.matrix_world
            for vertex in mesh.vertices:
                point = matrix @ vertex.co
                digest.update(struct.pack("<3f", point.x, point.y, point.z))
            for polygon in mesh.polygons:
                digest.update(struct.pack("<%dI" % len(polygon.vertices), *polygon.vertices))
                digest.update(struct.pack("<I", polygon.material_index))
            for layer in mesh.uv_layers:
                digest.update(layer.name.encode("utf-8"))
                for loop in layer.data:
                    digest.update(struct.pack("<2f", loop.uv[0], loop.uv[1]))
            for layer in mesh.color_attributes:
                digest.update(layer.name.encode("utf-8"))
                for item in layer.data:
                    digest.update(struct.pack("<4f", *item.color))
            for slot in obj.material_slots:
                digest.update(_material_print(slot.material).encode("utf-8"))
            prints[obj.name] = digest.hexdigest()
        finally:
            evaluated.to_mesh_clear()
    return prints


# Returns a material's name and values as text: every node's type, every unlinked input's value and every
# picture's file name.
def _material_print(material):
    if material is None:
        return "<empty slot>"
    parts = [material.name]
    if material.node_tree is not None:
        for node in sorted(material.node_tree.nodes, key=lambda n: n.name):
            parts.append(node.bl_idname)
            image = getattr(node, "image", None)
            if image is not None:
                parts.append(os.path.basename(image.filepath))
            for socket in node.inputs:
                if socket.is_linked or not hasattr(socket, "default_value"):
                    continue
                value = socket.default_value
                try:
                    value = tuple(round(float(v), 6) for v in value)
                except TypeError:
                    value = round(float(value), 6) if isinstance(value, float) else value
                parts.append("%s=%r" % (socket.identifier, value))
    return "|".join(parts)
