import os

import bmesh
import bpy

from . import Step, count, report, slot_table
from . import uv_placement
from .. import partial, shading, surfaces
from ..exporting import part_rules
from ..jobs import WorkerError
from ..registry import BUILD_STEPS

ORDER = 80
NEUTRAL_TILE = (1.0, 1.0)
GENERATED = "Generated"
LIGHT_STRIP = "Light_Strip"
LIGHT_BULB = "Light_Bulb"
# Warm white and the Blender watts per metre of a 300 lm a metre strip (core LightOutput.h), for a light strip slot in
# a job without strip lights.
STRIP_COLOUR = (1.0, 0.85, 0.66)
STRIP_POWER = 22.5
# Warm white and the Blender watts of an 800 lm bulb, for a light bulb slot in a job without spot lights.
BULB_COLOUR = (1.0, 0.9, 0.8)
BULB_POWER = 60.0
WATTS_PER_STRENGTH = 2.0
SHORTEST_STRIP = 1e-6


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
    placements = dict(ctx.state.get("material_placements", {}))
    for name in sorted(used):
        if name in kept:
            continue
        mat = bpy.data.materials[name]
        slot = slots.get(name) or unlisted_slot(name)
        entry = library.get(slot["material"]) if slot["material"] else None
        maps = None
        surface = None
        values = None
        tile = NEUTRAL_TILE
        if entry is not None:
            try:
                maps = {k: (v.replace("\\", "/") if v else None) for k, v in entry["maps"].items()}
                values = entry.get("surface")
                shading.apply_maps(mat, maps, None, values)
                tile = (entry["tile_size"]["width"], entry["tile_size"]["height"])
            except shading.MapError as error:
                report(ctx, "material_failed", "warning", "The material %s could not be loaded: %s" % (
                    slot["material"], error), None, None)
                maps = None
        glow = None
        if maps is None and is_glowing(slot):
            glow = glow_of(ctx, slot)
            maps = shading.apply_light_strip(mat, folder, *glow, name=slot["surface"])
        if maps is None:
            surface = slot["surface"] if slot["surface"] in surfaces.LOOKS else "Wall_Inside"
            maps = shading.apply_neutral(mat, surface, folder)
            values = None
        tiles[name] = tile
        if surface is None and glow is None:
            note_placement(placements, name, entry)
        entry_out = {
            "name": name,
            "material": slot["material"] if surface is None else None,
            "surface": surface,
            "maps": maps,
            "alpha_mode": "blend" if maps.get("opacity") else "opaque",
        }
        if surface is None:
            entry_out["tile_size"] = {"width": tile[0], "height": tile[1]}
            add_placement(entry_out, placements.get(name))
        if glow is not None:
            entry_out["emission"] = emission_of(glow)
        add_extra_values(entry_out, maps, values)
        mark_glass(entry_out, mat)
        built.append(entry_out)
        count(ctx, "materials")
    scale_uvs(objects, tiles, placements, surface_entries(ctx))
    ctx.state["built_materials"] = built
    ctx.state["material_tiles"] = tiles
    ctx.state["material_placements"] = placements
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
    placements = ctx.state.setdefault("material_placements", {})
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
            values = None
            tile = NEUTRAL_TILE
            if entry is not None:
                try:
                    maps = {k: (v.replace("\\", "/") if v else None) for k, v in entry["maps"].items()}
                    values = entry.get("surface")
                    shading.apply_maps(mat, maps, None, values)
                    tile = (entry["tile_size"]["width"], entry["tile_size"]["height"])
                except shading.MapError as error:
                    report(ctx, "material_failed", "warning", "The material %s could not be loaded: %s" % (
                        slot["material"], error), None, None)
                    maps = None
            glow = None
            if maps is None and is_glowing(slot):
                glow = glow_of(ctx, slot)
                maps = shading.apply_light_strip(mat, folder, *glow, name=slot["surface"])
            if maps is None:
                surface = slot["surface"] if slot["surface"] in surfaces.LOOKS else "Wall_Inside"
                maps = shading.apply_neutral(mat, surface, folder)
                values = None
            tiles[mat.name] = tile
            if surface is None and glow is None:
                note_placement(placements, mat.name, entry)
            late = {
                "name": mat.name,
                "material": slot["material"] if surface is None else None,
                "surface": surface,
                "maps": maps,
                "alpha_mode": "blend" if maps.get("opacity") else "opaque",
            }
            if surface is None:
                add_placement(late, placements.get(mat.name))
            if glow is not None:
                late["emission"] = emission_of(glow)
            add_extra_values(late, maps, values)
            mark_glass(late, mat)
            ctx.state["built_materials"].append(late)
            count(ctx, "materials")
    scale_uvs(objects, tiles, placements, surface_entries(ctx))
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
    values = library.get("surface")
    try:
        shading.apply_maps(mat, maps, uv_map, values)
    except shading.MapError as error:
        report(ctx, "material_failed", "warning", "The material %s could not be loaded: %s" % (
            entry["material"], error), None, None)
        bpy.data.materials.remove(mat)
        return None
    listed = {
        "name": mat.name, "material": entry["material"], "surface": None, "asset": asset_id, "maps": maps,
        "alpha_mode": "blend" if maps.get("opacity") else "opaque", "tile_size": library["tile_size"]}
    add_extra_values(listed, maps, values)
    mark_glass(listed, mat)
    ctx.state.setdefault("asset_materials", []).append(listed)
    made[name] = mat
    return mat


# Adds "glass": true to a materials.json entry whose Blender material carries the plynth_glass mark the import
# gives glass, so the export can treat it as glass. Nothing is added for any other material.
def mark_glass(entry, mat):
    if mat is not None and mat.get("plynth_glass"):
        entry["glass"] = True


# Returns True for a light strip slot with no material of its own, which gets the built-in light strip look.
def is_light_strip(slot):
    return slot["surface"] == LIGHT_STRIP and not slot["material"]


# Returns True for a light strip or light bulb slot with no material of its own: both get a glowing built-in look.
def is_glowing(slot):
    return slot["surface"] in (LIGHT_STRIP, LIGHT_BULB) and not slot["material"]


# Returns the glow of a glowing slot: the strips' for a light strip, the lamps' for a light bulb.
def glow_of(ctx, slot):
    return bulb_glow(ctx) if slot["surface"] == LIGHT_BULB else strip_glow(ctx)


# Returns the colour and glow strength of the light bulb look from the job's lamps (spot lights, which hold the
# downlights, bare bulbs and the lights of lamp assets, and light markers): their mean colour, warm white when there is
# none, and a strength of one for every 2 W of their mean power.
def bulb_glow(ctx):
    floors = ctx.state.get("all_floors") or ctx.params.get("floors", [])
    lamps = [(light["colour"], light["power"]) for floor in floors for light in floor.get("spot_lights", [])]
    lamps += [(light["color"], light["power"]) for floor in floors for light in floor.get("lights", [])]
    if not lamps:
        return BULB_COLOUR, BULB_POWER / WATTS_PER_STRENGTH
    colour = tuple(sum(float(light[0][i]) for light in lamps) / len(lamps) for i in range(3))
    power = sum(float(light[1]) for light in lamps) / len(lamps)
    return colour, power / WATTS_PER_STRENGTH


# Returns the colour and glow strength of the light strip look from the job's strips: their mean colour, warm
# white when there is none, and a strength of one for every 2 W per metre of their mean power per metre.
def strip_glow(ctx):
    floors = ctx.state.get("all_floors") or ctx.params.get("floors", [])
    strips = [light for floor in floors for light in floor.get("strip_lights", [])]
    if not strips:
        return STRIP_COLOUR, STRIP_POWER / WATTS_PER_STRENGTH
    colour = tuple(sum(float(light["colour"][i]) for light in strips) / len(strips) for i in range(3))
    power = sum(per_metre(light) for light in strips) / len(strips)
    return colour, power / WATTS_PER_STRENGTH


# Returns the watts per metre of a strip piece: its power over its length, or its power when it has no length.
def per_metre(light):
    start, end = light.get("start"), light.get("end")
    length = sum((float(end[i]) - float(start[i])) ** 2 for i in range(3)) ** 0.5 if start and end else 0.0
    return float(light["power"]) / length if length > SHORTEST_STRIP else float(light["power"])


# Returns the emission entry of materials.json for a glow of (colour, strength): the colour that glows and how
# strongly.
def emission_of(glow):
    colour, strength = glow
    return {"colour": [float(c) for c in colour], "strength": float(strength)}


# Adds to a materials.json entry the numbers that go with its extra maps ("surface_values") and, for an emission
# map, the glow ("emission": white at the emission strength). Nothing is added for a material without extra maps.
def add_extra_values(entry, maps, values):
    if not any(maps.get(channel) for channel in shading.EXTRA_CHANNELS):
        return
    if values:
        entry["surface_values"] = dict(values)
    if maps.get("emission"):
        strength = float((values or {}).get("emission_strength", 1.0))
        entry["emission"] = {"colour": [1.0, 1.0, 1.0], "strength": strength}


# Returns the entry of a slot the table does not list: no material and the Wall_Inside look, or the Generated
# look for the Generated slot.
def unlisted_slot(name):
    return {"name": name, "material": None, "surface": GENERATED if name == GENERATED else "Wall_Inside"}


# Keeps the placement of a library material that loaded under its Blender material name, when it has one.
def note_placement(placements, name, entry):
    found = uv_placement.material_placement(entry)
    if found is not None:
        placements[name] = found
    else:
        placements.pop(name, None)


# Writes a material's placement into its materials.json entry, only when it has one.
def add_placement(entry_out, found):
    if found is not None:
        entry_out["uv_offset"] = [found[0], found[1]]
        entry_out["uv_rotation"] = found[2]


# Returns the job's surface placements that core could tie to faces, by object name: each with its match, its
# placement and its tile size. Empty when the job has none.
def surface_entries(ctx):
    found = {}
    for entry in ctx.params.get("surface_uvs") or []:
        if not entry.get("object"):
            continue
        placement, tile = uv_placement.surface_change(entry)
        found.setdefault(entry["object"], []).append(
            {"name": entry["slot"], "match": entry.get("match") or {}, "placement": placement, "tile": tile})
    return found


# Reads one integer face attribute of a mesh as a list, or returns None when the mesh has none.
def face_ints(mesh, name):
    attribute = mesh.attributes.get(name)
    if attribute is None or attribute.domain != "FACE" or attribute.data_type != "INT":
        return None
    values = [0] * len(mesh.polygons)
    attribute.data.foreach_get("value", values)
    return values


# Turns face indexes into names through the list an object keeps beside them; None where there is none.
def face_names(indexes, names, count_faces):
    if indexes is None or names is None:
        return [None] * count_faces
    names = list(names)
    return [names[i] if 0 <= i < len(names) else None for i in indexes]


# Returns the surface entry each face of an object takes, by the rules of the export's part slots, or None for a
# face no entry takes.
def face_surfaces(obj, entries, slot_names):
    mesh = obj.data
    total = len(mesh.polygons)
    walls = face_names(face_ints(mesh, "plynth_wall"), obj.get("plynth_walls"), total)
    rooms = face_names(face_ints(mesh, "plynth_room"), obj.get("plynth_rooms"), total)
    codes = face_ints(mesh, "plynth_side") or [-1] * total
    openings = face_names(face_ints(mesh, "plynth_opening"), obj.get("plynth_openings"), total)
    roof_faces = face_ints(mesh, "plynth_roof_face") or [None] * total
    sides = part_rules.effective_sides(walls, codes, rooms)
    lookup = part_rules.index_entries(entries)
    chosen = []
    for index, polygon in enumerate(mesh.polygons):
        slot = slot_names[polygon.material_index] if 0 <= polygon.material_index < len(slot_names) else None
        picked = part_rules.pick(lookup, walls[index], sides[index], openings[index], roof_faces[index], slot or "")
        chosen.append(entries[picked] if picked >= 0 else None)
    return chosen


# Divides the UVs of every face by the tile size of its material. A face whose material or surface has a texture
# placement (placements by material name, surfaces by object name from surface_entries) has it applied first.
def scale_uvs(objects, tiles, placements=None, surfaces=None):
    placements = placements or {}
    surfaces = surfaces or {}
    for obj in objects:
        names = [m.name if m else None for m in obj.data.materials]
        entries = surfaces.get(obj.name)
        chosen = face_surfaces(obj, entries, names) if entries else None
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        uv = bm.loops.layers.uv.get("UVMap")
        if uv is not None:
            for index, face in enumerate(bm.faces):
                name = names[face.material_index]
                width, height = tiles.get(name, NEUTRAL_TILE)
                material = placements.get(name)
                surface = chosen[index] if chosen else None
                if material is None and surface is None:
                    for loop in face.loops:
                        loop[uv].uv = (loop[uv].uv.x / width, loop[uv].uv.y / height)
                    continue
                tile = uv_placement.face_tile((width, height), surface["tile"] if surface else None)
                moved = surface["placement"] if surface else None
                for loop in face.loops:
                    loop[uv].uv = uv_placement.place(loop[uv].uv.x, loop[uv].uv.y, tile, material, moved)
            bm.to_mesh(obj.data)
        bm.free()


BUILD_STEPS.register("materials", Step(ORDER, "Applying materials", run))
