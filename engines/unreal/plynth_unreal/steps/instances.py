import time
import unreal

from .. import accent_glow, facts, instance_plan, instance_state, kept, library_manifest, link_bundle, shared_content, ue
from ..context import value_hash
from ..errors import LinkError
from ..master import GRAPH_VERSION, MODE_EXPRESSION, TAG_SHADING_MODE
from ..parameters import BLEND_MODES, SHADING_MODELS
from ..registry import step


# Makes or updates one material instance for each material of the materials file, with the master as parent. A
# building's own material is made once in Shared/Materials as MI_<key>_<content hash> (issue 268), so every building
# that shows it the same way uses one instance. A library material has one shared instance in Library/Materials
# instead. An instance the user changed is left as it is and listed in ctx.edited, and so is the building's own
# MI_<key> of an earlier send that the user changed. What a material shows that the master cannot carry is recorded
# in the result and in ctx.not_exact by instance name. Runs before the meshes, so each is built and saved once with its
# materials on. Without a library the pictures come in with the meshes, and it runs after them (run_late).
@step("instances", 23, "material_failed", applies=lambda ctx: ctx.pack and ctx.job["library"] is not None)
def run(ctx):
    weathering = ctx.doc.get("weathering") is not None
    shape_wear = bool((ctx.job.get("looks") or {}).get("shape_wear"))
    parent = ctx.parents["master"]
    mode = ue.get_tag(parent, TAG_SHADING_MODE)
    for entry in ctx.doc["materials"]:
        wanted = instance_plan.plan(entry, ctx.texture_assets, weathering, shape_wear)
        accent_glow.apply(ctx, entry, wanted)
        ctx.instances[entry["key"]] = build(ctx, entry, wanted, parent, mode)


# Makes the material instances of a job without a library.
@step("instances_late", 70, "material_failed", applies=lambda ctx: ctx.pack and ctx.job["library"] is None)
def run_late(ctx):
    run(ctx)


# Makes or updates the instance of one material entry where it belongs and returns it. owner is None for a building's
# own material and (folder, tag) for an instance a library asset keeps in its own folder; a library material
# always goes to the library's shared folder. A building's own material goes to Shared/Materials unless it binds a
# texture of the building's own folder, such as the room pictures of fake interiors.
TIMES = {"make": 0.0, "fill_params": 0.0, "overrides": 0.0, "update": 0.0}


def build(ctx, entry, wanted, parent, mode, owner=None):
    reference = instance_plan.shared_reference(entry) if ctx.library is not None else None
    stamps = texture_stamps(ctx, wanted)
    source_hash = value_hash("instance", wanted, GRAPH_VERSION, mode, stamps)
    if reference is not None:
        content = value_hash("shared", reference["key"], wanted, GRAPH_VERSION, mode)
        name = instance_plan.shared_name(reference, content)
        folder, tag = ctx.library_materials_folder, "material:" + reference["id"]
    elif owner:
        name = instance_plan.instance_name(entry)
        folder, tag = owner[0], owner[1]
    elif shareable(ctx, wanted):
        own = kept_own(ctx, entry)
        if own is not None:
            return own
        source_hash = shared_hash(ctx, wanted, mode, stamps)
        folder, tag = shared_content.MATERIALS_FOLDER, shared_content.TAG
        name = shared_name(ctx, entry, source_hash)
    else:
        name = instance_plan.instance_name(entry)
        folder, tag = ctx.materials_folder, None
    path = folder + "/" + name
    if wanted["not_exact"]:
        ctx.not_exact[name] = wanted["not_exact"]
        ctx.result.not_exact(name, wanted["not_exact"])
    claim = ctx.claim if tag is None else (lambda asset, where, action, stamp=None:
                                           ctx.claim_shared(asset, where, action, tag, stamp))
    if settled(ctx, path, source_hash, tag is not None):
        ctx.keep(path, "material_instance")
        return note(ctx, path, kept.Kept(path), wanted)
    instance = ue.load(path)
    if instance is not None:
        if instance_state.user_edited(ctx, instance, tag is not None):
            ue.warn("%s was changed after Plynth made it, so it is left as it is" % path)
            if path not in ctx.edited:
                ctx.edited.append(path)
            claim(instance, path, "unchanged")
            return note(ctx, path, instance, None)
        if ctx.unchanged(instance, source_hash) and isinstance(instance, unreal.MaterialInstanceConstant):
            claim(instance, path, "unchanged")
            return note(ctx, path, instance, wanted)
    action = "created" if instance is None else "updated"
    if instance is None:
        ue.make_folder(folder)
        mark = time.monotonic()
        instance = make(entry, name, folder)
        TIMES["make"] += time.monotonic() - mark
        if folder == shared_content.MATERIALS_FOLDER:
            shared_content.remember(ctx, folder, path)
    fill(ctx, instance, wanted, parent, mode)
    claim(instance, path, action, source_hash)
    instance_state.record(instance)
    return note(ctx, path, instance, wanted)


# True when what is known of an instance says it is Plynth's, untouched by the user and of this content, so it need not be
# loaded.
def settled(ctx, path, source_hash, shared):
    book = facts.book()
    if not book.knows(path, "kind", "edited") or book.get(path, "edited") or not ctx.still_holds(path, source_hash):
        return False
    if shared:
        return book.tag(path, library_manifest.TAG_LIBRARY) != ""
    return book.tag(path, ue.TAG_BUILDING) == ctx.building


# Returns True when a building's own material can go to the shared folder: every texture it binds is outside the
# building's folder.
def shareable(ctx, wanted):
    return shared_content.can_share(ctx.content_path, [texture_path(ctx, name) for name in wanted["textures"].values()])


# Returns the asset name of a building material's shared instance: MI_<key>_<hash start>, or the name of an instance
# of the same content another key made, so equal materials of other names are one instance too.
def shared_name(ctx, entry, source_hash):
    name = shared_content.instance_name(entry["key"], source_hash)
    folder = shared_content.MATERIALS_FOLDER
    if ue.exists(folder + "/" + name):
        return name
    found = shared_content.find_by_content(ctx, folder, source_hash)
    return found.rsplit("/", 1)[-1] if found else name


# Returns the content hash of a shared instance: everything it sets, with the full path and source fingerprint of
# each texture it binds, the master graph and the shading mode. Two buildings get the same hash only when the
# instance would be the same asset.
def shared_hash(ctx, wanted, mode, stamps):
    bound = dict(wanted, textures=dict((parameter, texture_path(ctx, name))
                                       for parameter, name in wanted["textures"].items()))
    return value_hash("shared-building", bound, GRAPH_VERSION, mode, stamps)


# Returns the building's own MI_<key> of an earlier send when the user changed it, so the building keeps showing it
# (listed in ctx.edited), or None. One Plynth made and left alone is no longer used, and the cleanup step deletes it.
def kept_own(ctx, entry):
    path = ctx.materials_folder + "/" + instance_plan.instance_name(entry)
    book = facts.book()
    if book.knows(path, "edited") and not book.get(path, "edited") and book.tag(path, ue.TAG_BUILDING) == ctx.building:
        return None
    instance = ue.load(path)
    if instance is None or not instance_state.user_edited(ctx, instance):
        return None
    ue.warn("%s was changed after Plynth made it, so the building keeps it instead of the shared instance" % path)
    if path not in ctx.edited:
        ctx.edited.append(path)
    ctx.claim(instance, path, "unchanged")
    keep_bound_textures(ctx, instance)
    return note(ctx, path, instance, None)


# Keeps the textures of the building's own folder that a kept instance binds, which the textures step of a send
# before issue 268 put there, so the cleanup step does not delete them under it.
def keep_bound_textures(ctx, instance):
    for value in ue.try_get(instance, "texture_parameter_values", []) or []:
        texture = ue.try_get(value, "parameter_value")
        if texture is None:
            continue
        path = ue.package_path(texture.get_path_name())
        if path.startswith(ctx.content_path + "/") and path not in ctx.expected:
            ctx.claim(texture, path, "unchanged")


# Notes an instance this send keeps, with the plan it was made from (None for one the user changed), so the texture
# binding check can read every Plynth instance. Returns the instance.
def note(ctx, path, instance, wanted):
    ctx.made_instances[path] = (instance, wanted)
    return instance


# Makes an empty material instance of a name in a folder.
def make(entry, name, folder):
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    instance = tools.create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    if not isinstance(instance, unreal.MaterialInstanceConstant):
        raise LinkError("material_failed", "Unreal Engine could not make the material %s." % entry["key"])
    return instance


# Returns the package path of a texture a plan names: a full path as it is, a name inside the folder the instances
# find their textures in.
def texture_path(ctx, asset_name):
    return asset_name if asset_name.startswith("/") else ctx.texture_folder + "/" + asset_name


# Returns the source fingerprints of the textures an instance uses, so a new texture updates the instance.
def texture_stamps(ctx, wanted):
    stamps = {}
    for parameter, asset_name in wanted["textures"].items():
        stamps[parameter] = facts.book().tag(texture_path(ctx, asset_name), ue.TAG_SOURCE) or ""
    return stamps


# Returns a texture by path, loaded once for as long as ctx.texture_cache lives (a step that makes many instances sets it).
# A texture used by hundreds of instances is then read from disk once.
def load_texture(ctx, path):
    cache = getattr(ctx, "texture_cache", None)
    if cache is None:
        return ue.load(path)
    if path not in cache:
        cache[path] = ue.load(path)
    return cache[path]


# Clears an instance and sets its parent, the switches, maps, values and property overrides of the plan.
def fill(ctx, instance, wanted, parent, mode=None):
    library = unreal.MaterialEditingLibrary
    mark = time.monotonic()
    textures = {}
    for parameter, asset_name in wanted["textures"].items():
        texture = load_texture(ctx, texture_path(ctx, asset_name))
        if texture is None:
            raise LinkError("material_failed", "The material %s uses the texture %s, which was not imported."
                            % (instance.get_name(), asset_name))
        textures[parameter] = texture
    for parameter, asset_name in wanted.get("defaults", {}).items():
        texture = ue.load(ctx.master_folder + "/" + asset_name)
        if texture is None:
            raise LinkError("material_failed", "The material %s uses the default texture %s, which was not made."
                            % (instance.get_name(), asset_name))
        textures[parameter] = texture
    vectors = dict((name, unreal.LinearColor(*values)) for name, values in wanted["vectors"].items())
    plugin = link_bundle.plugin_library()
    filler = getattr(plugin, "fill_material_instance", None) if plugin is not None else None
    if filler is not None:
        # One call sets the parent, the switches, the pictures and the numbers and updates the instance once; the editor's
        # own setters update it after every value.
        try:
            filled = filler(instance, parent, dict(wanted["switches"]), textures,
                            dict((name, float(number)) for name, number in wanted["scalars"].items()), vectors)
        except Exception as error:
            ue.warn("the plugin could not fill %s (%s), so it is filled one value at a time" % (instance.get_name(), error))
            filled = False
        if filled:
            TIMES["fill_params"] += time.monotonic() - mark
            mark = time.monotonic()
            set_overrides(instance, wanted["overrides"], mode)
            TIMES["overrides"] += time.monotonic() - mark
            mark = time.monotonic()
            library.update_material_instance(instance)
            TIMES["update"] += time.monotonic() - mark
            return
    library.set_material_instance_parent(instance, parent)
    library.clear_all_material_instance_parameters(instance)
    for name, state in wanted["switches"].items():
        library.set_material_instance_static_switch_parameter_value(instance, name, state)
    for parameter, texture in textures.items():
        library.set_material_instance_texture_parameter_value(instance, parameter, texture)
    for name, number in wanted["scalars"].items():
        library.set_material_instance_scalar_parameter_value(instance, name, number)
    for name, values in wanted["vectors"].items():
        library.set_material_instance_vector_parameter_value(instance, name, unreal.LinearColor(*values))
    TIMES["fill_params"] += time.monotonic() - mark
    mark = time.monotonic()
    set_overrides(instance, wanted["overrides"], mode)
    TIMES["overrides"] += time.monotonic() - mark
    mark = time.monotonic()
    library.update_material_instance(instance)
    TIMES["update"] += time.monotonic() - mark


# Sets the instance's property overrides: the blend mode and two sided setting, the opacity level a cut-out is cut
# at, and the shading model when the master lets instances choose it. An override that is not needed is cleared, so
# the master's value shows.
def set_overrides(instance, wanted, mode):
    overrides = ue.try_get(instance, "base_property_overrides")
    if overrides is None:
        if wanted["two_sided"] or wanted["blend"] != "opaque" or wanted["model"] != "standard":
            ue.warn("this engine has no material instance overrides; %s keeps the master's blend, model and sides"
                    % instance.get_name())
        return
    blend = ue.enum_value("BlendMode", BLEND_MODES[wanted["blend"]])
    ue.try_set(overrides, "override_blend_mode", wanted["blend"] != "opaque")
    if blend is not None:
        ue.try_set(overrides, "blend_mode", blend)
    ue.try_set(overrides, "override_two_sided", bool(wanted["two_sided"]))
    ue.try_set(overrides, "two_sided", bool(wanted["two_sided"]))
    set_opacity_clip(overrides, wanted.get("opacity_clip"))
    if mode != MODE_EXPRESSION:
        model = ue.enum_value("MaterialShadingModel", SHADING_MODELS[wanted["model"]])
        ue.try_set(overrides, "override_shading_model", wanted["model"] != "standard")
        if model is not None:
            ue.try_set(overrides, "shading_model", model)
    ue.try_set(instance, "base_property_overrides", overrides)


# Sets the opacity level a cut-out is cut at, or clears it so the master's level shows. An engine without the
# setting keeps the master's level.
def set_opacity_clip(overrides, clip):
    if ue.try_get(overrides, "override_opacity_mask_clip_value") is None:
        if clip is not None:
            ue.warn("this engine has no opacity clip override, so a cut-out keeps the master's level")
        return
    ue.try_set(overrides, "override_opacity_mask_clip_value", clip is not None)
    if clip is not None:
        ue.try_set(overrides, "opacity_mask_clip_value", float(clip))
