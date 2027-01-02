import unreal

from . import ue, user_slots

# The most material slots one Nanite mesh takes in the engine versions Plynth supports.
MAX_SLOTS = 64
# Before this engine version Nanite did not draw masked materials.
MASKED_NANITE_VERSION = (5, 1)
# How the engine builds the fallback mesh: by the relative error below, so no project setting reduces it.
FALLBACK_TARGET = "RELATIVE_ERROR"


# Returns the engine's version as numbers, or None when it cannot be read.
def engine_numbers():
    parts = ue.engine_version().split(".")
    try:
        return int(parts[0]), int(parts[1])
    except (IndexError, ValueError):
        return None


# Returns the blend of the material a slot shows in the materials file, or None.
def slot_blend(ctx, slot):
    return names_blend(ctx, user_slots.slot_names(slot))


# Returns the blend of the material a slot known by these names shows in the materials file, or None.
def names_blend(ctx, names):
    if ctx.doc is None:
        return None
    for name in names:
        key = ctx.slot_key(name)
        for entry in ctx.doc["materials"]:
            if entry["key"] == key:
                return entry["blend"]
    return None


# Returns the blends of every slot of a mesh.
def mesh_blends(ctx, mesh):
    slots = ue.try_get(mesh, "static_materials", []) or []
    return set(slot_blend(ctx, slot) for slot in slots)


# Returns True when the mesh has a slot with a translucent material, by the job or by the materials file.
def has_translucent(ctx, mesh, flagged):
    return bool(flagged) or "translucent" in mesh_blends(ctx, mesh)


# Returns the blends of the materials the components put on a mesh, by their materials file keys.
def key_blends(ctx, keys):
    if ctx.doc is None:
        return set()
    wanted = set(key for key in keys or () if key)
    return set(entry["blend"] for entry in ctx.doc["materials"] if entry["key"] in wanted)


# Returns True when Nanite should be on for the mesh: every opaque or masked mesh, small or large, so the engine
# culls and draws them all with its own system. Not when the quality target or the link turns Nanite
# off, not with a translucent slot (by the job, the materials file or a material the components put on it), and
# not with a masked slot before the engine draws those.
def wants_nanite(ctx, mesh, flagged, keys=()):
    if not quality(ctx)["nanite"] or flagged:
        return False
    return blends_take_nanite(mesh_blends(ctx, mesh) | key_blends(ctx, keys))


# Returns what wants_nanite gives for a mesh whose slots are known by these lists of names.
def slots_want_nanite(ctx, slots, flagged, keys=()):
    if not quality(ctx)["nanite"] or flagged:
        return False
    return blends_take_nanite(set(names_blend(ctx, names) for names in slots) | key_blends(ctx, keys))


# Returns True when Nanite draws every one of the blends.
def blends_take_nanite(blends):
    if "translucent" in blends:
        return False
    if "masked" in blends:
        version = engine_numbers()
        if version is not None and version < MASKED_NANITE_VERSION:
            return False
    return True


# Returns True when the materials file gives the blend of every slot of the mesh, so a mesh whose slots the job
# does not flag can be trusted not to be glass.
def blends_known(ctx, mesh):
    slots = ue.try_get(mesh, "static_materials", []) or []
    return ctx.doc is not None and bool(slots) and all(slot_blend(ctx, slot) is not None for slot in slots)


# Sets Nanite on a mesh as wanted, notes the choice for the nanite check, and marks the mesh updated when it changed.
def apply_nanite(ctx, mesh, path, wanted, apply=True):
    if mesh is None:
        return False
    found = getattr(ctx, "nanite_wanted", None)
    if isinstance(found, dict):
        found[path] = bool(wanted)
    changed = set_nanite(mesh, wanted, apply)
    if changed:
        ctx.touched(mesh, path)
    return changed


# Returns the largest side of a mesh's box in metres, or None when the mesh or its size is not known.
def largest_side_m(mesh):
    if mesh is None:
        return None
    box = ue.try_call(mesh, "get_bounding_box")
    low, high = ue.try_get(box, "min"), ue.try_get(box, "max")
    try:
        if low is not None and high is not None:
            return max(float(high.x) - float(low.x), float(high.y) - float(low.y), float(high.z) - float(low.z)) / 100.0
        extent = ue.try_get(ue.try_call(mesh, "get_bounds"), "box_extent")
        if extent is not None:
            return 2.0 * max(float(extent.x), float(extent.y), float(extent.z)) / 100.0
    except (AttributeError, TypeError, ValueError):
        return None
    return None


# Returns the Nanite settings of a mesh, or None when this engine does not give them.
def nanite_settings(mesh):
    try:
        return ue.mesh_tools().get_nanite_settings(mesh)
    except Exception:
        return ue.try_get(mesh, "nanite_settings")


# Returns True when Nanite is on for the mesh, or None when this engine does not say.
def nanite_enabled(mesh):
    settings = nanite_settings(mesh)
    if settings is None:
        return None
    value = ue.try_get(settings, "enabled")
    return None if value is None else bool(value)


# Returns True when the Nanite fallback keeps every triangle: built by relative error, with no error, and every
# triangle kept. An engine that has no fallback target counts on the relative error alone.
def fallback_full(settings):
    error = ue.try_get(settings, "fallback_relative_error")
    keep = ue.try_get(settings, "keep_percent_triangles")
    trim = ue.try_get(settings, "trim_relative_error")
    target = ue.try_get(settings, "fallback_target")
    wanted = ue.enum_value("NaniteFallbackTarget", FALLBACK_TARGET)
    by_error = target is None or wanted is None or target == wanted
    return by_error and (error is None or float(error) == 0.0) and (keep is None or float(keep) >= 1.0) and \
        (trim is None or float(trim) == 0.0)


# Turns Nanite on or off for a mesh. With it on, Nanite keeps every source triangle and the fallback is built by
# relative error 0, so it is the full mesh too. Returns True when it changed. With apply False the mesh is not built
# again yet; the caller's next edit of the mesh builds it, or apply_changes.
def set_nanite(mesh, enabled, apply=True):
    settings = nanite_settings(mesh)
    if settings is None:
        ue.warn("this engine gives no Nanite settings for %s" % mesh.get_name())
        return False
    enabled = bool(enabled)
    same = bool(ue.try_get(settings, "enabled", False)) == enabled
    if same and (not enabled or fallback_full(settings)):
        return False
    ue.try_set(settings, "enabled", enabled)
    if enabled:
        target = ue.enum_value("NaniteFallbackTarget", FALLBACK_TARGET)
        if target is not None:
            ue.try_set(settings, "fallback_target", target)
        ue.try_set(settings, "fallback_relative_error", 0.0)
        ue.try_set(settings, "fallback_percent_triangles", 1.0)
        ue.try_set(settings, "keep_percent_triangles", 1.0)
        ue.try_set(settings, "trim_relative_error", 0.0)
    try:
        ue.mesh_tools().set_nanite_settings(mesh, settings, bool(apply))
    except Exception:
        ue.try_set(mesh, "nanite_settings", settings)
    return True


# Builds a mesh again with the settings it holds, after set_nanite with apply False.
def apply_changes(mesh):
    settings = nanite_settings(mesh)
    if settings is None:
        return
    try:
        ue.mesh_tools().set_nanite_settings(mesh, settings, True)
    except Exception:
        ue.try_set(mesh, "nanite_settings", settings)


# Returns the quality switches of the job a context runs.
def quality(ctx):
    found = getattr(ctx, "quality", None)
    return found if isinstance(found, dict) else {"nanite": True, "lod_count": 3, "collision": "simple", "extras": []}


# Returns the plain name of a collision trace flag, so a flag read in an earlier send can be compared.
def flag_name(flag):
    for name in ("CTF_USE_DEFAULT", "CTF_USE_SIMPLE_AND_COMPLEX", "CTF_USE_SIMPLE_AS_COMPLEX",
                 "CTF_USE_COMPLEX_AS_SIMPLE"):
        found = ue.enum_value("CollisionTraceFlag", name)
        if found is not None and found == flag:
            return name
    return "other"


# Returns the trace flag a mesh should have: its simple collision used as complex for the simple kind, the
# engine's default (traces hit the mesh's own triangles) for the detailed kind.
def wanted_trace_flag(ctx):
    return ue.enum_value("CollisionTraceFlag", wanted_flag_name(ctx))


# Returns the plain name of the trace flag a mesh should have.
def wanted_flag_name(ctx):
    return "CTF_USE_DEFAULT" if quality(ctx)["collision"] == "detailed" else "CTF_USE_SIMPLE_AS_COMPLEX"


# True when what is known of a mesh (the facts of facts.py) says set_nanite would change nothing.
def nanite_settled(book, path, wanted):
    if not book.knows(path, "nanite", "fallback"):
        return False
    return book.get(path, "nanite") is bool(wanted) and (not wanted or book.get(path, "fallback"))


# Returns True when the mesh's trace flag is the one the job's collision kind wants, or None when this engine
# does not say.
def trace_flag_right(ctx, mesh):
    setup = ue.try_get(mesh, "body_setup")
    wanted = wanted_trace_flag(ctx)
    if setup is None or wanted is None:
        return None
    return ue.try_get(setup, "collision_trace_flag") == wanted


# Gives the mesh the trace flag the job's collision kind wants. Returns True when it changed.
def set_trace_flag(ctx, mesh):
    if quality(ctx)["collision"] != "detailed":
        return set_simple_as_complex(mesh)
    setup = ue.try_get(mesh, "body_setup")
    wanted = wanted_trace_flag(ctx)
    if setup is None or wanted is None:
        ue.warn("this engine gives no collision setup for %s" % mesh.get_name())
        return False
    if ue.try_get(setup, "collision_trace_flag") == wanted:
        return False
    ue.try_set(setup, "collision_trace_flag", wanted)
    return True


# Gives a library mesh the trace flag the job's collision kind wants, so Unreal does not also keep collision made from
# every triangle of the furniture. A mesh with no box or hull, such as a door leaf, keeps its flag: its triangles are all
# a trace can hit. Returns True when it changed.
def set_library_trace_flag(ctx, mesh):
    if mesh is None or ue.collision_count(mesh) <= 0:
        return False
    return set_trace_flag(ctx, mesh)


# Returns True when the mesh answers traces with its simple collision, or None when this engine does not say.
def simple_as_complex(mesh):
    setup = ue.try_get(mesh, "body_setup")
    wanted = ue.enum_value("CollisionTraceFlag", "CTF_USE_SIMPLE_AS_COMPLEX")
    if setup is None or wanted is None:
        return None
    return ue.try_get(setup, "collision_trace_flag") == wanted


# Makes the mesh use its simple collision as its complex collision. Returns True when it changed.
def set_simple_as_complex(mesh):
    setup = ue.try_get(mesh, "body_setup")
    wanted = ue.enum_value("CollisionTraceFlag", "CTF_USE_SIMPLE_AS_COMPLEX")
    if setup is None or wanted is None:
        ue.warn("this engine gives no collision setup for %s" % mesh.get_name())
        return False
    if ue.try_get(setup, "collision_trace_flag") == wanted:
        return False
    ue.try_set(setup, "collision_trace_flag", wanted)
    return True


# Returns how many material slots a mesh has.
def slot_count(mesh):
    return len(ue.try_get(mesh, "static_materials", []) or [])


# Returns True when the object is a static mesh.
def is_static_mesh(asset):
    return isinstance(asset, unreal.StaticMesh)
