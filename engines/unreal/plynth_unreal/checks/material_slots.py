import unreal

from .. import instance_plan, ue, user_slots
from ..registry import check


# Checks every mesh's slot names are the materials file's slots and each holds the Plynth instance of its
# material or the user's own, or, without Pack with materials, that no slot points at a material in the building
# folder and no material asset is left there. Material instances the user changed are named as a warning.
@check("material_slots", 50)
def run(ctx):
    keys = {}
    if ctx.pack:
        keys = dict((entry["key"], entry) for entry in ctx.doc["materials"])

    def expected_path(name):
        key = ctx.slot_key(name)
        if key is None or key not in keys:
            return None
        if ctx.instances.get(key) is not None:
            return user_slots.material_path(ctx.instances[key])
        return ctx.materials_folder + "/" + instance_plan.instance_name(keys[key])

    far_owned = getattr(ctx, "far_owned", set())
    problems = []
    slots = 0
    kept = 0
    for path in ctx.all_mesh_paths(with_kit=False):
        mesh = ue.load(path)
        if mesh is None:
            problems.append("%s is missing" % path.rsplit("/", 1)[-1])
            continue
        for slot in mesh.get_editor_property("static_materials"):
            slots += 1
            name = user_slots.slot_names(slot)[0] if user_slots.slot_names(slot) else ""
            material = ue.try_get(slot, "material_interface")
            material_path = user_slots.material_path(material)
            if user_slots.is_user_material(ctx, material):
                kept += 1
                continue
            if not ctx.pack:
                if material_path.startswith(ctx.content_path + "/") and material_path not in far_owned:
                    problems.append("%s slot %s still uses %s" % (mesh.get_name(), name, material_path))
                continue
            wanted = expected_path(name)
            if wanted is None:
                problems.append("%s has the slot %s, which the materials file does not name" % (mesh.get_name(), name))
            elif material_path != wanted:
                problems.append("%s slot %s uses %s instead of %s" % (mesh.get_name(), name,
                                                                     material_path or "no material", wanted))
    if not ctx.pack:
        left = [path for path in ue.list_folder(ctx.content_path)
                if path not in far_owned and isinstance(ue.load(path), unreal.MaterialInterface)]
        if left:
            problems.append("%d material assets are still there" % len(left))
    if problems:
        return "fail", "%d slot problems: %s." % (len(problems), "; ".join(problems[:10]))
    if ctx.edited:
        return "warning", "%d material instances were changed in the editor and left as they are: %s." % (
            len(ctx.edited), ", ".join(path.rsplit("/", 1)[-1] for path in ctx.edited[:10]))
    if not ctx.pack:
        return "pass", "Pack with materials is off: %d slots use Unreal's default material, %d hold the user's own." % (
            slots - kept, kept)
    return "pass", "All %d slots have the file's names and their material instances; %d hold the user's own." % (
        slots, kept)
