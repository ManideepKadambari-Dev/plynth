import json
import struct

import numpy as np

GLB_MAGIC = 0x46546C67
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942
CORNERS = [[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]]
CORNER_UVS = [[0, 0], [1, 0], [1, 1], [0, 1]]


# Writes a .glb of one square with a material, its four corner colours as COLOR_0 (none when colours is None) and,
# when texture is given, a picture file beside it on the base color. edits changes the document before it is written.
def write_square(path, colours=None, texture=None, edits=None):
    positions = np.array(CORNERS, dtype=np.float32)
    uvs = np.array(CORNER_UVS, dtype=np.float32)
    indices = np.array([0, 1, 2, 0, 2, 3], dtype=np.uint16)
    parts = [positions.tobytes(), uvs.tobytes(), indices.tobytes()]
    attributes = {"POSITION": 0, "TEXCOORD_0": 1}
    accessors = [{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0],
                  "max": [1, 1, 0]},
                 {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC2"},
                 {"bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR"}]
    if colours is not None:
        parts.append(np.array(colours, dtype=np.float32).tobytes())
        attributes["COLOR_0"] = 3
        accessors.append({"bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC4"})
    views, offset = [], 0
    for part in parts:
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(part)})
        offset += len(part)
    blob = b"".join(parts)
    material = {"name": "Painted", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0.0,
                                                           "roughnessFactor": 0.8}}
    document = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
                "meshes": [{"primitives": [{"attributes": attributes, "indices": 2, "material": 0}]}],
                "materials": [material], "buffers": [{"byteLength": len(blob)}], "bufferViews": views,
                "accessors": accessors}
    if texture:
        document["images"] = [{"uri": texture}]
        document["textures"] = [{"source": 0}]
        material["pbrMetallicRoughness"]["baseColorTexture"] = {"index": 0}
    if edits:
        edits(document)
    text = json.dumps(document).encode("utf-8")
    text += b" " * (-len(text) % 4)
    blob += b"\0" * (-len(blob) % 4)
    total = 12 + 8 + len(text) + 8 + len(blob)
    with open(path, "wb") as handle:
        handle.write(struct.pack("<III", GLB_MAGIC, 2, total))
        handle.write(struct.pack("<II", len(text), JSON_CHUNK) + text)
        handle.write(struct.pack("<II", len(blob), BIN_CHUNK) + blob)
