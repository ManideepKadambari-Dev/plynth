import json
import os
import re

import unreal

from .. import importing, ue
from ..context import file_hash, value_hash
from ..errors import LinkError
from ..registry import step

SIDECAR_SUFFIX = "_openings.json"
SIDECAR_FORMAT = "plynth-openings"
SIDECAR_VERSION = 1
BLUEPRINT_VERSION = "hinged-piece-1"
# The name a Blueprint is made under until it is complete; only a complete one gets its real name.
MAKING_SUFFIX = "_Making"
ASSET_NAME = re.compile(r"^[A-Za-z0-9_-]+$")
CM = 100.0
LEAF = "Leaf"
HINGE = "Hinge"


# Returns the name of the openings file the job lists among its data files, or None.
def sidecar_name(ctx):
    for name in ctx.job["data_files"]:
        if name.lower().endswith(SIDECAR_SUFFIX):
            return name
    return None


# Checks one piece of the openings file and returns it, or raises bad_job naming what is wrong.
def check_piece(piece, index):
    where = "openings piece %d" % index
    if not isinstance(piece, dict):
        raise LinkError("bad_job", "The %s is not an object." % where)
    for key, kind in (("mesh", str), ("opening", str), ("kind", str), ("part", str)):
        if not isinstance(piece.get(key), kind):
            raise LinkError("bad_job", "The %s has no %s." % (where, key))
    if not ASSET_NAME.match(piece["mesh"]):
        raise LinkError("bad_job", "The %s has a mesh name that is not allowed." % where)
    for key in ("hinge", "axis"):
        value = piece.get(key)
        if not isinstance(value, list) or len(value) != 3 or not all(
                isinstance(n, (int, float)) and not isinstance(n, bool) for n in value):
            raise LinkError("bad_job", "The %s has no three numbers in %s." % (where, key))
    angle = piece.get("open_angle")
    if isinstance(angle, bool) or not isinstance(angle, (int, float)):
        raise LinkError("bad_job", "The %s has no open_angle." % where)
    return piece


# Reads the openings file and returns its description of the pieces. Raises bad_job when it is not valid.
def read_sidecar(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            data = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The openings file %s could not be read: %s" % (path, error))
    if not isinstance(data, dict) or data.get("format") != SIDECAR_FORMAT or data.get("version") != SIDECAR_VERSION:
        raise LinkError("bad_job", "The openings file %s is not a Plynth openings file of this version." % path)
    if not isinstance(data.get("file"), str) or not re.match(r"^[A-Za-z0-9_-]+\.fbx$", data["file"]):
        raise LinkError("bad_job", "The openings file %s names no FBX file." % path)
    pieces = data.get("pieces")
    if not isinstance(pieces, list):
        raise LinkError("bad_job", "The openings file %s has no pieces list." % path)
    data["pieces"] = [check_piece(piece, index) for index, piece in enumerate(pieces)]
    return data


# Imports the file of the door leaves and window sashes into Openings/, one mesh per piece, and remembers each
# piece with the package path of its mesh. Skips the import when nothing in the file changed.
@step("openings", 45, "import_failed", applies=lambda ctx: sidecar_name(ctx) is not None and ctx.send_parts())
def import_pieces(ctx):
    data = read_sidecar(ctx.source(sidecar_name(ctx)))
    filename = ctx.source(data["file"])
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The openings file %s is missing." % filename)
    names = [piece["mesh"] for piece in data["pieces"]]
    if not names:
        return
    paths = [ctx.openings_folder + "/" + name for name in names]
    source_hash = file_hash(filename, "openings", names)
    before = [ue.load(path) for path in paths]
    if all(ctx.unchanged(asset, source_hash) for asset in before):
        for asset, path in zip(before, paths):
            ctx.claim(asset, path, "unchanged")
    else:
        importing.import_fbx(filename, ctx.openings_folder, None, names)
        for old, path in zip(before, paths):
            ctx.claim(ue.load(path), path, "created" if old is None else "updated", source_hash)
    ctx.pieces = [dict(piece, path=path) for piece, path in zip(data["pieces"], paths)]


# Returns the name of the Blueprint the building's moving pieces are placed with.
def blueprint_name(ctx):
    return "BP_%s_HingedPiece" % ctx.building


# Makes the Blueprint of a moving piece, once: an actor with the piece's mesh that simulates physics and a
# physics constraint on its hinge that locks everything but the turn about the vertical axis, so the piece swings
# open and closed when it is pushed in play. A complete Blueprint that is there is left as it is, so the user's
# changes to it stay; one without its parts, such as one an older version left half made, is made again (issue
# 187). It is made under a temporary name and gets its real name only when complete, so a half made one is never
# kept. When the engine cannot build it, a warning is logged, the pieces are placed as plain mesh actors and the
# openings check fails.
@step("openings_blueprint", 85, "import_failed", applies=lambda ctx: bool(ctx.pieces))
def make_blueprint(ctx):
    path = ctx.blueprints_folder + "/" + blueprint_name(ctx)
    stamp = value_hash("blueprint", BLUEPRINT_VERSION)
    ctx.blueprint_problem = None
    existing = ue.load(path)
    if existing is not None:
        problem = blueprint_problem(existing, path)
        if problem is None:
            ctx.claim(existing, path, "unchanged")
            ctx.piece_blueprint = path
            return
        ue.warn("the Blueprint %s is not complete (%s), so it is made again" % (path, problem))
        if not ue.delete(path):
            ctx.blueprint_problem = "the broken Blueprint %s could not be replaced" % path
            ue.warn(ctx.blueprint_problem)
            return
    temporary = blueprint_name(ctx) + MAKING_SUFFIX
    try:
        ue.make_folder(ctx.blueprints_folder)
        ue.delete(ctx.blueprints_folder + "/" + temporary)
        blueprint = build_blueprint(ctx, temporary)
        problem = blueprint_problem(blueprint, ctx.blueprints_folder + "/" + temporary)
        if problem is not None:
            raise RuntimeError(problem)
        if not ue.assets().rename_asset(ctx.blueprints_folder + "/" + temporary, path):
            raise RuntimeError("it could not be given its name")
        ue.delete(ctx.blueprints_folder + "/" + temporary)
    except Exception as error:
        ue.delete(ctx.blueprints_folder + "/" + temporary)
        ctx.blueprint_problem = "the Blueprint for the moving pieces could not be made (%s)" % error
        ue.warn("%s, so they are placed as plain meshes" % ctx.blueprint_problem)
        return
    blueprint = ue.load(path)
    ctx.claim(blueprint, path, "created", stamp)
    ctx.piece_blueprint = path


# Builds the Blueprint asset with its two components and compiles it. Raises when the engine lacks a call.
def build_blueprint(ctx, name):
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", unreal.Actor)
    blueprint = tools.create_asset(name, ctx.blueprints_folder, unreal.Blueprint, factory)
    if blueprint is None:
        raise RuntimeError("the asset could not be created")
    subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    root = subsystem.k2_gather_subobject_data_for_blueprint(blueprint)[0]
    leaf = add_component(subsystem, blueprint, root, unreal.StaticMeshComponent, LEAF)
    hinge = add_component(subsystem, blueprint, root, unreal.PhysicsConstraintComponent, HINGE)
    set_up_leaf(template_of(leaf))
    if not set_up_hinge(template_of(hinge), 90.0):
        raise RuntimeError("the hinge could not be joined to the leaf")
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    return blueprint


# Returns what the Blueprint at a path lacks to swing a piece, or None when it is complete: a leaf mesh component,
# a hinge joined to the leaf, and a compiled class.
def blueprint_problem(blueprint, path):
    try:
        subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
        handles = list(subsystem.k2_gather_subobject_data_for_blueprint(blueprint))
    except Exception as error:
        return "its parts could not be read: %s" % error
    parts = {}
    for handle in handles:
        try:
            component = template_of(handle)
            if component is not None:
                parts.setdefault(handle_name(handle, component), component)
        except Exception:
            continue
    leaf = parts.get(LEAF)
    hinge = parts.get(HINGE)
    if not isinstance(leaf, unreal.StaticMeshComponent):
        return "it has no %s mesh component" % LEAF
    if not isinstance(hinge, unreal.PhysicsConstraintComponent):
        return "it has no %s constraint" % HINGE
    joined = ue.try_get(hinge, "component_name2")
    if constrained_name(joined) != LEAF:
        return "its %s is not joined to the %s" % (HINGE, LEAF)
    try:
        compiled = unreal.EditorAssetLibrary.load_blueprint_class(path)
    except Exception:
        compiled = None
    if compiled is None:
        return "it has no compiled class"
    return None


# Returns the variable name of a Blueprint part, or its template's name when this engine does not say.
def handle_name(handle, component):
    library = unreal.SubobjectDataBlueprintFunctionLibrary
    getter = getattr(library, "get_variable_name", None)
    if getter is not None:
        try:
            name = str(getter(library.get_data(handle)))
            if name and name != "None":
                return name
        except Exception:
            pass
    return part_name(component)


# Returns the name of a Blueprint component template without the ending the engine gives templates.
def part_name(component):
    name = str(component.get_name())
    return name[:-len("_GEN_VARIABLE")] if name.endswith("_GEN_VARIABLE") else name


# Returns the component name a constraint is joined to, as text.
def constrained_name(value):
    if value is None:
        return ""
    found = ue.try_get(value, "component_name", None)
    return str(found if found is not None else value)


# Adds one component under the parent and names it. Returns the new component's handle.
def add_component(subsystem, blueprint, parent, component_class, name):
    params = unreal.AddNewSubobjectParams(parent_handle=parent, new_class=component_class,
                                          blueprint_context=blueprint)
    handle, reason = subsystem.add_new_subobject(params)
    is_valid = getattr(unreal.SubobjectDataBlueprintFunctionLibrary, "is_handle_valid", None)
    if handle is None or (is_valid is not None and not is_valid(handle)):
        raise RuntimeError("the %s component could not be added: %s" % (name, reason))
    subsystem.rename_subobject(handle, name)
    return handle


# Returns the component object a handle stands for.
def template_of(handle):
    data = unreal.SubobjectDataBlueprintFunctionLibrary.get_data(handle)
    return unreal.SubobjectDataBlueprintFunctionLibrary.get_object(data)


# Makes the leaf mesh component simulate physics with some damping, so it swings and settles.
def set_up_leaf(leaf):
    set_simulating(leaf, True)
    body = ue.try_get(leaf, "body_instance")
    if body is not None:
        ue.try_set(body, "linear_damping", 1.0)
        ue.try_set(body, "angular_damping", 4.0)
        ue.try_set(leaf, "body_instance", body)
    profile = getattr(leaf, "set_collision_profile_name", None)
    if profile is not None:
        profile("PhysicsActor")


# Switches the physics of a mesh component on its body settings.
def set_simulating(component, simulate):
    body = ue.try_get(component, "body_instance")
    if body is None:
        return False
    ue.try_set(body, "simulate_physics", bool(simulate))
    return ue.try_set(component, "body_instance", body)


# Sets up the constraint: it joins the leaf to the world, locks every move and every turn but the one about its
# own X axis, turned to point up, and lets that one reach the angle either way from the closed position. Returns
# False when the leaf could not be joined.
def set_up_hinge(hinge, angle):
    try:
        joined = ue.try_set(hinge, "component_name2", leaf_name())
    except Exception as error:
        ue.warn("could not name the leaf on %s: %s" % (type(hinge).__name__, error))
        joined = False
    ue.try_set(hinge, "relative_rotation", unreal.Rotator(0.0, 90.0, 0.0))
    locked = ue.enum_value("LinearConstraintMotion", "LCM_LOCKED")
    angular_locked = ue.enum_value("AngularConstraintMotion", "ACM_LOCKED")
    limited = ue.enum_value("AngularConstraintMotion", "ACM_LIMITED")
    for name in ("set_linear_x_limit", "set_linear_y_limit", "set_linear_z_limit"):
        call(hinge, name, locked, 0.0)
    for name in ("set_angular_swing1_limit", "set_angular_swing2_limit"):
        call(hinge, name, angular_locked, 0.0)
    call(hinge, "set_angular_twist_limit", limited, float(angle))
    return joined


# Returns the constraint's name of the leaf component. UE 5.8 takes no values when it is made (its "call() takes
# at most 0 arguments" broke the Blueprint, issue 187), so the name is set after.
def leaf_name():
    value = unreal.ConstrainComponentPropName()
    value.set_editor_property("component_name", LEAF)
    return value


# Calls a method of a component when this engine has it and logs when it does not or the call fails.
def call(component, method, *args):
    function = getattr(component, method, None)
    if function is None:
        ue.warn("%s has no %s in this engine" % (type(component).__name__, method))
        return False
    try:
        function(*args)
        return True
    except Exception as error:
        ue.warn("%s failed on %s: %s" % (method, type(component).__name__, error))
        return False


# Returns the label of a piece's actor: the kind, the opening and the part, for example Door_o1_Leaf.
def actor_label(piece):
    return "%s_%s_%s" % (piece["kind"].capitalize(), piece["opening"], piece["part"].capitalize())


# Returns the tag every moving piece actor of the building carries, apart from the building's own tag so the
# actors check still counts only the building's meshes.
def pieces_tag(ctx):
    return ctx.job["level"]["tag"] + ":Openings"


# Returns the building's first actor, whose place the pieces follow, or None.
def building_actor(ctx):
    from .level import has_tag
    tag = ctx.job["level"]["tag"]
    for actor in ue.actors().get_all_level_actors():
        if has_tag(actor, tag):
            return actor
    return None


# Turns a point of the piece file's frame (metres, Z up, right handed) into the level, following the building's
# actor when there is one. The FBX import mirrors Y.
def level_location(point, base):
    local = unreal.Vector(point[0] * CM, -point[1] * CM, point[2] * CM)
    if base is None:
        return local
    return base.get_actor_transform().transform_location(local)


# Gives each moving piece one actor in the open level, at its hinge, and removes the ones of pieces that are gone.
# A piece's actor that is already there stays where the user left it. One that is a plain mesh while the Blueprint
# is there, as an older version left it when its Blueprint broke (issue 187), is made again from the Blueprint at
# the same place. The level is not saved.
@step("openings_actors", 105, "level_failed", applies=lambda ctx: ctx.send_parts())
def place_pieces(ctx):
    from .level import has_tag, transaction
    tag = pieces_tag(ctx)
    wanted = {actor_label(piece): piece for piece in ctx.pieces}
    with transaction("Plynth: update the doors and windows of %s" % ctx.building):
        ours = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)]
        kept = {}
        places = {}
        swing_class = blueprint_class(ctx) if ctx.job["level"]["place_actors"] else None
        for actor in ours:
            label = actor.get_actor_label()
            if label in wanted and label not in kept and label not in places:
                if swing_class is None or same_class(actor, swing_class):
                    kept[label] = actor
                    continue
                places[label] = (actor.get_actor_location(), actor.get_actor_rotation())
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, "", "removed")
        if not ctx.job["level"]["place_actors"]:
            return
        base = building_actor(ctx)
        for label, piece in wanted.items():
            mesh = ue.load(piece["path"])
            if mesh is None:
                raise LinkError("level_failed", "The mesh %s is missing, so it could not be placed." % piece["path"])
            actor = kept.get(label)
            action = "kept"
            if actor is None:
                actor = spawn_piece(ctx, piece, label, tag, base, places.get(label))
                action = "spawned"
            set_piece_mesh(actor, mesh, piece)
            ctx.result.actor(label, piece["path"], action)


# Returns the class of the building's Blueprint for moving pieces, or None when there is none.
def blueprint_class(ctx):
    if ctx.piece_blueprint is None:
        return None
    try:
        return unreal.EditorAssetLibrary.load_blueprint_class(ctx.piece_blueprint)
    except Exception:
        return None


# True when the actor was made from the class.
def same_class(actor, actor_class):
    try:
        return actor.get_class() == actor_class
    except Exception:
        return True


# Spawns the actor of one piece: the Blueprint when it was made, else a plain mesh actor. It goes at the piece's
# hinge, or at the place given, which is where an actor it stands in for was.
def spawn_piece(ctx, piece, label, tag, base, place=None):
    location = level_location(piece["hinge"], base)
    rotation = base.get_actor_rotation() if base is not None else unreal.Rotator(0.0, 0.0, 0.0)
    if place is not None:
        location, rotation = place
    actor = None
    if ctx.piece_blueprint is not None:
        actor_class = unreal.EditorAssetLibrary.load_blueprint_class(ctx.piece_blueprint)
        if actor_class is not None:
            actor = ue.actors().spawn_actor_from_class(actor_class, location, rotation)
    if actor is None:
        actor = ue.actors().spawn_actor_from_object(ue.load(piece["path"]), location, rotation)
    if actor is None:
        raise LinkError("level_failed", "Unreal Engine could not place %s in the level." % label)
    actor.set_actor_label(label)
    actor.set_editor_property("tags", [unreal.Name(tag)])
    try:
        actor.set_folder_path(unreal.Name("Plynth/" + ctx.building))
    except Exception as error:
        ue.warn("could not put %s in an outliner folder: %s" % (label, error))
    if base is not None:
        try:
            actor.attach_to_actor(base, unreal.Name(""), unreal.AttachmentRule.KEEP_WORLD,
                                  unreal.AttachmentRule.KEEP_WORLD, unreal.AttachmentRule.KEEP_WORLD, False)
        except Exception as error:
            ue.warn("could not attach %s to the building: %s" % (label, error))
    return actor


# Shows the piece's mesh on the actor's mesh component, and sets how far its hinge opens. Doors simulate
# physics; windows are left closed until the user turns it on.
def set_piece_mesh(actor, mesh, piece):
    components = actor.get_components_by_class(unreal.StaticMeshComponent)
    if not components:
        return
    leaf = components[0]
    if ue.try_get(leaf, "static_mesh") != mesh:
        leaf.set_static_mesh(mesh)
    constraints = actor.get_components_by_class(unreal.PhysicsConstraintComponent)
    if constraints:
        set_up_hinge(constraints[0], abs(float(piece["open_angle"])))
        set_simulating(leaf, piece["kind"] == "door")
