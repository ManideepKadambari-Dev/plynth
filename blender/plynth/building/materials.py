import os

import bmesh
import bpy

from . import Step, count, report, slot_table
from .. import partial, shading, surfaces
from ..jobs import WorkerError
from ..registry import BUILD_STEPS

ORDER = 80
NEUTRAL_TILE = (1.0, 1.0)
GENERATED = "Generated"
LIGHT_STRIP = "Light_Strip"
# Warm white and 10 W per metre, for a light strip slot in a job without strip lights.
STRIP_COLOUR = (1.0, 0.85, 0.66)
STRIP_POWER = 10.0
WATTS_PER_STRENGTH = 2.0


# Returns the objects the build made, which are the mesh objects with a plynth kind other than items and
# collision meshes. A real copy of a catalog asset keeps its own materials and is left out.
def built_objects():
    return [o for o in bpy.data.objects
            if o.type == "MESH" and "plynth_kind" in o and o["plynth_kind"] not in ("item", "collision")
            and "plynth_asset" not in o]


# Deletes the neutral look images an earlier build wrote into the folder, so only the ones this build
# needs are left. Files with other names are not touched.
def clear_neutral_images(folder):
    for surface in surfaces.LOOKS:
        for channel in shading.CHANNELS:
            path = os.path.join(folder, "%s_%s.png" % (surface, channel))
            try:
                if os.path.isfile(path):
                    os.remove(path)
            except OSError:
                pass


# Makes a Blender material for every slot the built objects use: the library material the slot shows, from its
# image maps, or the neutral look of the slot's surface as constant images written to the textures folder.
# A map that will not load gives material_failed and the neutral look. Only the slots table says which
# material a slot shows, so a library material id is never taken for a slot name. Then every UV is divided
# by the tile size of its material, so a tile is one repeat of the image. The result is kept in ctx.state for
# the materials file, with the tile size of every library material, so the kit uses the size the walls were
# built with.
def run(ctx):
    library = {m["id"]: m for m in ctx.params.get("materials", [])}
    slots = slot_table(ctx)
    objects = partial.own_objects(ctx, built_objects())
    kept = ctx.state.get("kept_materials", {})
    used = []
    for obj in objects:
        for mat in obj.data.materials:
            if mat is not None and mat.name not in used:
                used.append(mat.name)
    folder = os.path.join(ctx.params["output_folder"], ctx.params.get("textures_folder", "textures"))
    try:
        os.makedirs(folder, exist_ok=True)
    except OSError as error:
        raise WorkerError("save_failed", "The textures folder could not be made: %s" % error)
    if not partial.active(ctx):
        clear_neutral_images(folder)
    built = list(ctx.state.get("built_materials", []))
    tiles = dict(ctx.state.get("material_tiles", {}))
    for name in sorted(used):
        if name in kept:
            continue
        mat = bpy.data.materials[name]
        slot = slots.get(name) or unlisted_slot(name)
        entry = library.get(slot["material"]) if slot["material"] else None
        maps = None
        surface = None
        tile = NEUTRAL_TILE
        if entry is not None:
            try:
                maps = {k: (v.replace("\\", "/") if v else None) for k, v in entry["maps"].items()}
                shading.apply_maps(mat, maps)
                tile = (entry["tile_size"]["width"], entry["tile_size"]["height"])
            except shading.MapError as error:
                report(ctx, "material_failed", "warning", "The material %s could not be loaded: %s" % (
                    slot["material"], error), None, None)
                maps = None
        glow = None
        if maps is None and is_light_strip(slot):
            glow = strip_glow(ctx)
            maps = shading.apply_light_strip(mat, folder, *glow)
        if maps is None:
            surface = slot["surface"] if slot["surface"] in surfaces.LOOKS else "Wall_Inside"
            maps = shading.apply_neutral(mat, surface, folder)
        tiles[name] = tile
        entry_out = {
            "name": name,
            "material": slot["material"] if surface is None else None,
            "surface": surface,
            "maps": maps,
            "alpha_mode": "blend" if maps.get("opacity") else "opaque",
        }
        if surface is None:
            entry_out["tile_size"] = {"width": tile[0], "height": tile[1]}
        if glow is not None:
            entry_out["emission"] = emission_of(glow)
        built.append(entry_out)
        count(ctx, "materials")
    scale_uvs(objects, tiles)
    ctx.state["built_materials"] = built
    ctx.state["material_tiles"] = tiles
    listed = ctx.state.get("built_objects", []) + [
        {"name": o.name, "slots": [m.name if m else "" for m in o.data.materials]} for o in objects] + ctx.state.get("item_objects", [])
    ctx.state["built_objects"] = sorted(listed, key=lambda entry: entry["name"])


# Gives objects made after this step (trim, railings) their materials the same way: a slot no earlier object
# used gets its material made now, then the UVs of these objects only are divided by the tile sizes. Before the
# materials step has run it does nothing, since that step will see the objects itself.
def finish_late_objects(ctx, objects):
    if "built_materials" not in ctx.state:
        return
    library = {m["id"]: m for m in ctx.params.get("materials", [])}
    slots = slot_table(ctx)
    tiles = ctx.state.setdefault("material_tiles", {})
    done = {entry["name"] for entry in ctx.state["built_materials"]}
    folder = os.path.join(ctx.params["output_folder"], ctx.params.get("textures_folder", "textures"))
    os.makedirs(folder, exist_ok=True)
    for obj in objects:
        for mat in obj.data.materials:
            if mat is None or mat.name in done:
                continue
            done.add(mat.name)
            slot = slots.get(mat.name) or unlisted_slot(mat.name)
            entry = library.get(slot["material"]) if slot["material"] else None
            maps = None
            surface = None
            tile = NEUTRAL_TILE
            if entry is not None:
                try:
                    maps = {k: (v.replace("\\", "/") if v else None) for k, v in entry["maps"].items()}
                    shading.apply_maps(mat, maps)
                    tile = (entry["tile_size"]["width"], entry["tile_size"]["height"])
                except shading.MapError as error:
                    report(ctx, "material_failed", "warning", "The material %s could not be loaded: %s" % (
                        slot["material"], error), None, None)
                    maps = None
            glow = None
            if maps is None and is_light_strip(slot):
                glow = strip_glow(ctx)
                maps = shading.apply_light_strip(mat, folder, *glow)
            if maps is None:
                surface = slot["surface"] if slot["surface"] in surfaces.LOOKS else "Wall_Inside"
                maps = shading.apply_neutral(mat, surface, folder)
            tiles[mat.name] = tile
            late = {
                "name": mat.name,
                "material": slot["material"] if surface is None else None,
                "surface": surface,
                "maps": maps,
                "alpha_mode": "blend" if maps.get("opacity") else "opaque",
            }
            if glow is not None:
                late["emission"] = emission_of(glow)
            ctx.state["built_materials"].append(late)
            count(ctx, "materials")
    scale_uvs(objects, tiles)
    listed = ctx.state.setdefault("built_objects", [])
    for obj in sorted(objects, key=lambda o: o.name):
        listed.append({"name": obj.name, "slots": [m.name if m else "" for m in obj.data.materials]})
    listed.sort(key=lambda entry: entry["name"])


# Returns the Blender material that puts the library material of one slot override on a placed asset, made once
# for each build slot and kept in ctx.state, or None when the maps do not load (material_failed, and the asset
# keeps its own material). The images use the asset's own UVs, one UV unit is one tile, so the tile size is
# not applied. The material is listed for materials.json with the asset it was first made for.
def item_slot_material(ctx, asset_id, entry):
    made = ctx.state.setdefault("item_materials", {})
    uv_map = ctx.state.get("asset_uv_maps", {}).get((asset_id, entry["slot"]))
    name = entry["build_slot"] if not uv_map else "%s_%s" % (entry["build_slot"], uv_map)
    if name in made:
        return made[name]
    library = {m["id"]: m for m in ctx.params.get("materials", [])}.get(entry["material"])
    made[name] = None
    if library is None:
        return None
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    maps = {k: (v.replace("\\", "/") if v else None) for k, v in library["maps"].items()}
    try:
        shading.apply_maps(mat, maps, uv_map)
    except shading.MapError as error:
        report(ctx, "material_failed", "warning", "The material %s could not be loaded: %s" % (
            entry["material"], error), None, None)
        bpy.data.materials.remove(mat)
        return None
    ctx.state.setdefault("asset_materials", []).append({
        "name": mat.name, "material": entry["material"], "surface": None, "asset": asset_id, "maps": maps,
        "alpha_mode": "blend" if maps.get("opacity") else "opaque", "tile_size": library["tile_size"]})
    made[name] = mat
    return mat


# Returns True for a light strip slot with no material of its own, which gets the built-in light strip look.
def is_light_strip(slot):
    return slot["surface"] == LIGHT_STRIP and not slot["material"]


# Returns the colour and glow strength of the light strip look from the job's strips: their mean colour, warm
# white when there is none, and a strength of one for every 2 W per metre of their mean power.
def strip_glow(ctx):
    floors = ctx.state.get("all_floors") or ctx.params.get("floors", [])
    strips = [light for floor in floors for light in floor.get("strip_lights", [])]
    if not strips:
        return STRIP_COLOUR, STRIP_POWER / WATTS_PER_STRENGTH
    colour = tuple(sum(float(light["colour"][i]) for light in strips) / len(strips) for i in range(3))
    power = sum(float(light["power"]) for light in strips) / len(strips)
    return colour, power / WATTS_PER_STRENGTH


# Returns the emission entry of materials.json for a glow of (colour, strength): the colour that glows and how
# strongly.
def emission_of(glow):
    colour, strength = glow
    return {"colour": [float(c) for c in colour], "strength": float(strength)}


# Returns the entry of a slot the table does not list: no material and the Wall_Inside look, or the Generated
# look for the Generated slot.
def unlisted_slot(name):
    return {"name": name, "material": None, "surface": GENERATED if name == GENERATED else "Wall_Inside"}


# Divides the UVs of every face by the tile size of its material.
def scale_uvs(objects, tiles):
    for obj in objects:
        names = [m.name if m else None for m in obj.data.materials]
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        uv = bm.loops.layers.uv.get("UVMap")
        if uv is not None:
            for face in bm.faces:
                width, height = tiles.get(names[face.material_index], NEUTRAL_TILE)
                for loop in face.loops:
                    loop[uv].uv = (loop[uv].uv.x / width, loop[uv].uv.y / height)
            bm.to_mesh(obj.data)
        bm.free()


BUILD_STEPS.register("materials", Step(ORDER, "Applying materials", run))
