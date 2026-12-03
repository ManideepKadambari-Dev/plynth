r"""Draws the sample materials of Plynth into the folders next to this file.

Run it with Blender in the background. First point all five user variables at a private folder, so the run
cannot touch your own Blender settings or add-ons (PowerShell):
    $p = "$env:TEMP\plynth-blender-private"
    foreach ($d in "", "config", "scripts", "extensions", "datafiles") { New-Item -ItemType Directory -Force "$p\$d" | Out-Null }
    $env:BLENDER_USER_RESOURCES = $p
    $env:BLENDER_USER_CONFIG = "$p\config"
    $env:BLENDER_USER_SCRIPTS = "$p\scripts"
    $env:BLENDER_USER_EXTENSIONS = "$p\extensions"
    $env:BLENDER_USER_DATAFILES = "$p\datafiles"
Then:
    blender --background --factory-startup --python samples/materials/make_sample_materials.py
    blender --background --factory-startup --python samples/materials/make_sample_materials.py -- white_paint

Ids after "--" draw only those materials; without them every material is drawn again.

It draws only white_paint, brushed_steel and clear_glass, from numbers (tileable noise). White paint and brushed
steel get a full set: colour, normal, roughness, occlusion and height, and brushed steel a metallic map too.
Clear glass has no maps, only values. The output is the same every time. The other samples are scanned CC0 sets
from Poly Haven, listed in README.md, and are not drawn here.
Naming ids after "--" that are not drawn does nothing, and a drawn folder is replaced in full.
"""
import json
import os
import shutil
import sys

import bpy
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "blender"))

from plynth.materials import write_png  # noqa: E402


# Returns a smooth 0 to 1 step between two edges.
def smoothstep(low, high, value):
    t = np.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


# Returns tileable value noise of height x width pixels from a lattice of cells_y x cells_x random values.
def value_noise(rng, height, width, cells_y, cells_x):
    lattice = rng.rand(cells_y, cells_x)
    y = np.arange(height) * cells_y / height
    x = np.arange(width) * cells_x / width
    y0 = np.floor(y).astype(int)
    x0 = np.floor(x).astype(int)
    fy = smoothstep(0, 1, y - y0)[:, None]
    fx = smoothstep(0, 1, x - x0)[None, :]
    y1 = (y0 + 1) % cells_y
    x1 = (x0 + 1) % cells_x
    y0 %= cells_y
    x0 %= cells_x
    top = lattice[y0][:, x0] * (1 - fx) + lattice[y0][:, x1] * fx
    bottom = lattice[y1][:, x0] * (1 - fx) + lattice[y1][:, x1] * fx
    return top * (1 - fy) + bottom * fy


# Returns tileable noise from several octaves, 0 to 1.
def fbm(rng, size, cells_y, cells_x=None, octaves=4):
    cells_x = cells_x or cells_y
    total = np.zeros((size, size))
    weight = 1.0
    norm = 0.0
    for octave in range(octaves):
        factor = 2 ** octave
        total += weight * value_noise(rng, size, size, cells_y * factor, cells_x * factor)
        norm += weight
        weight *= 0.5
    return total / norm


# Turns floats 0 to 1 into bytes.
def to_bytes(values):
    return np.clip(np.rint(np.asarray(values) * 255.0), 0, 255).astype(np.uint8)


# Writes an RGB PNG from floats 0 to 1.
def save_rgb(path, rgb):
    write_png(path, to_bytes(rgb))


# Writes a one channel grey PNG from a plane of floats 0 to 1.
def save_grey(path, plane):
    write_png(path, to_bytes(plane)[:, :, None])


# Returns a plane of floats stretched to cover 0 to 1.
def stretch(plane):
    return (plane - plane.min()) / (plane.max() - plane.min())


# Returns an OpenGL normal map (RGB floats 0 to 1) from a tileable height plane. strength is the slope of a
# height step of 1 over one pixel.
def normal_from_height(height, strength):
    slope_x = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5 * strength
    slope_y = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5 * strength
    normal = np.stack([-slope_x, slope_y, np.ones_like(height)], axis=2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    return normal * 0.5 + 0.5


# Brushed steel: a tile 0.5 m square of fine horizontal streaks.
def brushed_steel(folder):
    size = 512
    rng = np.random.RandomState(53)
    streak = fbm(rng, size, 120, 2, 3)
    fine = fbm(rng, size, 200, 4, 2)
    tone = 0.6 * streak + 0.4 * fine
    grey = 0.58 + 0.12 * tone
    color = np.stack([grey, grey * 1.01, grey * 1.03], axis=2)
    roughness = 0.22 + 0.22 * tone
    save_rgb(os.path.join(folder, "brushed_steel_basecolor.png"), np.clip(color, 0, 1))
    save_grey(os.path.join(folder, "brushed_steel_roughness.png"), roughness)
    height = stretch(0.5 * tone + 0.5 * fine)
    save_rgb(os.path.join(folder, "brushed_steel_normal.png"), normal_from_height(height, 2.5))
    save_grey(os.path.join(folder, "brushed_steel_metallic.png"), 0.96 + 0.04 * tone)
    save_grey(os.path.join(folder, "brushed_steel_ao.png"), 0.97 + 0.03 * smoothstep(0.3, 0.7, streak))
    save_grey(os.path.join(folder, "brushed_steel_height.png"), height)


# White wall paint: a faint mottled off white.
def white_paint(folder):
    size = 512
    rng = np.random.RandomState(61)
    soft = fbm(rng, size, 6, 6, 4)
    fine = fbm(rng, size, 64, 64, 2)
    tone = 0.93 + 0.025 * soft + 0.012 * fine
    color = np.stack([tone, tone * 0.995, tone * 0.98], axis=2)
    save_rgb(os.path.join(folder, "paint.png"), color)
    height = stretch(0.6 * fine + 0.4 * soft)
    save_rgb(os.path.join(folder, "paint_normal.png"), normal_from_height(height, 1.5))
    save_grey(os.path.join(folder, "paint_roughness.png"), 0.9 + 0.03 * (fine - 0.5))
    save_grey(os.path.join(folder, "paint_ao.png"), 0.97 + 0.03 * smoothstep(0.35, 0.65, soft))
    save_grey(os.path.join(folder, "paint_height.png"), height)


# Clear glass has no images, only values in material.json.
def clear_glass(folder):
    pass


# Each material: its drawing function and what material.json says.
MATERIALS = [
    ("white_paint", white_paint, {
        "name": "White paint", "groups": ["wall", "ceiling"], "tags": ["paint", "smooth", "white"], "class": "plaster",
        "tile_size": {"width": 1.0, "height": 1.0},
        "maps": {"base_color": "paint.png", "normal": "paint_normal.png", "roughness": "paint_roughness.png",
                 "occlusion": "paint_ao.png", "height": "paint_height.png"}, "normal": "opengl"}),
    ("brushed_steel", brushed_steel, {
        "name": "Brushed steel", "groups": ["metal"], "tags": ["metal", "steel"], "class": "metal",
        "tile_size": {"width": 0.5, "height": 0.5},
        "maps": {"base_color": "brushed_steel_basecolor.png", "normal": "brushed_steel_normal.png",
                 "roughness": "brushed_steel_roughness.png", "metallic": "brushed_steel_metallic.png",
                 "occlusion": "brushed_steel_ao.png", "height": "brushed_steel_height.png"}, "normal": "opengl"}),
    ("clear_glass", clear_glass, {
        "name": "Clear glass", "groups": ["glass"], "tags": ["clear", "glass"], "class": "glass",
        "tile_size": {"width": 1.0, "height": 1.0}, "base_color_value": [0.82, 0.9, 0.93],
        "values": {"roughness": 0.05, "opacity": 0.2}}),
]


# Draws every sample into its own folder with its material.json.
def main():
    wanted = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    for material_id, draw, info in MATERIALS:
        if wanted and material_id not in wanted:
            continue
        folder = os.path.join(HERE, material_id)
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        draw(folder)
        source = {"format": "plynth-material-source", "version": 1, "id": material_id}
        source.update(info)
        source["license"] = "cc0"
        with open(os.path.join(folder, "material.json"), "w", encoding="utf-8", newline="\n") as handle:
            json.dump(source, handle, indent=2)
            handle.write("\n")
        print("drew", material_id)
    total = sum(os.path.getsize(os.path.join(root, name)) for root, _, files in os.walk(HERE) for name in files)
    print("samples/materials is %.2f MB" % (total / 1048576.0))


if __name__ == "__main__":
    main()
