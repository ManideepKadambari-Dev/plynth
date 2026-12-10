import unreal

from .. import class_graphs, ue
from .. import game_classes as gc
from ..errors import LinkError
from ..registry import step

MAKING = "_Making_"
# The library tag of the shared classes, so no building counts them as its own.
TAG = "Plynth.Classes"
# What each class is made from: its parent class, the function that fills it and the calls it must answer.
MAKERS = {"door": ("Actor", class_graphs.build_openable, gc.OPENABLE_CALLS),
          "window": ("Actor", class_graphs.build_openable, gc.OPENABLE_CALLS),
          "switch": ("ActorComponent", class_graphs.build_switch, gc.SWITCH_CALLS)}


# Returns the kinds of Plynth class the planned components use.
def wanted(ctx):
    kinds = set()
    for item in getattr(ctx, "components", None) or []:
        if item["kind"] == "child" and item["values"].get("actor_class") == gc.class_path("door"):
            kinds.add("door")
        elif item["kind"] == "child" and item["values"].get("actor_class") == gc.class_path("window"):
            kinds.add("window")
        elif item["kind"] == "switch":
            kinds.add("switch")
    return kinds


# Makes Plynth's game classes in Content/Plynth/Classes the first time a building needs them: the door and window
# classes that open, close and lock, and the light switch that turns a building's lights on, off and dims them. A
# class that is there is never changed, so the user's own changes to it stay.
@step("classes", 86, "level_failed", applies=lambda ctx: bool(wanted(ctx)))
def make_classes(ctx):
    ue.make_folder(gc.CLASSES_PATH)
    for kind in sorted(wanted(ctx)):
        path = gc.class_path(kind)
        found = ue.load(path)
        if found is not None:
            ctx.claim_shared(found, path, "unchanged", TAG)
            continue
        ctx.claim_shared(make(ctx, kind), path, "created", TAG)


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
