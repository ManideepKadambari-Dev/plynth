import hashlib
import os

ORM_CHANNELS = ("occlusion", "roughness", "metallic")
IMAGE_FORMATS = {".png": "PNG", ".jpg": "JPEG", ".jpeg": "JPEG", ".tga": "TARGA", ".tif": "TIFF",
                 ".tiff": "TIFF", ".bmp": "BMP", ".exr": "OPEN_EXR"}
DEFAULT_CHANNEL_VALUES = {"occlusion": 1.0, "roughness": 0.5, "metallic": 0.0}


# Returns the largest power of two that is not above the value, and 1 for a value below 1.
def floor_power_of_two(value):
    return 1 << (max(int(value), 1).bit_length() - 1)


# Returns the power of two nearest to the value (a tie goes up), and 1 for a value below 1.
def nearest_power_of_two(value):
    value = max(int(round(value)), 1)
    lower = floor_power_of_two(value)
    upper = lower * 2
    return lower if value - lower < upper - value else upper


# Returns the size a picture is written at: the larger side at the cap when it is above it, the other side in
# proportion, then each side the nearest power of two that is not above the cap. A size that is already a power
# of two within the cap stays as it is.
def target_size(width, height, cap):
    if width <= 0 or height <= 0 or cap <= 0:
        return width, height
    cap = floor_power_of_two(cap)
    largest = max(width, height)
    if largest > cap:
        scale = cap / largest
        width = max(1, int(round(width * scale)))
        height = max(1, int(round(height * scale)))
    return min(nearest_power_of_two(width), cap), min(nearest_power_of_two(height), cap)


# Returns the cap for a picture: the small item cap when every user of it is a small item, else the general
# one, and never above the general one. A cap the budget does not give means no limit (None).
def cap_for(small, budget):
    if not budget:
        return None
    general = int(budget.get("max_size") or 0)
    small_cap = int(budget.get("small_item_max_size") or 0)
    if small and small_cap:
        return min(small_cap, general) if general else small_cap
    return general or None


# Returns the ids of the assets whose largest side is at most the limit. sides lists one (asset id, largest
# side in metres) for every placed copy; an asset counts by its largest copy.
def small_assets(sides, limit):
    largest = {}
    for asset, side in sides:
        largest[asset] = max(side, largest.get(asset, 0.0))
    return {asset for asset, side in largest.items() if side <= limit}


# Returns the hash of a file's bytes, so two files with the same content compare equal whatever their names.
def content_hash(path):
    digest = hashlib.sha1()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


# Merges plan entries (dictionaries with "images", "small", "users" and "uses") that have the same key into the
# first of them, so the content is written once. keyer(entry) gives the key: the content of the file and the
# channels it is used as, so a roughness map and a normal map that happen to be equal stay two files, which
# the files are told apart by. The merged entry keeps every image datablock and counts as small only when every
# entry merged into it did. Returns the kept entries in their order.
def merge_same_content(plan, keyer):
    kept = []
    by_key = {}
    for entry in plan:
        key = keyer(entry)
        first = by_key.get(key)
        if first is None:
            by_key[key] = entry
            kept.append(entry)
            continue
        for image in entry["images"]:
            if image not in first["images"]:
                first["images"].append(image)
        first["small"] = first["small"] and entry["small"]
        first["users"] = sorted(set(first["users"]) | set(entry["users"]))
        first["uses"] = sorted(set(first["uses"]) | set(entry["uses"]))
    return kept


# Returns the key of a plan entry for merge_same_content: the hash of its file and the channels it is used as.
def content_key(entry):
    return content_hash(entry["source"]), tuple(sorted({label for _, label in entry["uses"]}))


# Says whether a material has enough of the three maps to be packed into one image: two or more of them.
def can_pack(sources):
    return sum(1 for channel in ORM_CHANNELS if sources.get(channel)) >= 2


# Returns the size an ORM image is written at: the larger of the sizes of the maps it packs (by the larger
# side, then the other), brought within the cap. sizes is a list of (width, height) pairs.
def orm_size(sizes, cap):
    width, height = max(sizes, key=lambda size: (max(size), min(size)))
    return target_size(width, height, cap) if cap else (width, height)


# Makes the pixels of an ORM image: occlusion in red, roughness in green, metallic in blue, alpha 1. planes
# holds a numpy array of height rows and width columns with values 0 to 1 for each channel that has a map, None
# for one that has not, and constants the value such a channel takes. Returns an array of shape (height, width, 4).
def pack_orm_pixels(planes, constants, width, height):
    import numpy as np
    pixels = np.ones((height, width, 4), dtype=np.float32)
    for index, channel in enumerate(ORM_CHANNELS):
        plane = planes.get(channel)
        if plane is None:
            pixels[:, :, index] = constants.get(channel, DEFAULT_CHANNEL_VALUES[channel])
        else:
            pixels[:, :, index] = np.asarray(plane, dtype=np.float32).reshape(height, width)
    return np.clip(pixels, 0.0, 1.0)


# Returns the (width, height) of a picture file, or (0, 0) when it cannot be read.
def image_size(path):
    import bpy
    try:
        image = bpy.data.images.load(path, check_existing=False)
    except RuntimeError:
        return 0, 0
    try:
        return int(image.size[0]), int(image.size[1])
    finally:
        bpy.data.images.remove(image)


# Writes a copy of a picture at the given size in its own file type, leaving the source alone.
def write_resized(source, target, width, height):
    import bpy
    image = bpy.data.images.load(source, check_existing=False)
    try:
        if image.size[0] != width or image.size[1] != height:
            image.scale(width, height)
        image.filepath_raw = target
        image.file_format = IMAGE_FORMATS.get(os.path.splitext(target)[1].lower(), "PNG")
        image.save()
    finally:
        bpy.data.images.remove(image)


# Reads the red channel of a picture, scaled to the size, as an array of height rows with values 0 to 1. The
# picture is read as data, so no color conversion changes the values.
def read_plane(source, width, height):
    import bpy
    import numpy as np
    image = bpy.data.images.load(source, check_existing=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        if image.size[0] != width or image.size[1] != height:
            image.scale(width, height)
        pixels = np.zeros(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(pixels)
    finally:
        bpy.data.images.remove(image)
    return pixels.reshape(height, width, 4)[:, :, 0]


# Writes one ORM PNG from the maps (a path or None for each of the three channels) and the values a missing
# map takes.
def write_orm(target, sources, constants, width, height):
    import bpy
    planes = {channel: (read_plane(path, width, height) if path else None) for channel, path in sources.items()}
    pixels = pack_orm_pixels(planes, constants, width, height)
    image = bpy.data.images.new("plynth_orm", width, height, alpha=False, float_buffer=False, is_data=True)
    try:
        image.pixels.foreach_set(pixels.ravel())
        image.filepath_raw = target
        image.file_format = "PNG"
        image.save()
    finally:
        bpy.data.images.remove(image)


# Returns the entry of the result's texture_files for one written file.
def file_entry(name, width, height, source_width, source_height, size_bytes, packed=()):
    return {"file": name, "width": int(width), "height": int(height), "source_width": int(source_width),
            "source_height": int(source_height), "bytes": int(size_bytes), "packed": list(packed)}
