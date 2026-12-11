r"""Draws the sample decals of Plynth into the folders next to this file.

Run it with a Python that has numpy (no Blender needed):
    python samples/decals/make_decals.py
    python samples/decals/make_decals.py decal_wall_crack decal_soot

Ids after the command draw only those decals; without them every decal is drawn again. Each decal is a folder with a
colour map, an opacity map (the cut out of the stain or crack) and a material.json that the library imports like any
texture set. Everything is drawn from numbers with a fixed seed, so the output is the same every time. Nothing here
comes from a photograph or from the web.
"""
import json
import os
import shutil
import struct
import sys
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
LONGEST = 2048
# Pixel measures below were tuned on a picture 1024 long; they scale with the real size so the look stays the same.
SCALE = LONGEST / 1024.0


# Returns a smooth 0 to 1 step between two edges.
def smoothstep(low, high, value):
    t = np.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


# Returns value noise of height x width pixels from a lattice of cells_y x cells_x random values.
def value_noise(rng, height, width, cells_y, cells_x):
    lattice = rng.random((cells_y + 2, cells_x + 2))
    y = np.arange(height) * cells_y / height
    x = np.arange(width) * cells_x / width
    y0 = np.floor(y).astype(int)
    x0 = np.floor(x).astype(int)
    fy = smoothstep(0, 1, y - y0)[:, None]
    fx = smoothstep(0, 1, x - x0)[None, :]
    top = lattice[y0][:, x0] * (1 - fx) + lattice[y0][:, x0 + 1] * fx
    bottom = lattice[y0 + 1][:, x0] * (1 - fx) + lattice[y0 + 1][:, x0 + 1] * fx
    return top * (1 - fy) + bottom * fy


# Returns noise of several octaves, 0 to 1.
def fbm(rng, height, width, cells, octaves=5):
    total = np.zeros((height, width))
    amount = 1.0
    norm = 0.0
    for octave in range(octaves):
        total += amount * value_noise(rng, height, width, max(1, cells * 2 ** octave), max(1, cells * 2 ** octave))
        norm += amount
        amount *= 0.5
    return total / norm


# Returns the picture size in pixels for a decal of width x height metres, the longer side LONGEST.
def pixel_size(width, height):
    if width >= height:
        return max(64, int(round(LONGEST * height / width))), LONGEST
    return LONGEST, max(64, int(round(LONGEST * width / height)))


# Returns the x and y of every pixel from 0 to 1 across the picture, y growing downward.
def grid(height, width):
    y, x = np.mgrid[0:height, 0:width]
    return (x + 0.5) / width, (y + 0.5) / height


# Returns a blob mask: 1 inside a wobbly ellipse with a soft edge, and the distance d (1 at the edge).
def blob(rng, height, width, rx, ry, wobble=0.35, soft=0.25, cx=0.5, cy=0.5):
    x, y = grid(height, width)
    d = np.sqrt(((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2)
    d = d * (1.0 + (fbm(rng, height, width, 3, 4) - 0.5) * 2.0 * wobble)
    return smoothstep(1.0, 1.0 - soft, d), d


# Stamps a soft round dot of a radius in pixels on a mask.
def stamp(mask, x, y, radius, strength=1.0):
    r = int(np.ceil(radius)) + 1
    y0, y1 = max(0, int(y) - r), min(mask.shape[0], int(y) + r + 1)
    x0, x1 = max(0, int(x) - r), min(mask.shape[1], int(x) + r + 1)
    if y0 >= y1 or x0 >= x1:
        return
    yy, xx = np.mgrid[y0:y1, x0:x1]
    d = np.sqrt((xx - x) ** 2 + (yy - y) ** 2) / max(radius, 0.5)
    mask[y0:y1, x0:x1] = np.maximum(mask[y0:y1, x0:x1], strength * (1.0 - smoothstep(0.55, 1.0, d)))


# Draws a crack from a point in a direction, wandering and branching, onto a mask. Positions are in pixels.
def crack(rng, mask, x, y, angle, length, width, branches=2, depth=0):
    step = SCALE
    steps = int(length / step)
    for k in range(steps):
        t = k / max(1, steps)
        angle += rng.normal(0.0, 0.07)
        x += np.cos(angle) * step
        y += np.sin(angle) * step
        stamp(mask, x, y, width * (1.0 - 0.7 * t) * (0.9 + 0.2 * rng.random()))
        if depth < 2 and branches > 0 and rng.random() < 0.006 * (3 - depth):
            side = angle + rng.choice([-1.0, 1.0]) * (0.5 + 0.6 * rng.random())
            crack(rng, mask, x, y, side, length * (0.3 + 0.3 * rng.random()) * (1.0 - t), width * 0.7, branches - 1, depth + 1)


# Returns an array of height x width x 3 filled with a colour, varied by noise.
def tint(rng, height, width, colour, vary=0.25):
    noise = fbm(rng, height, width, 4, 4)[:, :, None]
    base = np.array(colour, dtype=float)[None, None, :]
    return np.clip(base * (1.0 - vary + vary * 2.0 * noise), 0.0, 1.0)


# The draw functions: each returns (colour, opacity) arrays of the picture size, colour 0 to 1 RGB, opacity 0 to 1.
def damp_patch(rng, h, w):
    mask, d = blob(rng, h, w, 0.46, 0.4, 0.45, 0.45)
    x, y = grid(h, w)
    ring = np.exp(-((d - 0.88) / 0.07) ** 2)
    alpha = mask * (0.35 + 0.3 * fbm(rng, h, w, 6)) + ring * 0.25 * (d < 1.15)
    alpha *= 1.0 - 0.5 * smoothstep(0.0, 0.5, fbm(rng, h, w, 14, 3) - 0.35)
    return tint(rng, h, w, (0.20, 0.17, 0.13)), np.clip(alpha, 0, 1)


def water_stain(rng, h, w):
    mask, d = blob(rng, h, w, 0.45, 0.45, 0.4, 0.3)
    rings = 0.5 + 0.5 * np.cos(d * 22.0 + fbm(rng, h, w, 4) * 5.0)
    alpha = mask * (0.18 + 0.32 * rings) + np.exp(-((d - 0.9) / 0.05) ** 2) * 0.35 * (d < 1.2)
    return tint(rng, h, w, (0.46, 0.33, 0.16)), np.clip(alpha, 0, 1)


def rust_streak(rng, h, w):
    x, y = grid(h, w)
    centre = 0.5 + (fbm(rng, h, w, 3, 3) - 0.5) * 0.35
    width = 0.07 + 0.09 * smoothstep(0.0, 0.7, y) + 0.04 * fbm(rng, h, w, 8, 3)
    across = np.exp(-(((x - centre) / width) ** 2))
    along = smoothstep(0.0, 0.12, y) * (1.0 - smoothstep(0.78, 1.0, y) * 0.9)
    alpha = across * along * (0.45 + 0.5 * fbm(rng, h, w, 10, 4))
    return tint(rng, h, w, (0.48, 0.22, 0.09), 0.35), np.clip(alpha, 0, 1)


def oil_stain(rng, h, w):
    mask, d = blob(rng, h, w, 0.46, 0.38, 0.5, 0.3)
    swirl = 0.5 + 0.5 * np.cos(d * 9.0 + fbm(rng, h, w, 3) * 8.0)
    alpha = mask * (0.45 + 0.35 * swirl)
    colour = tint(rng, h, w, (0.05, 0.05, 0.06), 0.3)
    colour[:, :, :] += 0.03 * swirl[:, :, None]
    return np.clip(colour, 0, 1), np.clip(alpha, 0, 1)


def wall_crack(rng, h, w):
    mask = np.zeros((h, w))
    crack(rng, mask, w * 0.5, 2 * SCALE, np.pi / 2 + rng.normal(0, 0.15), h * 0.97, 3.2 * SCALE)
    alpha = np.clip(mask, 0, 1)
    shadow = np.clip(np.roll(alpha, int(round(2 * SCALE)), axis=1) * 0.35, 0, 1)
    return tint(rng, h, w, (0.07, 0.065, 0.06), 0.2), np.clip(np.maximum(alpha, shadow * (1 - alpha)), 0, 1)


def hairline_cracks(rng, h, w):
    mask = np.zeros((h, w))
    for k in range(4):
        crack(rng, mask, w * (0.2 + 0.6 * rng.random()), h * (0.1 + 0.2 * rng.random()), rng.random() * 2 * np.pi, h * 0.5, 2.0 * SCALE, 3)
    return tint(rng, h, w, (0.10, 0.095, 0.09), 0.2), np.clip(mask * 0.85, 0, 1)


def floor_crack(rng, h, w):
    mask = np.zeros((h, w))
    crack(rng, mask, 2 * SCALE, h * 0.5, 0.0 + rng.normal(0, 0.1), w * 0.97, 3.6 * SCALE, 3)
    return tint(rng, h, w, (0.06, 0.06, 0.06), 0.2), np.clip(mask, 0, 1)


def leak_streaks(rng, h, w):
    x, y = grid(h, w)
    alpha = np.zeros((h, w))
    for k in range(5):
        centre = 0.12 + 0.76 * (k + rng.random() * 0.6) / 5.0
        width = 0.018 + 0.03 * rng.random()
        length = 0.55 + 0.4 * rng.random()
        wobble = (fbm(rng, h, w, 3, 3) - 0.5) * 0.04
        across = np.exp(-(((x - centre - wobble) / width) ** 2))
        along = smoothstep(0.0, 0.06, y) * (1.0 - smoothstep(length - 0.08, length, y))
        alpha = np.maximum(alpha, across * along * (0.35 + 0.5 * rng.random()))
        stamp_y = int(length * h)
        stamp(alpha, centre * w, stamp_y, width * w * 1.3, 0.8)
    alpha += 0.2 * np.exp(-((y / 0.1) ** 2)) * fbm(rng, h, w, 8, 3)
    return tint(rng, h, w, (0.22, 0.19, 0.14), 0.3), np.clip(alpha, 0, 1)


def ceiling_leak(rng, h, w):
    mask, d = blob(rng, h, w, 0.44, 0.44, 0.4, 0.3)
    rings = np.exp(-(((d % 0.28) - 0.2) / 0.04) ** 2)
    core = smoothstep(0.55, 0.0, d)
    alpha = mask * (0.18 + 0.4 * core) + rings * mask * 0.2
    return tint(rng, h, w, (0.40, 0.31, 0.15), 0.3), np.clip(alpha, 0, 1)


def ground_dirt(rng, h, w):
    x, y = grid(h, w)
    edge = 0.55 + (fbm(rng, h, w, 10, 5) - 0.5) * 0.9
    alpha = smoothstep(edge - 0.35, edge + 0.25, y) * (0.75 + 0.25 * fbm(rng, h, w, 12))
    splash = (fbm(rng, h, w, 30, 3) > 0.62) * smoothstep(0.2, 0.7, y) * 0.5
    return tint(rng, h, w, (0.17, 0.13, 0.09), 0.35), np.clip(np.maximum(alpha, splash * (1 - smoothstep(0.85, 1.0, y))), 0, 1)


def soot(rng, h, w):
    x, y = grid(h, w)
    spread = 0.1 + 0.32 * (1.0 - y)
    across = np.exp(-(((x - 0.5 + (fbm(rng, h, w, 3, 3) - 0.5) * 0.15) / spread) ** 2))
    alpha = across * smoothstep(0.0, 0.45, y) * (0.8 - 0.55 * smoothstep(0.2, 1.0, 1.0 - y)) * (0.55 + 0.45 * fbm(rng, h, w, 9))
    alpha = np.where(y > 0.97, alpha * 0.6, alpha)
    return tint(rng, h, w, (0.045, 0.045, 0.05), 0.2), np.clip(alpha * smoothstep(0.0, 0.2, 1.0 - y + 0.2), 0, 1)


def moss_patch(rng, h, w):
    mask, d = blob(rng, h, w, 0.46, 0.4, 0.5, 0.5)
    fuzz = fbm(rng, h, w, 40, 3)
    alpha = mask * smoothstep(0.25, 0.55, fuzz + (1.0 - d) * 0.5)
    colour = tint(rng, h, w, (0.20, 0.34, 0.10), 0.45)
    return colour, np.clip(alpha, 0, 1)


# id, name, category, width, height, draw function, seed
DECALS = [
    ("decal_damp_patch", "Damp patch", "stain", 1.0, 0.8, damp_patch),
    ("decal_water_stain", "Water stain", "stain", 0.9, 0.9, water_stain),
    ("decal_rust_streak", "Rust streak", "stain", 0.3, 1.2, rust_streak),
    ("decal_oil_stain", "Oil stain", "stain", 0.8, 0.6, oil_stain),
    ("decal_wall_crack", "Wall crack", "crack", 0.5, 1.2, wall_crack),
    ("decal_hairline_cracks", "Hairline cracks", "crack", 0.9, 0.9, hairline_cracks),
    ("decal_floor_crack", "Floor crack", "crack", 1.2, 0.5, floor_crack),
    ("decal_leak_streaks", "Leak streaks", "leak", 0.8, 1.0, leak_streaks),
    ("decal_ceiling_leak", "Ceiling leak", "leak", 1.0, 1.0, ceiling_leak),
    ("decal_ground_dirt", "Ground dirt", "dirt", 1.6, 0.5, ground_dirt),
    ("decal_soot", "Soot", "dirt", 0.9, 1.2, soot),
    ("decal_moss_patch", "Moss patch", "dirt", 0.8, 0.6, moss_patch),
]


# Writes an 8 bit PNG of 1 (grey) or 3 (RGB) channels.
def write_png(path, data):
    data = np.ascontiguousarray(data, dtype=np.uint8)
    height, width = data.shape[:2]
    channels = 1 if data.ndim == 2 else data.shape[2]
    raw = b"".join(b"\x00" + data[row].tobytes() for row in range(height))

    def chunk(kind, body):
        block = kind + body
        return struct.pack(">I", len(body)) + block + struct.pack(">I", zlib.crc32(block) & 0xFFFFFFFF)

    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0 if channels == 1 else 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


# Draws one decal into its folder, replacing what was there.
def draw(entry, index):
    decal_id, name, category, width, height, function = entry
    h, w = pixel_size(width, height)
    rng = np.random.default_rng(1200 + index)
    colour, alpha = function(rng, h, w)
    x, y = grid(h, w)
    edge = np.minimum(np.minimum(x, 1.0 - x), np.minimum(y, 1.0 - y))
    alpha = alpha * smoothstep(0.0, 0.03, edge)
    folder = os.path.join(HERE, decal_id)
    if os.path.isdir(folder):
        shutil.rmtree(folder)
    os.makedirs(folder)
    write_png(os.path.join(folder, decal_id + "_basecolor.png"), np.round(colour * 255.0))
    write_png(os.path.join(folder, decal_id + "_opacity.png"), np.round(alpha * 255.0))
    source = {"format": "plynth-material-source", "version": 1, "id": decal_id, "name": name,
              "groups": ["decal", category], "tags": ["decal", category], "class": "other",
              "tile_size": {"width": width, "height": height},
              "maps": {"base_color": decal_id + "_basecolor.png", "opacity": decal_id + "_opacity.png"},
              "license": "cc0"}
    with open(os.path.join(folder, "material.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(source, handle, indent=2)
        handle.write("\n")
    print("drew %s (%d x %d)" % (decal_id, w, h))


if __name__ == "__main__":
    wanted = sys.argv[1:]
    for index, entry in enumerate(DECALS):
        if not wanted or entry[0] in wanted:
            draw(entry, index)
