from .. import assembly, ue
from ..registry import check
from ..steps import hlod_material, world


# Returns the last part of an asset path.
def short(path):
    return path.rsplit("/", 1)[-1]


# Returns the package path of an object, or None.
def path_of(obj):
    try:
        return obj.get_path_name().split(".")[0] if obj is not None else None
    except Exception:
        return None


# Returns what differs between Plynth's two far layers and the chain the world step set (issue 269), skipping the
# settings this engine does not have.
def differences(ctx, layer, parent, missing):
    found = []
    if path_of(ue.try_get(layer, "parent_layer")) != assembly.FAR_HLOD_PARENT_LAYER:
        found.append("%s does not have %s as its parent" % (short(assembly.FAR_HLOD_LAYER),
                                                            short(assembly.FAR_HLOD_PARENT_LAYER)))
    approximate = ue.enum_value("HLODLayerType", world.LAYER_TYPE)
    if approximate is not None and ue.try_get(parent, "layer_type") != approximate:
        found.append("%s is not an approximated layer" % short(assembly.FAR_HLOD_PARENT_LAYER))
    for name, value in world.PARENT_SETTINGS + ((world.FAR_FIELD, True),):
        if name in missing:
            continue
        actual = ue.try_get(parent, name)
        same = abs(float(actual) - float(value)) < 1.0 if isinstance(value, (int, float)) and not isinstance(
            value, bool) and isinstance(actual, (int, float)) else actual == value
        if not same:
            found.append("%s has %s %s, not %s" % (short(assembly.FAR_HLOD_PARENT_LAYER), name, actual, value))
    settings = ue.try_get(parent, "hlod_builder_settings")
    if settings is not None and "emissive_map" not in missing:
        mesh = ue.try_get(settings, "mesh_approximation_settings")
        material = ue.try_get(mesh, "material_settings") if mesh is not None else None
        if material is not None and ue.try_get(material, "emissive_map") is not True:
            found.append("%s does not bake the glow" % short(assembly.FAR_HLOD_PARENT_LAYER))
    chained = getattr(ctx, "hlod_chain", None) or {}
    if chained.get("material") and path_of(ue.try_get(settings, "hlod_material")) != hlod_material.PATH:
        found.append("%s does not use %s" % (short(assembly.FAR_HLOD_PARENT_LAYER), short(hlod_material.PATH)))
    return found


# Checks the HLOD chain of Plynth's own far layer (issue 269): the far layer has the approximated parent layer with
# its cells, range, Lumen far field, baked glow and night material. A layer the job names is the user's and is not
# looked at. Settings this engine does not have give a warning; settings Plynth set in this send that did not hold
# fail; differences on a chain set in an earlier send are the user's changes and give a warning.
@check("hlod", 62)
def run(ctx):
    path = assembly.hlod_layer(ctx)
    if not path:
        return "pass", "The copies use no HLOD layer."
    if not world.uses_chain(ctx):
        return "pass", "The copies use the HLOD layer %s, which Plynth leaves as it is." % path
    chained = getattr(ctx, "hlod_chain", None)
    if chained is None:
        return "pass", "The send placed no Blueprint, so it set no HLOD layers."
    layer = ue.load(assembly.FAR_HLOD_LAYER)
    if layer is None:
        return "fail", "The HLOD layer %s is missing." % short(assembly.FAR_HLOD_LAYER)
    missing = list(chained.get("missing") or [])
    if "parent_layer" in missing:
        return "warning", ("This Unreal Engine has no parent setting on HLOD layers, so far copies stay instanced far "
                           "versions with no simplified mesh beyond.")
    parent = ue.load(assembly.FAR_HLOD_PARENT_LAYER)
    if parent is None:
        return "fail", "The HLOD layer %s is missing." % short(assembly.FAR_HLOD_PARENT_LAYER)
    found = differences(ctx, layer, parent, missing)
    if found and chained.get("set"):
        return "fail", "%s." % "; ".join(found)
    if found:
        return "warning", "%s; Plynth leaves changes made in the editor as they are." % "; ".join(found)
    if missing:
        return "warning", "This Unreal Engine has no %s on HLOD layers; the rest of the chain is set." % ", ".join(
            missing)
    settings = ue.try_get(parent, "hlod_builder_settings")
    lit = path_of(ue.try_get(settings, "hlod_material")) == hlod_material.PATH if settings is not None else False
    return "pass", "%s places the far versions; beyond, %s draws one simplified mesh per cell %s." % (
        short(assembly.FAR_HLOD_LAYER), short(assembly.FAR_HLOD_PARENT_LAYER),
        "that glows at night" if lit else "with the day look")
