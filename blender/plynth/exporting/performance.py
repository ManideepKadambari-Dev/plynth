from . import texture_kinds
from .split_meshes import floor_of


# Describes the lights the export holds for the performance report: each one's name, floor, kind and whether it
# casts shadows. Lights the profile leaves out of its files are not in the list.
def light_report(lights):
    found = []
    for obj in lights:
        data = obj.data
        found.append({"name": obj.name, "floor": floor_of(obj), "kind": str(obj.get("plynth_light") or "point"),
                      "shadow": bool(getattr(data, "use_shadow", True))})
    return sorted(found, key=lambda light: light["name"])


# Returns what the pictures of a library asset's materials take in an engine: ([{"key": the image's name, "memory":
# bytes before compression}], unknown), where unknown is true when a picture's size could not be read. A picture
# shown by several materials counts once.
def asset_textures(meshes):
    found = {}
    unknown = False
    for source in meshes:
        for slot in source.material_slots:
            material = slot.material
            if material is None or not material.use_nodes or material.node_tree is None:
                continue
            for node in material.node_tree.nodes:
                if node.type != "TEX_IMAGE" or node.image is None or node.image.name in found:
                    continue
                width, height = node.image.size
                if width <= 0 or height <= 0:
                    unknown = True
                    continue
                found[node.image.name] = texture_kinds.texture_memory(width, height, node.image.channels or 4)
    return [{"key": key, "memory": int(memory)} for key, memory in sorted(found.items())], unknown
