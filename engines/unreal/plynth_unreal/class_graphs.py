import unreal

from . import blueprint_plan as bp
from . import game_classes as gc
from . import lights_near
from . import openings_near as near
from .parameters import LEAF_GLASS_INDEX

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
SET_COLLISION = "/Script/Engine.PrimitiveComponent.SetCollisionEnabled"
SET_CUSTOM_DATA = "/Script/Engine.PrimitiveComponent.SetCustomPrimitiveDataFloat"
COMPONENT_ROTATION = "/Script/Engine.SceneComponent.K2_GetComponentRotation"
COMPONENT_LOCATION = "/Script/Engine.SceneComponent.K2_GetComponentLocation"
NOT_EQUAL_ROTATORS = "/Script/Engine.KismetMathLibrary.NotEqual_RotatorRotator"
NOT_EQUAL_VECTORS = "/Script/Engine.KismetMathLibrary.NotEqual_VectorVector"
# How far in degrees a real leaf may stand turned from its still leaf, and in centimetres moved from it (a sliding
# leaf), and still count as shut.
SHUT_DEGREES = "0.5"
SHUT_CM = "1.0"
FOR_EACH = "/Engine/EditorBlueprintResources/StandardMacros.StandardMacros:ForEachLoop"
LIGHT_BASE = "/Script/Engine.LightComponentBase"
LIGHT_COMPONENT = "/Script/Engine.LightComponent"
COMPONENTS_BY_TAG = "/Script/Engine.Actor.GetComponentsByTag"
IS_VALID = "/Script/Engine.KismetSystemLibrary.IsValid"
SET_TIMER = "/Script/Engine.KismetSystemLibrary.K2_SetTimer"
GAME_STATE = "/Script/Engine.GameplayStatics.GetGameState"
GAME_STATE_CLASS = "/Script/Engine.GameStateBase"
# Every player's state, on the server and on each client; each one's pawn is measured from.
PLAYER_ARRAY = "PlayerArray"
STATE_PAWN = "/Script/Engine.PlayerState.GetPawn"
DISTANCE_TO = "/Script/Engine.Actor.GetDistanceTo"
SET_CHILD_CLASS = "/Script/Engine.ChildActorComponent.SetChildActorClass"
SET_WORLD_TRANSFORM = "/Script/Engine.SceneComponent.K2_SetWorldTransform"
WORLD_TRANSFORM = "/Script/Engine.SceneComponent.K2_GetComponentToWorld"
ARRAY_GET = "Utilities|Array|Get(acopy)"
CHILD_ACTOR_COMPONENT = "/Script/Engine.ChildActorComponent"
# The child actor a child actor component made. Unreal 5.8 and 5.9 have no Blueprint call for it, only this readable
# property.
CHILD_ACTOR = "ChildActor"
MESH_COMPONENT = "/Script/Engine.StaticMeshComponent"
# The calls of the near lights component, checked against the Unreal 5.9 headers. SetHiddenInGame, unlike
# SetVisibility, leaves the light switch's own on and off alone, and like it takes the light out of the scene: a light
# hidden in the game makes no render state (ULightComponent::CreateRenderState_Concurrent adds it only when
# ShouldRender, which IsVisible and so bHiddenInGame decide in a game world). An editor world ignores it.
SET_HIDDEN = "/Script/Engine.SceneComponent.SetHiddenInGame"
CAMERA_MANAGER = "/Script/Engine.GameplayStatics.GetPlayerCameraManager"
CAMERA_LOCATION = "/Script/Engine.PlayerCameraManager.GetCameraLocation"
ACTOR_LOCATION = "/Script/Engine.Actor.K2_GetActorLocation"
VECTOR_DISTANCE = "/Script/Engine.KismetMathLibrary.Vector_Distance"
CONSOLE_FLOAT = "/Script/Engine.KismetSystemLibrary.GetConsoleVariableFloatValue"


# Returns the engine's Blueprint editing library.
def library():
    return unreal.BlueprintEditorLibrary


# Returns the editor of one graph of a Blueprint.
def editor_of(graph):
    return unreal.BlueprintGraphEditor.get_graph_editor(graph)


# Returns a pin type by its plain name (bool, int, real, name), "object:<Class>" for an object of an engine class,
# "class:<Class>" for that class or one made from it, and any of these with "[]" after it for a list.
def pin_type(kind):
    if kind.endswith("[]"):
        return library().get_array_type(pin_type(kind[:-2]))
    if kind.startswith("object:"):
        return library().get_object_reference_type(getattr(unreal, kind[len("object:"):]))
    if kind.startswith("class:"):
        return library().get_class_reference_type(getattr(unreal, kind[len("class:"):]))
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
    leaf.set_editor_property("component_tags", [unreal.Name(gc.LEAF_TAG)])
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


# Makes the near openings component every building with still doors and windows holds. At the start of play it finds
# the building's holder (a child actor component) and looks every Interval seconds, by its Check event, how far the
# Watcher actor is, or else the nearest pawn of any player. Within NearDistance (or with KeepNear on) the holder makes the building's real
# doors and windows: each takes the place of its still leaf, which hides without collision, and the building's glass
# components (tagged Plynth.LeafGlass) hide the still leaves' panes, as the real leaves carry their own glass. Beyond
# FarDistance, when every real leaf is shut (not turned and not slid), each still leaf takes its door's place again, the panes show and the real
# ones go; while any stands open they stay, so the glass is never shown shut beside an open leaf. OpeningActor gives
# game code the real door or window of a component name while they are there.
def build_near(blueprint):
    add_variables(blueprint, gc.NEAR_VARIABLES)
    library().compile_blueprint(blueprint)
    events = editor_of(library().find_event_graph(blueprint))
    add_find_holder(blueprint, events)
    near_pin, far_pin = add_check(events)
    add_go_near(events, near_pin)
    add_go_far(events, far_pin)
    add_opening_actor(blueprint)


# Adds a call node or fails naming the function.
def call(graph, path):
    node = graph.add_call_function_node(path)
    if node is None:
        raise RuntimeError("the call %s could not be added" % path)
    return node


# Returns the output pin of a node that reads a member variable.
def read(graph, name):
    return graph.add_get_member_variable_node(name).find_output_pin(name)


# Joins a node into the flow after an exec pin and returns the pin the flow goes on from. A pure node has no flow pins,
# so the flow goes on from the same pin.
def then(graph, previous, node, what):
    pin = node.find_execute_pin()
    if pin is None or not pin.is_valid():
        return previous
    link(previous, pin, what)
    return node.find_then_pin()


# Returns the output pin of the first item of a list pin, or of the item at an index pin.
def item(graph, array, index=None, what="the list"):
    node = graph.create_node_from_name(ARRAY_GET, unreal.Vector2D(0.0, 0.0), [])
    if node is None:
        raise RuntimeError("the node %s could not be made" % ARRAY_GET)
    link(array, pin_of(node, ("TargetArray", "Array")), what)
    if index is not None:
        link(index, pin_of(node, ("Index", "Dimension 1")), what + " index")
    return pin_of(node, ("Item", "Output", "ReturnValue"), True)


# Returns the output pin of the first component of an actor of a class with a tag, the tag a text or a pin.
def tagged(graph, actor, component_class, tag, what):
    node = call(graph, COMPONENTS_BY_TAG)
    link(actor, node.find_self_pin(), what + " actor")
    literal(node, "ComponentClass", component_class)
    if isinstance(tag, str):
        literal(node, "Tag", tag)
    else:
        link(tag, node.find_input_pin("Tag"), what + " tag")
    return item(graph, node.find_output_pin("ReturnValue"), None, what)


# Returns the output pin of the actor that owns the component.
def owner(graph):
    return call(graph, GET_OWNER).find_output_pin("ReturnValue")


# Returns the output pin that says whether an object pin holds an object.
def valid(graph, pin, what):
    node = call(graph, IS_VALID)
    link(pin, node.find_input_pin("Object"), what)
    return node.find_output_pin("ReturnValue")


# Returns the output pin of the actor a child actor component pin makes.
def child_actor(graph, component, what):
    node = graph.add_get_member_variable_node(CHILD_ACTOR, CHILD_ACTOR_COMPONENT)
    if node is None:
        raise RuntimeError("the %s of a child actor component could not be read" % CHILD_ACTOR)
    link(component, node.find_self_pin(), what)
    return node.find_output_pin(CHILD_ACTOR)


# Adds a branch on a condition pin and joins each flow pin given to it. Returns the branch.
def branch(graph, condition, sources, what):
    node = graph.add_branch_node()
    for source in sources:
        link(source, node.find_execute_pin(), what)
    link(condition, node.find_condition_pin(), what + " condition")
    return node


# Adds a node that sets a member variable from a pin after each flow pin given. Returns the node.
def store(graph, name, value, sources, what):
    node = graph.add_set_member_variable_node(name)
    for source in sources:
        link(source, node.find_execute_pin(), what)
    link(value, node.find_input_pin(name), what + " value")
    return node


# Adds the start of play: Holder is the building's child actor component tagged Plynth.OpeningsHolder, and the Check
# event runs every Interval seconds from then on.
def add_find_holder(blueprint, events):
    start = library().add_event_override(blueprint, "ReceiveBeginPlay", unreal.IntPoint(0, 0))
    if start is None:
        raise RuntimeError("the start of play event could not be added")
    holder = tagged(events, owner(events), CHILD_ACTOR_COMPONENT, near.HOLDER_TAG, "the holder")
    keep = store(events, "Holder", holder, [start.find_then_pin()], "the holder")
    timer = call(events, SET_TIMER)
    link(keep.find_then_pin(), timer.find_execute_pin(), "the timer")
    literal(timer, "FunctionName", "Check")
    link(read(events, "Interval"), timer.find_input_pin("Time"), "the timer time")
    literal(timer, "bLooping", "true")


# Adds the Check event: Limit is FarDistance while the real doors are there and NearDistance while they are not. With
# KeepNear on the building is near. Else with the Watcher set the building is near when the Watcher is within Limit;
# without it, when the pawn of any player in the game's list of players is, so every player of a game with several
# finds the doors real around them. Returns the flow pins that go on when the building is near and when it is far; with
# no one to measure from, nothing changes.
def add_check(events):
    event = events.add_custom_event_node("Check")
    present = branch(events, valid(events, child_actor(events, read(events, "Holder"), "the holder"), "the real doors"),
                     [event.find_then_pin()], "the real doors")
    far_limit = store(events, "Limit", read(events, "FarDistance"), [present.find_then_pin()], "the far limit")
    near_limit = store(events, "Limit", read(events, "NearDistance"), [present.find_else_pin()], "the near limit")
    kept = branch(events, read(events, "KeepNear"), [far_limit.find_then_pin(), near_limit.find_then_pin()],
                  "keep near")
    watched = branch(events, valid(events, read(events, "Watcher"), "the watcher"), [kept.find_else_pin()],
                     "the watcher")
    by_watcher = branch(events, within(events, read(events, "Watcher"), "the watcher"), [watched.find_then_pin()],
                        "the watcher within the limit")
    nobody = flag(events, "Someone", "false", [watched.find_else_pin()], "no one seen yet")
    far_away = flag(events, "Close", "false", [nobody.find_then_pin()], "no one close yet")
    state = call(events, GAME_STATE).find_output_pin("ReturnValue")
    has_state = branch(events, valid(events, state, "the game state"), [far_away.find_then_pin()], "the game state")
    players = events.add_get_member_variable_node(PLAYER_ARRAY, GAME_STATE_CLASS)
    if players is None:
        raise RuntimeError("the %s of the game state could not be read" % PLAYER_ARRAY)
    link(state, players.find_self_pin(), "the players' game state")
    loop = events.add_macro_node(FOR_EACH)
    link(has_state.find_then_pin(), loop.find_input_pin("Exec"), "the player loop")
    link(players.find_output_pin(PLAYER_ARRAY), loop.find_input_pin("Array"), "the players of the loop")
    pawn = call(events, STATE_PAWN)
    link(loop.find_output_pin("Array Element"), pawn.find_self_pin(), "the player's state")
    seen = store(events, "Seen", pawn.find_output_pin("ReturnValue"), [loop.find_output_pin("LoopBody")], "the pawn")
    alive = branch(events, valid(events, read(events, "Seen"), "the pawn"), [seen.find_then_pin()], "a pawn")
    someone = flag(events, "Someone", "true", [alive.find_then_pin()], "someone seen")
    inside = branch(events, within(events, read(events, "Seen"), "the pawn"), [someone.find_then_pin()],
                    "the pawn within the limit")
    flag(events, "Close", "true", [inside.find_then_pin()], "someone close")
    measured = branch(events, read(events, "Someone"), [loop.find_output_pin("Completed")], "someone to measure from")
    close = branch(events, read(events, "Close"), [measured.find_then_pin()], "anyone within the limit")
    return ([kept.find_then_pin(), by_watcher.find_then_pin(), close.find_then_pin()],
            [by_watcher.find_else_pin(), close.find_else_pin()])


# Returns the output pin that says whether an actor pin's actor is nearer the building than Limit.
def within(events, actor, what):
    distance = call(events, DISTANCE_TO)
    link(owner(events), distance.find_self_pin(), "the building")
    link(actor, distance.find_input_pin("OtherActor"), what)
    nearer = operator(events, GREATER)
    link(read(events, "Limit"), nearer.find_input_pin("A"), "the limit")
    link(distance.find_output_pin("ReturnValue"), nearer.find_input_pin("B"), "the distance to " + what)
    return nearer.find_output_pin("ReturnValue")


# Adds a node that sets a true or false member variable after each flow pin given. Returns the node.
def flag(events, name, value, sources, what):
    node = events.add_set_member_variable_node(name)
    literal(node, name, value)
    for source in sources:
        link(source, node.find_execute_pin(), what)
    return node


# Returns the pins of one door or window in a loop over Holders: its still leaf in the building and the leaf of its
# real door, the component of the door tagged PlynthLeaf.
def loop_pins(events, loop):
    index = loop.find_output_pin("Array Index")
    still = tagged(events, owner(events), MESH_COMPONENT, item(events, read(events, "Leaves"), index,
                                                               "the still leaf name"), "the still leaf")
    holder = child_actor(events, read(events, "Holder"), "the holder")
    door_component = tagged(events, holder, CHILD_ACTOR_COMPONENT, loop.find_output_pin("Array Element"), "the door")
    leaf = tagged(events, child_actor(events, door_component, "the door"), MESH_COMPONENT, gc.LEAF_TAG, "the leaf")
    return still, leaf


# Adds, after a flow pin, the calls that move one leaf to where another stands, open or shut, then show or hide the
# still leaf and give it its collision back or take it away. Returns the flow pin after them.
def swap_leaf(events, flow, source, target, still, shown):
    place = call(events, WORLD_TRANSFORM)
    link(source, place.find_self_pin(), "the leaf to read")
    put = call(events, SET_WORLD_TRANSFORM)
    flow = then(events, flow, put, "place the leaf")
    link(target, put.find_self_pin(), "the leaf to place")
    link(place.find_output_pin("ReturnValue"), put.find_input_pin("NewTransform"), "the leaf's place")
    literal(put, "bTeleport", "true")
    show = call(events, SET_VISIBILITY)
    flow = then(events, flow, show, "show the still leaf")
    link(still, show.find_self_pin(), "the still leaf to show")
    literal(show, "bNewVisibility", "true" if shown else "false")
    solid = call(events, SET_COLLISION)
    flow = then(events, flow, solid, "the still leaf's collision")
    link(still, solid.find_self_pin(), "the still leaf's collision")
    literal(solid, "NewType", "QueryAndPhysics" if shown else "NoCollision")
    return flow


# Adds a loop over Holders after the flow pins given. Returns the loop node.
def holders_loop(events, sources):
    loop = events.add_macro_node(FOR_EACH)
    for source in sources:
        link(source, loop.find_input_pin("Exec"), "the door loop")
    link(read(events, "Holders"), loop.find_input_pin("Array"), "the doors of the loop")
    return loop


# Adds what makes the real doors when the building is near and they are not there yet: the holder gets its class, then
# each door's leaf goes where its still leaf is, open or shut, and the still leaf hides without collision.
def add_go_near(events, sources):
    there = branch(events, valid(events, child_actor(events, read(events, "Holder"), "the holder"), "the real doors"),
                   sources, "the doors are there")
    make = call(events, SET_CHILD_CLASS)
    link(there.find_else_pin(), make.find_execute_pin(), "make the doors")
    link(read(events, "Holder"), make.find_self_pin(), "the holder to fill")
    link(read(events, "HolderClass"), pin_of(make, ("InClass", "Class", "NewClass")), "the holder class")
    loop = holders_loop(events, [make.find_then_pin()])
    still, leaf = loop_pins(events, loop)
    swap_leaf(events, loop.find_output_pin("LoopBody"), still, leaf, still, False)
    set_leaf_glass(events, loop.find_output_pin("Completed"), "1.0")


# Adds, after a flow pin, a loop that sets PlynthLeafGlass in the custom primitive data of each of the owner's glass
# components tagged Plynth.LeafGlass to the value: 1 hides the still leaves' panes, 0 shows them. The LeafGlass variable
# keeps the value first, so it can be read back. Returns the flow pin after the loop.
def set_leaf_glass(events, flow, value):
    mirror = events.add_set_member_variable_node("LeafGlass")
    literal(mirror, "LeafGlass", value)
    link(flow, mirror.find_execute_pin(), "the leaf glass value")
    flow = mirror.find_then_pin()
    found = call(events, COMPONENTS_BY_TAG)
    link(owner(events), found.find_self_pin(), "the glass components' actor")
    literal(found, "ComponentClass", MESH_COMPONENT)
    literal(found, "Tag", near.LEAF_GLASS_TAG)
    loop = events.add_macro_node(FOR_EACH)
    link(flow, loop.find_input_pin("Exec"), "the glass loop")
    link(found.find_output_pin("ReturnValue"), loop.find_input_pin("Array"), "the glass components")
    data = call(events, SET_CUSTOM_DATA)
    link(loop.find_output_pin("LoopBody"), data.find_execute_pin(), "the glass panes")
    link(loop.find_output_pin("Array Element"), data.find_self_pin(), "the glass component")
    literal(data, "DataIndex", str(LEAF_GLASS_INDEX))
    literal(data, "Value", value)
    return loop.find_output_pin("Completed")


# Adds what takes the real doors away when the building is far and they are there and all shut: each still leaf goes
# where its door's leaf is and shows with its collision, the still leaves' panes show again in the building's glass, then
# the holder's class is cleared, which removes the doors. A leaf is open when it stands turned or moved from its still
# leaf, which kept the shut place (a sliding leaf moves without turning); while one is open the doors stay.
def add_go_far(events, sources):
    there = branch(events, valid(events, child_actor(events, read(events, "Holder"), "the holder"), "the real doors"),
                   sources, "the doors are there to take away")
    none_open = events.add_set_member_variable_node("AnyOpen")
    literal(none_open, "AnyOpen", "false")
    link(there.find_then_pin(), none_open.find_execute_pin(), "no leaf open yet")
    looking = holders_loop(events, [none_open.find_then_pin()])
    still, leaf = loop_pins(events, looking)
    turned = call(events, NOT_EQUAL_ROTATORS)
    for pin, component, what in (("A", leaf, "the real leaf"), ("B", still, "the still leaf")):
        rotation = call(events, COMPONENT_ROTATION)
        link(component, rotation.find_self_pin(), what + "'s turn")
        link(rotation.find_output_pin("ReturnValue"), turned.find_input_pin(pin), what + "'s turn to compare")
    literal(turned, "ErrorTolerance", SHUT_DEGREES)
    moved = call(events, NOT_EQUAL_VECTORS)
    for pin, component, what in (("A", leaf, "the real leaf"), ("B", still, "the still leaf")):
        place = call(events, COMPONENT_LOCATION)
        link(component, place.find_self_pin(), what + "'s place")
        link(place.find_output_pin("ReturnValue"), moved.find_input_pin(pin), what + "'s place to compare")
    literal(moved, "ErrorTolerance", SHUT_CM)
    is_open = branch(events, turned.find_output_pin("ReturnValue"), [looking.find_output_pin("LoopBody")],
                     "a turned leaf")
    is_moved = branch(events, moved.find_output_pin("ReturnValue"), [is_open.find_else_pin()], "a moved leaf")
    flag(events, "AnyOpen", "true", [is_open.find_then_pin(), is_moved.find_then_pin()], "an open leaf is noted")
    all_shut = branch(events, read(events, "AnyOpen"), [looking.find_output_pin("Completed")], "every leaf shut")
    loop = holders_loop(events, [all_shut.find_else_pin()])
    still, leaf = loop_pins(events, loop)
    swap_leaf(events, loop.find_output_pin("LoopBody"), leaf, still, still, True)
    shown = set_leaf_glass(events, loop.find_output_pin("Completed"), "0.0")
    drop = call(events, SET_CHILD_CLASS)
    link(shown, drop.find_execute_pin(), "take the doors away")
    link(read(events, "Holder"), drop.find_self_pin(), "the holder to empty")


# Adds OpeningActor: the real door or window of a component name (the name it had in the building's Blueprint, such as
# Door_o3) while the doors are there, else nothing.
def add_opening_actor(blueprint):
    function = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, "OpeningActor")
    function.add_graph_input_parameter("Name", pin_type("name"))
    entry = function.find_graph_entry_pin().get_owning_node()
    result = function.add_graph_output_parameter("Actor", pin_type("object:Actor"))
    holder = child_actor(function, read(function, "Holder"), "the holder")
    there = branch(function, valid(function, holder, "the real doors"), [function.find_graph_entry_pin()],
                   "OpeningActor")
    found = tagged(function, holder, CHILD_ACTOR_COMPONENT, entry.find_output_pin("Name"), "the named door")
    link(there.find_then_pin(), result.find_execute_pin(), "OpeningActor found")
    link(child_actor(function, found, "the named door"), result.find_input_pin("Actor"), "OpeningActor value")
    empty = function.add_return_node()
    link(there.find_else_pin(), empty.find_execute_pin(), "OpeningActor none")


# Makes the near lights component every building whose lights fade out by a max draw distance holds. At the start of
# play it notes the building's Plynth lights (its light components tagged PlynthMade) and looks every Interval seconds,
# by its Check event, how far the camera is: the Watcher actor when set, else the first player's camera. Beyond
# FarDistance, or the far side of it the engine's max draw distance scale gives, it hides the lights in the game, which
# takes them out of the scene; within NearDistance it shows them again. With KeepNear on they always show. With no
# camera and no Watcher nothing changes. It only ever touches the hidden in game flag, so the light switch's on, off and
# dimming stay as they are. It also runs the room switch (room_graph): the windows of each room glow while a light of
# the room is on, and SetRoomLights and SetBuildingLights let a game switch rooms itself.
def build_near_lights(blueprint):
    from . import room_graph
    add_variables(blueprint, gc.NEAR_LIGHTS_VARIABLES)
    library().compile_blueprint(blueprint)
    room_graph.add_find_parts(blueprint)
    library().compile_blueprint(blueprint)
    room_graph.add_update_rooms(blueprint)
    library().compile_blueprint(blueprint)
    room_graph.add_set_room_lights(blueprint)
    room_graph.add_set_building_lights(blueprint)
    library().compile_blueprint(blueprint)
    events = editor_of(library().find_event_graph(blueprint))
    add_find_lights(blueprint, events, room_graph.add_room_start)
    near_pins, far_pins = add_light_check(events, lambda flow: room_graph.add_room_look(blueprint, events, flow))
    add_show_lights(events, near_pins, True)
    add_show_lights(events, far_pins, False)


# Adds the start of play: Lights holds the owner's light components tagged PlynthMade, Lit is on as they all show, and
# the Check event runs every Interval seconds from then on, the first time somewhere within half an Interval either side
# of it, so the buildings of a big level do not all look in the same frame.
def add_find_lights(blueprint, events, rooms_start=None):
    start = library().add_event_override(blueprint, "ReceiveBeginPlay", unreal.IntPoint(0, 0))
    if start is None:
        raise RuntimeError("the start of play event could not be added")
    found = call(events, COMPONENTS_BY_TAG)
    link(owner(events), found.find_self_pin(), "the lights' actor")
    literal(found, "ComponentClass", LIGHT_COMPONENT)
    literal(found, "Tag", bp.MADE_TAG)
    flow = then(events, start.find_then_pin(), found, "find the lights")
    keep = store(events, "Lights", found.find_output_pin("ReturnValue"), [flow], "the lights")
    lit = events.add_set_member_variable_node("Lit")
    literal(lit, "Lit", "true")
    link(keep.find_then_pin(), lit.find_execute_pin(), "the lights show")
    flow = lit.find_then_pin()
    if rooms_start is not None:
        flow = rooms_start(blueprint, events, flow)
    timer = call(events, SET_TIMER)
    link(flow, timer.find_execute_pin(), "the lights' timer")
    literal(timer, "FunctionName", "Check")
    link(read(events, "Interval"), timer.find_input_pin("Time"), "the lights' timer time")
    literal(timer, "bLooping", "true")
    spread = operator(events, MULTIPLY)
    link(read(events, "Interval"), spread.find_input_pin("A"), "the spread of the first look")
    literal(spread, "B", "0.5")
    link(spread.find_output_pin("ReturnValue"), timer.find_input_pin("InitialStartDelayVariance"),
         "the spread of the first look")


# Returns the output pin of an actor's location.
def location(graph, actor, what):
    node = call(graph, ACTOR_LOCATION)
    link(actor, node.find_self_pin(), what)
    return node.find_output_pin("ReturnValue")


# Returns the output pin of the distance between two location pins.
def distance_between(graph, one, other, what):
    node = call(graph, VECTOR_DISTANCE)
    link(one, node.find_input_pin("V1"), what + " from")
    link(other, node.find_input_pin("V2"), what + " to")
    return node.find_output_pin("ReturnValue")


# Adds the Check event of the near lights: Distance is how far the building's origin stands from the Watcher when set,
# else from the first player's camera; Limit is FarDistance while the lights show and NearDistance while they are
# hidden, times the engine's max draw distance scale when that is above 1. Returns the flow pins that go on when the
# lights should show (within the limit, or KeepNear on) and when they should hide; with no one to measure from, nothing
# changes.
def add_light_check(events, look=None):
    event = events.add_custom_event_node("Check")
    flows = look(event.find_then_pin()) if look is not None else [event.find_then_pin()]
    kept = branch(events, read(events, "KeepNear"), flows, "keep the lights")
    watched = branch(events, valid(events, read(events, "Watcher"), "the lights' watcher"), [kept.find_else_pin()],
                     "the lights' watcher")
    by_watcher = store(events, "Distance", distance_between(
        events, location(events, owner(events), "the building"),
        location(events, read(events, "Watcher"), "the watcher"), "the watcher's distance"),
        [watched.find_then_pin()], "the watcher's distance")
    camera = call(events, CAMERA_MANAGER).find_output_pin("ReturnValue")
    seen = branch(events, valid(events, camera, "the camera"), [watched.find_else_pin()], "the camera")
    eye = call(events, CAMERA_LOCATION)
    link(camera, eye.find_self_pin(), "the camera's place")
    by_camera = store(events, "Distance", distance_between(
        events, location(events, owner(events), "the building"), eye.find_output_pin("ReturnValue"),
        "the camera's distance"), [seen.find_then_pin()], "the camera's distance")
    lit = branch(events, read(events, "Lit"), [by_watcher.find_then_pin(), by_camera.find_then_pin()], "the lights show")
    far_limit = store(events, "Limit", read(events, "FarDistance"), [lit.find_then_pin()], "the lights' far limit")
    near_limit = store(events, "Limit", read(events, "NearDistance"), [lit.find_else_pin()], "the lights' near limit")
    scale = call(events, CONSOLE_FLOAT)
    literal(scale, "VariableName", lights_near.DRAW_SCALE)
    for source in (far_limit.find_then_pin(), near_limit.find_then_pin()):
        link(source, scale.find_execute_pin(), "the draw distance scale")
    above = operator(events, GREATER)
    link(scale.find_output_pin("ReturnValue"), above.find_input_pin("A"), "the draw distance scale above 1")
    literal(above, "B", "1.0")
    scaled = branch(events, above.find_output_pin("ReturnValue"), [scale.find_then_pin()], "a longer draw distance")
    times = operator(events, MULTIPLY)
    link(read(events, "Limit"), times.find_input_pin("A"), "the limit to scale")
    link(scale.find_output_pin("ReturnValue"), times.find_input_pin("B"), "the scale of the limit")
    longer = store(events, "Limit", times.find_output_pin("ReturnValue"), [scaled.find_then_pin()], "the longer limit")
    within = operator(events, GREATER)
    link(read(events, "Limit"), within.find_input_pin("A"), "the lights' limit")
    link(read(events, "Distance"), within.find_input_pin("B"), "the lights' distance")
    close = branch(events, within.find_output_pin("ReturnValue"), [scaled.find_else_pin(), longer.find_then_pin()],
                   "the lights within the limit")
    return [kept.find_then_pin(), close.find_then_pin()], [close.find_else_pin()]


# Adds what shows the lights (shown) or hides them after the flow pins given, when they are not that way already: each
# light's hidden in game flag is set, then Lit notes the change.
def add_show_lights(events, sources, shown):
    lit = branch(events, read(events, "Lit"), sources, "the lights shown or hidden")
    loop = events.add_macro_node(FOR_EACH)
    link(lit.find_else_pin() if shown else lit.find_then_pin(), loop.find_input_pin("Exec"), "the light loop")
    link(read(events, "Lights"), loop.find_input_pin("Array"), "the lights of the loop")
    hide = call(events, SET_HIDDEN)
    link(loop.find_output_pin("LoopBody"), hide.find_execute_pin(), "hide or show a light")
    link(loop.find_output_pin("Array Element"), hide.find_self_pin(), "the light to hide or show")
    literal(hide, "NewHidden", "false" if shown else "true")
    mark = events.add_set_member_variable_node("Lit")
    literal(mark, "Lit", "true" if shown else "false")
    link(loop.find_output_pin("Completed"), mark.find_execute_pin(), "the lights noted")


# Returns the problems the engine's compiler reports for the graphs of a Blueprint, empty when there are none.
def graph_problems(blueprint):
    problems = []
    for graph in library().list_graphs(blueprint) or []:
        for node in editor_of(graph).list_nodes_with_errors() or []:
            problems.append("%s in %s" % (node.get_node_title(), graph.get_name()))
    return problems
