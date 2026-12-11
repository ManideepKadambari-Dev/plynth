import hashlib
import os
import struct
import zlib

from ..imagehead import header_size

DECAL_KIND = "decal"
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


# Returns the cap for a picture: the small item cap when every user of it is a small item, the part cap of its kinds
# of part (issue 249) when it has one, the stricter of those two when both apply, and never above the general one.
# A hero picture (issue 249) gets neither the small item cap nor the part cap, only the general one. A decal picture
# (issue 125, one only decals show) gets no cap at all, so a crack or stain stays sharp close up. A cap the budget does
# not give means no limit (None).
def cap_for(small, budget, part_cap=None, hero=False, decal=False):
    if not budget or decal:
        return None
    general = int(budget.get("max_size") or 0)
    if hero:
        return general or None
    caps = []
    small_cap = int(budget.get("small_item_max_size") or 0)
    if small and small_cap:
        caps.append(small_cap)
    if part_cap:
        caps.append(int(part_cap))
    if general:
        caps.append(general)
    return min(caps) if caps else None


# Returns the part cap of a picture whose users are of the given kinds of part: the largest cap of those kinds, or
# None (no part cap) when a user is shell (a wall, floor or roof), has no kind that sizes names, or there is nothing
# to cap. sizes maps a kind of part to its largest side.
def part_cap(sizes, kinds, shell):
    if shell or not kinds or not sizes:
        return None
    caps = [sizes.get(kind) for kind in kinds]
    if any(not cap for cap in caps):
        return None
    return max(int(cap) for cap in caps)


# Returns the kind of part a part cap is reported for: the kind with the largest cap, the first by name on a tie.
def report_kind(sizes, kinds):
    capped = [kind for kind in kinds if sizes.get(kind)]
    if not capped:
        return ""
    return sorted(capped, key=lambda kind: (-int(sizes[kind]), kind))[0]


# Notes one object that shows a material of owner into usage: the owner's kinds of part (a part's plynth_kind as the
# parts file names it, or the kind an instanced mesh stands for), whether anything of the shell shows it, and whether
# it is a hero material. kind is the object's plynth_kind, instance_kind its plynth_instance_kind.
def note_usage(usage, owner, kind, instance_kind, hero):
    from . import part_kinds
    found = usage.setdefault(owner, {"kinds": set(), "shell": False, "hero": False, "decal": True})
    found["decal"] = found["decal"] and kind == DECAL_KIND
    if kind == "instance" and instance_kind:
        kind = instance_kind
    if part_kinds.is_part(kind):
        found["kinds"].add(part_kinds.parts_file_kind(kind))
    else:
        found["shell"] = True
    found["hero"] = found["hero"] or bool(hero)


# Returns the part cap, hero flag and kinds of a picture from the usage of its users (note_usage). An owner nothing
# showed counts as shell, so its picture keeps its size.
def entry_usage(usage, owners, sizes):
    kinds = set()
    shell = not owners
    hero = False
    decal = bool(owners)
    for owner in owners:
        found = usage.get(owner)
        if found is None:
            shell = True
            decal = False
            continue
        decal = decal and found["decal"]
        kinds |= found["kinds"]
        shell = shell or found["shell"]
        hero = hero or found["hero"]
    return {"part_cap": part_cap(sizes, kinds, shell), "hero": hero, "part_kinds": sorted(kinds), "decal": decal}


# Returns the part cap of two merged pictures: none when either is uncapped, else the larger.
def merge_part_caps(first, second):
    if not first or not second:
        return None
    return max(first, second)


# Returns the ids of the assets whose largest side is at most the limit. sides lists one (asset id, largest
# side in metres) for every placed copy; an asset counts by its largest copy.
def small_assets(sides, limit):
    largest = {}
    for asset, side in sides:
        largest[asset] = max(side, largest.get(asset, 0.0))
    return {asset for asset, side in largest.items() if side <= limit}


_HASHES = {}


# Returns the hash of a file's bytes, so two files with the same content compare equal whatever their names. A file
# read before with the same size and change time is not read again.
def content_hash(path):
    try:
        stat = os.stat(path)
        key = (os.path.abspath(path), stat.st_size, stat.st_mtime_ns)
    except OSError:
        key = None
    if key is not None and key in _HASHES:
        return _HASHES[key]
    found = _file_hash(path)
    if key is not None:
        _HASHES[key] = found
    return found


# Returns the sha1 of a file's bytes as hex.
def _file_hash(path):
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
        if "part_cap" in first or "part_cap" in entry:
            first["part_cap"] = merge_part_caps(first.get("part_cap"), entry.get("part_cap"))
            first["hero"] = bool(first.get("hero")) or bool(entry.get("hero"))
            first["decal"] = bool(first.get("decal")) and bool(entry.get("decal"))
            first["part_kinds"] = sorted(set(first.get("part_kinds", ())) | set(entry.get("part_kinds", ())))
        first["users"] = sorted(set(first["users"]) | set(entry["users"]))
        first["uses"] = sorted(set(first["uses"]) | set(entry["uses"]))
    return kept


# Returns the key of a plan entry for merge_same_content: the hash of its file and the channels it is used as.
def content_key(entry):
    return content_hash(entry["source"]), tuple(sorted({label for _, label in entry["uses"]}))


# Says whether a material has enough of the three maps to be packed into one image: two or more of them.
def can_pack(sources):
    return sum(1 for channel in ORM_CHANNELS if sources.get(channel)) >= 2


# Returns the size the maps of an ORM image come from: the widest width and the tallest height among them, so
# no map is made smaller to fit. sizes is a list of (width, height) pairs.
def orm_source_size(sizes):
    return max(width for width, _ in sizes), max(height for _, height in sizes)


# Returns the size an ORM image is written at: orm_source_size, brought within the cap when there is one.
def orm_size(sizes, cap):
    width, height = orm_source_size(sizes)
    return target_size(width, height, cap) if cap else (width, height)


# Returns the bits each channel of the packed image gets: 16 when any map has more than 8 bits, else 8, so no
# map loses a bit.
def orm_bits(bits):
    return 16 if any(b > 8 for b in bits) else 8


# Turns the channels of an ORM image into whole numbers of the bit depth: occlusion, roughness and metallic as
# red, green and blue. planes and constants are as pack_orm_pixels takes them. A value read from an 8 or 16 bit
# map comes back as the same whole number (or, from 8 into 16 bits, the same value times 257), so packing loses
# nothing. Returns an array of shape (height, width, 3), uint8 or uint16, rows in the order of the planes.
def orm_samples(planes, constants, width, height, bits):
    import numpy as np
    top = 65535 if bits == 16 else 255
    samples = np.empty((height, width, 3), dtype=np.uint16 if bits == 16 else np.uint8)
    for index, channel in enumerate(ORM_CHANNELS):
        plane = planes.get(channel)
        if plane is None:
            value = constants.get(channel, DEFAULT_CHANNEL_VALUES[channel])
            samples[:, :, index] = int(round(min(max(float(value), 0.0), 1.0) * top))
        else:
            values = np.clip(np.asarray(plane, dtype=np.float32).reshape(height, width), 0.0, 1.0)
            samples[:, :, index] = np.rint(values * top)
    return samples


# Returns one PNG chunk: its length, type, data and check sum.
def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


# Writes an RGB PNG of 8 or 16 bits a channel from an array of shape (height, width, 3), uint8 or uint16, the
# first row at the top. No colour profile is written: the values are data. Rows are compressed a block at a
# time, so an 8K picture needs no second full copy in memory.
def write_png(path, samples):
    import numpy as np
    height, width, channels = samples.shape
    if channels != 3:
        raise ValueError("an RGB picture needs 3 channels")
    bits = 16 if samples.dtype == np.uint16 else 8
    row_bytes = width * 3 * (bits // 8)
    block = max(1, (1 << 22) // (row_bytes + 1))
    compressor = zlib.compressobj(6)
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n")
        handle.write(png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, bits, 2, 0, 0, 0)))
        for start in range(0, height, block):
            part = samples[start:start + block]
            rows = part.astype(">u2").view(np.uint8) if bits == 16 else part
            framed = np.zeros((part.shape[0], row_bytes + 1), dtype=np.uint8)
            framed[:, 1:] = rows.reshape(part.shape[0], row_bytes)
            data = compressor.compress(framed.tobytes())
            if data:
                handle.write(png_chunk(b"IDAT", data))
        handle.write(png_chunk(b"IDAT", compressor.flush()))
        handle.write(png_chunk(b"IEND", b""))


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


# Returns the (width, height) of a picture file, or (0, 0) when it cannot be read. A PNG or JPEG header gives it
# without decoding the picture.
def image_size(path):
    found = header_size(path)
    if found is not None and found[0] > 0 and found[1] > 0:
        return found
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


# Reads the red channel of a picture, scaled to the size, as an array of height rows (the bottom row first, as
# Blender keeps them) with values 0 to 1, and the bits a channel of the file holds (16 for a picture Blender
# keeps as more than 8 bits, else 8). The picture is read as data with its channels kept apart, so no colour
# conversion or alpha changes the values. A picture of the size is never scaled.
def read_plane(source, width, height):
    import bpy
    import numpy as np
    image = bpy.data.images.load(source, check_existing=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        image.alpha_mode = "CHANNEL_PACKED"
        if hasattr(image, "use_half_precision"):
            image.use_half_precision = False
        bits = 16 if image.is_float else 8
        if image.size[0] != width or image.size[1] != height:
            image.scale(width, height)
        pixels = np.zeros(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(pixels)
    finally:
        bpy.data.images.remove(image)
    return pixels.reshape(height, width, 4)[:, :, 0].copy(), bits


# Reads the maps of an ORM image (a path or None for each of the three channels) and returns its samples as
# write_png takes them, the first row at the top: 16 bits a channel when a map has more than 8, else 8. Needs
# Blender; the encoding that follows does not, so it can run on another thread (issue 173).
def orm_pixels(sources, constants, width, height):
    planes = {}
    bits = []
    for channel, path in sources.items():
        if path:
            planes[channel], depth = read_plane(path, width, height)
            bits.append(depth)
        else:
            planes[channel] = None
    return orm_samples(planes, constants, width, height, orm_bits(bits))[::-1]


# Writes one ORM PNG from the maps (a path or None for each of the three channels) and the values a missing
# map takes, without loss, and no further compression than the PNG's own, which loses nothing.
def write_orm(target, sources, constants, width, height):
    write_png(target, orm_pixels(sources, constants, width, height))


# Returns the entry of the result's texture_files for one written file. source_pixels is given for a packed
# image only: the pixels of the separate maps it holds. constant marks a picture of one colour written as a 4 by 4
# PNG (issue 182), a lossless cut and not a cap, so the budget never counts it as made smaller.
def file_entry(name, width, height, source_width, source_height, size_bytes, packed=(), source_pixels=0,
               constant=False, part_kind=""):
    entry = {"file": name, "width": int(width), "height": int(height), "source_width": int(source_width),
             "source_height": int(source_height), "bytes": int(size_bytes), "packed": list(packed)}
    if packed and source_pixels:
        entry["source_pixels"] = int(source_pixels)
    if constant:
        entry["constant"] = True
    if part_kind:
        entry["part_kind"] = part_kind
    return entry


# Marks the texture_files entries of one colour pictures whose colour went onto the shader and that no material
# shows any more, with "value": true, so the report says the file carries them as material values and not as 4 by 4
# pictures. names are the file names of those pictures.
def mark_values(files, names):
    names = set(names)
    for entry in files:
        if entry.get("constant") and entry["file"] in names:
            entry["value"] = True
