import json
import os
import re

import unreal

from .. import importing, link_bundle, mesh_settings, ue
from ..context import file_hash
from ..errors import LinkError
from ..registry import step

SIDECAR_SUFFIX = "_openings.json"
SIDECAR_FORMAT = "plynth-openings"
# Version 2 (0.6.0) adds "still" and "glass_only" to a piece: its glass is in the building's glass mesh. Version 1 files,
# written by older builds, have neither and keep their glass in the piece, so they are read without those two words.
# Version 3 (0.6.0) adds "rooms", the building's room ids in the order of the room index its windows carry (the room
# switch, room_lights); older files have none, and their windows keep the lit share of MPC_Plynth.
SIDECAR_VERSIONS = (1, 2, 3)
SIDECAR_VERSION = 3
V2_WORDS = ("still", "glass_only")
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
    still = piece.get("still")
    if still is not None and (not isinstance(still, dict) or not isinstance(still.get("mesh"), str)
                              or not ASSET_NAME.match(still["mesh"])):
        raise LinkError("bad_job", "The %s has a still copy without a mesh name that is allowed." % where)
    if not isinstance(piece.get("glass_only", False), bool) or (piece.get("glass_only") and still is not None):
        raise LinkError("bad_job", "The %s says glass_only with something other than true alone." % where)
    return piece


# Returns the mesh names of the openings file: every piece's, then the still copy of each leaf whose glass went into
# the building's glass mesh (0.6.0).
def mesh_names(pieces):
    return [piece["mesh"] for piece in pieces] + [piece["still"]["mesh"] for piece in pieces if piece.get("still")]


# Reads the openings file and returns its description of the pieces. Raises bad_job when it is not valid.
def read_sidecar(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            data = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The openings file %s could not be read: %s" % (path, error))
    if not isinstance(data, dict) or data.get("format") != SIDECAR_FORMAT or data.get("version") not in SIDECAR_VERSIONS:
        raise LinkError("bad_job", "The openings file %s is not a Plynth openings file of this version." % path)
    if not isinstance(data.get("file"), str) or not re.match(r"^[A-Za-z0-9_-]+\.fbx$", data["file"]):
        raise LinkError("bad_job", "The openings file %s names no FBX file." % path)
    pieces = data.get("pieces")
    if not isinstance(pieces, list):
        raise LinkError("bad_job", "The openings file %s has no pieces list." % path)
    if data["version"] == 1:
        pieces = [{key: value for key, value in piece.items() if key not in V2_WORDS} if isinstance(piece, dict) else piece
                  for piece in pieces]
    data["pieces"] = [check_piece(piece, index) for index, piece in enumerate(pieces)]
    rooms = data.get("rooms", []) if data["version"] >= 3 else []
    if not isinstance(rooms, list) or not all(isinstance(room, str) and room for room in rooms):
        raise LinkError("bad_job", "The openings file %s has a rooms list that is not a list of room names." % path)
    data["rooms"] = rooms
    return data


# Imports the file of the door leaves and window sashes into Openings/, one mesh per piece and one for each still copy,
# and remembers each piece with the package path of its mesh and of its still copy (still_path, None without one).
# ctx.still_meshes maps a leaf's path to its still copy's, or to None for a leaf of glass alone (glass_only), whose
# panes the building's glass mesh shows, so its still leaf is the leaf hidden for good, kept for its collision. Skips the import when nothing in the file changed. A mesh
# gets Nanite when the materials file shows every slot is opaque or masked, as a still copy without its glass does; a
# window sash with glass, or a piece whose materials the job does not carry, stays an ordinary mesh.
@step("openings", 45, "import_failed", applies=lambda ctx: sidecar_name(ctx) is not None and ctx.send_parts())
def import_pieces(ctx):
    data = read_sidecar(ctx.source(sidecar_name(ctx)))
    if data.get("bundle") is True:
        use_bundle_pieces(ctx, data)
        return
    filename = ctx.source(data["file"])
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The openings file %s is missing." % filename)
    names = mesh_names(data["pieces"])
    if not names:
        return
    paths = [ctx.openings_folder + "/" + name for name in names]
    source_hash = file_hash(filename, "openings", names)
    before = [ue.load(path) for path in paths]
    # A send of the props alone leaves the doors and windows as they are when they are all there (issue 285).
    kept = not ctx.sends("openings") and all(asset is not None for asset in before)
    if kept or all(ctx.unchanged(asset, source_hash) for asset in before):
        for asset, path in zip(before, paths):
            ctx.claim(asset, path, "unchanged")
    else:
        importing.import_fbx(filename, ctx.openings_folder, None, names)
        for old, path in zip(before, paths):
            ctx.claim(ue.load(path), path, "created" if old is None else "updated", source_hash)
    ctx.pieces = [dict(piece, path=path, still_path=(ctx.openings_folder + "/" + piece["still"]["mesh"]
                                                     if piece.get("still") else None))
                  for piece, path in zip(data["pieces"], paths)]
    ctx.still_meshes = dict((piece["path"], piece["still_path"]) for piece in ctx.pieces
                            if piece["still_path"] or piece.get("glass_only"))
    for path in paths:
        mesh = ue.load(path)
        if mesh is not None:
            wanted = mesh_settings.blends_known(ctx, mesh) and mesh_settings.wants_nanite(ctx, mesh, False)
            mesh_settings.apply_nanite(ctx, mesh, path, wanted)


# A native send has no FBX file of moving pieces: each leaf and sash is a mesh of the link bundle, built by the plugin into
# the building's Meshes folder with its hinge as the pivot. The pieces are remembered with those paths, as an imported file
# would give them.
def use_bundle_pieces(ctx, data):
    names = mesh_names(data["pieces"])
    if not names:
        return
    link_bundle.prepare(ctx, names)
    paths = [ctx.meshes_folder + "/" + name for name in names]
    for name, path in zip(names, paths):
        mesh = ue.load(path)
        if mesh is None:
            raise LinkError("import_failed", "The moving piece %s was not built from the link bundle at %s." % (name, path))
        if path not in ctx.expected:
            ctx.claim(mesh, path, "unchanged")
    ctx.pieces = [dict(piece, path=ctx.meshes_folder + "/" + piece["mesh"],
                       still_path=(ctx.meshes_folder + "/" + piece["still"]["mesh"] if piece.get("still") else None))
                  for piece in data["pieces"]]
    ctx.still_meshes = dict((piece["path"], piece["still_path"]) for piece in ctx.pieces
                            if piece["still_path"] or piece.get("glass_only"))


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
# at most 0 arguments" broke the Blueprint, issue 187), so the name is set after. 5.9 is the same.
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


# Returns the label of a moving piece, which names its Blueprint and the component that holds it: the kind, the
# opening and the part, for example Door_o1_Leaf.
def actor_label(piece):
    return "%s_%s_%s" % (piece["kind"].capitalize(), piece["opening"], piece["part"].capitalize())
