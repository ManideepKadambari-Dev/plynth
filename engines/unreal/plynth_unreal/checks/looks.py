import unreal

from .. import components, looks, parameters, ue
from .. import blueprint_plan as bp
from ..registry import check
from ..steps import blueprint as steps
from . import blueprint as blueprint_check

CLOSE = 1e-3


# True when two lists of numbers are the same within CLOSE.
def same(found, wanted):
    return len(found) == len(wanted) and all(abs(float(a) - float(b)) < CLOSE for a, b in zip(found, wanted))


# Returns the problems of the Blueprint's templates against the planned looks: custom data and draw distances.
def template_problems(ctx, found):
    problems = []
    for item in ctx.components:
        if item["kind"] not in looks.MESH_KINDS or item["group"] not in ctx.groups:
            continue
        template = found.get(item["name"])
        if template is None:
            continue
        values = item["values"]
        wanted = values.get("custom_data") or []
        if not same(components.custom_data_of(template), wanted):
            problems.append("%s has the custom data %s, not %s" % (item["name"], components.custom_data_of(template),
                                                                  wanted))
        looked = "min_distance" in values or "max_distance" in values
        if looked:
            near, far = float(values.get("min_distance") or 0.0), float(values.get("max_distance") or 0.0)
        else:
            near, far = float(values.get("min_draw_cm") or 0.0), float(values.get("max_draw_cm") or 0.0)
            if item["kind"] == "instanced" and near and not far:
                far = float(components.NO_END_CM)
        if item["kind"] == "instanced":
            start = "instance_start_cull_distance" if looked else "instance_min_draw_distance"
            shown = (ue.try_get(template, start, 0), ue.try_get(template, "instance_end_cull_distance", 0))
        else:
            shown = (ue.try_get(template, "min_draw_distance", 0.0), ue.try_get(template, "ld_max_draw_distance", 0.0))
        if not same([float(shown[0] or 0), float(shown[1] or 0)], [round(near), round(far)] if item["kind"] == "instanced"
                    else [near, far]):
            problems.append("%s shows from %s to %s cm, not %g to %g" % (item["name"], shown[0], shown[1], near, far))
    return problems


# Returns the problems of the interior windows: each interior instance has the switch on and the atlas set.
def interior_problems(ctx):
    problems = []
    library = unreal.MaterialEditingLibrary
    for key, instance in ctx.instances.items():
        if looks.split_key(key)[1] != looks.INTERIOR:
            continue
        try:
            on = library.get_material_instance_static_switch_parameter_value(instance, "UseInteriorMapping")
            atlas = library.get_material_instance_texture_parameter_value(instance, "InteriorAtlas")
        except Exception as error:
            problems.append("%s could not be read: %s" % (instance.get_name(), error))
            continue
        if not on or atlas is None:
            problems.append("%s does not show the room pictures" % instance.get_name())
    return problems


# True for a still door leaf, which keeps no variation of its own.
def near_static(tags):
    from .. import openings_near
    return openings_near.STATIC_TAG in tags


# Returns the problems of the placed copies the job gives their own variation.
def copy_problems(ctx):
    problems = []
    placed = dict((actor.get_actor_label(), actor) for actor in steps.placed_copies(ctx))
    planned = dict((item["name"].lower(), item["values"].get("custom_data") or []) for item in ctx.components
                   if item["kind"] in looks.MESH_KINDS)
    for item in ctx.looks["copies"]:
        actor = placed.get(item["label"])
        if actor is None:
            continue
        for component in actor.get_components_by_class(unreal.PrimitiveComponent):
            tags = [str(tag) for tag in ue.try_get(component, "component_tags", []) or []]
            if bp.MADE_TAG not in tags or near_static(tags):
                continue
            found = components.custom_data_of(component)
            wanted = looks.copy_custom_data(item["custom_data"], planned.get(component.get_name().lower(), found), found)
            if not same(found, wanted):
                problems.append("%s of %s has the custom data %s" % (component.get_name(), item["label"],
                                                                     components.custom_data_of(component)))
                break
    return problems


# Checks the looks of the send (issues 245, 253 and 257): every Plynth component holds the planned custom data and
# draw distances, every far glass twin is there, every interior window shows the room pictures and every placed copy
# the job names holds its own variation.
@check("looks", 59)
def run(ctx):
    found = blueprint_check.built(ctx)
    if found is None or getattr(ctx, "looks", None) is None:
        return "pass", "Nothing of the looks to check."
    problems = template_problems(ctx, found) + interior_problems(ctx) + copy_problems(ctx)
    if problems:
        return "fail", "; ".join(problems[:8]) + "."
    twins = sum(1 for item in ctx.components if "min_distance" in item["values"])
    varied = sum(1 for item in ctx.components if not looks.is_default(item["values"].get("custom_data")))
    carried = sum(1 for item in ctx.components
                  if len(item["values"].get("custom_data") or []) > parameters.CUSTOM_DATA_FLOATS)
    interiors = sum(1 for key in ctx.instances if looks.split_key(key)[1] == looks.INTERIOR)
    return "pass", ("%d components carry a variation, %d carry the colour and roughness of shared materials, %d far "
                    "glass twins, %d interior window materials, %d placed copies with their own variation."
                    % (varied, carried, twins, interiors, len(ctx.looks["copies"])))
