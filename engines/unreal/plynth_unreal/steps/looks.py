import glob
import json
import os

import unreal

from .. import assembly, components, copy_values, facts, importing, instance_plan, interior_floors, kept, looks, shared_content, texture_settings, ue
from .. import user_slots
from .. import openings_near as near
from .. import blueprint_plan as bp
from ..context import file_hash
from ..errors import LinkError
from ..materials_file import description_of, is_decal_key
from ..master import TAG_SHADING_MODE
from ..registry import step
from . import blueprint as blueprint_step
from . import instances as instance_step
from . import packed_level as packed_step

INTERIORS_FORMAT = "plynth-interiors"
INTERIORS_VERSION = 1
INTERIORS_SUFFIX = "_interiors.json"
# The slot of the back plane that closes a window of the exterior-only version (issue 256); fake interiors show the
# rooms there too.
BACK_SLOT = "Window_Back"
# The asset name ending of each material version.
VERSION_SUFFIX = {looks.FAR: "_Far", looks.INTERIOR: "_Interior", looks.KIT: "_Kit"}


# Says whether this Unreal measures draw distances to the edge of a component instead of its middle.
def draws_to_edge():
    try:
        return bool(unreal.SystemLibrary.get_console_variable_bool_value("r.DistanceCullToSphereEdge"))
    except Exception:
        return False


# Gives the building's components this send's looks before the Blueprint is written: the Blueprint's variation as
# custom primitive data (issue 245), shared kit pieces their tiling (the kit's UVs are in metres), a far opaque twin
# of every component with glass when far glass is on (issue 253), or the interior windows when fake interiors are on
# (issue 257). The material versions these need are made as instances of the master next to the others.
@step("looks", 86, "material_failed")
def run(ctx):
    found = looks.read(ctx.job)
    if not ctx.pack:
        found["far_glass"] = None
        found["fake_interiors"] = False
    interiors = import_interiors(ctx) if found["fake_interiors"] else None
    if interiors is None:
        found["fake_interiors"] = False
    ctx.looks = found
    entries = dict((entry["key"], entry) for entry in (ctx.doc or {}).get("materials", [])) if ctx.pack else {}

    # Says a materials file key is see-through glass.
    def is_glass(key):
        entry = entries.get(key)
        return entry is not None and description_of(entry)["overrides"]["blend"] == "translucent"

    # Says a materials file key shows differently on a shared kit piece.
    def needs_kit(key):
        entry = entries.get(key)
        return entry is not None and instance_plan.kit_tiling(entry) is not None

    back = ctx.slot_key(BACK_SLOT) if ctx.pack else None
    to_edge = draws_to_edge()
    ctx.components, limits = interior_floors.limited(ctx.components, found, assembly.glass_reach_m, bp.is_inside, to_edge)
    ctx.components, needed = looks.apply(ctx.components, found, lambda item: mesh_keys(ctx, item), is_glass,
                                         needs_kit, lambda key: is_glass(key) or (back is not None and key == back),
                                         assembly.glass_reach_m, to_edge)
    for key, kind in needed:
        make_version(ctx, entries, key, kind, interiors)
    shared = share_copy_values(ctx, entries)
    summary = []
    if found["custom_data"] is not None:
        summary.append("variation %s" % ", ".join("%g" % value for value in found["custom_data"]))
    twins = sum(1 for item in ctx.components if "min_distance" in item["values"])
    if twins:
        summary.append("%d far glass twins from %g m in front of the glass" % (twins, found["far_glass"]))
    if found["fake_interiors"]:
        summary.append("interior windows from %d room pictures" % interiors["rooms"])
    if shared:
        summary.append("%d materials show their colour and roughness from the components' custom data on a shared "
                       "instance" % shared)
    if limits:
        ctx.result.note("%s: the rooms of each floor stop drawing from %g m away, when the floor's windows are closed."
                        % (bp.blueprint_name(ctx.building), max(limits.values())))
    elif any(interior_floors.part_of(item) for item in ctx.components):
        ctx.result.note("%s: the rooms of each floor draw at any distance, because the windows stay clear at any distance. "
                        "Set a far glass distance so the floors can stop drawing far away."
                        % bp.blueprint_name(ctx.building))
    if summary:
        ctx.result.note("%s looks: %s." % (bp.blueprint_name(ctx.building), "; ".join(summary)))


# Returns the materials file key of each slot of a component's mesh, in slot order, or an empty list when the mesh
# is missing or the send leaves the component's group as it is (its mesh may not be in the project yet). A slot gets
# the key shown_key finds, else "".
def mesh_keys(ctx, item):
    path = item["values"].get("mesh")
    if bp.send_group(item["group"]) not in (getattr(ctx, "groups", None) or bp.SEND_GROUPS):
        return []
    slots = facts.book().get(path, "slots") if path else None
    if slots is None:
        return []
    docs = getattr(ctx, "library_docs", None)
    held = getattr(ctx, "library_keys", None)
    if held is None or held[0] is not docs:
        held = ctx.library_keys = (docs, library_slot_keys(ctx))
    return [key_of_slot(ctx, names, shown, held[1]) for _, names, shown in slots]


# Returns the key of a mesh slot: the one the materials file, or a library asset's own, gives its exact name, or the one
# a shorter form of its name gives when the slot shows that key's instance. A shorter name alone is not enough
# (issue 283): the many slots of a library asset, such as a car, all shortened to one key of another slot, and its far
# glass twin put that one material on every slot. "" when no key fits.
def shown_key(ctx, slot, library):
    return key_of_slot(ctx, user_slots.slot_names(slot), user_slots.material_path(ue.try_get(slot, "material_interface")),
                       library)


# Returns what shown_key does for a slot given as its names and the package path of its material.
def key_of_slot(ctx, names, shown, library):
    for name in names:
        exact = ctx.slot_keys.get(name.lower()) or library.get(name.lower())
        if exact:
            return exact
    for name in names:
        key = ctx.slot_key(name)
        if key and shown and shown == kept.path_of(ctx.instances, key):
            return key
    return ""


# Returns the slot names, lower case, of every library asset of the send with the key each shows.
def library_slot_keys(ctx):
    found = {}
    for entry in getattr(ctx, "library_docs", None) or []:
        for slot in (entry.get("doc") or {}).get("slots") or []:
            found.setdefault(str(slot["slot"]).lower(), slot["material"])
    return found


# Makes the instance of one material version and keeps it under its version key, so components can name it.
def make_version(ctx, entries, key, kind, interiors):
    entry = entries.get(key)
    if entry is None:
        ue.warn("a component asks for the %s version of %s, which the materials file does not have" % (kind, key))
        return
    weathering = (ctx.doc or {}).get("weathering") is not None
    wanted = instance_plan.plan(entry, ctx.texture_assets, weathering, ctx.looks["shape_wear"])
    if kind == looks.FAR:
        version_plan = instance_plan.opaque_glass_plan(entry, wanted, ctx.looks.get("room_colour"))
    elif kind == looks.INTERIOR:
        version_plan = instance_plan.interior_plan(entry, wanted, interiors)
    else:
        version_plan = instance_plan.kit_plan(entry, wanted) or wanted
    version = dict(entry)
    version["key"] = key + VERSION_SUFFIX[kind]
    parent = ctx.parents["master"]
    mode = ue.get_tag(parent, TAG_SHADING_MODE)
    ctx.instances[looks.variant_key(key, kind)] = instance_step.build(ctx, version, version_plan, parent, mode)


# Lets building materials that differ only in colour and roughness share one instance (issue 268): each such slot of a
# component outside the HLOD mesh shows the shared instance of a lane, and the component carries the material's own
# colour and roughness in that lane of its custom data, so it looks as before. Not with the packed level, whose
# conversion may not keep custom data. Returns how many materials do so.
def share_copy_values(ctx, entries):
    if not ctx.pack or packed_step.wanted(ctx):
        return 0
    weathering = (ctx.doc or {}).get("weathering") is not None
    splits = {}

    # Returns the split of a key's plan, worked out once.
    def split_of(key):
        if key not in splits:
            splits[key] = copy_split(ctx, entries.get(key), weathering)
        return splits[key]

    # Says a component may carry copy values: it stays out of the HLOD mesh and is not the far version.
    def eligible(item):
        return item["values"].get("hlod") is False and not item["values"].get("far")

    parent = ctx.parents["master"]
    mode = ue.get_tag(parent, TAG_SHADING_MODE)

    # Says the shared instance of a key's plan for a lane is already in the project.
    def made(key, lane):
        wanted = copy_values.plan_for_lane(splits[key][0], lane)
        source_hash = instance_step.shared_hash(ctx, wanted, mode, instance_step.texture_stamps(ctx, wanted))
        return shared_content.find_by_content(ctx, shared_content.MATERIALS_FOLDER, source_hash) is not None

    ctx.components, needed = copy_values.apply(ctx.components, split_of, eligible,
                                               lambda item: own_slot_keys(ctx, item), made)
    for key, lane in needed:
        version = dict(entries[key])
        version["key"] = key + copy_values.SUFFIX
        wanted = copy_values.plan_for_lane(splits[key][0], lane)
        instance = instance_step.build(ctx, version, wanted, parent, mode)
        ctx.instances[looks.variant_key(key, copy_values.kind_of_lane(lane))] = instance
    return len(set(key for key, _lane in needed))


# Returns copy_values.split of a material entry's plan, or None when the material keeps its own instance: a decal, a
# library material, one whose instance stays in the building's folder (it binds the building's own pictures or the
# user changed it there) and one whose shared instance the user changed.
def copy_split(ctx, entry, weathering):
    if entry is None or is_decal_key(entry["key"]):
        return None
    if ctx.library is not None and instance_plan.shared_reference(entry) is not None:
        return None
    own = kept.path_of(ctx.instances, entry["key"])
    if not shared_content.is_shared(own) or own in ctx.edited:
        return None
    return copy_values.split(instance_plan.plan(entry, ctx.texture_assets, weathering, ctx.looks["shape_wear"]))


# Returns the materials file key of each slot of a component's mesh that shows Plynth's own instance of it, and ""
# for a slot that shows something else, such as the user's own material.
def own_slot_keys(ctx, item):
    path = item["values"].get("mesh")
    keys = []
    for _, names, shown in (facts.book().get(path, "slots") if path else None) or []:
        key = ""
        for name in names:
            key = ctx.slot_key(name) or ""
            if key:
                break
        keys.append(key if key and shown and shown == kept.path_of(ctx.instances, key) else "")
    return keys


# Returns the interiors file the export wrote next to the other files, or None.
def interiors_file(ctx):
    found = sorted(glob.glob(os.path.join(ctx.source_folder, "*" + INTERIORS_SUFFIX)))
    return found[0].replace("\\", "/") if found else None


# Reads and checks an interiors file (written by core/src/native/steps/RoomPictures.cpp). Raises bad_job when it
# is not one.
def read_interiors(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            doc = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The interiors file %s could not be read: %s" % (path, error))
    if not isinstance(doc, dict) or doc.get("format") != INTERIORS_FORMAT or doc.get("version") != INTERIORS_VERSION:
        raise LinkError("bad_job", "The interiors file %s is not a %s file of version %d."
                        % (path, INTERIORS_FORMAT, INTERIORS_VERSION))
    for key in ("columns", "rows", "rooms"):
        if isinstance(doc.get(key), bool) or not isinstance(doc.get(key), int) or doc[key] < 1:
            raise LinkError("bad_job", "The interiors file %s has no whole number %s." % (path, key))
    size = doc.get("room_size")
    if not isinstance(size, list) or len(size) != 3 or not all(isinstance(v, (int, float)) and v > 0 for v in size):
        raise LinkError("bad_job", "The interiors file %s has no room size." % path)
    fraction = doc.get("far_fraction")
    if not isinstance(fraction, (int, float)) or not 0.05 <= fraction <= 0.95:
        raise LinkError("bad_job", "The interiors file %s has no back wall fraction." % path)
    if not isinstance(doc.get("atlas"), str) or not doc["atlas"].startswith("Textures/"):
        raise LinkError("bad_job", "The interiors file %s names no atlas in Textures/." % path)
    return doc


# Imports the room pictures atlas of the interiors file into the building's Textures folder and returns what the
# interior windows need, or None (with a note) when the building has no room large enough to picture.
def import_interiors(ctx):
    path = interiors_file(ctx)
    if path is None:
        ctx.result.note("Fake interiors are on, but the building has no room large enough to picture, so the windows "
                        "keep their glass.")
        return None
    doc = read_interiors(path)
    filename = ctx.source(doc["atlas"])
    if not os.path.isfile(filename):
        raise LinkError("material_failed", "The room pictures atlas %s is missing." % filename)
    name = os.path.splitext(os.path.basename(filename))[0]
    target = ctx.textures_folder + "/" + name
    ue.make_folder(ctx.textures_folder)
    asset = ue.load(target)
    source_hash = file_hash(filename, "interiors", True)
    if ctx.unchanged(asset, source_hash):
        ctx.claim(asset, target, "unchanged")
    else:
        action = "created" if asset is None else "updated"
        asset = importing.import_texture(filename, ctx.textures_folder, name)
        texture_settings.apply(asset, "base_color", True)
        ctx.claim(asset, target, action, source_hash)
    # The rooms are read at coordinates the engine's streaming cannot foresee, so it would keep only the smallest mips
    # and every window would show a blur. One atlas per building stays loaded whole instead.
    ue.try_set_if_changed(asset, "never_stream", True)
    return {"asset": target, "columns": doc["columns"], "rows": doc["rows"], "rooms": doc["rooms"],
            "far_fraction": float(doc["far_fraction"]), "room_size": [float(v) for v in doc["room_size"]]}


# Gives each placed copy the job names its own variation (issue 245): the custom primitive data of every Plynth
# component of that copy, kept in the level as the copy's own values. The whole list is written each send, the numbers
# after the variation as the Blueprint has them now, since a copy that keeps its own list no longer follows the
# Blueprint's. A name no copy in the open level has is noted. Still door leaves keep none, like the real doors that
# take their place near the player.
@step("copy_looks", 101, "level_failed", applies=lambda ctx: bool(looks.read(ctx.job)["copies"]))
def copies(ctx):
    planned = planned_custom_data(ctx)
    placed = dict((actor.get_actor_label(), actor) for actor in blueprint_step.placed_copies(ctx))
    for item in looks.read(ctx.job)["copies"]:
        actor = placed.get(item["label"])
        if actor is None:
            ctx.result.note("The open level has no copy of %s named %s, so its variation waits for the next send "
                            "with that level open." % (bp.blueprint_name(ctx.building), item["label"]))
            continue
        count, missed = 0, 0
        with unreal.ScopedEditorTransaction("Plynth variation of %s" % item["label"]):
            actor.modify()
            for component in actor.get_components_by_class(unreal.PrimitiveComponent):
                tags = [str(tag) for tag in ue.try_get(component, "component_tags", []) or []]
                if bp.MADE_TAG not in tags or near.STATIC_TAG in tags:
                    continue
                found = components.custom_data_of(component)
                wanted = looks.copy_custom_data(item["custom_data"], planned.get(component.get_name().lower(), found),
                                                found)
                if components.set_copy_custom_data(component, wanted):
                    count += 1
                else:
                    missed += 1
        ctx.result.note("%s has its own variation on %d components%s." % (
            item["label"], count, "; %d did not take it" % missed if missed else ""))


# Returns the custom data this send planned for each mesh component of the building's Blueprint, by lower case name.
# A component the plan does not name keeps the numbers it has after the variation.
def planned_custom_data(ctx):
    return dict((item["name"].lower(), item["values"].get("custom_data") or []) for item in ctx.components
                if item["kind"] in looks.MESH_KINDS)
