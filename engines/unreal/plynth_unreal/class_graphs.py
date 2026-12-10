import unreal

from . import game_classes as gc

EASE_SECONDS = "0.6"
MOVE = "/Script/Engine.KismetSystemLibrary.MoveComponentTo"
MAKE_ROTATOR = "/Script/Engine.KismetMathLibrary.MakeRotator"
# Operators are made by their menu names: the engine looks a call up by its short name, so a path such as
# KismetMathLibrary.Greater_DoubleDouble can land on another class's operator of the same name.
MULTIPLY = "Utilities|Operators|Multiply"
GREATER = "Utilities|Operators|Greater(>)"
EQUAL = "Utilities|Operators|Equal(==)"
BOOL_OR = "Math|Boolean|ORBoolean"
SET_MESH = "/Script/Engine.StaticMeshComponent.SetStaticMesh"
GET_OWNER = "/Script/Engine.ActorComponent.GetOwner"
COMPONENTS_BY_CLASS = "/Script/Engine.Actor.K2_GetComponentsByClass"
HAS_TAG = "/Script/Engine.ActorComponent.ComponentHasTag"
SET_INTENSITY = "/Script/Engine.LightComponent.SetIntensity"
SET_VISIBILITY = "/Script/Engine.SceneComponent.SetVisibility"
FOR_EACH = "/Engine/EditorBlueprintResources/StandardMacros.StandardMacros:ForEachLoop"
LIGHT_BASE = "/Script/Engine.LightComponentBase"
LIGHT_COMPONENT = "/Script/Engine.LightComponent"


# Returns the engine's Blueprint editing library.
def library():
    return unreal.BlueprintEditorLibrary


# Returns the editor of one graph of a Blueprint.
def editor_of(graph):
    return unreal.BlueprintGraphEditor.get_graph_editor(graph)


# Returns a pin type by its plain name (bool, real, name), "object:<Class>" for an object of an engine class, and
# either with "[]" after it for a list.
def pin_type(kind):
    if kind.endswith("[]"):
        return library().get_array_type(pin_type(kind[:-2]))
    if kind.startswith("object:"):
        return library().get_object_reference_type(getattr(unreal, kind[len("object:"):]))
    return library().get_basic_type_by_name(kind)


# Joins two pins, or fails naming them, so a graph is never left half wired.
def link(out_pin, in_pin, what):
    for pin, side in ((out_pin, "out"), (in_pin, "in")):
        if pin is None or not pin.is_valid():
            raise RuntimeError("the %s pin of %s was not found%s" % (side, what, pins_note(in_pin if side == "out"
                                                                                           else out_pin)))
    if not out_pin.try_create_connection(in_pin):
        raise RuntimeError("the pins of %s could not be joined" % what)


# Returns the pins of the node across a found pin, to name in an error.
def pins_note(pin):
    try:
        node = pin.get_owning_node()
        return " (the other node %s has %s)" % (node.get_node_title(), ", ".join(
            str(other.get_pin_name()) for other in node.list_all_pins()))
    except Exception:
        return ""


# Returns the pins of a node, to name in an error.
def node_pins(node):
    try:
        return "%s has %s" % (node.get_node_title(), ", ".join(str(p.get_pin_name()) for p in node.list_all_pins()))
    except Exception:
        return "the node is %s" % node


# Returns the first pin of a node found under one of the names, input or output, or fails naming the node's pins.
# Some engine nodes name their pins differently from the function they call, such as the array item getter.
def pin_of(node, names, output=False):
    for name in names:
        pin = node.find_output_pin(name) if output else node.find_input_pin(name)
        if pin is not None and pin.is_valid():
            return pin
    raise RuntimeError("none of the pins %s was found (%s)" % (", ".join(names), node_pins(node)))


# Adds an operator node by its menu name. Its pin types follow the first pin joined to it.
def operator(editor, menu):
    node = editor.create_node_from_name(menu, unreal.Vector2D(0.0, 0.0), [])
    if node is None:
        raise RuntimeError("the node %s could not be made" % menu)
    return node


# Sets the literal value of a node's input pin, or fails naming it.
def literal(node, name, value):
    pin = node.find_input_pin(name)
    if pin is None or not pin.is_valid() or not pin.set_pin_value(value):
        raise RuntimeError("the value %s of %s could not be set (%s)" % (value, name, node_pins(node)))


# Adds the class's member variables with their types and makes the editable ones settable on each placed copy.
def add_variables(blueprint, variables):
    have = set(str(name) for name in library().list_member_variable_names(blueprint))
    for name, kind, editable in variables:
        if name not in have and not library().add_member_variable(blueprint, name, pin_type(kind)):
            raise RuntimeError("the variable %s could not be added" % name)
        library().set_blueprint_variable_instance_editable(blueprint, name, editable)
        library().set_blueprint_variable_category(blueprint, name, unreal.Text("Plynth"))


# Adds a component to a new Blueprint under its root and gives it a name.
def add_component(blueprint, component_class, name):
    subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    root = subsystem.k2_gather_subobject_data_for_blueprint(blueprint)[0]
    params = unreal.AddNewSubobjectParams(parent_handle=root, new_class=component_class, blueprint_context=blueprint)
    handle, reason = subsystem.add_new_subobject(params)
    if not unreal.SubobjectDataBlueprintFunctionLibrary.is_handle_valid(handle):
        raise RuntimeError("the component %s could not be added: %s" % (name, reason))
    subsystem.rename_subobject(handle, unreal.Text(name))
    data = unreal.SubobjectDataBlueprintFunctionLibrary.get_data(handle)
    return unreal.SubobjectDataBlueprintFunctionLibrary.get_object(data)


# Makes the door or window class: a leaf mesh that turns about the hinge, the variables a building fills in for
# each copy, a construction script that shows the leaf mesh, and the calls Open, Close, Lock, Unlock and IsOpen.
def build_openable(blueprint):
    leaf = add_component(blueprint, unreal.StaticMeshComponent, gc.LEAF)
    leaf.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
    add_variables(blueprint, gc.OPENABLE_VARIABLES)
    library().compile_blueprint(blueprint)
    construction = editor_of(library().find_graph(blueprint, "UserConstructionScript"))
    set_mesh = construction.add_call_function_node(SET_MESH)
    link(construction.find_graph_entry_pin(), set_mesh.find_execute_pin(), "the construction script")
    link(construction.add_get_member_variable_node(gc.LEAF).find_output_pin(gc.LEAF), set_mesh.find_self_pin(),
         "the leaf of the construction script")
    link(construction.add_get_member_variable_node("LeafMesh").find_output_pin("LeafMesh"),
         set_mesh.find_input_pin("NewMesh"), "the leaf mesh of the construction script")
    events = editor_of(library().find_event_graph(blueprint))
    add_swing(events, "Open", True)
    add_swing(events, "Close", False)
    add_flag_event(events, "Lock", "Locked", "true")
    add_flag_event(events, "Unlock", "Locked", "false")
    add_getter(blueprint, "IsOpen", "IsOpenNow", "Open")


# Adds an event that turns the leaf open or shut over a short time, unless the piece is locked, and notes the state.
def add_swing(events, name, opening):
    event = events.add_custom_event_node(name)
    branch = events.add_branch_node()
    link(event.find_then_pin(), branch.find_execute_pin(), name)
    link(events.add_get_member_variable_node("Locked").find_output_pin("Locked"), branch.find_condition_pin(),
         name + " lock")
    state = events.add_set_member_variable_node("IsOpenNow")
    literal(state, "IsOpenNow", "true" if opening else "false")
    link(branch.find_else_pin(), state.find_execute_pin(), name + " state")
    move = events.add_call_function_node(MOVE)
    link(state.find_then_pin(), move.find_input_pin("Move"), name + " move")
    link(events.add_get_member_variable_node(gc.LEAF).find_output_pin(gc.LEAF), move.find_input_pin("Component"),
         name + " leaf")
    turn = events.add_call_function_node(MAKE_ROTATOR)
    if opening:
        link(events.add_get_member_variable_node("OpenAngle").find_output_pin("OpenAngle"), turn.find_input_pin("Yaw"),
             name + " angle")
    link(turn.find_output_pin("ReturnValue"), move.find_input_pin("TargetRelativeRotation"), name + " turn")
    literal(move, "OverTime", EASE_SECONDS)
    literal(move, "bEaseIn", "true")
    literal(move, "bEaseOut", "true")


# Adds an event that sets a true or false variable.
def add_flag_event(events, name, variable, value):
    event = events.add_custom_event_node(name)
    setter = events.add_set_member_variable_node(variable)
    literal(setter, variable, value)
    link(event.find_then_pin(), setter.find_execute_pin(), name)


# Adds a pure function that returns a true or false variable under the output name.
def add_getter(blueprint, name, variable, output):
    function = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, name)
    result = function.add_graph_output_parameter(output, pin_type("bool"))
    function.set_is_pure_function(True)
    try:
        link(function.find_graph_entry_pin(), result.find_execute_pin(), name + " flow")
    except RuntimeError:
        pass
    link(function.add_get_member_variable_node(variable).find_output_pin(variable), result.find_input_pin(output),
         name + " value")


# Makes the light switch, a component every building with lights holds: at the start of play it notes each light
# of its building and that light's brightness, then TurnOn, TurnOff and SetLevel change the lights of a group (a
# tag such as Room.Kitchen, or None for all of them) to a share of their own brightness.
def build_switch(blueprint):
    add_variables(blueprint, gc.SWITCH_VARIABLES)
    library().compile_blueprint(blueprint)
    add_note_lights(blueprint, editor_of(library().find_event_graph(blueprint)))
    add_level_function(blueprint, "SetLevel", None)
    add_level_function(blueprint, "TurnOn", "1.0")
    add_level_function(blueprint, "TurnOff", "0.0")


# Adds the start of play: every light component of the owner goes into Lights, its brightness into Brightness.
def add_note_lights(blueprint, events):
    start = library().add_event_override(blueprint, "ReceiveBeginPlay", unreal.IntPoint(0, 0))
    if start is None:
        raise RuntimeError("the start of play event could not be added")
    owner = events.add_call_function_node(GET_OWNER)
    found = events.add_call_function_node(COMPONENTS_BY_CLASS)
    link(owner.find_output_pin("ReturnValue"), found.find_self_pin(), "the owner of the lights")
    literal(found, "ComponentClass", LIGHT_COMPONENT)
    keep = events.add_set_member_variable_node("Lights")
    link(start.find_then_pin(), keep.find_execute_pin(), "the start of play")
    link(found.find_output_pin("ReturnValue"), keep.find_input_pin("Lights"), "the found lights")
    loop = events.add_macro_node(FOR_EACH)
    link(keep.find_then_pin(), loop.find_input_pin("Exec"), "the light loop")
    link(events.add_get_member_variable_node("Lights").find_output_pin("Lights"), loop.find_input_pin("Array"),
         "the lights of the loop")
    brightness = events.add_get_member_variable_node("Intensity", LIGHT_BASE)
    link(loop.find_output_pin("Array Element"), brightness.find_self_pin(), "the light whose brightness is read")
    add = events.create_node_from_name("Utilities|Array|Add", unreal.Vector2D(0.0, 0.0), [])
    link(loop.find_output_pin("LoopBody"), add.find_execute_pin(), "the brightness list")
    link(events.add_get_member_variable_node("Brightness").find_output_pin("Brightness"),
         add.find_input_pin("TargetArray"), "the brightness list target")
    link(brightness.find_output_pin("Intensity"), add.find_input_pin("NewItem"), "the brightness value")


# Adds a function with a Group input that sets each noted light with the group's tag, or every light when the
# group is None, to its own brightness times the level and hides it at level 0. The level is the Level input when
# fixed is None, else that fixed value.
def add_level_function(blueprint, name, fixed):
    function = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, name)
    function.add_graph_input_parameter("Group", pin_type("name"))
    if fixed is None:
        function.add_graph_input_parameter("Level", pin_type("real"))
    entry = function.find_graph_entry_pin().get_owning_node()
    loop = function.add_macro_node(FOR_EACH)
    link(function.find_graph_entry_pin(), loop.find_input_pin("Exec"), name + " loop")
    link(function.add_get_member_variable_node("Lights").find_output_pin("Lights"), loop.find_input_pin("Array"),
         name + " lights")
    element = loop.find_output_pin("Array Element")
    tagged = function.add_call_function_node(HAS_TAG)
    link(element, tagged.find_self_pin(), name + " tag test")
    link(entry.find_output_pin("Group"), tagged.find_input_pin("Tag"), name + " group")
    every = operator(function, EQUAL)
    link(entry.find_output_pin("Group"), every.find_input_pin("A"), name + " no group")
    literal(every, "B", "None")
    either = operator(function, BOOL_OR)
    link(tagged.find_output_pin("ReturnValue"), either.find_input_pin("A"), name + " either A")
    link(every.find_output_pin("ReturnValue"), either.find_input_pin("B"), name + " either B")
    branch = function.add_branch_node()
    link(loop.find_output_pin("LoopBody"), branch.find_execute_pin(), name + " branch")
    link(either.find_output_pin("ReturnValue"), branch.find_condition_pin(), name + " condition")
    get = function.create_node_from_name("Utilities|Array|Get(acopy)", unreal.Vector2D(0.0, 0.0), [])
    link(function.add_get_member_variable_node("Brightness").find_output_pin("Brightness"),
         pin_of(get, ("TargetArray", "Array")), name + " brightness list")
    link(loop.find_output_pin("Array Index"), pin_of(get, ("Index", "Dimension 1")), name + " index")
    times = operator(function, MULTIPLY)
    link(pin_of(get, ("Item", "Output", "ReturnValue"), True), times.find_input_pin("A"), name + " brightness")
    above = None
    if fixed is None:
        link(entry.find_output_pin("Level"), times.find_input_pin("B"), name + " level")
        above = operator(function, GREATER)
        link(entry.find_output_pin("Level"), above.find_input_pin("A"), name + " above zero")
        literal(above, "B", "0.0")
    else:
        literal(times, "B", fixed)
    shine = function.add_call_function_node(SET_INTENSITY)
    link(branch.find_then_pin(), shine.find_execute_pin(), name + " shine")
    link(element, shine.find_self_pin(), name + " light")
    link(times.find_output_pin("ReturnValue"), shine.find_input_pin("NewIntensity"), name + " new brightness")
    show = function.add_call_function_node(SET_VISIBILITY)
    link(shine.find_then_pin(), show.find_execute_pin(), name + " show")
    link(element, show.find_self_pin(), name + " shown light")
    if above is not None:
        link(above.find_output_pin("ReturnValue"), show.find_input_pin("bNewVisibility"), name + " visible")
    else:
        literal(show, "bNewVisibility", "true" if float(fixed) > 0.0 else "false")


# Returns the problems the engine's compiler reports for the graphs of a Blueprint, empty when there are none.
def graph_problems(blueprint):
    problems = []
    for graph in library().list_graphs(blueprint) or []:
        for node in editor_of(graph).list_nodes_with_errors() or []:
            problems.append("%s in %s" % (node.get_node_title(), graph.get_name()))
    return problems
