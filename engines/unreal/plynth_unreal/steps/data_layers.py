import unreal

from .. import interior_floors, ue
from ..errors import LinkError
from ..registry import step
from . import interior_blueprint, upgrade

# The data layer every building's inside goes on, one for the whole project. The C++ side has the same path
# (kUnrealInteriorDataLayerPath in UnrealLink.h); it is not a user setting.
LAYER_PATH = "/Game/Plynth/DataLayers/DL_Plynth_Interiors"
# The library tag of a data layer Plynth made, so no building counts it as its own.
TAG = "Plynth.DataLayers"
# The engine names the data layer calls need, in the editor of Unreal 5.8 and 5.9.
CLASSES = ("DataLayerEditorSubsystem", "DataLayerAsset", "DataLayerFactory", "DataLayerCreationParameters")
CALLS = ("get_data_layer_instance", "create_data_layer_instance", "add_actors_to_data_layer",
         "get_actors_from_data_layer")


# Says whether the open level is a World Partition level.
def partitioned():
    library = getattr(unreal, "WorldPartitionBlueprintLibrary", None)
    if library is None:
        return False
    try:
        world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
        return library.get_data_layer_manager(world) is not None
    except Exception:
        return False


# Returns the data layer editor subsystem. Fails with a plain sentence when this engine does not have the calls Plynth
# needs, naming what is missing.
def subsystem():
    missing = [name for name in CLASSES if getattr(unreal, name, None) is None]
    found = None
    if "DataLayerEditorSubsystem" not in missing:
        try:
            found = unreal.get_editor_subsystem(unreal.DataLayerEditorSubsystem)
        except Exception:
            found = None
        if found is None:
            missing.append("the data layer subsystem")
        else:
            missing += [name for name in CALLS if not hasattr(found, name)]
    if missing:
        raise LinkError("level_failed", "This Unreal Engine does not give Plynth the data layer calls it needs (%s). "
                        "Put the interior copies on a data layer by hand, or update the Plynth script."
                        % ", ".join(missing))
    return found


# Returns the data layer asset, making it once when it is missing, as a runtime data layer: a new data layer asset is
# an editor one, which the game never loads or unloads. One made as an editor layer by an earlier send is turned into a
# runtime one. Fails the send when something else is there.
def layer_asset(ctx):
    found = ue.load(LAYER_PATH)
    if found is not None:
        if not isinstance(found, unreal.DataLayerAsset):
            raise LinkError("level_failed", "%s is a %s, not a data layer. Move or rename it." % (
                LAYER_PATH, found.get_class().get_name()))
        ctx.claim_shared(found, LAYER_PATH, "unchanged", TAG)
        if not is_runtime(found):
            set_runtime(found)
            ctx.touched(found, LAYER_PATH)
            ue.save_folder(LAYER_PATH.rpartition("/")[0])
        return found
    folder, _, name = LAYER_PATH.rpartition("/")
    ue.make_folder(folder)
    made = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, unreal.DataLayerAsset,
                                                                  unreal.DataLayerFactory())
    if made is None:
        raise LinkError("level_failed", "The data layer %s could not be made." % LAYER_PATH)
    set_runtime(made)
    ctx.claim_shared(made, LAYER_PATH, "created", TAG)
    ue.save_folder(folder)
    return made


# Returns the engine's runtime data layer type, or None when this engine does not name it.
def runtime_type():
    return ue.enum_value("DataLayerType", "RUNTIME")


# True when a data layer asset is a runtime data layer.
def is_runtime(asset):
    wanted = runtime_type()
    return wanted is not None and ue.try_get(asset, "data_layer_type") == wanted


# Makes a data layer asset a runtime data layer. Warns when this engine does not let Plynth.
def set_runtime(asset):
    wanted = runtime_type()
    if wanted is None or not ue.try_set(asset, "data_layer_type", wanted):
        ue.warn("could not make %s a runtime data layer; set its type to Runtime by hand" % LAYER_PATH)


# Returns the level's instance of the data layer asset, adding it to the level when the level has none yet.
def layer_instance(tool, asset):
    found = tool.get_data_layer_instance(asset)
    if found is not None:
        return found
    params = unreal.DataLayerCreationParameters()
    params.set_editor_property("data_layer_asset", asset)
    params.set_editor_property("is_private", False)
    made = tool.create_data_layer_instance(params)
    if made is None:
        raise LinkError("level_failed", "The open level could not take the data layer %s." % LAYER_PATH)
    return made


# Returns the object paths of the actors on a data layer instance.
def members(tool, instance):
    return set(actor.get_path_name() for actor in tool.get_actors_from_data_layer(instance) or [])


# Takes the copies of an inside that is now sent floor by floor off the shared data layer an earlier send put them on.
def take_off(ctx):
    asset = ue.load(LAYER_PATH) if partitioned() else None
    if asset is None:
        return
    tool = subsystem()
    instance = tool.get_data_layer_instance(asset)
    if instance is None:
        return
    there = members(tool, instance)
    copies = [actor for part, _ in interior_floors.parts(ctx) for actor in interior_blueprint.interior_copies(ctx, part)
              if actor.get_path_name() in there]
    if not copies:
        return
    with upgrade.transaction("Plynth: data layer of %s" % ctx.building):
        if not ue.try_call(tool, "remove_actors_from_data_layer", copies, instance):
            ctx.result.note("Unreal Engine did not take %d interior copies of %s off the data layer %s. Take them off by hand, "
                            "or they stay unloaded in the game." % (len(copies), ctx.building, LAYER_PATH))


# Puts every interior copy of the building on the shared data layer, in a World Partition level. The asset is made once
# and the level gets its instance of it the first time. A level without World Partition keeps the copies where they
# are and the result's data_layer stays empty. An inside sent floor by floor stays off it, since each floor loads by its own
# place and a data layer starts unloaded in the game. The copies hold the data layer by their own setting, so a later send
# only adds the ones that are not on it yet.
@step("data_layers", 103, "level_failed", applies=lambda ctx: interior_blueprint.split(ctx))
def run(ctx):
    if interior_floors.apart(ctx):
        take_off(ctx)
        return
    copies = interior_blueprint.interior_copies(ctx)
    if not copies:
        return
    if not partitioned():
        ctx.result.note("The open level has no World Partition, so the interior copies of %s are not on a data layer."
                        % ctx.building)
        return
    tool = subsystem()
    asset = layer_asset(ctx)
    with upgrade.transaction("Plynth: data layer of %s" % ctx.building):
        instance = layer_instance(tool, asset)
        there = members(tool, instance)
        waiting = [actor for actor in copies if actor.get_path_name() not in there]
        if waiting and not tool.add_actors_to_data_layer(waiting, instance):
            ctx.result.note("Unreal Engine did not put %d interior copies of %s on the data layer." % (
                len(waiting), ctx.building))
    ctx.result.interior["data_layer"] = LAYER_PATH
    ctx.result.note("%d interior copies of %s are on the data layer %s." % (len(copies), ctx.building, LAYER_PATH))
