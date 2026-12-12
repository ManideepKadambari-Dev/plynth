import unreal

from . import ue

# Plynth's material parameter collection (issue 270): the one place a level, a Blueprint or a sequence sets the time
# of day for every Plynth building. NightAmount runs from 0 (day, the look of 0.5.4) to 1 (night); LitShare is the
# share of windows that are lit at night.
MPC_PATH = "/Game/Plynth/Classes/MPC_Plynth"
NIGHT_AMOUNT = "NightAmount"
LIT_SHARE = "LitShare"
SCALARS = {NIGHT_AMOUNT: 0.0, LIT_SHARE: 0.6}

# The library tag of Plynth's shared classes, so no building counts the collection as its own and remove keeps it.
TAG = "Plynth.Classes"


# Returns the collection, made the first time or loaded, with every parameter of SCALARS. A parameter the user added
# or a value the user changed is kept. Gives None, with a warning, when this engine cannot make it; the master then
# shows the day look only.
def ensure_mpc(ctx):
    made = getattr(ctx, "night_collection", None)
    if made is not None:
        return made
    try:
        collection, action = load_or_make()
        if add_missing(collection) and action == "unchanged":
            action = "updated"
    except Exception as error:
        ue.warn("the night collection %s could not be made, so windows keep the day look: %s" % (MPC_PATH, error))
        return None
    ctx.claim_shared(collection, MPC_PATH, action, TAG)
    ctx.night_collection = collection
    return collection


# Returns the collection and "unchanged", or a new one and "created". Raises when the engine makes none.
def load_or_make():
    found = ue.load(MPC_PATH)
    if found is not None:
        return found, "unchanged"
    folder, name = MPC_PATH.rsplit("/", 1)
    ue.make_folder(folder)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    made = tools.create_asset(name, folder, unreal.MaterialParameterCollection,
                              unreal.MaterialParameterCollectionFactoryNew())
    if made is None:
        raise RuntimeError("the asset tools made no collection")
    return made, "created"


# Gives the names of SCALARS the collection lacks.
def missing_scalars(collection):
    current = ue.try_get(collection, "scalar_parameters", None) or []
    names = set(str(item.get_editor_property("parameter_name")) for item in current)
    return [name for name in SCALARS if name not in names]


# Adds the parameters of SCALARS the collection lacks, at their defaults. Returns True when it added any.
def add_missing(collection):
    missing = missing_scalars(collection)
    if not missing:
        return False
    current = list(ue.try_get(collection, "scalar_parameters", None) or [])
    for name in missing:
        item = unreal.CollectionScalarParameter()
        item.set_editor_property("parameter_name", name)
        item.set_editor_property("default_value", float(SCALARS[name]))
        current.append(item)
    collection.set_editor_property("scalar_parameters", current)
    return True
