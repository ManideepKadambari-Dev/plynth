from . import ue
from .library_manifest import TAG_LIBRARY

# The materials a static mesh shows when its slot has none of its own.
ENGINE_DEFAULTS = ("/Engine/EngineMaterials/WorldGridMaterial", "/Engine/EngineMaterials/DefaultMaterial")


# Returns the package path of a material, or an empty text for none.
def material_path(material):
    return ue.package_path(material.get_path_name()) if material is not None else ""


# Returns True when a slot's material is the user's own: there is one, it is not the engine's default, it is not
# tagged as this building's and it is not a Plynth instance of the shared library.
def is_user_material(ctx, material):
    if material is None:
        return False
    if material_path(material) in ENGINE_DEFAULTS:
        return False
    if ue.get_tag(material, TAG_LIBRARY):
        return False
    return ue.get_tag(material, ue.TAG_BUILDING) != ctx.building


# Returns what is_user_material says of the material at a package path, an empty text for none.
def is_user_path(ctx, path):
    from . import facts
    if not path or path in ENGINE_DEFAULTS or facts.book().tag(path, TAG_LIBRARY):
        return False
    return facts.book().tag(path, ue.TAG_BUILDING) != ctx.building


# Returns the names a mesh slot is known by, the slot's own name first.
def slot_names(slot):
    names = []
    for prop in ("material_slot_name", "imported_material_slot_name"):
        name = str(ue.try_get(slot, prop, "") or "")
        if name and name not in names:
            names.append(name)
    return names


# Notes the user's own materials on the slots of a mesh that is about to be imported again, which would
# otherwise put the file's slots back with no material.
def remember(ctx, mesh_path):
    mesh = ue.load(mesh_path)
    if mesh is None:
        return
    for slot in mesh.get_editor_property("static_materials"):
        material = ue.try_get(slot, "material_interface")
        names = slot_names(slot)
        if not names or not is_user_material(ctx, material):
            continue
        entry = {"mesh": mesh_path, "slot": names[0], "material": material_path(material)}
        if entry not in ctx.remembered:
            ctx.remembered.append(entry)


# Decides where each remembered material goes. present maps a slot name, lower case, to the (mesh path, slot
# index) pairs that have it now. A material goes back on the same mesh when that mesh still has the slot, else on
# the first mesh that has it; with no such mesh, or when the material asset is gone, it is gone. Returns the
# targets as a dict of (mesh path, slot index) to the remembered entry, and the entries that are gone.
def restore_targets(ctx, present):
    targets = {}
    gone = []
    for entry in ctx.remembered:
        candidates = present.get(entry["slot"].lower(), [])
        if not candidates or ue.load(entry["material"]) is None:
            gone.append(entry)
            continue
        chosen = next((item for item in candidates if item[0] == entry["mesh"]), candidates[0])
        if chosen in targets:
            gone.append(entry)
        else:
            targets[chosen] = entry
    return targets, gone
