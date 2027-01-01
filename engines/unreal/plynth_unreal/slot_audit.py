from . import facts, ue, user_slots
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
# slot shows, None when the file names none. The slot is given as its names and the package path of its material.
def slot_problem(ctx, mesh_name, names, path, entry, defaults_count):
    name = names[0] if names else "(no name)"
    if user_slots.is_user_path(ctx, path):
        return None
    if not path or path.startswith("/Engine/"):
        if defaults_count:
            return "%s slot %s shows Unreal's default material" % (mesh_name, name)
        return None
    book = facts.book()
    if entry is not None and has_textures(entry) and book.get(path, "kind") == "material_instance" \
            and not book.get(path, "bound"):
        return "%s slot %s shows %s without any of its pictures" % (mesh_name, name, path.rsplit("/", 1)[-1])
    return None


# Returns the slot problems of every library mesh and every building mesh of the send (issue 284). A library mesh may
# never show Unreal's default material; a building mesh is checked for pictures only, as the material slots check names
# its other slot problems. Nothing is checked without Pack with materials.
def problems(ctx):
    if not getattr(ctx, "pack", False):
        return []
    found = []
    for path, plan in sorted((getattr(ctx, "library_slot_plans", None) or {}).items()):
        for _, names, shown in facts.book().get(path, "slots") or []:
            key = None
            for name in names:
                key = plan["slots"].get(slot_key(name))
                if key is not None:
                    break
            problem = slot_problem(ctx, path.rsplit("/", 1)[-1], names, shown, plan["entries"].get(key), True)
            if problem:
                found.append(problem)
    entries = dict((entry["key"], entry) for entry in ((getattr(ctx, "doc", None) or {}).get("materials") or []))
    for path in ctx.all_mesh_paths(with_kit=False):
        for _, names, shown in facts.book().get(path, "slots") or []:
            key = ctx.slot_key(names[0]) if names else None
            problem = slot_problem(ctx, path.rsplit("/", 1)[-1], names, shown, entries.get(key), False)
            if problem:
                found.append(problem)
    return found


# Returns one sentence naming the slot problems, the first NAMED of them by name.
def sentence(found):
    named = "; ".join(found[:NAMED])
    more = " and %d more" % (len(found) - NAMED) if len(found) > NAMED else ""
    return "%d material slots are wrong: %s%s." % (len(found), named, more)
