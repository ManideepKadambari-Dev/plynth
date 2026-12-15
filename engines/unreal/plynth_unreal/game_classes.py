from . import blueprint_plan as bp

# Where Plynth's own game classes live, shared by every building of the project.
CLASSES_PATH = "/Game/Plynth/Classes"
DOOR = "BP_PlynthDoor"
WINDOW = "BP_PlynthWindow"
SWITCH = "BPC_PlynthLightSwitch"
# 0.6.0: a new class, since a class that is there is never changed and the one before 0.6.0 (BPC_PlynthOpenings, left
# for the buildings sent with it) does not hide the still leaves' panes in the building's glass.
OPENINGS = "BPC_PlynthNearOpenings"
# 0.6.0: the component that hides a building's lights in the game while the camera is too far for them to show.
NEAR_LIGHTS = "BPC_PlynthNearLights"
LEAF = "Leaf"
# The tag of the component that is the leaf of a door or window class, Plynth's or the user's.
LEAF_TAG = "PlynthLeaf"
SWITCH_COMPONENT = "LightSwitch"

# The variables of the door and window classes: name, type and whether each placed copy can set it.
OPENABLE_VARIABLES = (("LeafMesh", "object:StaticMesh", True), ("OpenAngle", "real", True),
                      ("Opening", "name", True), ("RoomFront", "name", True), ("RoomBack", "name", True),
                      ("Locked", "bool", True), ("IsOpenNow", "bool", False))
# The variables of the light switch: the lights it found at the start of play and their own brightness.
SWITCH_VARIABLES = (("Lights", "object:LightComponent[]", False), ("Brightness", "real[]", False))
# The calls each class answers, checked after it is made.
OPENABLE_CALLS = ("Open", "Close", "Lock", "Unlock", "IsOpen")
SWITCH_CALLS = ("TurnOn", "TurnOff", "SetLevel")
# The variables of the near openings component: the distances in centimetres at which the building's doors and
# windows become real actors and go again, how often it looks, a switch and an actor game code may set, the holder
# class, and for each door or window its holder component, its still leaf and its opening.
# Holder is the building's child actor component that makes the holder; Seen, Limit, AnyOpen, Someone and Close are
# working values.
# LeafGlass holds the PlynthLeafGlass value last given to the building's glass, which game code and tests can read
# where the engine's Python cannot read custom primitive data (5.9).
NEAR_VARIABLES = (("NearDistance", "real", True), ("FarDistance", "real", True), ("Interval", "real", True),
                  ("KeepNear", "bool", True), ("Watcher", "object:Actor", True), ("HolderClass", "class:Actor", True),
                  ("Holders", "name[]", True), ("Leaves", "name[]", True), ("Openings", "name[]", True),
                  ("Holder", "object:ChildActorComponent", False),
                  ("Seen", "object:Actor", False), ("Limit", "real", False), ("AnyOpen", "bool", False),
                  ("Someone", "bool", False), ("Close", "bool", False),
                  ("LeafGlass", "real", False))
NEAR_CALLS = ("Check", "OpeningActor")
# The variables of the near lights component: the distances in centimetres from the camera (or the Watcher actor) within
# which the building's lights show and beyond which they hide, how often it looks, and a switch and an actor game code
# may set. Lights, Lit, Distance and Limit are working values: the building's Plynth lights, whether they show now, how
# far the camera was at the last look, and the distance it was held against.
# The room switch (0.6.0, room_lights): each room's id and Room: tag in the order of the room index the windows carry,
# its word and bit in the glass components' custom data, and whether SetRoomLights or SetBuildingLights holds it lit
# without lights of its own (RoomForced). Glass holds the components the room switch writes to; Word0 to Word3
# and Shown0 to Shown3 are the four room words worked out now and last written, Found, Look and Ready working values.
NEAR_LIGHTS_VARIABLES = (("NearDistance", "real", True), ("FarDistance", "real", True), ("Interval", "real", True),
                         ("KeepNear", "bool", True), ("Watcher", "object:Actor", True),
                         ("Lights", "object:LightComponent[]", False), ("Lit", "bool", False),
                         ("Distance", "real", False), ("Limit", "real", False),
                         ("RoomIds", "name[]", True), ("RoomTags", "name[]", True), ("RoomWords", "int[]", True),
                         ("RoomBits", "real[]", True), ("RoomForced", "bool[]", True),
                         ("Glass", "object:PrimitiveComponent[]", False),
                         ("Word0", "real", False), ("Word1", "real", False), ("Word2", "real", False),
                         ("Word3", "real", False), ("Shown0", "real", False), ("Shown1", "real", False),
                         ("Shown2", "real", False), ("Shown3", "real", False), ("Found", "bool", False),
                         ("Look", "int", False), ("Ready", "bool", False))
NEAR_LIGHTS_CALLS = ("Check", "FindParts", "UpdateRooms", "SetRoomLights", "SetBuildingLights")
# The variables a user's light class gets when it has them, with the light's values. CastShadows (issue 288) is the
# shadow choice of the light budget, so a user's light keeps the same shadow budget as Plynth's own.
LIGHT_DATA = ("Intensity", "LightColor", "AttenuationRadius", "CastShadows", "Room")


# Returns the asset name of Plynth's class for doors, windows, the light switch, the near openings or the near lights
# component.
def class_name(kind):
    return {"door": DOOR, "window": WINDOW, "switch": SWITCH, "openings": OPENINGS, "near_lights": NEAR_LIGHTS}[kind]


# Returns the package path of Plynth's class for doors, windows, the light switch, the near openings or the near lights
# component.
def class_path(kind):
    return CLASSES_PATH + "/" + class_name(kind)


# Returns the room names a door's tags give, for its RoomFront and RoomBack variables: the first two Room: tags in
# order, "Outside" for a side with no room.
def door_rooms(tags):
    rooms = [str(tag)[len("Room:"):] for tag in tags if str(tag).startswith("Room:")]
    rooms += ["Outside"] * (2 - len(rooms))
    return rooms[0], rooms[1]


# Returns what a door or window's child actor gets set on its copy: the leaf mesh, the open angle, the opening and
# the rooms on each side. Plynth's own class has all of these; a user's class gets the ones it has.
def opening_data(mesh_path, open_angle, opening, tags):
    front, back = door_rooms(tags)
    data = {"OpenAngle": round(-float(open_angle), 4) + 0.0, "Opening": str(opening or ""), "RoomFront": front,
            "RoomBack": back}
    if mesh_path:
        data["LeafMesh"] = mesh_path
    return data


# Returns what a user's light class gets set on its copy, from a light spec's values.
def light_data(values, tags):
    rooms = [str(tag)[len("Room:"):] for tag in tags if str(tag).startswith("Room:")]
    return {"Intensity": float(values["lumens"]), "LightColor": list(values["color"]) + [1.0],
            "AttenuationRadius": float(values["radius"]), "CastShadows": bool(values.get("shadows", True)),
            "Room": rooms[0] if rooms else ""}


# Returns the child component that places a user's light class instead of a Plynth light, with the same place,
# tags and values.
def user_light_spec(light_spec, class_path_of_user):
    values = light_spec["values"]
    return bp.spec(light_spec["name"], "child", light_spec["group"], transform=values["transform"],
                   tags=list(values.get("tags", [])), actor_class=class_path_of_user,
                   data=light_data(values, values.get("tags", [])))


# Returns the light switch component, the building's one place to turn its lights on, off and dim.
def switch_spec():
    return bp.spec(SWITCH_COMPONENT, "switch", "props", component_class=class_path("switch"))


# True when the planned components use one of Plynth's classes: a door or window child of Plynth's class, a light
# the switch drives, or the near openings or near lights component.
def uses_classes(specs):
    plynth = (class_path("door"), class_path("window"))
    for item in specs:
        if item["kind"] == "child" and item["values"].get("actor_class") in plynth:
            return True
        if item["kind"] in ("switch", "openings", "near_lights"):
            return True
    return False
