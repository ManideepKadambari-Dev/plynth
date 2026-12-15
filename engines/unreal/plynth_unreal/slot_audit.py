import unreal

from . import ue, user_slots
from .steps.library_instances import slot_key

# The most slots one note or check names; the rest are counted.
NAMED = 10


# Returns True when an entry of a materials file has a picture for any channel.
def has_textures(entry):
    textures = (entry or {}).get("textures") or {}
    return any(value for value in textures.values())


# Returns True when a material instance has at least one picture bound to a texture parameter of its own.
def has_bound_texture(instance):
    for value in ue.try_get(instance, "texture_parameter_values", []) or []:
        if ue.try_get(value, "parameter_value") is not None:
            return True
    return False


# Returns what is wrong with one slot, or None: no material or Unreal's default one where Plynth planned its own, or a
# Plynth instance without a picture for a material whose maps the file lists. entry is the materials file entry the
# slot shows, None when the file names none.
def slot_problem(ctx, mesh_name, slot, entry, defaults_count):
    names = user_slots.slot_names(slot)
    name = names[0] if names else "(no name)"
    material = ue.try_get(slot, "material_interface")
    if user_slots.is_user_material(ctx, material):
        return None
    path = user_slots.material_path(material)
    if material is None or path.startswith("/Engine/"):
        if defaults_count:
            return "%s slot %s shows Unreal's default material" % (mesh_name, name)
        return None
    if entry is not None and has_textures(entry) and isinstance(material, unreal.MaterialInstanceConstant) \
            and not has_bound_texture(material):
        return "%s slot %s shows %s without any of its pictures" % (mesh_name, name, material.get_name())
    return None


# Returns the slot problems of every library mesh and every building mesh of the send (issue 284). A library mesh may
# never show Unreal's default material; a building mesh is checked for pictures only, as the material slots check names
# its other slot problems. Nothing is checked without Pack with materials.
def problems(ctx):
    if not getattr(ctx, "pack", False):
        return []
    found = []
    for path, plan in sorted((getattr(ctx, "library_slot_plans", None) or {}).items()):
        mesh = ue.load(path)
        if mesh is None:
            continue
        for slot in ue.try_get(mesh, "static_materials", []) or []:
            key = None
            for name in user_slots.slot_names(slot):
                key = plan["slots"].get(slot_key(name))
                if key is not None:
                    break
            problem = slot_problem(ctx, mesh.get_name(), slot, plan["entries"].get(key), True)
            if problem:
                found.append(problem)
    entries = dict((entry["key"], entry) for entry in ((getattr(ctx, "doc", None) or {}).get("materials") or []))
    for path in ctx.all_mesh_paths(with_kit=False):
        mesh = ue.load(path)
        if mesh is None:
            continue
        for slot in ue.try_get(mesh, "static_materials", []) or []:
            names = user_slots.slot_names(slot)
            key = ctx.slot_key(names[0]) if names else None
            problem = slot_problem(ctx, mesh.get_name(), slot, entries.get(key), False)
            if problem:
                found.append(problem)
    return found


# Returns one sentence naming the slot problems, the first NAMED of them by name.
def sentence(found):
    named = "; ".join(found[:NAMED])
    more = " and %d more" % (len(found) - NAMED) if len(found) > NAMED else ""
    return "%d material slots are wrong: %s%s." % (len(found), named, more)
