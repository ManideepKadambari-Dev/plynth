"""Checks what editor Python in Unreal 5.8 can make for game-ready buildings: Blueprint interfaces and their
functions, an interface added to a Blueprint, member variables, gameplay tags without an ini change, HLOD layers,
the World Partition settings of an actor class and a World Partition level.

Run it twice in a fresh editor each time, with PROBE_PHASE set to make and then verify, and PROBE_OUT set to a
results file. PROBE_LISTS names a JSON file the make phase writes the engine's names into, for reading later.
"""

import json
import os
import re
import traceback

import unreal

FOLDER = "/Game/Probe"
INTERFACE = "BPI_ProbeDoor"
DOOR = "BP_ProbeDoor"
LAYER = "HLOD_Probe"
LEVEL = FOLDER + "/L_ProbeWorld"
TEMPLATE = "/Engine/Maps/Templates/OpenWorld"
RESULTS = []
PATTERN = re.compile(r"Interface|K2Node|EdGraph|Graph|GameplayTag|HLOD|WorldPartition|DataLayer|PCG", re.I)


# Records one check as PASS or FAIL and prints it.
def check(name, ok, note=""):
    RESULTS.append({"phase": os.environ.get("PROBE_PHASE", ""), "name": name, "ok": bool(ok), "note": str(note)})
    unreal.log("PROBE %s  %s  %s" % ("PASS" if ok else "FAIL", name, note))
    return ok


# Runs a step, records a FAIL with the error when it raises, and returns its result.
def guarded(name, step, *args):
    try:
        return step(*args)
    except Exception as error:
        check(name, False, "raised %s: %s" % (type(error).__name__, error))
        unreal.log_warning(traceback.format_exc())
        return None


# Returns the public names of an engine type, or an empty list when the type is missing.
def names_of(kind):
    found = getattr(unreal, kind, None)
    return [name for name in dir(found) if not name.startswith("_")] if found is not None else []


# Writes the engine names the later steps depend on into the lists file.
def write_lists():
    lists = {"matching": sorted(name for name in dir(unreal) if PATTERN.search(name))}
    for kind in ("BlueprintEditorLibrary", "BlueprintFactory", "Blueprint", "EdGraph", "HLODLayer",
                 "BlueprintGameplayTagLibrary", "GameplayTagsManager", "WorldPartitionBlueprintLibrary",
                 "LevelEditorSubsystem", "KismetSystemLibrary", "SystemLibrary"):
        lists[kind] = names_of(kind)
    with open(os.environ["PROBE_LISTS"], "w", encoding="utf-8") as handle:
        json.dump(lists, handle, indent=1)
    library = lists["BlueprintEditorLibrary"]
    check("BlueprintEditorLibrary listed", bool(library), ", ".join(library))
    check("graph node names", True, ", ".join(name for name in lists["matching"] if "Node" in name)[:3000])


# Makes an asset with a factory under the probe folder, replacing an old one.
def make_asset(name, asset_class, factory):
    name += os.environ.get("PROBE_SUFFIX", "")
    path = FOLDER + "/" + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.EditorAssetLibrary.delete_asset(path)
    return unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, FOLDER, asset_class, factory)


# Tries the ways a Blueprint interface could be made and returns the one that worked.
def make_interface():
    made = None
    if hasattr(unreal, "BlueprintInterfaceFactory"):
        made = guarded("interface by BlueprintInterfaceFactory",
                       lambda: make_asset(INTERFACE, unreal.Blueprint, unreal.BlueprintInterfaceFactory()))
        check("interface by BlueprintInterfaceFactory", made is not None, made)
    if made is None:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property("parent_class", unreal.Interface)
        kind = getattr(getattr(unreal, "BlueprintType", None), "BPTYPE_INTERFACE", None)
        check("BlueprintType.BPTYPE_INTERFACE exists", kind is not None, kind)
        if kind is not None:
            guarded("factory blueprint_type set", lambda: factory.set_editor_property("blueprint_type", kind))
        made = guarded("interface by BlueprintFactory", lambda: make_asset(INTERFACE, unreal.Blueprint, factory))
        check("interface by BlueprintFactory", made is not None, made)
    if made is not None:
        kind = guarded("interface type read", lambda: made.get_editor_property("blueprint_type"))
        check("made asset is an interface", "INTERFACE" in str(kind).upper(), kind)
    return made


# Adds the door functions to the interface and reports what the graphs offer for parameters.
def add_functions(interface):
    library = unreal.BlueprintEditorLibrary
    graphs = {}
    for name in ("Open", "Close", "Lock", "Unlock", "IsOpen"):
        graph = guarded("add_function_graph " + name, lambda n=name: library.add_function_graph(interface, n))
        check("add_function_graph " + name, graph is not None, graph)
        graphs[name] = graph
    if graphs.get("Lock") is not None:
        check("function graph names", True, ", ".join(name for name in dir(graphs["Lock"]) if not name.startswith("_")))
        nodes = guarded("graph nodes read", lambda: graphs["Lock"].get_editor_property("nodes"))
        check("graph nodes readable", nodes is not None, nodes)
    library.compile_blueprint(interface)
    check("interface saved", unreal.EditorAssetLibrary.save_loaded_asset(interface, False))
    return graphs


# Tries every way to add the interface to an actor Blueprint and reports which one took.
def implement(door, interface):
    library = unreal.BlueprintEditorLibrary
    for name in ("add_interface", "implement_interface", "add_implemented_interface", "implement_new_interface"):
        call = getattr(library, name, None)
        check("BlueprintEditorLibrary." + name + " exists", call is not None)
        if call is not None:
            guarded(name, lambda c=call: c(door, interface.generated_class()))
            guarded(name + " by asset", lambda c=call: c(door, interface))
    current = guarded("implemented_interfaces read", lambda: door.get_editor_property("implemented_interfaces"))
    check("implemented_interfaces readable", current is not None, current)
    library.compile_blueprint(door)


# Adds a member variable and reports whether it is there after compile.
def add_variable(door):
    library = unreal.BlueprintEditorLibrary
    kind = guarded("bool pin type", lambda: library.get_basic_type_by_name("bool"))
    done = guarded("add_member_variable", lambda: library.add_member_variable(door, "IsOpenNow", kind))
    check("add_member_variable", bool(done), done)
    library.compile_blueprint(door)
    default = unreal.get_default_object(door.generated_class())
    value = guarded("member variable read", lambda: default.get_editor_property("IsOpenNow"))
    check("member variable on the class", value is not None, value)


# Makes a plain actor Blueprint with one mesh.
def make_door():
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", unreal.Actor)
    door = make_asset(DOOR, unreal.Blueprint, factory)
    check("door Blueprint made", door is not None)
    return door


# Tries to make a gameplay tag that no ini lists and reports whether the engine knows it.
def gameplay_tag():
    library = getattr(unreal, "BlueprintGameplayTagLibrary", None)
    check("BlueprintGameplayTagLibrary exists", library is not None)
    tag = guarded("GameplayTag made", lambda: unreal.GameplayTag())
    if tag is None:
        return
    guarded("GameplayTag import_text", lambda: tag.import_text('(TagName="Plynth.Door")'))
    name = guarded("GameplayTag name read", lambda: tag.get_editor_property("tag_name"))
    valid = guarded("tag valid", lambda: library.is_gameplay_tag_valid(tag)) if library else None
    check("unlisted gameplay tag is valid", bool(valid), "name %s valid %s" % (name, valid))
    manager = getattr(unreal, "GameplayTagsManager", None)
    check("GameplayTagsManager exposed", manager is not None, names_of("GameplayTagsManager"))


# Makes an HLOD layer asset and reports its settings.
def make_layer():
    factory_class = getattr(unreal, "HLODLayerFactory", None)
    check("HLODLayerFactory exists", factory_class is not None)
    if factory_class is None or not hasattr(unreal, "HLODLayer"):
        return None
    layer = guarded("HLOD layer made", lambda: make_asset(LAYER, unreal.HLODLayer, factory_class()))
    check("HLOD layer made", layer is not None, layer)
    if layer is not None:
        check("HLOD layer names", True, ", ".join(names_of("HLODLayer")))
        kind = guarded("HLOD layer_type read", lambda: layer.get_editor_property("layer_type"))
        check("HLOD layer_type readable", kind is not None, kind)
        unreal.EditorAssetLibrary.save_loaded_asset(layer, False)
    return layer


# Sets spatial loading and the HLOD layer on the door Blueprint's default object.
def world_settings(door, layer):
    default = unreal.get_default_object(door.generated_class())
    loaded = guarded("is_spatially_loaded read", lambda: default.get_editor_property("is_spatially_loaded"))
    check("is_spatially_loaded readable", loaded is not None, loaded)
    guarded("is_spatially_loaded set", lambda: default.set_editor_property("is_spatially_loaded", False))
    if layer is not None:
        guarded("hlod_layer set", lambda: default.set_editor_property("hlod_layer", layer))
    unreal.BlueprintEditorLibrary.compile_blueprint(door)
    check("door saved", unreal.EditorAssetLibrary.save_loaded_asset(door, False))


# Makes a World Partition level from the open world template and places one copy of the door.
def world_level(door):
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if unreal.EditorAssetLibrary.does_asset_exist(LEVEL):
        unreal.EditorAssetLibrary.delete_asset(LEVEL)
    made = guarded("new_level_from_template", lambda: levels.new_level_from_template(LEVEL, TEMPLATE))
    check("new_level_from_template", bool(made), made)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    partition = guarded("world partition read", lambda: world.get_world_partition())
    check("level has World Partition", partition is not None, partition)
    actor = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).spawn_actor_from_class(
        door.generated_class(), unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
    check("copy placed", actor is not None)
    if actor is not None:
        actor.set_actor_label("ProbeCopy")
        report_copy(actor)
    check("level saved", bool(levels.save_current_level()))


# Reports what a placed copy carries: spatial loading, HLOD layer and the interface.
def report_copy(actor):
    loaded = guarded("copy is_spatially_loaded", lambda: actor.get_editor_property("is_spatially_loaded"))
    check("copy is_spatially_loaded false", loaded is False, loaded)
    layer = guarded("copy hlod_layer", lambda: actor.get_editor_property("hlod_layer"))
    check("copy hlod_layer set", layer is not None, layer)
    interface = unreal.load_asset(FOLDER + "/" + INTERFACE)
    if interface is not None:
        does = guarded("does_implement_interface", lambda: unreal.SystemLibrary.does_implement_interface(
            actor, interface.generated_class()))
        check("copy implements the interface", bool(does), does)


# Phase one: makes everything.
def phase_make():
    write_lists()
    interface = guarded("make interface", make_interface)
    if interface is not None:
        guarded("add functions", add_functions, interface)
    door = guarded("make door", make_door)
    if door is not None:
        if interface is not None:
            guarded("implement", implement, door, interface)
        guarded("add variable", add_variable, door)
        layer = guarded("make layer", make_layer)
        guarded("world settings", world_settings, door, layer)
        guarded("world level", world_level, door)
    guarded("gameplay tag", gameplay_tag)


# Phase two, in a fresh editor: checks what survived the reload.
def phase_verify():
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    check("level loaded", bool(levels.load_level(LEVEL)))
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    check("level has World Partition after reload", guarded("partition", lambda: world.get_world_partition()) is not None)
    interface = unreal.load_asset(FOLDER + "/" + INTERFACE)
    check("interface loads", interface is not None)
    if interface is not None:
        for name in ("Open", "Lock", "IsOpen"):
            graph = guarded("find_graph " + name, lambda n=name: unreal.BlueprintEditorLibrary.find_graph(interface, n))
            check("interface keeps " + name, graph is not None, graph)
    copies = [actor for actor in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
              if actor.get_actor_label() == "ProbeCopy"]
    check("copy found after reload", bool(copies), len(copies))
    for actor in copies:
        report_copy(actor)


# Writes the documentation of every call of the graph editing types into the lists file, for reading later.
def phase_docs():
    docs = {}
    for kind in ("BlueprintEditorLibrary", "BlueprintGraphEditor", "BlueprintGraphPin", "BlueprintGraphPinLibrary",
                 "GameplayTagLibrary", "K2Node", "EdGraphNode", "K2Node_CallFunction", "K2Node_Timeline",
                 "K2Node_Event", "K2Node_CustomEvent", "K2Node_FunctionEntry", "K2Node_VariableGet",
                 "K2Node_VariableSet", "BlueprintInterfaceFactory", "EdGraphPinType", "GameplayTag",
                 "GameplayTagContainer", "Actor", "PCGComponent", "PCGGraph"):
        found = getattr(unreal, kind, None)
        if found is None:
            docs[kind] = None
            continue
        entry = {"doc": (found.__doc__ or "")[:4000]}
        for name in dir(found):
            if name.startswith("_") or name in ("acquire_editor_element_handle", "call_method", "cast"):
                continue
            item = getattr(found, name, None)
            if callable(item):
                entry[name] = (getattr(item, "__doc__", "") or "")[:1500]
        docs[kind] = entry
    with open(os.environ["PROBE_LISTS"].replace(".json", "-docs.json"), "w", encoding="utf-8") as handle:
        json.dump(docs, handle, indent=1)
    check("docs written", True, len(docs))


# Looks for any way to add an interface to a Blueprint: engine names, graph actions and Blueprint properties.
def phase_interface():
    wanted = re.compile(r"Implement|Kismet|BlueprintEditor|EditorUtil|Interface", re.I)
    check("names", True, ", ".join(name for name in dir(unreal) if wanted.search(name)))
    interface = make_interface()
    editor = unreal.BlueprintGraphEditor
    for name in ("Open", "Lock", "IsOpen", "SetLevel"):
        graph = unreal.BlueprintEditorLibrary.add_function_graph(interface, name)
        edit = editor.get_graph_editor(graph)
        if name == "Lock":
            pin = guarded("input parameter", lambda: edit.add_graph_input_parameter("Locked"))
            check("input parameter", pin is not None, pin)
        if name == "SetLevel":
            pin = guarded("real input", lambda: edit.add_graph_input_parameter(
                "Level", unreal.BlueprintEditorLibrary.get_basic_type_by_name("real")))
            check("real input parameter", pin is not None, pin)
        if name == "IsOpen":
            node = guarded("output parameter", lambda: edit.add_graph_output_parameter("Open"))
            check("output parameter", node is not None, node)
    unreal.BlueprintEditorLibrary.compile_blueprint(interface)
    unreal.EditorAssetLibrary.save_loaded_asset(interface, False)
    door = make_door()
    for prop in ("implemented_interfaces", "ImplementedInterfaces", "interfaces"):
        guarded("read " + prop, lambda p=prop: check("read " + prop, True, door.get_editor_property(p)))
    unreal.BlueprintEditorLibrary.compile_blueprint(door)
    events = editor.get_graph_editor(unreal.BlueprintEditorLibrary.find_event_graph(door))
    available = guarded("available nodes", lambda: list(events.list_available_nodes([])))
    if available is not None:
        check("available node count", True, len(available))
        check("available with Probe or Interface", True,
              " || ".join(str(n) for n in available if re.search(r"Probe|Interface|Open|Message", str(n)))[:6000])
    functions = guarded("list_functions", lambda: unreal.BlueprintEditorLibrary.list_functions(door))
    check("door functions", True, [str(f) for f in functions or []][:20])
    check("BlueprintFunctionInfo", True, (getattr(unreal, "BlueprintFunctionInfo", None).__doc__ or "")[:2000]
          if hasattr(unreal, "BlueprintFunctionInfo") else None)
    check("BlueprintInterfaceFactory doc", True, unreal.BlueprintInterfaceFactory.__doc__[:3000])
    check("Blueprint doc", True, unreal.Blueprint.__doc__[:6000])


# Runs the phase named in PROBE_PHASE, writes the results and closes the editor.
def main():
    phase = os.environ.get("PROBE_PHASE", "")
    try:
        unreal.AssetRegistryHelpers.get_asset_registry().wait_for_completion()
        steps = {"make": phase_make, "verify": phase_verify, "docs": phase_docs, "interface": phase_interface}
        if phase not in steps:
            check("phase is known", False, phase)
        else:
            guarded("phase %s ran without an error" % phase, steps[phase])
    finally:
        with open(os.environ["PROBE_OUT"], "a", encoding="utf-8") as handle:
            for row in RESULTS:
                handle.write(json.dumps(row) + "\n")
        unreal.SystemLibrary.quit_editor()


main()
