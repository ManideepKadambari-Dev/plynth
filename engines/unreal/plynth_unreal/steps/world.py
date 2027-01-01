import unreal

from .. import assembly, interior_floors, night, ue
from ..errors import LinkError
from ..registry import step
from . import blueprint, hlod_material
from .interior_blueprint import interior_path

# The library tag of an HLOD layer Plynth made, so no building counts it as its own.
TAG = "Plynth.Classes"
# How a layer Plynth makes merges far buildings: one simplified mesh with baked textures, the cheapest to draw. Plynth's
# own far layer instead places each building's far version as it is, which is already that simple mesh.
LAYER_TYPE = "MESH_APPROXIMATE"
FAR_LAYER_TYPE = "INSTANCING"
# Written on Plynth's two far layers once the chain settings are on them (issue 269). A layer that carries this
# version is left as it is on later sends, so changes made in the editor stay.
CHAIN_TAG = "PlynthHlodChain"
CHAIN_VERSION = "hlod-chain-1"
# Plynth's parent far layer: cells of 1 km, loaded up to 4 km, so the simplified meshes stand in well past the far
# layer's own range (512 m by default) and nothing changes up close.
PARENT_SETTINGS = (("is_spatially_loaded", True), ("cell_size", 102400), ("loading_range", 409600.0))
# Puts the parent layer's meshes in Lumen's far field although they stream.
FAR_FIELD = "force_ray_tracing_far_field"
MISSING = object()
# Written on the parent layer once the night bake (issue 221) is on it, apart from the chain version so layers made
# earlier get it without their other settings being set again.
NIGHT_TAG = "PlynthHlodNight"
NIGHT_VERSION = "hlod-night-1"
# The engine's modifier that sets a parameter of a material parameter collection while the layer's meshes are baked.
NIGHT_MODIFIER = "MaterialParameterCollectionHLODModifier"
# The modifier's property names as the engine's headers give them (OverrideValue, MPC), then the names Plynth used before.
MODIFIER_VALUE = ("override_value", "parameter_value")
MODIFIER_COLLECTION = ("mpc", "material_parameter_collection")
# Plynth's Blueprint child of the engine's modifier, which keeps the collection and NightAmount at 1 as its defaults in
# the saved asset. The engine's own class only keeps them in memory for the editor session.
MODIFIER_PATH = "/Game/Plynth/Classes/BP_PlynthNightHLODModifier"


# Returns the job's World Partition settings: (spatially loaded, HLOD layer path or None).
def settings(job):
    world = job.get("world") or {}
    return bool(world.get("spatially_loaded", True)), world.get("hlod_layer")


# Returns the HLOD layer at the path, making it when it is missing. Fails the send when something else is there.
def layer_at(ctx, path, layer_type=LAYER_TYPE):
    found = ue.load(path)
    if found is not None:
        if not isinstance(found, unreal.HLODLayer):
            raise LinkError("level_failed", "The HLOD layer %s is a %s, not an HLOD layer. Choose another path in "
                            "Plynth." % (path, found.get_class().get_name()))
        ctx.claim_shared(found, path, "unchanged", TAG)
        return found
    folder, _, name = path.rpartition("/")
    ue.make_folder(folder)
    layer = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, unreal.HLODLayer,
                                                                   unreal.HLODLayerFactory())
    if layer is None:
        raise LinkError("level_failed", "The HLOD layer %s could not be made." % path)
    kind = ue.enum_value("HLODLayerType", layer_type)
    if kind is not None:
        ue.try_set(layer, "layer_type", kind)
    ctx.claim_shared(layer, path, "created", TAG)
    return layer


# Sets whether the copies of a Blueprint stream with the grid and which HLOD layer merges them. Returns True when
# a setting changed.
def set_world(blueprint_path, loaded, layer):
    default = unreal.get_default_object(unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path))
    changed = ue.try_get(default, "is_spatially_loaded", loaded) != loaded
    if changed:
        ue.try_set(default, "is_spatially_loaded", loaded)
    old = ue.try_get(default, "hlod_layer")
    if (old.get_path_name() if old else None) != (layer.get_path_name() if layer else None):
        ue.try_set(default, "hlod_layer", layer)
        changed = True
    return changed


# Returns True when the copies use Plynth's own far layer, which gets the two step chain. A layer the job names is the
# user's and is left as it is.
def uses_chain(ctx):
    return getattr(ctx, "far_proxy", None) is not None and assembly.hlod_layer(ctx) == assembly.FAR_HLOD_LAYER


# Gives Plynth's far layer its parent: one simplified mesh per cell with baked textures, glow included, for the far
# versions beyond the far layer's loading range. Settings go on once per chain version. Records on ctx.hlod_chain what
# was set and which settings this engine does not have, for the hlod check and the result notes.
def chain(ctx, layer):
    report = {"parent": None, "set": False, "missing": [], "material": None, "note": None, "night_bake": None}
    ctx.hlod_chain = report
    if ue.try_get(layer, "parent_layer", MISSING) is MISSING:
        report["missing"].append("parent_layer")
        ctx.result.note("This Unreal Engine has no parent setting on HLOD layers, so far copies stay instanced far "
                        "versions with no simplified mesh beyond.")
        return
    path = assembly.FAR_HLOD_PARENT_LAYER
    made = ue.load(path) is None
    parent = layer_at(ctx, path, LAYER_TYPE)
    report["parent"] = path
    if made or ue.get_tag(parent, CHAIN_TAG) != CHAIN_VERSION:
        parent_settings(ctx, parent, report)
        ue.set_tag(parent, CHAIN_TAG, CHAIN_VERSION)
        report["set"] = True
        if not made:
            ctx.touched(parent, path)
    if ue.get_tag(layer, CHAIN_TAG) != CHAIN_VERSION:
        ue.try_set(layer, "parent_layer", parent)
        ue.set_tag(layer, CHAIN_TAG, CHAIN_VERSION)
        report["set"] = True
        ctx.touched(layer, assembly.FAR_HLOD_LAYER)
    night_bake(ctx, parent, report)
    if report["note"]:
        ctx.result.note(report["note"])
    ctx.result.note("HLOD chain: %s places the far versions up to %d m; beyond, %s draws one simplified mesh per %d "
                    "m cell, in Lumen's far field when the project turns it on." % (
                        assembly.FAR_HLOD_LAYER.rsplit("/", 1)[-1], loading_range_m(layer), path.rsplit("/", 1)[-1],
                        int(dict(PARENT_SETTINGS)["cell_size"] / 100)))


# Returns a layer's loading range in metres, or the engine's default when this engine does not say.
def loading_range_m(layer):
    value = ue.try_get(layer, "loading_range", 51200.0)
    return int(round(float(value if isinstance(value, (int, float)) else 51200.0) / 100.0))


# Puts the parent layer's settings on: its cells and range, Lumen's far field, the glow baked with the other
# textures and the HLOD material that lets the glow follow the night. Notes the settings this engine lacks.
def parent_settings(ctx, parent, report):
    for name, value in PARENT_SETTINGS + ((FAR_FIELD, True),):
        if ue.try_get(parent, name, MISSING) is MISSING or not ue.try_set(parent, name, value):
            report["missing"].append(name)
    settings = ue.try_get(parent, "hlod_builder_settings")
    if settings is None or "Approximate" not in type_name(settings):
        report["missing"].append("hlod_builder_settings")
        return
    if not bake_glow(settings):
        report["missing"].append("emissive_map")
    if ue.try_get(settings, "hlod_material", MISSING) is MISSING:
        report["missing"].append("hlod_material")
        report["note"] = "This Unreal Engine takes no HLOD material, so the far simplified mesh keeps its day look."
        return
    material, report["note"] = hlod_material.ensure(ctx, base_material(settings))
    if material is not None and ue.try_set(settings, "hlod_material", material):
        report["material"] = hlod_material.PATH


# Makes the parent layer bake its meshes with NightAmount at 1, so the lit windows of the far version are in the baked
# glow picture; the HLOD material then multiplies that glow by the real night amount (issue 221). Done once per night
# version, and again when the layer was tagged by an earlier version that set the engine's class itself, or Plynth's
# modifier class is gone. Records on the report whether it is on; an engine without the modifier keeps the far cells
# dark at night, which is said once in the send's notes.
def night_bake(ctx, parent, report):
    if ue.get_tag(parent, NIGHT_TAG) == NIGHT_VERSION and uses_night_class(parent):
        claim_modifier(ctx)
        report["night_bake"] = True
        return
    collection = hlod_material.night_collection(ctx)
    report["night_bake"] = collection is not None and set_night_modifier(ctx, parent, collection)
    if report["night_bake"]:
        ue.set_tag(parent, NIGHT_TAG, NIGHT_VERSION)
        ctx.touched(parent, assembly.FAR_HLOD_PARENT_LAYER)
    else:
        ctx.result.note("This Unreal Engine cannot bake the night into the simplified far mesh, so lit windows show "
                        "there by day only up to the far layer's range.")


# True when the layer's modifier class is Plynth's night modifier Blueprint and that Blueprint is there.
def uses_night_class(parent):
    found = ue.try_get(parent, "hlod_modifier_class")
    if found is None or not ue.exists(MODIFIER_PATH):
        return False
    try:
        return ue.package_path(found.get_path_name()) == MODIFIER_PATH
    except Exception:
        return False


# Marks Plynth's night modifier Blueprint as one this send keeps.
def claim_modifier(ctx):
    found = ue.load(MODIFIER_PATH)
    if found is not None:
        ctx.claim_shared(found, MODIFIER_PATH, "unchanged", TAG)


# Gives the layer Plynth's modifier class that sets NightAmount to 1 while baking. Returns False when the engine has no
# such modifier or one of its settings, or the class could not be made.
def set_night_modifier(ctx, parent, collection):
    modifier = getattr(unreal, NIGHT_MODIFIER, None)
    parameter = getattr(unreal, "HLODModifierScalarParameter", None)
    if modifier is None or parameter is None:
        return False
    if ue.try_get(parent, "hlod_modifier_class", MISSING) is MISSING:
        return False
    made_class = night_modifier_class(ctx, modifier, parameter, collection)
    return made_class is not None and ue.try_set(parent, "hlod_modifier_class", made_class)


# Returns the class of Plynth's night modifier Blueprint, a child of the engine's modifier whose defaults name the
# collection and NightAmount at 1, making the Blueprint when it is missing and putting its defaults right when they
# are not. Returns None when it could not be made or its defaults could not be set.
def night_modifier_class(ctx, modifier, parameter, collection):
    blueprint = ue.load(MODIFIER_PATH)
    action = "unchanged"
    if blueprint is None:
        folder, _, name = MODIFIER_PATH.rpartition("/")
        ue.make_folder(folder)
        try:
            factory = unreal.BlueprintFactory()
            factory.set_editor_property("parent_class", modifier)
            blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, unreal.Blueprint, factory)
        except Exception as error:
            ue.warn("the night HLOD modifier could not be made: %s" % error)
            blueprint = None
        if blueprint is None:
            return None
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        action = "created"
    try:
        made_class = unreal.EditorAssetLibrary.load_blueprint_class(MODIFIER_PATH)
        default = unreal.get_default_object(made_class)
    except Exception as error:
        ue.warn("the night HLOD modifier's defaults could not be read: %s" % error)
        return None
    if not night_defaults_right(default, collection):
        made = parameter()
        if not (ue.try_set(made, "parameter_name", night.NIGHT_AMOUNT) and set_first(made, MODIFIER_VALUE, 1.0)):
            return None
        if not (set_first(default, MODIFIER_COLLECTION, collection) and ue.try_set(default, "scalar_parameters", [made])):
            return None
        ue.try_call(blueprint, "modify")
        if action == "unchanged":
            action = "updated"
    ctx.claim_shared(blueprint, MODIFIER_PATH, action, TAG)
    return made_class


# True when the modifier's defaults name the collection and set NightAmount to 1.
def night_defaults_right(default, collection):
    found = None
    for name in MODIFIER_COLLECTION:
        found = ue.try_get(default, name, MISSING)
        if found is not MISSING:
            break
    if found is MISSING or found != collection:
        return False
    parameters = ue.try_get(default, "scalar_parameters") or []
    if len(parameters) != 1:
        return False
    value = None
    for name in MODIFIER_VALUE:
        value = ue.try_get(parameters[0], name, MISSING)
        if value is not MISSING:
            break
    return str(ue.try_get(parameters[0], "parameter_name", "")) == night.NIGHT_AMOUNT and value == 1.0


# Sets the first of the property names the object has. Returns False when it has none of them.
def set_first(obj, names, value):
    for name in names:
        if ue.try_get(obj, name, MISSING) is not MISSING:
            return ue.try_set(obj, name, value)
    return False


# Returns the class name of an engine object.
def type_name(obj):
    try:
        return obj.get_class().get_name()
    except Exception:
        return type(obj).__name__


# Turns on the baked glow texture of an approximated layer's settings. Returns False when this engine lacks one of
# the settings on the way.
def bake_glow(settings):
    mesh = ue.try_get(settings, "mesh_approximation_settings")
    material = ue.try_get(mesh, "material_settings") if mesh is not None else None
    if material is None or not ue.try_set(material, "emissive_map", True):
        return False
    return ue.try_set(mesh, "material_settings", material) and ue.try_set(settings, "mesh_approximation_settings", mesh)


# Returns the package path of the HLOD material the settings name, to copy Plynth's from, or None when they name
# none or already name Plynth's.
def base_material(settings):
    current = ue.try_get(settings, "hlod_material")
    if current is None:
        return None
    path = current.get_path_name().split(".")[0]
    return None if path == hlod_material.PATH else path


# Gives the building's Blueprint its World Partition settings: whether its copies stream in and out with the grid
# and the HLOD layer that merges far copies, making the layer when the job names one that is missing. The settings
# only take effect in a World Partition level; in any other level they are kept and do nothing. A send with a far
# version and no layer named uses Plynth's far layer, so streamed out copies show their far version, with a parent
# layer that draws one simplified mesh per cell farther out (issue 269). A layer the job names is never changed.
# Compiles the Blueprint when a setting changed, so every placed copy follows. The inside Blueprint, when the send set
# the inside apart, streams like the building and has no HLOD layer: the inside is on a data layer and never far.
@step("world", 101, "level_failed", applies=lambda ctx: getattr(ctx, "blueprint_plan", None) is not None)
def apply(ctx):
    loaded, _ = settings(ctx.job)
    layer_path = assembly.hlod_layer(ctx)
    kind = FAR_LAYER_TYPE if layer_path == assembly.FAR_HLOD_LAYER else LAYER_TYPE
    layer = layer_at(ctx, layer_path, kind) if layer_path else None
    if layer is not None and uses_chain(ctx):
        chain(ctx, layer)
    made = ue.load(blueprint.blueprint_path(ctx))
    if made is None:
        return
    if set_world(blueprint.blueprint_path(ctx), loaded, layer):
        unreal.BlueprintEditorLibrary.compile_blueprint(made)
        ctx.touched(made, blueprint.blueprint_path(ctx))
    for part, _ in interior_floors.parts(ctx):
        # The floors of an inside always stream: that is what they are apart for.
        path = interior_path(ctx, part)
        inside = ue.load(path)
        if inside is not None and set_world(path, loaded or part != interior_floors.SHARED, None):
            unreal.BlueprintEditorLibrary.compile_blueprint(inside)
            ctx.touched(inside, path)
    ctx.result.note("World Partition: copies %s, HLOD layer %s." % (
        "stream in and out with the grid" if loaded else "always loaded", layer_path or "none"))
