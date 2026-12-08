import unreal

from . import ue, user_slots

# The most material slots one Nanite mesh takes in the engine versions Plynth supports.
MAX_SLOTS = 64
# Before this engine version Nanite did not draw masked materials.
MASKED_NANITE_VERSION = (5, 1)
# Parts meshes with fewer triangles than this stay ordinary meshes; library meshes always get Nanite.
NANITE_TRIANGLE_FLOOR = 2000


# Returns the engine's version as numbers, or None when it cannot be read.
def engine_numbers():
    parts = ue.engine_version().split(".")
    try:
        return int(parts[0]), int(parts[1])
    except (IndexError, ValueError):
        return None


# Returns the blend of the material a slot shows in the materials file, or None.
def slot_blend(ctx, slot):
    if ctx.doc is None:
        return None
    for name in user_slots.slot_names(slot):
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


# Returns True when Nanite should be on for the mesh: not when the quality target turns Nanite off, not with a
# translucent slot, and not with a masked slot before the engine draws those.
def wants_nanite(ctx, mesh, flagged):
    if not quality(ctx)["nanite"]:
        return False
    if has_translucent(ctx, mesh, flagged):
        return False
    if not is_library_mesh(ctx, mesh):
        count = triangle_count(mesh)
        if count is not None and count < NANITE_TRIANGLE_FLOOR:
            return False
    if "masked" in mesh_blends(ctx, mesh):
        version = engine_numbers()
        if version is not None and version < MASKED_NANITE_VERSION:
            return False
    return True


# Returns True when the mesh lives in the shared library folder.
def is_library_mesh(ctx, mesh):
    folder = getattr(ctx, "library_path", None)
    try:
        path = mesh.get_path_name()
    except Exception:
        return False
    return bool(folder) and isinstance(path, str) and path.startswith(folder + "/")


# Returns the triangle count of the mesh's first level, or None when this engine does not say.
def triangle_count(mesh):
    for name in ("get_number_triangles", "get_num_triangles"):
        try:
            value = getattr(ue.mesh_tools(), name)(mesh, 0)
        except Exception:
            continue
        if isinstance(value, int) and not isinstance(value, bool):
            return value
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


# Returns True when the Nanite fallback keeps every triangle: no relative error and all triangles kept.
def fallback_full(settings):
    error = ue.try_get(settings, "fallback_relative_error")
    keep = ue.try_get(settings, "keep_percent_triangles")
    return (error is None or float(error) == 0.0) and (keep is None or float(keep) >= 1.0)


# Turns Nanite on or off for a mesh. With it on, the fallback is kept at full detail. Returns True when it changed.
# With apply False the mesh is not built again yet; the caller's next edit of the mesh builds it, or apply_changes.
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
        ue.try_set(settings, "fallback_relative_error", 0.0)
        ue.try_set(settings, "keep_percent_triangles", 1.0)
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


# Returns the trace flag a mesh should have: its simple collision used as complex for the simple kind, the
# engine's default (traces hit the mesh's own triangles) for the detailed kind.
def wanted_trace_flag(ctx):
    name = "CTF_USE_DEFAULT" if quality(ctx)["collision"] == "detailed" else "CTF_USE_SIMPLE_AS_COMPLEX"
    return ue.enum_value("CollisionTraceFlag", name)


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
