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


# Returns a wavering sideways offset for each row of a picture (shape h x 1), a few slow waves and a little drift, in
# fractions of the picture width, so a drip runs a little crooked.
def waver(rng, h, amount):
    t = np.arange(h) / h
    offset = np.zeros(h)
    for _ in range(3):
        offset += rng.uniform(0.3, 1.0) * np.sin(t * rng.uniform(4.0, 16.0) + rng.random() * 6.28)
    return (offset / 3.0 * amount)[:, None]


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
    x, y = grid(h, w)
    wx = x + (fbm(rng, h, w, 3, 4) - 0.5) * 0.28 + (fbm(rng, h, w, 14, 3) - 0.5) * 0.06
    wy = y + (fbm(rng, h, w, 3, 4) - 0.5) * 0.28 + (fbm(rng, h, w, 14, 3) - 0.5) * 0.06
    cx, cy, rx, ry = 0.5, 0.36, 0.4, 0.27
    d = np.hypot((wx - cx) / rx, (wy - cy) / ry) * (1.0 + (fbm(rng, h, w, 5, 4) - 0.5) * 0.45)
    inside = smoothstep(1.0, 0.93, d)
    mottle = 0.10 + 0.22 * fbm(rng, h, w, 8, 5) * (0.6 + 0.8 * fbm(rng, h, w, 3, 3))
    tide = np.exp(-(((d - 0.97) / 0.035) ** 2)) * 0.4 * (0.4 + 0.9 * fbm(rng, h, w, 9, 4))
    inner = d + (fbm(rng, h, w, 4, 4) - 0.5) * 0.5
    tide2 = np.exp(-(((inner - 0.6) / 0.03) ** 2)) * 0.4 * smoothstep(0.45, 0.6, fbm(rng, h, w, 6, 3))
    drips = np.zeros((h, w))
    for k in range(int(rng.integers(3, 6))):
        xk = cx + (rng.random() - 0.5) * 0.55
        y0 = cy + ry * np.sqrt(max(0.0, 1.0 - ((xk - cx) / rx) ** 2)) * 0.85
        length = 0.08 + 0.4 * rng.random() ** 1.5
        width = 0.0025 + 0.0035 * rng.random()
        run = np.clip((y - y0) / length, 0.0, 1.0)
        thin = width * (1.0 - 0.7 * run)
        across = np.abs(x - xk - waver(rng, h, 0.012))
        along = smoothstep(y0 - 0.03, y0 + 0.01, y) * (1.0 - smoothstep(0.9, 1.0, (y - y0) / length))
        body = np.exp(-((across / thin) ** 2)) * 0.5
        rim = np.exp(-(((across - thin) / 0.0015) ** 2)) * 0.25
        drips = np.maximum(drips, (body + rim) * along)
    alpha = np.clip(inside * mottle + tide + tide2 + drips, 0.0, 1.0)
    dark = np.clip(tide + tide2 + drips, 0.0, 1.0)
    colour = tint(rng, h, w, (0.50, 0.37, 0.19), 0.3) * (1.0 - 0.4 * dark)[:, :, None]
    return np.clip(colour, 0.0, 1.0), alpha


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


# Returns one fracture as a list of (x, y, radius) points in pixels: a zigzag from a start going in a direction, turning
# sharply at each joint and pulled back toward the direction, with a radius that swells and pinches along it and
# tapers to a hairline at both ends.
def fracture(rng, start, direction, length, radius, wander=0.8):
    x, y = start
    angle = direction
    points = [(x, y, 0.4 * SCALE)]
    travelled = 0.0
    swells = [(rng.random(), 0.05 + 0.1 * rng.random(), 0.3 + 0.7 * rng.random()) for _ in range(3)]
    while travelled < length:
        step = rng.uniform(7, 30) * SCALE
        if rng.random() < 0.3:
            turn = rng.choice([-1.0, 1.0]) * rng.uniform(0.35, 1.0) * wander
        else:
            turn = rng.normal(0.0, 0.18)
        angle = direction + 0.6 * (angle - direction) + turn
        x += np.cos(angle) * step
        y += np.sin(angle) * step
        travelled += step
        t = min(travelled / length, 1.0)
        taper = np.sin(np.pi * t) ** 0.55
        grow = 0.55 + 0.4 * rng.random()
        for centre, spread, amount in swells:
            grow += amount * np.exp(-(((t - centre) / spread) ** 2))
        points.append((x, y, max(0.4 * SCALE, radius * SCALE * taper * grow)))
    points[-1] = (points[-1][0], points[-1][1], 0.4 * SCALE)
    return points


# Returns a fracture with a few short side branches, as a list of point lists.
def fracture_with_branches(rng, start, direction, length, radius, branches, hairs=0):
    main = fracture(rng, start, direction, length, radius)
    lines = [main]
    count = min(branches + hairs, len(main) - 3)
    spots = rng.choice(np.arange(2, len(main) - 1), size=max(count, 0), replace=False)
    kinds = ["branch"] * min(branches, count) + ["hair"] * max(0, count - branches)
    rng.shuffle(kinds)
    for k, kind in zip(spots, kinds):
        u = rng.random()
        x = main[k - 1][0] + (main[k][0] - main[k - 1][0]) * u
        y = main[k - 1][1] + (main[k][1] - main[k - 1][1]) * u
        back = np.arctan2(main[k][1] - main[k - 1][1], main[k][0] - main[k - 1][0])
        if kind == "branch":
            side = back + rng.choice([-1.0, 1.0]) * rng.uniform(0.35, 0.9)
            lines.append(fracture(rng, (x, y), side, length * rng.uniform(0.05, 0.2), max(1.0, main[k][2] / SCALE * 0.45), 0.6))
            continue
        side = back + rng.choice([-1.0, 1.0]) * rng.uniform(0.25, 1.4)
        hair = fracture(rng, (x, y), side, length * (0.03 + 0.25 * rng.random() ** 2), 0.65, 0.9)
        lines.append(hair)
        if rng.random() < 0.4 and len(hair) > 3:
            m = int(rng.integers(1, len(hair) - 1))
            lines.append(fracture(rng, hair[m][:2], side + rng.choice([-1.0, 1.0]) * rng.uniform(0.4, 1.2),
                                  length * rng.uniform(0.02, 0.08), 0.6, 0.9))
    return lines


# Returns the scaled distance to the nearest fracture (1 at the edge of its groove), that fracture's radius and the
# plain distance in pixels, for every pixel.
def fracture_field(lines, h, w, reach):
    near = np.full((h, w), 1e9)
    radius = np.ones((h, w))
    plain = np.full((h, w), 1e9)
    for points in lines:
        for (x0, y0, r0), (x1, y1, r1) in zip(points[:-1], points[1:]):
            pad = max(r0, r1) * 4 + reach
            ya, yb = max(0, int(min(y0, y1) - pad)), min(h, int(max(y0, y1) + pad) + 1)
            xa, xb = max(0, int(min(x0, x1) - pad)), min(w, int(max(x0, x1) + pad) + 1)
            if ya >= yb or xa >= xb:
                continue
            py, px = np.mgrid[ya:yb, xa:xb]
            dx, dy = x1 - x0, y1 - y0
            t = np.clip(((px - x0) * dx + (py - y0) * dy) / max(dx * dx + dy * dy, 1e-6), 0.0, 1.0)
            dist = np.hypot(px - (x0 + t * dx), py - (y0 + t * dy))
            r = r0 + (r1 - r0) * t
            scaled = dist / np.maximum(r, 0.3)
            better = scaled < near[ya:yb, xa:xb]
            near[ya:yb, xa:xb] = np.where(better, scaled, near[ya:yb, xa:xb])
            radius[ya:yb, xa:xb] = np.where(better, r, radius[ya:yb, xa:xb])
            plain[ya:yb, xa:xb] = np.minimum(plain[ya:yb, xa:xb], dist)
    return near, radius, plain


# Returns a tangent space normal map (OpenGL green) from a height map in pixel units, as 8 bit RGB.
def normal_from_height(height, strength=1.0):
    soft = height.copy()
    for _ in range(2):
        soft = (soft + np.roll(soft, 1, 0) + np.roll(soft, -1, 0) + np.roll(soft, 1, 1) + np.roll(soft, -1, 1)) / 5.0
    gy, gx = np.gradient(soft)
    normal = np.dstack([-gx * strength, gy * strength, np.ones_like(soft)])
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    return np.round((normal * 0.5 + 0.5) * 255.0)


# Draws fractures as grooves: chipped edges along the wide parts, a dark interior with a lighter lip, soft dirt around
# them, a normal map of the groove and a roughness map. Returns colour, opacity and the extra maps.
def crack_picture(rng, h, w, lines, dirt=0.3, lip_tint=(0.86, 0.84, 0.80)):
    near, radius, plain = fracture_field(lines, h, w, 34 * SCALE)
    chip = fbm(rng, h, w, 50, 4)
    pits = fbm(rng, h, w, 160, 2)
    wide = np.clip(radius / (4.0 * SCALE), 0.35, 1.0)
    wobble = ((fbm(rng, h, w, 14, 3) - 0.5) * 7.0 + (chip - 0.5) * 5.0 + (pits - 0.5) * 2.5) * SCALE
    edge = near + wobble / np.maximum(radius, 0.8 * SCALE) * 0.45 + (chip - 0.5) * 0.9 * wide
    depth = np.clip(1.0 - edge, 0.0, 1.0)
    core = smoothstep(1.0, 0.82, edge)
    patches = smoothstep(0.42, 0.68, fbm(rng, h, w, 26, 4))
    lip = smoothstep(1.9, 1.15, edge) * (1.0 - core) * 0.6 * (0.25 + 0.75 * patches)
    flakes = (fbm(rng, h, w, 95, 3) > 0.66) * np.exp(-plain / (9.0 * SCALE)) * wide * (1.0 - core)
    pitsmask = (fbm(rng, h, w, 120, 3) > 0.7) * np.exp(-plain / (7.0 * SCALE)) * wide * (1.0 - core)
    halo = np.exp(-plain / (15.0 * SCALE)) * dirt * (0.4 + 0.9 * fbm(rng, h, w, 7, 4)) * np.clip(radius / (3.0 * SCALE), 0.3, 1.0)
    halo = np.clip(halo, 0.0, 0.6) * (1.0 - core)
    shade = fbm(rng, h, w, 9, 4)
    inside = np.array([0.03, 0.027, 0.025])[None, None, :] + (0.02 + 0.2 * smoothstep(0.35, 0.75, shade) * (1.0 - depth)
                                                               + 0.05 * fbm(rng, h, w, 30, 3))[:, :, None]
    layers = [(halo, tint(rng, h, w, (0.16, 0.14, 0.11), 0.25)), (lip, np.array(lip_tint)[None, None, :] * np.ones((h, w, 3))),
              (flakes * 0.75, np.array(lip_tint)[None, None, :] * np.ones((h, w, 3)) * 0.95),
              (pitsmask * 0.8, np.full((h, w, 3), 0.06)), (core, inside)]
    alpha = np.zeros((h, w))
    colour = np.zeros((h, w, 3))
    for layer_alpha, layer_colour in layers:
        out = layer_alpha + alpha * (1.0 - layer_alpha)
        colour = (layer_colour * layer_alpha[:, :, None] + colour * (alpha * (1.0 - layer_alpha))[:, :, None]) / np.maximum(out, 1e-4)[:, :, None]
        alpha = out
    height = -(depth ** 0.9) * radius + 0.25 * radius * smoothstep(1.9, 1.15, edge) * (1.0 - core) * patches - 0.5 * radius * (pitsmask + 0.3 * flakes)
    rough = np.full((h, w), 0.92) - 0.1 * lip
    return np.clip(colour, 0, 1), np.clip(alpha, 0, 1), {"normal": normal_from_height(height, 1.3), "roughness": np.round(rough * 255.0)}


def wall_crack(rng, h, w):
    lines = fracture_with_branches(rng, (w * (0.35 + 0.3 * rng.random()), 2 * SCALE), np.pi / 2 + rng.normal(0, 0.12), h * 1.25, 2.6, 4, 16)
    return crack_picture(rng, h, w, lines)


def hairline_cracks(rng, h, w):
    lines = []
    for k in range(3):
        start = (w * (0.1 + 0.8 * rng.random()), h * (0.05 + 0.25 * rng.random()))
        lines += fracture_with_branches(rng, start, 0.35 * np.pi + 0.3 * np.pi * rng.random() + k * 0.4, h * 1.1, 1.4, 2, 8)
    return crack_picture(rng, h, w, lines, dirt=0.2)


def floor_crack(rng, h, w):
    lines = fracture_with_branches(rng, (2 * SCALE, h * (0.35 + 0.3 * rng.random())), rng.normal(0, 0.1), w * 1.25, 2.8, 4, 16)
    return crack_picture(rng, h, w, lines, lip_tint=(0.7, 0.69, 0.67))


def leak_streaks(rng, h, w):
    x, y = grid(h, w)
    alpha = np.zeros((h, w))
    for k in range(6):
        centre = 0.1 + 0.8 * (k + rng.random() * 0.7) / 6.0
        width = 0.004 + 0.008 * rng.random()
        length = 0.3 + 0.65 * rng.random() ** 0.8
        run = np.clip(y / length, 0.0, 1.0)
        thin = width * (1.0 - 0.6 * run)
        across = np.abs(x - centre - waver(rng, h, 0.015))
        along = smoothstep(0.0, 0.05, y) * (1.0 - smoothstep(0.9, 1.0, y / length))
        body = np.exp(-((across / thin) ** 2)) * (0.3 + 0.35 * rng.random())
        rim = np.exp(-(((across - thin) / 0.0016) ** 2)) * 0.2
        alpha = np.maximum(alpha, (body + rim) * along)
    alpha += 0.15 * np.exp(-((y / 0.1) ** 2)) * fbm(rng, h, w, 8, 3)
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


# Wraps a draw function of a stain so its edge is uneven and speckled instead of a smooth blob, its middle is darker and
# its roughness is the given value (low for wet or oily). bump makes a small normal map from the opacity.
def stain(function, rough, bump=0.0, edges=True):
    def draw_stain(rng, h, w):
        colour, alpha = function(rng, h, w)
        if not edges:
            fine = fbm(rng, h, w, 90, 3)
            grained = np.clip(alpha * (0.85 + 0.3 * fine), 0.0, 1.0)
            return colour, grained, {"roughness": np.round(np.full((h, w), rough) * 255.0)}
        erode = fbm(rng, h, w, 20, 5)
        fine = fbm(rng, h, w, 90, 3)
        ragged = np.clip(alpha * (0.65 + 0.7 * erode), 0.0, 1.0)
        shaped = smoothstep(0.08, 0.30, ragged) * np.clip(alpha * 1.6, 0.0, 1.0) * (0.8 + 0.2 * fine)
        speckle = (fine > 0.68) * smoothstep(0.02, 0.2, alpha) * 0.45
        shaped = np.clip(np.maximum(shaped, speckle * (1.0 - smoothstep(0.5, 0.9, alpha))), 0.0, 1.0)
        colour = np.clip(colour * (1.0 - 0.3 * shaped)[:, :, None] * (0.85 + 0.3 * erode)[:, :, None], 0.0, 1.0)
        extras = {"roughness": np.round(np.full((h, w), rough) * 255.0)}
        if bump:
            extras["normal"] = normal_from_height(shaped * fine * bump * SCALE)
        return colour, shaped, extras
    return draw_stain


# id, name, category, width, height, draw function, seed
DECALS = [
    ("decal_damp_patch", "Damp patch", "stain", 1.0, 0.8, stain(damp_patch, 0.35)),
    ("decal_water_stain", "Water stain", "stain", 0.9, 0.9, stain(water_stain, 0.8, edges=False)),
    ("decal_rust_streak", "Rust streak", "stain", 0.3, 1.2, stain(rust_streak, 0.85, 0.6)),
    ("decal_oil_stain", "Oil stain", "stain", 0.8, 0.6, stain(oil_stain, 0.12)),
    ("decal_wall_crack", "Wall crack", "crack", 0.5, 1.2, wall_crack),
    ("decal_hairline_cracks", "Hairline cracks", "crack", 0.9, 0.9, hairline_cracks),
    ("decal_floor_crack", "Floor crack", "crack", 1.2, 0.5, floor_crack),
    ("decal_leak_streaks", "Leak streaks", "leak", 0.8, 1.0, stain(leak_streaks, 0.45)),
    ("decal_ceiling_leak", "Ceiling leak", "leak", 1.0, 1.0, stain(ceiling_leak, 0.5)),
    ("decal_ground_dirt", "Ground dirt", "dirt", 1.6, 0.5, stain(ground_dirt, 0.95)),
    ("decal_soot", "Soot", "dirt", 0.9, 1.2, stain(soot, 0.97)),
    ("decal_moss_patch", "Moss patch", "dirt", 0.8, 0.6, stain(moss_patch, 0.9, 1.5)),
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
    drawn = function(rng, h, w)
    colour, alpha = drawn[0], drawn[1]
    extras = drawn[2] if len(drawn) > 2 else {}
    x, y = grid(h, w)
    edge = np.minimum(np.minimum(x, 1.0 - x), np.minimum(y, 1.0 - y))
    alpha = alpha * smoothstep(0.0, 0.03, edge)
    folder = os.path.join(HERE, decal_id)
    if os.path.isdir(folder):
        shutil.rmtree(folder)
    os.makedirs(folder)
    write_png(os.path.join(folder, decal_id + "_basecolor.png"), np.round(colour * 255.0))
    write_png(os.path.join(folder, decal_id + "_opacity.png"), np.round(alpha * 255.0))
    maps = {"base_color": decal_id + "_basecolor.png", "opacity": decal_id + "_opacity.png"}
    for channel in ("normal", "roughness"):
        if channel in extras:
            maps[channel] = "%s_%s.png" % (decal_id, channel)
            write_png(os.path.join(folder, maps[channel]), extras[channel])
    source = {"format": "plynth-material-source", "version": 1, "id": decal_id, "name": name,
              "groups": ["decal", category], "tags": ["decal", category], "class": "other",
              "tile_size": {"width": width, "height": height},
              "maps": maps, "normal": "opengl", "license": "cc0"}
    with open(os.path.join(folder, "material.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(source, handle, indent=2)
        handle.write("\n")
    print("drew %s (%d x %d)" % (decal_id, w, h))


if __name__ == "__main__":
    wanted = sys.argv[1:]
    for index, entry in enumerate(DECALS):
        if not wanted or entry[0] in wanted:
            draw(entry, index)
