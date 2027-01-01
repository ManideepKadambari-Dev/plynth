from .. import facts, kept, link_bundle, ue, user_slots
from ..registry import step

# The material the headless swap probe puts on a slot, as a user would.
PROBE_MATERIAL = "/Engine/BasicShapes/BasicShapeMaterial"


# Puts the engine's own material on the slot the job's swap probe names, on the first mesh that has it, and makes
# that mesh import again whatever it holds, so the later steps are tested with a user's swap. Does nothing when
# no mesh has the slot yet.
@step("swap_probe", 25, "material_failed",
      applies=lambda ctx: bool(ctx.job["checks"]) and bool(ctx.job["checks"]["swap_probe"]))
def swap_probe(ctx):
    name = ctx.job["checks"]["swap_probe"]
    material = ue.load(PROBE_MATERIAL)
    for path in ctx.all_mesh_paths(with_kit=False):
        mesh = ue.load(path)
        if mesh is None:
            continue
        for index, slot in enumerate(mesh.get_editor_property("static_materials")):
            if name.lower() not in [item.lower() for item in user_slots.slot_names(slot)]:
                continue
            if material is None:
                ue.warn("the swap probe material %s does not exist" % PROBE_MATERIAL)
                return
            mesh.set_material(index, material)
            ctx.force_meshes.add(path)
            ctx.probe = {"slot": name, "mesh": path, "material": user_slots.material_path(material)}
            return
    ue.warn("no mesh has the slot %s yet, so the swap probe did nothing" % name)


# Puts each slot's material instance on every mesh with Pack with materials, or Unreal's default material
# without it, so the meshes never point at materials that are about to be removed. A slot that holds the user's own
# material keeps it, and one the user had before a mesh was imported again gets it back.
@step("slots", 80, "material_failed")
def run(ctx):
    meshes = []
    present = {}
    for path in ctx.all_mesh_paths(with_kit=False):
        slots = facts.book().get(path, "slots")
        if slots is None:
            continue
        meshes.append((path, slots))
        for index, (_, names, _) in enumerate(slots):
            for name in names:
                present.setdefault(name.lower(), []).append((path, index))
    targets, gone = user_slots.restore_targets(ctx, present)
    for entry in gone:
        ctx.result.user_slot(entry["mesh"], entry["slot"], entry["material"], "gone")
    for path, slots in meshes:
        own = settled(ctx, slots) if not any((path, index) in targets for index in range(len(slots))) else None
        if own is not None:
            for name, material in own:
                ctx.result.user_slot(path, name, material, "kept")
            continue
        mesh = ue.load(path)
        changed = False
        for index, slot in enumerate(mesh.get_editor_property("static_materials")):
            if settle(ctx, mesh, path, index, slot, targets.get((path, index))):
                changed = True
        if changed:
            ctx.touched(mesh, path)


# Returns the slots of a mesh that hold the user's own material, as (slot name, material path), when every other slot
# already shows what it should, or None when the mesh has to be looked at.
def settled(ctx, slots):
    own = []
    for _, names, current in slots:
        if user_slots.is_user_path(ctx, current):
            own.append((names[0] if names else "", current))
            continue
        wanted = ""
        if ctx.pack:
            key = key_for(ctx, names)
            if key is None:
                return None
            wanted = kept.path_of(ctx.instances, key)
        if current != wanted:
            return None
    return own


# Puts a material on a slot, without building the mesh again when the plugin can.
def put(mesh, index, material):
    if not link_bundle.set_materials(mesh, [(index, material)]):
        mesh.set_material(index, material)


# Sets one slot. A slot holding the user's material keeps it; one with a remembered material gets it back; any
# other gets its material's instance, or the default material without Pack with materials. Returns True when
# the slot was changed.
def settle(ctx, mesh, path, index, slot, remembered):
    current = ue.try_get(slot, "material_interface")
    name = slot_name(slot)
    if user_slots.is_user_material(ctx, current):
        ctx.result.user_slot(path, name, user_slots.material_path(current), "kept")
        return False
    if remembered is not None:
        put(mesh, index, ue.load(remembered["material"]))
        ctx.result.user_slot(path, name, remembered["material"], "kept")
        return True
    wanted = None
    if ctx.pack:
        wanted = instance_for(ctx, slot)
        if wanted is None:
            ue.warn("%s has the slot %s, which the materials file has no material for" % (path, name))
            return False
    if current != wanted:
        put(mesh, index, wanted)
        return True
    return False


# Returns the name of a mesh's material slot.
def slot_name(slot):
    names = user_slots.slot_names(slot)
    return names[0] if names else ""


# Returns the material instance for a mesh slot, by its slot name or the name it was imported with.
def instance_for(ctx, slot):
    key = key_for(ctx, user_slots.slot_names(slot))
    return ctx.instances[key] if key is not None else None


# Returns the key of the material instance a slot known by these names shows, or None.
def key_for(ctx, names):
    for name in names:
        key = ctx.slot_key(name)
        if key is not None and key in ctx.instances:
            return key
    return None
