import os
import struct
import zlib

# Issue 182. The lossless picture cuts of an export, without Blender: which pictures hold one colour, which grey
# ones are stored with three channels, which carry an alpha that is fully opaque, and the PNG writer for the
# smaller form. Blender only decodes the pictures (textures.py); everything else is here.

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
# Channels of each PNG colour type that this writer and reader handle: grey, RGB, grey and alpha, RGBA. Palette
# pictures (type 3) are left as they are.
PNG_CHANNELS = {0: 1, 2: 3, 4: 2, 6: 4}
PNG_TYPES = {1: 0, 3: 2, 2: 4, 4: 6}
# Ancillary chunks that change how a picture is shown and so travel into the smaller file. iCCP is only valid for
# the colour model of its profile, so a picture with one is never made grey.
KEPT_CHUNKS = (b"gAMA", b"cHRM", b"sRGB", b"iCCP", b"pHYs")
# A picture this small is always decoded to see whether it holds one colour; a larger one only when its file is
# far smaller than its pixels, which a picture with detail never is.
SMALL_PIXELS = 64 * 64
CONSTANT_BYTES_PER_PIXEL = 0.02
CONSTANT_SIDE = 4
LUMINANCE = (0.2126, 0.7152, 0.0722)


# Reads the header and chunk names of a PNG file without decoding it. Returns {"width", "height", "bits",
# "colour_type", "channels", "interlaced", "chunks": {type: [data of each, only for the kept chunks]}} or None for a
# file that is not a PNG.
def png_info(path):
    try:
        with open(path, "rb") as handle:
            if handle.read(8) != PNG_SIGNATURE:
                return None
            info = None
            chunks = {}
            while True:
                head = handle.read(8)
                if len(head) < 8:
                    break
                length, kind = struct.unpack(">I4s", head)
                if kind == b"IHDR":
                    data = handle.read(length)
                    width, height, bits, colour_type, _, _, interlace = struct.unpack(">IIBBBBB", data[:13])
                    info = {"width": width, "height": height, "bits": bits, "colour_type": colour_type,
                            "channels": PNG_CHANNELS.get(colour_type), "interlaced": interlace != 0}
                    handle.seek(4, 1)
                elif kind in KEPT_CHUNKS:
                    chunks.setdefault(kind, []).append(handle.read(length))
                    handle.seek(4, 1)
                elif kind == b"IEND":
                    break
                else:
                    handle.seek(length + 4, 1)
            if info is None:
                return None
            info["chunks"] = chunks
            return info
    except (OSError, struct.error):
        return None


# Says whether a picture may hold one colour and is worth decoding to find out: a small one, or one whose file
# holds far fewer bytes than it has pixels.
def maybe_constant(width, height, size_bytes):
    pixels = int(width) * int(height)
    if pixels <= 0:
        return False
    return pixels <= SMALL_PIXELS or size_bytes / float(pixels) < CONSTANT_BYTES_PER_PIXEL


# Looks at decoded pixels, an array of (height, width, channels) whole numbers as the file stores them. Returns
# {"constant": the one value of every channel as a tuple of whole numbers or None, "grey": True when red, green and
# blue are equal in every pixel, "opaque": True when there is an alpha channel and it is at its top in every pixel}.
def analyse(samples, bits):
    import numpy as np
    channels = samples.shape[2]
    top = (1 << bits) - 1
    flat = samples.reshape(-1, channels)
    first = flat[0]
    constant = tuple(int(v) for v in first) if bool(np.all(flat == first)) else None
    grey = channels >= 3 and bool(np.array_equal(flat[:, 0], flat[:, 1]) and np.array_equal(flat[:, 0], flat[:, 2]))
    opaque = channels in (2, 4) and bool(np.all(flat[:, -1] == top))
    return {"constant": constant, "grey": grey, "opaque": opaque}


# Returns the channels of the smaller form of a picture: grey drops green and blue, an opaque alpha goes. Returns
# None when nothing is smaller.
def smaller_channels(channels, kinds, may_grey):
    grey = kinds["grey"] and may_grey
    opaque = kinds["opaque"]
    if not grey and not opaque:
        return None
    colour = 1 if (grey or channels in (1, 2)) else 3
    alpha = channels in (2, 4) and not opaque
    return colour + (1 if alpha else 0)


# Takes the channels of the smaller form out of the samples: the first one for grey, all three otherwise, then
# the alpha when it stays.
def reduce_samples(samples, channels):
    import numpy as np
    have = samples.shape[2]
    colour = [0] if channels in (1, 2) else [0, 1, 2]
    alpha = [have - 1] if channels in (2, 4) else []
    return np.ascontiguousarray(samples[:, :, colour + alpha])


# Converts one sRGB value from 0 to 1 to linear, as Blender shows an sRGB picture.
def to_linear(value):
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


# Returns the value a one colour picture stands for, as numbers from 0 to 1 in the order of the file's channels:
# red, green and blue made linear when the picture is shown as sRGB, alpha and data pictures as they are. A grey
# picture gives its one channel three times, so every reader finds red, green and blue.
def material_value(constant, bits, srgb):
    top = float((1 << bits) - 1)
    values = [v / top for v in constant]
    if len(values) in (1, 2):
        values = [values[0]] * 3 + values[1:]
    if srgb:
        values = [to_linear(v) for v in values[:3]] + values[3:]
    return [round(v, 6) for v in values]


# Returns the number a value gives a single number input of the shader, as Blender turns a colour into a number:
# its luminance, which for a grey value is the value itself.
def as_number(value):
    if abs(value[0] - value[1]) < 1e-9 and abs(value[0] - value[2]) < 1e-9:
        return value[0]
    return sum(w * v for w, v in zip(LUMINANCE, value[:3]))


# Returns one PNG chunk: its length, type, data and check sum.
def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


# Encodes samples as a PNG: an array of (height, width, channels) uint8 or uint16, 1 to 4 channels (grey, grey and
# alpha, RGB, RGBA), the first row at the top. extra holds (type, data) chunks written before the pixels. Rows are
# compressed a block at a time with the same settings every time, so the same samples give the same bytes.
def png_bytes(samples, extra=()):
    import numpy as np
    height, width, channels = samples.shape
    if channels not in PNG_TYPES:
        raise ValueError("a PNG needs 1 to 4 channels")
    bits = 16 if samples.dtype == np.uint16 else 8
    row_bytes = width * channels * (bits // 8)
    block = max(1, (1 << 22) // (row_bytes + 1))
    compressor = zlib.compressobj(6)
    parts = [PNG_SIGNATURE, png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, bits, PNG_TYPES[channels],
                                                          0, 0, 0))]
    for kind, data in extra:
        parts.append(png_chunk(kind, data))
    for start in range(0, height, block):
        part = samples[start:start + block]
        rows = part.astype(">u2").view(np.uint8) if bits == 16 else part
        framed = np.zeros((part.shape[0], row_bytes + 1), dtype=np.uint8)
        framed[:, 1:] = rows.reshape(part.shape[0], row_bytes)
        data = compressor.compress(framed.tobytes())
        if data:
            parts.append(png_chunk(b"IDAT", data))
    parts.append(png_chunk(b"IDAT", compressor.flush()))
    parts.append(png_chunk(b"IEND", b""))
    return b"".join(parts)


# Writes samples as a PNG file (png_bytes), through a temporary name, so a broken write leaves no picture behind.
def write_samples(path, samples, extra=()):
    data = png_bytes(samples, extra)
    temporary = path + ".part"
    with open(temporary, "wb") as handle:
        handle.write(data)
    os.replace(temporary, path)


# Returns a picture of CONSTANT_SIDE by CONSTANT_SIDE pixels of one value, with the channels and bit depth given.
def constant_samples(constant, bits):
    import numpy as np
    dtype = np.uint16 if bits == 16 else np.uint8
    samples = np.empty((CONSTANT_SIDE, CONSTANT_SIDE, len(constant)), dtype=dtype)
    samples[:, :] = np.asarray(constant, dtype=dtype)
    return samples


# Returns the extra chunks of a source PNG that travel into a smaller form with the given channels, in file order:
# every kept chunk, except a colour profile when the picture becomes grey.
def kept_chunks(info, channels):
    if info is None:
        return []
    found = []
    for kind in KEPT_CHUNKS:
        if kind == b"iCCP" and channels in (1, 2) and info["channels"] not in (1, 2):
            continue
        for data in info["chunks"].get(kind, []):
            found.append((kind, data))
    return found


# Says whether a picture may be made grey: a PNG without a colour profile, since a profile names its colour model.
def may_grey(info):
    return info is not None and b"iCCP" not in info["chunks"]


# Returns the memory a picture takes in an engine before compression: its pixels times its channels, a third more
# for the smaller copies.
def texture_memory(width, height, channels):
    return int(round(int(width) * int(height) * max(int(channels), 1) * 4 / 3.0))
