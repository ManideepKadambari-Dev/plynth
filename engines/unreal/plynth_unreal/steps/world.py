import unreal

from .. import assembly, ue
from ..errors import LinkError
from ..registry import step
from . import blueprint
from .interior_blueprint import interior_path

# The library tag of an HLOD layer Plynth made, so no building counts it as its own.
TAG = "Plynth.Classes"
# How a layer Plynth makes merges far buildings: one simplified mesh with baked textures, the cheapest to draw. Plynth's
# own far layer instead places each building's far version as it is, which is already that simple mesh.
LAYER_TYPE = "MESH_APPROXIMATE"
FAR_LAYER_TYPE = "INSTANCING"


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


# Gives the building's Blueprint its World Partition settings: whether its copies stream in and out with the grid
# and the HLOD layer that merges far copies, making the layer when the job names one that is missing. The settings
# only take effect in a World Partition level; in any other level they are kept and do nothing. A send with a far
# version and no layer named uses Plynth's far layer, so streamed out copies show their far version. Compiles the
# Blueprint when a setting changed, so every placed copy follows. The inside Blueprint, when the send set the inside
# apart, streams like the building and has no HLOD layer: the inside is on a data layer and never far.
@step("world", 101, "level_failed", applies=lambda ctx: getattr(ctx, "blueprint_plan", None) is not None)
def apply(ctx):
    loaded, _ = settings(ctx.job)
    layer_path = assembly.hlod_layer(ctx)
    kind = FAR_LAYER_TYPE if layer_path == assembly.FAR_HLOD_LAYER else LAYER_TYPE
    layer = layer_at(ctx, layer_path, kind) if layer_path else None
    made = ue.load(blueprint.blueprint_path(ctx))
    if made is None:
        return
    if set_world(blueprint.blueprint_path(ctx), loaded, layer):
        unreal.BlueprintEditorLibrary.compile_blueprint(made)
        ctx.touched(made, blueprint.blueprint_path(ctx))
    inside = ue.load(interior_path(ctx)) if getattr(ctx, "interior_components", None) else None
    if inside is not None and set_world(interior_path(ctx), loaded, None):
        unreal.BlueprintEditorLibrary.compile_blueprint(inside)
        ctx.touched(inside, interior_path(ctx))
    ctx.result.note("World Partition: copies %s, HLOD layer %s." % (
        "stream in and out with the grid" if loaded else "always loaded", layer_path or "none"))
