import os
import shutil
import struct
import tempfile
import zlib

import unreal

from .. import importing, master, night, pngs, texture_settings, ue
from ..context import value_hash
from ..errors import LinkError
from ..parameters import (DEFAULT_DETAIL_NORMAL, DEFAULT_NOISE, DEFAULT_TEXTURES, MASTER_NAME, detail_normal_values,
                          noise_values)
from ..registry import step

# The tag that marks a shared library asset; the master's value is "master" (core EngineLibrary.h).
TAG_LIBRARY = "PlynthLibrary"
LIBRARY_MASTER = "master"


# Makes the project's one master material and its default textures in Library/Master, and the night collection it
# reads, when they are missing or out of date. The master is shared by every building, so it is not tagged as one
# building's and cleanup never sees it. Runs before the library meshes, whose materials need it.
@step("master", 51, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    ue.make_folder(ctx.master_folder)
    defaults = default_textures(ctx)
    ctx.parents["master"] = master_material(ctx, defaults, night.ensure_mpc(ctx))


# Records what happened to a shared asset and tags it as a library asset.
def claim_shared(ctx, asset, path, action, source_hash=None):
    ctx.expected.add(path)
    if action in ("created", "updated"):
        ue.set_tag(asset, TAG_LIBRARY, LIBRARY_MASTER)
        ue.set_tag(asset, ue.TAG_JOB, ctx.job["job_id"])
        if source_hash is not None:
            ue.set_tag(asset, ue.TAG_SOURCE, source_hash)
    ctx.result.asset(path, ue.kind_of(asset), action)


# Writes a grey noise picture as an 8 bit RGB PNG file.
def write_noise(path, size, seed):
    values = noise_values(size, seed)
    write_rgb(path, size, [(value, value, value) for value in values])


# Writes the detail normal picture as an 8 bit RGB PNG file.
def write_detail_normal(path, size, seed, strength):
    write_rgb(path, size, detail_normal_values(size, seed, strength))


# Writes size by size colours, row by row, as an 8 bit RGB PNG file.
def write_rgb(path, size, colours):
    rows = []
    for y in range(size):
        row = bytearray(b"\x00")
        for colour in colours[y * size:(y + 1) * size]:
            row += bytes(colour)
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n")
        handle.write(pngs.chunk(b"IHDR", header))
        handle.write(pngs.chunk(b"IDAT", zlib.compress(b"".join(rows), 9)))
        handle.write(pngs.chunk(b"IEND", b""))


# Returns what to make for each default texture: role, name, fingerprint, channel, sRGB and color (None for
# the noise and the detail normal, which are drawn).
def default_plan():
    plan = []
    for role, (name, rgb, channel, srgb) in DEFAULT_TEXTURES.items():
        plan.append((role, name, value_hash("default texture", rgb, channel, srgb), channel, srgb, rgb))
    plan.append((DEFAULT_NOISE["role"], DEFAULT_NOISE["name"], value_hash("default noise", DEFAULT_NOISE),
                 DEFAULT_NOISE["channel"], DEFAULT_NOISE["srgb"], None))
    plan.append((DEFAULT_DETAIL_NORMAL["role"], DEFAULT_DETAIL_NORMAL["name"],
                 value_hash("default detail normal", DEFAULT_DETAIL_NORMAL), DEFAULT_DETAIL_NORMAL["channel"],
                 DEFAULT_DETAIL_NORMAL["srgb"], None))
    return plan


# Sets a default texture's compression for its role. The height default is grey scale, to match the height sampler.
def apply_default_settings(asset, role, channel, srgb):
    if role == "height":
        grey = ue.enum_value("TextureCompressionSettings", "TC_GRAYSCALE")
        if grey is not None:
            ue.try_set(asset, "compression_settings", grey)
        ue.try_set(asset, "srgb", False)
        return
    texture_settings.apply(asset, channel, srgb)


# Makes the small default textures the master's samplers start with and returns them by role.
def default_textures(ctx):
    made = {}
    scratch = None
    try:
        for role, name, source_hash, channel, srgb, rgb in default_plan():
            path = ctx.master_folder + "/" + name
            asset = ue.load(path)
            if ctx.unchanged(asset, source_hash):
                claim_shared(ctx, asset, path, "unchanged")
            else:
                if scratch is None:
                    scratch = tempfile.mkdtemp(prefix="plynth_unreal_")
                filename = os.path.join(scratch, name + ".png")
                if role == DEFAULT_DETAIL_NORMAL["role"]:
                    write_detail_normal(filename, DEFAULT_DETAIL_NORMAL["size"], DEFAULT_DETAIL_NORMAL["seed"],
                                        DEFAULT_DETAIL_NORMAL["strength"])
                elif rgb is None:
                    write_noise(filename, DEFAULT_NOISE["size"], DEFAULT_NOISE["seed"])
                else:
                    pngs.write_solid(filename, rgb)
                action = "created" if asset is None else "updated"
                asset = importing.import_texture(filename, ctx.master_folder, name)
                apply_default_settings(asset, role, channel, srgb)
                claim_shared(ctx, asset, path, action, source_hash)
            made[role] = asset
    finally:
        if scratch is not None:
            shutil.rmtree(scratch, ignore_errors=True)
    return made


# Returns the master material, made or rebuilt when it is missing or its key changed (graph, virtual textures,
# shading model mode, whether the night collection is there).
def master_material(ctx, defaults, collection=None):
    path = ctx.master_folder + "/" + MASTER_NAME
    mode = master.MODE_OVERRIDE if master.override_available() else master.MODE_EXPRESSION
    source_hash = master.master_key(value_hash, mode, collection is not None)
    material = ue.load(path)
    if ctx.unchanged(material, source_hash) and isinstance(material, unreal.Material):
        claim_shared(ctx, material, path, "unchanged")
        return material
    action = "created" if material is None else "updated"
    if material is None:
        tools = unreal.AssetToolsHelpers.get_asset_tools()
        material = tools.create_asset(MASTER_NAME, ctx.master_folder, unreal.Material, unreal.MaterialFactoryNew())
    if not isinstance(material, unreal.Material):
        raise LinkError("material_failed", "Unreal Engine could not make the material %s." % path)
    clear_graph(material)
    master.set_usages(material)
    problems = master.build_graph(material, defaults, mode, collection)
    claim_shared(ctx, material, path, action, source_hash)
    ue.set_tag(material, master.TAG_MASTER_PROBLEMS, ",".join(problems))
    ue.set_tag(material, master.TAG_SHADING_MODE, mode)
    for problem in problems:
        ue.warn("the master material could not build the %s feature; its switch does nothing" % problem)
    return material


# The most delete calls clear_graph makes before it gives up.
CLEAR_TRIES = 32


# Removes every expression of a material. The engine's delete call removes only about half of them each time (seen in
# 5.8: 385 nodes left 192), and a master rebuilt over the rest does not compile, so it is called until none is left.
def clear_graph(material):
    library = unreal.MaterialEditingLibrary
    for _ in range(CLEAR_TRIES):
        library.delete_all_material_expressions(material)
        if library.get_num_material_expressions(material) == 0:
            return
    raise LinkError("material_failed", "Unreal Engine could not clear the old graph of %s to make it again."
                    % material.get_name())
