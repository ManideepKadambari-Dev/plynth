import unreal

from .. import ue

# The material the simplified far mesh of Plynth's parent HLOD layer draws with: the engine's HLOD flatten material
# with its glow multiplied by the night amount, so baked lit windows glow only at night.
PATH = "/Game/Plynth/Classes/M_Plynth_HLOD_Far1"
# The engine's own HLOD flatten material, used when the layer names none.
ENGINE_MATERIAL = "/Engine/EngineMaterials/FlattenMaterial_VT"
# The night scalar of Plynth's material parameter collection (night.py).
NIGHT_AMOUNT = "NightAmount"
# Written as the material's source tag, so a later version of the graph can tell an older one.
VERSION = "hlod-material-1"
TAG = "Plynth.Classes"


# Returns Plynth's material parameter collection, or None when this Plynth has no night collection or it could not
# be made.
def night_collection(ctx):
    try:
        from .. import night
    except ImportError:
        return None
    try:
        return night.ensure_mpc(ctx)
    except Exception as error:
        ue.warn("the night collection could not be made: %s" % error)
        return None


# Returns the HLOD material Plynth's parent layer uses, making it from the base material when it is missing, and a
# sentence for the result when it could not be made (then the material is None and the far mesh keeps its day look).
def ensure(ctx, base_path):
    found = ue.load(PATH)
    if found is not None:
        ctx.claim_shared(found, PATH, "unchanged", TAG)
        return found, None
    collection = night_collection(ctx)
    if collection is None:
        return None, "This Plynth has no night collection, so the far simplified mesh keeps its day look at night."
    base = base_path or ENGINE_MATERIAL
    folder, _, name = PATH.rpartition("/")
    ue.make_folder(folder)
    try:
        material = unreal.EditorAssetLibrary.duplicate_asset(base, PATH)
    except Exception as error:
        ue.warn("the HLOD material could not be copied from %s: %s" % (base, error))
        material = None
    if material is None:
        return None, ("Unreal Engine could not copy its HLOD material %s, so the far simplified mesh keeps its day "
                      "look at night." % base)
    if not glow_at_night(material, collection):
        ue.delete(PATH)
        return None, ("The HLOD material %s has no glow input to follow the night, so the far simplified mesh keeps "
                      "its day look at night." % base)
    ctx.claim_shared(material, PATH, "created", TAG, VERSION)
    return material, None


# Multiplies what feeds the material's glow by the night amount of the collection. Returns False when the material
# has no glow input or a link could not be made.
def glow_at_night(material, collection):
    library = unreal.MaterialEditingLibrary
    glow = ue.enum_value("MaterialProperty", "MP_EMISSIVE_COLOR")
    if glow is None:
        return False
    source = ue.try_call(library, "get_material_property_input_node", material, glow)
    if source is None:
        return False
    output = ue.try_call(library, "get_material_property_input_node_output_name", material, glow) or ""
    times = library.create_material_expression(material, unreal.MaterialExpressionMultiply, -300, 600)
    night = library.create_material_expression(material, unreal.MaterialExpressionCollectionParameter, -600, 700)
    if times is None or night is None:
        return False
    if not (ue.try_set(night, "collection", collection) and ue.try_set(night, "parameter_name", NIGHT_AMOUNT)):
        return False
    if not library.connect_material_expressions(source, output, times, "A"):
        return False
    if not library.connect_material_expressions(night, "", times, "B"):
        return False
    if not library.connect_material_property(times, "", glow):
        return False
    library.recompile_material(material)
    return True
