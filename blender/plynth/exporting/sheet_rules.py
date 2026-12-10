# The layout and UV rules of texture atlases and trim sheets, without Blender (numpy only). A picture is only ever
# copied into a page at its own size, never scaled, so the texel density of every surface stays what it was. A page
# grows (to the next power of two) or the pictures go on more pages; they never get smaller.
import math

import numpy as np

# The largest side a page grows to before the pictures go on a second page. A picture larger than this gets a page
# of its own size.
MAX_PAGE = 8192
# Pixels of the picture's own edge repeated around it in an atlas, so mip levels and filtering never read a
# neighbour's colours.
ATLAS_PAD = 8
# The thinner edge padding tried when the full one makes a page larger than its pictures; it still covers bilinear
# filtering and the first mip level.
THIN_PAD = 2
# Rows of the picture's true neighbour rows added above and below a trim band, for the same reason.
TRIM_PAD = 4
# How far a UV may lie outside its range before the face no longer fits.
EPS = 1e-4
# A picture whose sides are both at most this is one colour kept as a value, so it is never put on a page.
TINY_SIDE = 4


# Returns the smallest power of two that is not below the value, and 1 for a value below 1.
def pow2_up(value):
    value = int(math.ceil(value))
    return 1 if value <= 1 else 1 << (value - 1).bit_length()


# Packs padded rectangles into pages by shelves, tallest first. sizes is a list of (key, width, height). Returns pages
# as {"width", "height", "places": {key: (x, y)}} with y counted from the top, both sides powers of two. A page
# grows up to max_side before another page is started; a rectangle larger than that gets a page of its own size.
# The same input always gives the same pages.
def pack_rects(sizes, max_side=MAX_PAGE):
    remaining = sorted(sizes, key=lambda item: (-item[2], -item[1], str(item[0])))
    pages = []
    while remaining:
        widest = max(item[1] for item in remaining)
        tallest = max(item[2] for item in remaining)
        limit = max(max_side, pow2_up(widest), pow2_up(tallest))
        area = sum(item[1] * item[2] for item in remaining)
        width = min(limit, max(pow2_up(widest), pow2_up(math.isqrt(area) + 1)))
        places = {}
        left = []
        x = y = shelf = 0
        for key, w, h in remaining:
            if x + w > width:
                x, y, shelf = 0, y + shelf, 0
            if y + h > limit:
                left.append((key, w, h))
                continue
            places[key] = (x, y)
            x += w
            shelf = max(shelf, h)
        used = y + shelf
        pages.append({"width": width, "height": pow2_up(used), "places": places})
        remaining = left
    return pages


# Stacks rows of one width into sheets of at most max_side rows. rows is a list of (key, height). Returns sheets as
# {"height", "places": {key: y}} with y counted from the top; the height is not rounded when it is the only way to
# keep a row whole, else the next power of two. A row taller than max_side gets a sheet of its own.
def stack_rows(rows, max_side=MAX_PAGE):
    sheets = []
    current = None
    for key, height in sorted(rows, key=lambda row: (-row[1], str(row[0]))):
        if current is None or current["used"] + height > max_side:
            current = {"used": 0, "places": {}}
            sheets.append(current)
        current["places"][key] = current["used"]
        current["used"] += height
    return [{"height": pow2_up(sheet["used"]), "places": sheet["places"]} for sheet in sheets]


# Returns the lowest and highest UV of every face and the whole number each face is moved by to start in 0 to 1.
# uv has one row per corner; starts are the first corner of every face, in order.
def face_ranges(uv, starts):
    low = np.minimum.reduceat(uv, starts, axis=0)
    high = np.maximum.reduceat(uv, starts, axis=0)
    return low, high, np.floor(low + EPS)


# Says whether every face of an atlas member lies in one copy of its picture: moved by a whole number, both axes
# stay within 0 to 1.
def atlas_fits(low, high, shift):
    return bool(np.all(high - shift <= 1.0 + EPS)) if len(low) else True


# Returns the rows of a picture a trim band needs, from the lowest and highest V of the material's faces (each
# face moved to start in 0 to 1) and the picture's height: (first row, row count), counted from the bottom. None
# when the faces cover more than one copy of the picture.
def trim_band(vmin, vmax, height):
    if vmax - vmin > 1.0 + EPS:
        return None
    first = int(math.floor(vmin * height + EPS))
    last = int(math.ceil(vmax * height - EPS))
    return first, max(1, min(last - first, height))


# Returns the corner UVs of an atlas member inside its place on a page. place is the (x, y) of the padded rectangle
# from the top, size the picture's (width, height), page the page's (width, height). A corner of a face moved by a
# whole number lands on the same texel as before.
def atlas_uv(uv, starts, counts, shift, size, place, page, pad=ATLAS_PAD):
    width, height = size
    moved = uv - np.repeat(shift, counts, axis=0)
    moved = np.clip(moved, 0.0, 1.0)
    bottom = page[1] - (place[1] + pad + height)
    out = np.empty_like(uv)
    out[:, 0] = (place[0] + pad + moved[:, 0] * width) / page[0]
    out[:, 1] = (bottom + moved[:, 1] * height) / page[1]
    return out


# Returns the corner UVs of a trim member inside its band on a sheet of the same width as its picture. first is the
# band's first source row, place the band's top row on the sheet, height the picture's height and sheet_height the
# sheet's. U is not changed: the sheet repeats along U exactly as the picture did.
def trim_uv(uv, counts, shift, height, first, rows, place, sheet_height, pad=TRIM_PAD):
    moved = uv - np.repeat(shift, counts, axis=0)
    band = rows + 2 * pad
    bottom = sheet_height - (place + band)
    out = np.empty_like(uv)
    out[:, 0] = uv[:, 0]
    out[:, 1] = (bottom + pad + moved[:, 1] * height - first) / sheet_height
    return out


# Returns the picture as an array of shape (height, width, channels) with the channels asked for (3 or 4), the
# first row on top, and the bit depth asked for (8 or 16). A grey picture of one or two channels is spread over
# red, green and blue; a missing alpha is fully opaque; an 8 bit picture on a 16 bit page is scaled by 257, which
# keeps every value exact.
def normalise(samples, channels, bits):
    if samples.shape[2] in (1, 2):
        alpha = samples[:, :, 1:2] if samples.shape[2] == 2 else None
        grey = np.repeat(samples[:, :, 0:1], 3, axis=2)
        samples = grey if alpha is None else np.concatenate([grey, alpha], axis=2)
    have_bits = 16 if samples.dtype == np.uint16 else 8
    if have_bits == 8 and bits == 16:
        samples = samples.astype(np.uint16) * 257
    top = 65535 if bits == 16 else 255
    if channels == 4 and samples.shape[2] == 3:
        opaque = np.full(samples.shape[:2] + (1,), top, dtype=samples.dtype)
        samples = np.concatenate([samples, opaque], axis=2)
    elif channels == 3 and samples.shape[2] == 4:
        samples = samples[:, :, :3]
    return np.ascontiguousarray(samples)


# Returns the channel count and bit depth a page of these pictures needs: 4 when any has an alpha, 16 when any has
# 16 bits, so nothing is cut.
def page_format(pictures):
    channels = 3
    bits = 8
    for samples in pictures:
        if samples.shape[2] in (2, 4):
            channels = 4
        if samples.dtype == np.uint16:
            bits = 16
    return channels, bits


# Makes an empty page filled with the mean colour of the first picture, so an unused corner never pulls a strange
# colour into the edge of a mip level.
def empty_page(width, height, channels, bits, sample):
    dtype = np.uint16 if bits == 16 else np.uint8
    mean = np.rint(sample.reshape(-1, sample.shape[2]).mean(axis=0)).astype(dtype)
    page = np.empty((height, width, channels), dtype=dtype)
    page[:, :] = mean[:channels]
    return page


# Copies an atlas picture into the page with pad pixels of its own edge around it. place is the top left corner of the
# padded rectangle.
def blit_atlas(page, picture, place, pad=ATLAS_PAD):
    height, width = picture.shape[:2]
    padded = np.pad(picture, ((pad, pad), (pad, pad), (0, 0)), mode="edge")
    x, y = place
    page[y:y + height + 2 * pad, x:x + width + 2 * pad] = padded


# Copies a trim band into a sheet: rows first to first + rows of the picture counted from the bottom, with pad rows
# of its true neighbours (the picture repeats) above and below. place is the band's top row on the sheet.
def blit_band(sheet, picture, place, first, rows, pad=TRIM_PAD):
    height = picture.shape[0]
    band = rows + 2 * pad
    indexes = (np.arange(band)[::-1] + first - pad) % height
    sheet[place:place + band] = picture[height - 1 - indexes]
