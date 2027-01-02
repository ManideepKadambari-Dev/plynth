import time

import unreal

from .. import assembly, component_state, components, interior_floors, light_scale, link_bundle, live, ue
from .. import blueprint_plan as bp
from .. import game_classes as gc
from .. import kept as instance_paths
from .. import lights_near, room_lights, set_aside
from ..context import value_hash
from ..errors import LinkError
from ..registry import step
from . import opening_holders, openings, upgrade

PIECE_VERSION = "piece-blueprint-1"
# The tag on a Blueprint holding the fingerprint of the components it was last brought in line with.
TAG_PLAN = "PlynthPlanHash"
MAKING = "_Making_"
ACTOR_TAGS = ("Plynth", "Plynth.Building")
FOLDER = "Plynth"


# Returns the package path of the building's Blueprint.
def blueprint_path(ctx):
    return ctx.content_path + "/" + bp.blueprint_name(ctx.building)


# Works out what the building's Blueprint holds this send, before anything is made: the components and the moving
# pieces, with the lights scaled to the level's sun. Refuses a route this version does not make.
@step("assembly", 84, "bad_job")
def gather(ctx):
    route = assembly.route_of(ctx.job)
    if route != "blueprint":
        raise LinkError("bad_job", "The job asks for the %s route, but this version makes each building as one "
                        "Blueprint only. Choose the Blueprint route in Plynth." % route)
    specs, ctx.piece_specs = assembly.plan(ctx)
    light_scale.apply(ctx, specs)
    specs = room_lights.apply_to(ctx, specs)
    ctx.components = bp.full_specs(specs)
    ctx.exterior_components = bp.exterior_specs(specs)
    ctx.groups = assembly.groups_of(ctx.job)


# Makes or updates the small Blueprint of each door leaf and window sash: its mesh, which simulates physics for a
# door, and a hinge that lets it turn about its vertical axis only. The building's Blueprint holds each one in a
# child actor component. A Blueprint that is there is updated in place, never made again, so its placed copies and
# the user's changes stay.
@step("piece_blueprints", 85, "import_failed", applies=lambda ctx: bool(getattr(ctx, "piece_specs", None)))
def make_pieces(ctx):
    ue.make_folder(ctx.blueprints_folder)
    ctx.piece_blueprints = {}
    for piece in ctx.piece_specs:
        path = ctx.blueprints_folder + "/" + piece["name"]
        blueprint, action, _ = load_or_make(ctx, ctx.blueprints_folder, piece["name"], build_piece)
        changed = update_piece(blueprint, piece)
        if changed or action == "created":
            unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        problem = openings.blueprint_problem(blueprint, path)
        if problem is not None:
            raise LinkError("import_failed", "The Blueprint %s of a moving piece is not complete: %s." % (path, problem))
        ctx.claim(blueprint, path, action if action == "created" else ("updated" if changed else "unchanged"),
                  value_hash("piece", PIECE_VERSION, piece))
        ctx.piece_blueprints[piece["label"]] = path


# Adds the leaf and the hinge to a new piece Blueprint.
def build_piece(blueprint):
    subsystem = components.subsystem()
    root = subsystem.k2_gather_subobject_data_for_blueprint(blueprint)[0]
    openings.add_component(subsystem, blueprint, root, unreal.StaticMeshComponent, openings.LEAF)
    openings.add_component(subsystem, blueprint, root, unreal.PhysicsConstraintComponent, openings.HINGE)


# Writes the piece's mesh, physics and hinge into its Blueprint. Returns True when anything changed.
def update_piece(blueprint, piece):
    _, found = components.read(blueprint)
    leaf = found.get(openings.LEAF, (None, None))[1]
    hinge = found.get(openings.HINGE, (None, None))[1]
    if leaf is None or hinge is None:
        raise LinkError("import_failed", "The Blueprint %s lacks its leaf or hinge." % blueprint.get_name())
    stamp = value_hash("piece", PIECE_VERSION, piece)
    tags = [str(tag) for tag in ue.try_get(leaf, "component_tags", [])]
    if bp.HASH_PREFIX + stamp in tags:
        return False
    mesh = ue.load(piece["path"])
    if mesh is None:
        raise LinkError("import_failed", "The mesh %s of a moving piece is missing." % piece["path"])
    leaf.set_editor_property("static_mesh", mesh)
    openings.set_up_leaf(leaf)
    ue.try_set(leaf, "ld_max_draw_distance", float(piece.get("max_draw_cm") or 0.0))
    openings.set_simulating(leaf, piece["kind"] == "door")
    openings.set_up_hinge(hinge, abs(float(piece["open_angle"])))
    ue.try_set(leaf, "component_tags", [unreal.Name(bp.MADE_TAG), unreal.Name(bp.HASH_PREFIX + stamp)])
    return True


# Loads the Blueprint at folder/name, or makes it: under a temporary name first, filled by build, compiled and
# only then given its name, so a half made Blueprint is never kept. Returns (Blueprint, "created" or "kept", what
# build returned or None).
def load_or_make(ctx, folder, name, build, parent=None):
    path = folder + "/" + name
    found = ue.load(path)
    if found is not None:
        return found, "kept", None
    temporary = name + MAKING + ctx.job["job_id"].replace("-", "_")
    ue.delete(folder + "/" + temporary)
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", parent or unreal.Actor)
    blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(temporary, folder, unreal.Blueprint, factory)
    if blueprint is None:
        raise LinkError("level_failed", "The Blueprint %s could not be made." % path)
    try:
        built = build(blueprint)
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        if not ue.assets().rename_asset(folder + "/" + temporary, path):
            raise RuntimeError("it could not be given its name")
    except Exception as error:
        ue.delete(folder + "/" + temporary)
        raise LinkError("level_failed", "The Blueprint %s could not be made: %s" % (path, error))
    return ue.load(path) or blueprint, "created", built


# Makes or updates BP_<Building>, the one Blueprint that holds the building (without its inside when the send set the
# inside apart, which BP_<Building>_Interior holds), then places one copy in the open
# level the first time. Only the components whose fingerprint changed are written again, a component the user
# added is never touched, and the Blueprint is compiled once when anything changed, which updates every placed
# copy in every loaded level. Later sends never move, add or remove placed copies.
@step("blueprint", 100, "level_failed")
def run(ctx):
    started = time.monotonic()
    path = blueprint_path(ctx)
    ctx.components, ctx.interior_components = bp.split_interior(ctx.components)
    ctx.components = opening_holders.convert(ctx, ctx.components, bp.blueprint_name(ctx.building))
    ctx.interior_parts = [(part, opening_holders.convert(ctx, specs, bp.interior_blueprint_name(ctx.building, part)))
                          for part, specs in interior_floors.split(ctx.interior_components)]
    ctx.interior_components = [item for _, specs in ctx.interior_parts for item in specs]
    ctx.components = add_near_lights(ctx, ctx.components)
    note_shown(ctx, ctx.components)
    note_shown(ctx, ctx.interior_components)
    fingerprint = plan_fingerprint(ctx)
    made_at = time.monotonic()
    blueprint, action, plan = load_or_make(ctx, ctx.content_path, bp.blueprint_name(ctx.building),
                                           lambda made: update(ctx, made))
    ue.log("blueprint made in %.1f s (%s, %d components)" % (time.monotonic() - made_at, action, len(ctx.components)))
    if action != "created":
        ue.log("blueprint plan %s, stored %s" % (fingerprint[:10], ue.get_tag(blueprint, TAG_PLAN)[:10]))
        if ue.get_tag(blueprint, TAG_PLAN) == fingerprint and not missing_components(ctx, blueprint):
            # The components are exactly what the last send wrote, so reading every one of them to find that out again is
            # the slowest thing a repeated send can do. The diff keeps nothing the user did that this skips: user values
            # are only looked at when a component changes. A component the user deleted is made again.
            plan = {"add": [], "change": [], "remove": [], "keep": [item["name"] for item in ctx.components], "blocked": [],
                    "kept": {}, "root": False}
        else:
            plan = update(ctx, blueprint)
            if bp.changes_anything(plan):
                unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        if link_bundle.needs_compile(blueprint):
            unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    if ue.get_tag(blueprint, TAG_PLAN) != fingerprint:
        ue.set_tag(blueprint, TAG_PLAN, fingerprint)
    live.remember(ctx, path, fingerprint)
    set_class_tags(ctx, blueprint)
    changed = action == "created" or bp.changes_anything(plan)
    ctx.claim(blueprint, path, action if action == "created" else ("updated" if changed else "unchanged"))
    ctx.blueprint_plan = plan
    ctx.result.blueprint = path
    ctx.result.components = {"added": len(plan["add"]), "changed": len(plan["change"]), "removed": len(plan["remove"])}
    ctx.result.note("%s: %d components added, %d changed, %d removed, %d kept in %.1f s." % (
        bp.blueprint_name(ctx.building), len(plan["add"]), len(plan["change"]), len(plan["remove"]),
        len(plan["keep"]), time.monotonic() - started))
    for item in plan["blocked"]:
        ctx.result.note("%s already has a component %s of its own, so Plynth left it and did not add its own."
                        % (bp.blueprint_name(ctx.building), item["name"]))
    ctx.result.instances = sum(len(item["values"]["instances"]) for item in ctx.components + ctx.interior_components
                               if item["kind"] == "instanced")
    if ctx.job["level"]["place_actors"]:
        place(ctx, blueprint)


# Notes in each planned component which material instances its slots show. A slot keeps its key when its paint changes, but
# the instance then has another name, and without the note the part would count as unchanged and keep the old one.
def note_shown(ctx, specs):
    for item in specs:
        keys = item["values"].get("materials")
        if keys:
            item["values"]["shown"] = [instance_paths.path_of(ctx.instances, key) if key else "" for key in keys]


# Returns the names of the planned components the Blueprint no longer has, such as one the user deleted. Only the names
# are read, not the components.
def missing_components(ctx, blueprint):
    have = components.names(blueprint)
    return [item["name"] for item in ctx.components
            if bp.send_group(item["group"]) in ctx.groups and item["name"].lower() not in have]


# Returns the fingerprint of what this send plans for the building's Blueprint: every component's own fingerprint, the
# send groups and the root's mobility.
def plan_fingerprint(ctx):
    return value_hash("blueprint-plan", [bp.spec_hash(item) for item in ctx.components],
                      [bp.spec_hash(item) for item in ctx.interior_components], sorted(ctx.groups),
                      bool(getattr(ctx, "static_mobility", False)))


# Returns the building's components with the near lights component when every Plynth light fades out by a max draw
# distance and its class is there, so the lights leave the scene in the game while the camera is too far for them to
# show. The lights never move into the inside Blueprint, so the building's own Blueprint is the one that holds it.
def add_near_lights(ctx, specs):
    out = lights_near.convert(specs, ue.load(gc.class_path("near_lights")) is not None)
    found = lights_near.component_of(out)
    if found is not None and getattr(ctx, "room_data", None):
        found["values"]["data"].update(ctx.room_data)
    if found is not None and "props" in (getattr(ctx, "groups", None) or ()):
        ctx.result.note("%s: its %d lights leave the scene in the game while the camera is more than %g m away." % (
            bp.blueprint_name(ctx.building), len(lights_near.lights_of(out)),
            round(found["values"]["data"]["FarDistance"] / lights_near.CM, 1)))
    return out


# Brings the Blueprint's components in line with the plan (the building's components unless others are given). The
# root is static when the project draws without baked lighting, unless static says otherwise. A value the user changed
# in a Plynth component since the last send stays, also when the component is made again under another class, and the
# send report names it (issue 289). Returns the diff it carried out, with the kept values under "kept".
def update(ctx, blueprint, planned=None, static=None):
    actor_root, found = components.read(blueprint)
    static = getattr(ctx, "static_mobility", False) if static is None else static
    root, moved = components.root(blueprint, actor_root, found, static)
    planned = ctx.components if planned is None else planned
    note_shown(ctx, planned)
    plan = bp.diff(components.notes(found), planned, ctx.groups)
    plan["root"] = moved
    if plan["change"]:
        ue.log("%d components to add, %d to change, %d to remove" % (len(plan["add"]), len(plan["change"]), len(plan["remove"])))
        ue.log("components changed since the last send: %s" % ", ".join(
            "%s (%s)" % (item["name"], item["kind"]) for item in plan["change"][:12]))
    link_bundle.hold_blueprint(blueprint, True)
    try:
        kept = write_parts(ctx, blueprint, actor_root, root, found, plan)
    finally:
        link_bundle.hold_blueprint(blueprint, False, bool(plan["add"] or plan["remove"]))
    plan["kept"] = kept
    if kept:
        ctx.result.note(component_state.kept_sentence(blueprint.get_name(), kept))
    return plan


# Removes, changes and adds the parts a diff names, and returns the user's own values that stayed. What the user changed on a
# part that a shell only send takes out is set aside and comes back with the part when the whole building is sent again.
def write_parts(ctx, blueprint, actor_root, root, found, plan):
    record = component_state.parse(ue.get_tag(blueprint, component_state.TAG_VALUES))
    job = getattr(ctx, "job", None) or {}
    aside = set_aside.parse(ue.get_tag(blueprint, set_aside.TAG))
    remade = dict((name.lower(), components.snapshot(found[name][1])) for name in plan["remove"]
                  if any(item["name"].lower() == name.lower() for item in plan["add"]))
    for name in plan["remove"]:
        if job.get("shell_only") and name.lower() not in remade:
            entry = set_aside.entry_of(components.snapshot(found[name][1]), record.get(name.lower()))
            if entry is not None:
                aside[name.lower()] = entry
    gone = link_bundle.remove_parts(blueprint, plan["remove"])
    for name in plan["remove"]:
        if name not in gone and not components.remove(blueprint, actor_root, found[name][0]):
            raise LinkError("level_failed", "The component %s could not be removed from %s." % (name, blueprint.get_name()))
        del found[name]
        if name.lower() not in remade:
            record.pop(name.lower(), None)
    if remade:
        # A held Blueprint still knows the names of the parts just removed, and would refuse them for the new ones.
        link_bundle.hold_blueprint(blueprint, False, True)
        link_bundle.hold_blueprint(blueprint, True)
    kept = {}
    placed = link_bundle.followers(blueprint) if plan["change"] or plan["add"] else {}
    hide = link_bundle.hide_pattern if placed is not None else None
    if placed is None:
        placed = placed_parts(blueprint) if plan["change"] else {}
    for item in plan["change"]:
        key = item["name"].lower()
        if any(thrown_away(part) for part in placed.get(key, ())):
            placed = link_bundle.followers(blueprint) if hide is not None else placed_parts(blueprint)
        with ue.changing_template(quiet=True, copies=placed.get(key, ()), hide=hide):
            record[key], values = components.guarded_write(ctx, found_template(found, item["name"]), item, record.get(key))
        if values:
            kept[item["name"]] = values
    if (plan["change"] or plan["add"]) and hasattr(blueprint, "modify"):
        blueprint.modify()  # a quiet write does not mark the Blueprint as changed, and it must be saved
    loose = ("switch", "openings", "near_lights")
    under_root = [item for item in plan["add"] if item["kind"] not in loose]
    made = link_bundle.add_parts(blueprint, bp.ROOT, [item["name"] for item in under_root],
                                 [components.engine_class(bp.class_key(item)) for item in under_root])
    made = dict(zip((item["name"] for item in under_root), made or ()))
    for item in plan["add"]:
        key = item["name"].lower()
        template = made.get(item["name"])
        if template is None:
            parent = actor_root if item["kind"] in loose else root
            _, template = components.add(blueprint, parent, bp.class_key(item), item["name"])
        with ue.changing_template(quiet=True, copies=(), hide=hide):
            if key in remade:
                record[key], values = components.guarded_write(ctx, template, item, record.get(key), remade[key],
                                                               component_state.TRANSFORM)
            elif key in aside:
                entry = aside.pop(key)
                before = set_aside.values_of(entry, lambda name: ue.try_get(template, name), load_named)
                record[key], values = components.guarded_write(ctx, template, item, entry["last"], before)
            else:
                record[key], values = components.guarded_write(ctx, template, item, None)
        if values:
            kept[item["name"]] = values
    if job and not job.get("shell_only") and set(bp.SEND_GROUPS) <= set(getattr(ctx, "groups", None) or ()):
        aside = {}  # the whole building is back, so what is left belongs to parts that are gone from the plan
    save_record(blueprint, record)
    save_tag(blueprint, set_aside.TAG, set_aside.dump(aside))
    return kept


# True when the engine has made a placed building again since its parts were looked up, which leaves the old ones behind
# under another name. A value written to those would never show.
def thrown_away(part):
    try:
        return str(part.get_name()).startswith("TRASH_")
    except Exception:
        return True


# Returns the asset an object path names, or None when it is gone.
def load_named(path):
    return ue.load(ue.package_path(path))


# Returns the parts of the buildings placed in the open level by lower case name, to change together with the Blueprint's
# own parts. Without them a placed building only follows when it is made again.
def placed_parts(blueprint):
    found = {}
    try:
        for copy in components.placed(ue.package_path(blueprint.get_path_name())):
            for name, part in copy.items():
                found.setdefault(name.lower(), []).append(part)
    except Exception as error:
        ue.warn("could not read the placed copies of %s: %s" % (blueprint.get_name(), error))
    return found


# Carries out a live change that adds, removes or rewrites whole components, and shows it in the placed copies: meshes at
# once, with the compile left to the next send or to Unreal when Play starts, and anything else by compiling. A component
# keeps its materials or takes those of the change's paint (live_paint.Paints), so only parts already in the building can be
# added. Returns the user's own values that stayed.
def write_live(blueprint, actor_root, found, plan, static, paints=None):
    root, _ = components.root(blueprint, actor_root, found, static)
    ctx = LiveContext(found, plan, paints)
    parts = plan["add"] + plan["change"]
    names = set(item["name"] for item in parts) | set(plan["remove"])
    simple = (all(item["kind"] in ("mesh", "instanced") for item in parts) and
              all(isinstance(found[name][1], unreal.StaticMeshComponent) for name in plan["remove"]))
    link_bundle.hold_blueprint(blueprint, True)
    try:
        with ue.changing_template(quiet=True):
            kept = write_parts(ctx, blueprint, actor_root, root, found, plan)
    finally:
        link_bundle.hold_blueprint(blueprint, False, bool(plan["add"] or plan["remove"]))
    if not (simple and link_bundle.update_placed(blueprint, names)):
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    return kept


# What writing a component asks a send for, in a live change: the material instances by key, taken from the components
# that already show them or from the change's paint.
class LiveContext:
    # Notes the materials of every component the change replaces or rewrites.
    def __init__(self, found, plan, paints=None):
        self.instances = {}
        for item in plan["add"] + plan["change"]:
            keys = item["values"].get("materials") or []
            if item["name"] not in found or not keys:
                continue
            template = found[item["name"]][1]
            shown = list(ue.try_get(template, "override_materials", []) or [])
            order = components.keys_by_slot(components.mesh_slot_names(ue.try_get(template, "static_mesh")),
                                            item["values"].get("slots") or [], keys)
            for key, material in zip(order, shown):
                if key and material is not None:
                    self.instances[key] = material
        for item in plan["add"] + plan["change"] if paints is not None else []:
            for key in item["values"].get("materials") or []:
                material = paints.get(key)
                if material is not None:
                    self.instances[key] = material


# Notes on the Blueprint asset what Plynth wrote to its components, when that changed.
def save_record(blueprint, record):
    save_tag(blueprint, component_state.TAG_VALUES, component_state.dump(record))


# Writes a note on the Blueprint asset when its text changed.
def save_tag(blueprint, tag, text):
    if ue.get_tag(blueprint, tag) != text:
        try:
            ue.set_tag(blueprint, tag, text)
        except Exception as error:
            ue.warn("could not note what Plynth wrote to the components of %s: %s" % (blueprint.get_name(), error))


# Returns the template of a component by name, whatever the case of its name.
def found_template(found, name):
    for key, (_, template) in found.items():
        if key.lower() == name.lower():
            return template
    raise LinkError("level_failed", "The component %s is gone from the Blueprint." % name)


# Gives the Blueprint's default object the building's actor tags (and any extra ones), so every placed copy carries
# them. path is the Blueprint's package path, the building's own when none is given. Without level_tag the building's
# level tag is left out, as the copies of other versions of the building must not look like an older send's actors.
def set_class_tags(ctx, blueprint, path=None, extra=(), level_tag=True):
    try:
        actor_class = unreal.EditorAssetLibrary.load_blueprint_class(path or blueprint_path(ctx))
        default = unreal.get_default_object(actor_class)
        wanted = actor_tags(ctx) + list(extra)
        if not level_tag:
            wanted = [tag for tag in wanted if tag != ctx.job["level"]["tag"]]
        if [str(tag) for tag in default.get_editor_property("tags")] != wanted:
            default.set_editor_property("tags", [unreal.Name(tag) for tag in wanted])
    except Exception as error:
        ue.warn("could not give %s its actor tags: %s" % (blueprint.get_name(), error))


# Returns the actor tags every copy of the building carries: Plynth's own, then the building's type, size, floor
# count and style tags from the assembly and the job, which PCG rules and game code pick buildings by.
def actor_tags(ctx):
    tags = [ACTOR_TAGS[0], ctx.job["level"]["tag"], ACTOR_TAGS[1]]
    found = ctx.job.get("blueprint")
    kind = found.get("type") if isinstance(found, dict) else None
    if isinstance(kind, str) and kind:
        tags.append("Type." + kind.replace(" ", "_"))
    tags += [tag for tag in getattr(ctx, "building_tags", None) or [] if tag not in tags]
    return tags


# Returns the placed copies of the building's Blueprint in the open level.
def placed_copies(ctx):
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path(ctx))
    return [actor for actor in ue.actors().get_all_level_actors() if actor.get_class() == actor_class]


# Places one copy of the Blueprint when the open level has none yet, with the building's label, tags and outliner
# folder: at the origin, or where the building of an older send stood, whose loose actors it then replaces in the
# same undo step. A copy that is there is left where the user put it.
def place(ctx, blueprint):
    label = ctx.building
    copies = placed_copies(ctx)
    old = getattr(ctx, "old_place", None)
    with upgrade.transaction("Plynth: place %s" % label):
        upgrade.remove_old(ctx)
        if copies:
            for actor in copies:
                ctx.result.actor(actor.get_actor_label(), blueprint_path(ctx), "kept")
            return
        actor_class = unreal.EditorAssetLibrary.load_blueprint_class(blueprint_path(ctx))
        location = old["location"] if old else unreal.Vector(0.0, 0.0, 0.0)
        rotation = old["rotation"] if old else unreal.Rotator(0.0, 0.0, 0.0)
        actor = ue.actors().spawn_actor_from_class(actor_class, location, rotation)
        if actor is None:
            raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
        if old and old["scale"] is not None:
            ue.try_call(actor, "set_actor_scale3d", old["scale"])
        actor.set_actor_label(label)
        if [str(tag) for tag in actor.get_editor_property("tags")] != actor_tags(ctx):
            actor.set_editor_property("tags", [unreal.Name(tag) for tag in actor_tags(ctx)])
        try:
            actor.set_folder_path(unreal.Name(old["folder"] if old and old["folder"] else FOLDER))
        except Exception as error:
            ue.warn("could not put %s in an outliner folder: %s" % (label, error))
        ctx.result.actor(label, blueprint_path(ctx), "spawned")
