import unreal

from .. import class_graphs, components, ue
from .. import game_classes as gc
from .. import lights_near
from .. import openings_near as near
from ..errors import LinkError
from ..registry import step

MAKING = "_Making_"
# The library tag of the shared classes, so no building counts them as its own.
TAG = "Plynth.Classes"
# What each class is made from: its parent class, the function that fills it and the calls it must answer.
MAKERS = {"door": ("Actor", class_graphs.build_openable, gc.OPENABLE_CALLS),
          "window": ("Actor", class_graphs.build_openable, gc.OPENABLE_CALLS),
          "switch": ("ActorComponent", class_graphs.build_switch, gc.SWITCH_CALLS),
          "openings": ("ActorComponent", class_graphs.build_near, gc.NEAR_CALLS),
          "near_lights": ("ActorComponent", class_graphs.build_near_lights, gc.NEAR_LIGHTS_CALLS)}
# The classes a send can do without: when one cannot be made, what it would do is left undone and the result says why.
OPTIONAL = {"openings": "Doors and windows stay real actors everywhere for this send, as with openings always.",
            "near_lights": "The building's lights stay in the scene at every distance for this send."}


# Returns the kinds of Plynth class the planned components use, the near openings component when the job makes doors
# and windows near the player and the building has one that can be a still mesh, and the near lights component when
# every light of the building fades out by a max draw distance.
def wanted(ctx):
    kinds = set()
    planned = getattr(ctx, "components", None) or []
    if near.settings(getattr(ctx, "job", None) or {})[0] == "near" and any(near.is_swappable(item) for item in planned):
        kinds.add("openings")
    if lights_near.can_hide(lights_near.lights_of(planned)):
        kinds.add("near_lights")
    for item in planned:
        if item["kind"] == "child" and item["values"].get("actor_class") == gc.class_path("door"):
            kinds.add("door")
        elif item["kind"] == "child" and item["values"].get("actor_class") == gc.class_path("window"):
            kinds.add("window")
        elif item["kind"] == "switch":
            kinds.add("switch")
    return kinds


# Makes Plynth's game classes in Content/Plynth/Classes the first time a building needs them: the door and window
# classes that open, close and lock, the light switch that turns a building's lights on, off and dims them, and the
# component that makes a building's doors and windows real near the player and the one that hides its lights far from
# the camera. A class that is there is never changed,
# so the user's own changes to it stay; the one exception is the PlynthLeaf tag a door or window class made before
# 0.5.4 gets on its leaf, which the near openings component finds the leaf by.
@step("classes", 86, "level_failed", applies=lambda ctx: bool(wanted(ctx)))
def make_classes(ctx):
    ue.make_folder(gc.CLASSES_PATH)
    for kind in sorted(wanted(ctx)):
        path = gc.class_path(kind)
        found = ue.load(path)
        if found is not None:
            tagged = kind in ("door", "window") and tag_leaf(found)
            ctx.claim_shared(found, path, "updated" if tagged else "unchanged", TAG)
            continue
        if kind in OPTIONAL:
            made = make_or_note(ctx, kind)
            if made is not None:
                ctx.claim_shared(made, path, "created", TAG)
            continue
        ctx.claim_shared(make(ctx, kind), path, "created", TAG)


# Makes a class whose failure the send can live without, the near openings or near lights component: when it cannot
# be made, what it does is left undone for this send (OPTIONAL) and the result says why. Returns the class's Blueprint
# or None.
def make_or_note(ctx, kind):
    try:
        return make(ctx, kind)
    except LinkError as error:
        ue.warn(error.message)
        ctx.result.note("%s %s" % (error.message, OPTIONAL[kind]))
        return None


# Gives the leaf of a door or window class the PlynthLeaf tag when it lacks it, keeping its other tags, and compiles
# the class. Returns True when it changed.
def tag_leaf(blueprint):
    try:
        _, found = components.read(blueprint)
    except Exception as error:
        ue.warn("could not read the parts of %s: %s" % (blueprint.get_name(), error))
        return False
    leaf = found.get(gc.LEAF, (None, None))[1]
    if leaf is None:
        ue.warn("%s has no %s component to tag %s" % (blueprint.get_name(), gc.LEAF, gc.LEAF_TAG))
        return False
    tags = [str(tag) for tag in ue.try_get(leaf, "component_tags", []) or []]
    if gc.LEAF_TAG in tags:
        return False
    if not ue.try_set(leaf, "component_tags", [unreal.Name(tag) for tag in tags + [gc.LEAF_TAG]]):
        return False
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    return True


# Makes one class under a temporary name, fills and checks it, then gives it its real name, so a half made class is
# never kept. Returns the class's Blueprint.
def make(ctx, kind):
    parent, build, calls = MAKERS[kind]
    name = gc.class_name(kind)
    temporary = name + MAKING + ctx.job["job_id"].replace("-", "_")
    ue.delete(gc.CLASSES_PATH + "/" + temporary)
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", getattr(unreal, parent))
    blueprint = unreal.AssetToolsHelpers.get_asset_tools().create_asset(temporary, gc.CLASSES_PATH, unreal.Blueprint,
                                                                       factory)
    if blueprint is None:
        raise LinkError("level_failed", "The class %s could not be made." % name)
    try:
        build(blueprint)
        unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
        problem = missing_calls(blueprint, calls) or ", ".join(class_graphs.graph_problems(blueprint))
        if problem:
            raise RuntimeError(problem)
        blueprint.set_editor_property("blueprint_description", "Made by Plynth. Calls: %s." % ", ".join(calls))
        if not ue.assets().rename_asset(gc.CLASSES_PATH + "/" + temporary, gc.class_path(kind)):
            raise RuntimeError("it could not be given its name")
    except Exception as error:
        ue.delete(gc.CLASSES_PATH + "/" + temporary)
        raise LinkError("level_failed", "The class %s could not be made: %s" % (name, error))
    return ue.load(gc.class_path(kind)) or blueprint


# Returns the calls a class should answer but does not, as a sentence part, or an empty text.
def missing_calls(blueprint, calls):
    library = unreal.BlueprintEditorLibrary
    have = set(str(info.get_editor_property("name")) for info in list(library.list_functions(blueprint) or []) +
               list(library.list_events(blueprint) or []))
    missing = [call for call in calls if call not in have]
    return "it lacks %s" % ", ".join(missing) if missing else ""
