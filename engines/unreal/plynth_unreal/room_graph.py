import unreal

from . import class_graphs as cg
from . import room_lights
from .parameters import ROOM_KNOWN_INDEX, ROOM_WORDS

# The calls and nodes of the room switch in the near lights component, checked against the Unreal 5.9 headers. A light
# is on when its own visibility flag is set and its brightness is above 0: the flag (bVisible, readable in Blueprints)
# is what SetVisibility and the light switch change, while the near lights component's own hiding sets Hidden in Game,
# so a light it hid far from the camera still counts as on.
SCENE_COMPONENT = "/Script/Engine.SceneComponent"
VISIBLE = "bVisible"
INTENSITY = "Intensity"
PRIMITIVE_COMPONENT = "/Script/Engine.PrimitiveComponent"
INSTANCED_COMPONENT = "/Script/Engine.InstancedStaticMeshComponent"
SET_INSTANCE_DATA = "/Script/Engine.InstancedStaticMeshComponent.SetCustomDataValue"
# Nodes made by their menu names, the first of each list the engine knows (the names differ a little between versions).
ARRAY_FIND = ("Utilities|Array|FindItem", "Utilities|Array|Find", "Utilities|Array|Find Item")
ARRAY_SET = ("Utilities|Array|SetArrayElem", "Utilities|Array|Set Array Elem", "Utilities|Array|Set")
ARRAY_LENGTH = ("Utilities|Array|Length",)
ADD = ("Utilities|Operators|Add", "Utilities|Operators|Add(+)")
NOT_EQUAL = ("Utilities|Operators|Not Equal(!=)", "Utilities|Operators|NotEqual(!=)")
BOOL_AND = ("Math|Boolean|ANDBoolean", "Math|Boolean|AND")
# Far from the camera the room switch looks every LOOK_EVERY looks of the near lights component (8 seconds at its half
# second), near it at every look, so a city of buildings far away costs next to nothing.
LOOK_EVERY = 16
FAR_TAG = "Plynth.Far"


# Returns a node made by the first menu name of a list the engine knows, or fails naming the menu names it has that
# end like the first, so a renamed node is easy to find.
def menu_node(graph, names):
    if isinstance(names, str):
        names = (names,)
    for name in names:
        node = graph.create_node_from_name(name, unreal.Vector2D(0.0, 0.0), [])
        if node is not None:
            return node
    try:
        found = graph.list_available_nodes([])
    except Exception:
        found = []
    word = names[0].rsplit("|", 1)[-1].split("(")[0].lower()
    near = [str(item) for item in found or [] if word in str(item).lower()][:12]
    raise RuntimeError("none of the nodes %s could be made; the engine has %s" % (", ".join(names), ", ".join(near)))


# Returns a node that calls one of the component's own functions.
def call_own(graph, blueprint, name):
    generated = library_class_path(blueprint)
    for path in (generated + ":" + name, name):
        try:
            node = graph.add_call_function_node(path)
        except Exception:
            node = None
        if node is not None:
            return node
    raise RuntimeError("the call of %s could not be added" % name)


# Returns the path of the class a Blueprint makes, such as /Game/Plynth/Classes/BPC_X.BPC_X_C.
def library_class_path(blueprint):
    path = blueprint.get_path_name()
    return path + "_C" if "." in path else path


# Returns the output pin of a property of a component, read from another class's variable.
def property_of(graph, component, name, owner_class, what):
    node = graph.add_get_member_variable_node(name, owner_class)
    if node is None:
        raise RuntimeError("the %s of a component could not be read" % name)
    cg.link(component, node.find_self_pin(), what)
    return node.find_output_pin(name)


# Returns the output pin of an operator of two pins or values.
def two(graph, menu, a, b, what):
    node = menu_node(graph, menu)
    for name, value in (("A", a), ("B", b)):
        if isinstance(value, str):
            cg.literal(node, name, value)
        else:
            cg.link(value, node.find_input_pin(name), what + " " + name)
    return node.find_output_pin("ReturnValue")


# Adds a node that sets an item of a list variable after a flow pin and returns the pin the flow goes on from.
def set_item(graph, flow, array, index, value, what):
    node = menu_node(graph, ARRAY_SET)
    cg.link(flow, node.find_execute_pin(), what)
    cg.link(array, cg.pin_of(node, ("TargetArray", "Array")), what + " list")
    cg.link(index, cg.pin_of(node, ("Index",)), what + " index")
    if isinstance(value, str):
        cg.literal(node, "Item", value)
    else:
        cg.link(value, cg.pin_of(node, ("Item",)), what + " value")
    return node.find_then_pin()


# Adds a loop over a list variable after the flow pins given. Returns the loop node.
def loop_over(graph, name, sources, what):
    loop = graph.add_macro_node(cg.FOR_EACH)
    for source in sources:
        cg.link(source, loop.find_input_pin("Exec"), what)
    cg.link(cg.read(graph, name), loop.find_input_pin("Array"), what + " list")
    return loop


# Makes FindParts: Lights, Glass and Far hold the building's Plynth lights, the components the room words go to and
# the far version, Shown0 to Shown3 are set to -1 so the next look writes the words, and Ready notes it. The room
# switch's calls run it first when Ready is off, so they work in the editor too, where the game has not started.
def add_find_parts(blueprint):
    graph = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, "FindParts")
    flow = graph.find_graph_entry_pin()
    for name, component_class, tag in (("Lights", cg.LIGHT_COMPONENT, cg.bp.MADE_TAG),
                                       ("Glass", PRIMITIVE_COMPONENT, room_lights.GLASS_TAG),
                                       ("Far", INSTANCED_COMPONENT, FAR_TAG)):
        found = cg.call(graph, cg.COMPONENTS_BY_TAG)
        cg.link(cg.owner(graph), found.find_self_pin(), "the %s actor" % name)
        cg.literal(found, "ComponentClass", component_class)
        cg.literal(found, "Tag", tag)
        flow = cg.then(graph, flow, found, "find the %s components" % name)
        flow = cg.store(graph, name, found.find_output_pin("ReturnValue"), [flow], "the %s components" % name) \
            .find_then_pin()
    for index in range(ROOM_WORDS):
        flow = cg.flag(graph, "Shown%d" % index, "-1.0", [flow], "the room word not yet written").find_then_pin()
    cg.flag(graph, "Ready", "true", [flow], "the room switch ready")


# Adds, after a flow pin, FindParts when Ready is off. Returns the flow pin that goes on either way.
def ready(graph, blueprint, flow):
    done = cg.branch(graph, cg.read(graph, "Ready"), [flow], "the room switch ready")
    find = call_own(graph, blueprint, "FindParts")
    cg.link(done.find_else_pin(), find.find_execute_pin(), "find the room switch's parts")
    return [done.find_then_pin(), find.find_then_pin()]


# Adds the start of the room switch to the start of play, after the flow pin: FindParts, then UpdateRooms once.
# Returns the pin the flow goes on from.
def add_room_start(blueprint, events, flow):
    find = call_own(events, blueprint, "FindParts")
    flow = cg.then(events, flow, find, "the room switch's parts")
    update = call_own(events, blueprint, "UpdateRooms")
    return cg.then(events, flow, update, "the first room look")


# Adds the room look to the Check event, before the flow pin it goes on to: while the lights show, every look runs
# UpdateRooms; while they are hidden, every LOOK_EVERY looks. Returns the flow pins the check goes on from.
def add_room_look(blueprint, events, flow):
    count = cg.store(events, "Look", two(events, ADD, cg.read(events, "Look"), "1", "the next look"), [flow],
                     "the look count")
    often = two(events, cg.GREATER, cg.read(events, "Look"), str(LOOK_EVERY - 1), "a far look")
    due = cg.branch(events, two(events, cg.BOOL_OR, cg.read(events, "Lit"), often, "a room look due"),
                    [count.find_then_pin()], "the room look")
    reset = cg.flag(events, "Look", "0", [due.find_then_pin()], "the look count again")
    update = call_own(events, blueprint, "UpdateRooms")
    done = cg.then(events, reset.find_then_pin(), update, "the room look")
    return [done, due.find_else_pin()]


# Makes UpdateRooms: for each room, whether it is held lit (RoomForced) or a light tagged with its Room: tag is on; the
# words of the lit rooms are summed into Word0 to Word3 and, when they differ from what was last written, set on the
# glass components (PlynthRoomKnown 1 and PlynthRoomBits) and on the far version's instance (its custom data: the four
# words, then 1). Nothing happens without rooms.
def add_update_rooms(blueprint):
    graph = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, "UpdateRooms")
    length = menu_node(graph, ARRAY_LENGTH)
    cg.link(cg.read(graph, "RoomTags"), cg.pin_of(length, ("TargetArray", "Array")), "the number of rooms")
    rooms = cg.branch(graph, two(graph, cg.GREATER, cg.pin_of(length, ("ReturnValue",), True), "0", "any room"),
                      ready(graph, blueprint, graph.find_graph_entry_pin()), "rooms to switch")
    flow = rooms.find_then_pin()
    for index in range(ROOM_WORDS):
        flow = cg.flag(graph, "Word%d" % index, "0.0", [flow], "a room word from nothing").find_then_pin()
    each_room = loop_over(graph, "RoomTags", [flow], "the rooms")
    room = each_room.find_output_pin("Array Index")
    tag = each_room.find_output_pin("Array Element")
    held = cg.store(graph, "Found", cg.item(graph, cg.read(graph, "RoomForced"), room, "the held room"),
                    [each_room.find_output_pin("LoopBody")], "the room held lit")
    each_light = loop_over(graph, "Lights", [held.find_then_pin()], "the room's lights")
    light = each_light.find_output_pin("Array Element")
    tagged = cg.call(graph, cg.HAS_TAG)
    cg.link(light, tagged.find_self_pin(), "a light of the room")
    cg.link(tag, tagged.find_input_pin("Tag"), "the room's tag")
    shown = property_of(graph, light, VISIBLE, SCENE_COMPONENT, "the light's visibility")
    bright = two(graph, cg.GREATER, property_of(graph, light, INTENSITY, cg.LIGHT_BASE, "the light's brightness"),
                 "0.0", "a bright light")
    on = two(graph, BOOL_AND, two(graph, BOOL_AND, tagged.find_output_pin("ReturnValue"), shown, "a shown light"),
             bright, "a light that is on")
    lit = cg.branch(graph, on, [each_light.find_output_pin("LoopBody")], "a light on in the room")
    cg.flag(graph, "Found", "true", [lit.find_then_pin()], "the room is lit")
    counted = cg.branch(graph, cg.read(graph, "Found"), [each_light.find_output_pin("Completed")], "a lit room")
    word = cg.item(graph, cg.read(graph, "RoomWords"), room, "the room's word")
    bit = cg.item(graph, cg.read(graph, "RoomBits"), room, "the room's bit")
    sources = [counted.find_then_pin()]
    for index in range(ROOM_WORDS):
        name = "Word%d" % index
        if index < ROOM_WORDS - 1:
            pick = cg.branch(graph, two(graph, cg.EQUAL, word, str(index), "the word %d" % index), sources,
                             "the room's word %d" % index)
            add_to = [pick.find_then_pin()]
            sources = [pick.find_else_pin()]
        else:
            add_to = sources
        cg.store(graph, name, two(graph, ADD, cg.read(graph, name), bit, "the room's bit"), add_to,
                 "the room counted in %s" % name)
    add_write(graph, each_room.find_output_pin("Completed"))


# Adds, after the flow pin, the writing of the room words when any differs from what was last written.
def add_write(graph, flow):
    changed = None
    for index in range(ROOM_WORDS):
        differs = two(graph, NOT_EQUAL, cg.read(graph, "Word%d" % index), cg.read(graph, "Shown%d" % index),
                      "a changed word %d" % index)
        changed = differs if changed is None else two(graph, cg.BOOL_OR, changed, differs, "a changed word")
    write = cg.branch(graph, changed, [flow], "the room words changed")
    each_glass = loop_over(graph, "Glass", [write.find_then_pin()], "the glass components")
    step = each_glass.find_output_pin("LoopBody")
    for offset, value in enumerate(["1.0"] + ["Word%d" % index for index in range(ROOM_WORDS)]):
        node = cg.call(graph, cg.SET_CUSTOM_DATA)
        cg.link(step, node.find_execute_pin(), "a room value of the glass")
        cg.link(each_glass.find_output_pin("Array Element"), node.find_self_pin(), "the glass component")
        cg.literal(node, "DataIndex", str(ROOM_KNOWN_INDEX + offset))
        if value.startswith("Word"):
            cg.link(cg.read(graph, value), node.find_input_pin("Value"), "the glass room word")
        else:
            cg.literal(node, "Value", value)
        step = node.find_then_pin()
    each_far = loop_over(graph, "Far", [each_glass.find_output_pin("Completed")], "the far version")
    step = each_far.find_output_pin("LoopBody")
    for offset, value in enumerate(["Word%d" % index for index in range(ROOM_WORDS)] + ["1.0"]):
        node = cg.call(graph, SET_INSTANCE_DATA)
        cg.link(step, node.find_execute_pin(), "a room value of the far version")
        cg.link(each_far.find_output_pin("Array Element"), node.find_self_pin(), "the far version")
        cg.literal(node, "InstanceIndex", "0")
        cg.literal(node, "CustomDataIndex", str(offset))
        cg.literal(node, "bMarkRenderStateDirty", "true")
        if value.startswith("Word"):
            cg.link(cg.read(graph, value), node.find_input_pin("CustomDataValue"), "the far room word")
        else:
            cg.literal(node, "CustomDataValue", value)
        step = node.find_then_pin()
    flow = each_far.find_output_pin("Completed")
    for index in range(ROOM_WORDS):
        flow = cg.store(graph, "Shown%d" % index, cg.read(graph, "Word%d" % index), [flow],
                        "the word written").find_then_pin()


# Makes SetRoomLights(Room, On): the lights of the room (tagged with its Room: tag) are shown or hidden with their
# visibility, the room is held lit or not (RoomForced, so a room without lights can glow too), then UpdateRooms. A
# room the building does not have changes nothing.
def add_set_room_lights(blueprint):
    graph = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, "SetRoomLights")
    graph.add_graph_input_parameter("Room", cg.pin_type("name"))
    graph.add_graph_input_parameter("On", cg.pin_type("bool"))
    entry = graph.find_graph_entry_pin().get_owning_node()
    find = menu_node(graph, ARRAY_FIND)
    cg.link(cg.read(graph, "RoomIds"), cg.pin_of(find, ("TargetArray", "Array")), "the room ids")
    cg.link(entry.find_output_pin("Room"), cg.pin_of(find, ("ItemToFind", "Item")), "the room to find")
    index = cg.pin_of(find, ("ReturnValue", "Index"), True)
    known = cg.branch(graph, two(graph, cg.GREATER, index, "-1", "a room of the building"),
                      ready(graph, blueprint, graph.find_graph_entry_pin()), "SetRoomLights")
    flow = set_item(graph, known.find_then_pin(), cg.read(graph, "RoomForced"), index, entry.find_output_pin("On"),
                    "the room held lit")
    each_light = loop_over(graph, "Lights", [flow], "the room's lights")
    tagged = cg.call(graph, cg.HAS_TAG)
    cg.link(each_light.find_output_pin("Array Element"), tagged.find_self_pin(), "a light of the room")
    cg.link(cg.item(graph, cg.read(graph, "RoomTags"), index, "the room's tag"), tagged.find_input_pin("Tag"),
            "the room's tag")
    mine = cg.branch(graph, tagged.find_output_pin("ReturnValue"), [each_light.find_output_pin("LoopBody")],
                     "a light of the room")
    shown = cg.call(graph, cg.SET_VISIBILITY)
    cg.link(mine.find_then_pin(), shown.find_execute_pin(), "the room's light on or off")
    cg.link(each_light.find_output_pin("Array Element"), shown.find_self_pin(), "the room's light")
    cg.link(entry.find_output_pin("On"), shown.find_input_pin("bNewVisibility"), "the room's light shown")
    cg.then(graph, each_light.find_output_pin("Completed"), call_own(graph, blueprint, "UpdateRooms"),
            "the room switch")


# Makes SetBuildingLights(On): every light of the building is shown or hidden with its visibility and every room held
# lit or not, then UpdateRooms.
def add_set_building_lights(blueprint):
    graph = unreal.BlueprintGraphEditor.create_and_edit_function_graph(blueprint, "SetBuildingLights")
    graph.add_graph_input_parameter("On", cg.pin_type("bool"))
    entry = graph.find_graph_entry_pin().get_owning_node()
    each_light = loop_over(graph, "Lights", ready(graph, blueprint, graph.find_graph_entry_pin()),
                           "the building's lights")
    shown = cg.call(graph, cg.SET_VISIBILITY)
    cg.link(each_light.find_output_pin("LoopBody"), shown.find_execute_pin(), "a light on or off")
    cg.link(each_light.find_output_pin("Array Element"), shown.find_self_pin(), "the light")
    cg.link(entry.find_output_pin("On"), shown.find_input_pin("bNewVisibility"), "the light shown")
    each_room = loop_over(graph, "RoomForced", [each_light.find_output_pin("Completed")], "the building's rooms")
    set_item(graph, each_room.find_output_pin("LoopBody"), cg.read(graph, "RoomForced"),
             each_room.find_output_pin("Array Index"), entry.find_output_pin("On"), "a room held lit")
    cg.then(graph, each_room.find_output_pin("Completed"), call_own(graph, blueprint, "UpdateRooms"),
            "the building switch")
