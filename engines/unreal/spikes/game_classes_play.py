"""Checks Plynth's game classes in a real editor: makes the door, window and light switch classes, a small
building Blueprint that holds a door as a child actor and a light with the switch, places one copy, then plays the
level and calls Open, Lock, Close, Unlock, IsOpen, SetLevel, TurnOff and TurnOn on the copy, reading what changed.

Run it with -ExecutePythonScript in a throwaway project. Environment: PLAY_SCRIPTS (a folder holding a copy of
plynth_unreal) and PLAY_OUT (a JSON lines file the findings are appended to).
"""

import json
import os
import sys
import time
import traceback

import unreal

sys.dont_write_bytecode = True
sys.path.insert(0, os.environ["PLAY_SCRIPTS"])

from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import blueprint, classes  # noqa: E402

FOLDER = "/Game/Probe"
HOUSE = "BP_PlayHouse"
LEVEL = FOLDER + "/L_Play"
CUBE = "/Engine/BasicShapes/Cube"
FINDINGS = []
STATE = {"stage": "start", "at": 0.0, "handle": None, "deadline": time.monotonic() + 240.0}


# Records one finding and prints it.
def note(name, value):
    FINDINGS.append({"name": name, "value": value})
    unreal.log("PLAY %s: %s" % (name, json.dumps(value, default=str)))


# Writes the findings and closes the editor.
def finish():
    if STATE["handle"] is not None:
        unreal.unregister_slate_post_tick_callback(STATE["handle"])
        STATE["handle"] = None
    with open(os.environ["PLAY_OUT"], "a", encoding="utf-8") as handle:
        for row in FINDINGS:
            handle.write(json.dumps(row, default=str) + "\n")
    unreal.SystemLibrary.quit_editor()


# Returns a context good enough for the class and Blueprint steps.
def context():
    job = {"job_id": "play-1", "building": "PlayHouse", "content_path": FOLDER, "source_folder": ".",
           "project_folder": ".", "pack_materials": False, "level": {"tag": "Plynth:PlayHouse", "place_actors": False}}
    ctx = Context(job, Result("play-1"))
    door = bp.spec("Door_o1", "child", "openings", transform=bp.transform((0.0, 0.0, 0.0)),
                   tags=["Plynth.Door", "Room:k1", "Room.Kitchen"], actor_class=gc.class_path("door"),
                   data=gc.opening_data(CUBE, 90.0, "o1", ["Room:k1", "Room:h1"]))
    light = bp.spec("Light_l1", "light", "props", light="point", transform=bp.transform((0.0, 300.0, 250.0)),
                    tags=["Plynth.Light", "Room:k1", "Room.Kitchen"], lumens=800.0, color=[1.0, 0.9, 0.8],
                    radius=600.0, shadows=True)
    other = bp.spec("Light_l2", "light", "props", light="point", transform=bp.transform((0.0, -300.0, 250.0)),
                    tags=["Plynth.Light", "Room:h1", "Room.Hall"], lumens=400.0, color=[1.0, 1.0, 1.0],
                    radius=600.0, shadows=True)
    ctx.components = [door, light, other, gc.switch_spec()]
    ctx.groups = set(bp.GROUPS)
    return ctx


# Makes the classes and the building, places a copy in a new level and saves it.
def make():
    ctx = context()
    classes.make_classes(ctx)
    note("assets", ctx.result.assets)
    for kind in ("door", "window", "switch"):
        made = unreal.load_asset(gc.class_path(kind))
        note(kind + " problems", None if made is None else classes.class_graphs.graph_problems(made))
    house = unreal.load_asset(FOLDER + "/" + HOUSE)
    if house is None:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property("parent_class", unreal.Actor)
        house = unreal.AssetToolsHelpers.get_asset_tools().create_asset(HOUSE, FOLDER, unreal.Blueprint, factory)
    plan = blueprint.update(ctx, house)
    unreal.BlueprintEditorLibrary.compile_blueprint(house)
    note("house plan", {key: len(value) for key, value in plan.items()})
    unreal.EditorAssetLibrary.save_directory("/Game/Plynth/Classes", only_if_is_dirty=False)
    unreal.EditorAssetLibrary.save_loaded_asset(house, False)
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if unreal.EditorAssetLibrary.does_asset_exist(LEVEL):
        levels.load_level(LEVEL)
        for actor in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors():
            if actor.get_actor_label() == "PlayHouse":
                actor.destroy_actor()
    else:
        levels.new_level(LEVEL)
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(FOLDER + "/" + HOUSE)
    STATE["class"] = actor_class
    copy = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).spawn_actor_from_class(
        actor_class, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
    copy.set_actor_label("PlayHouse")
    door = child_door(copy)
    note("editor door", describe_door(door))
    note("level saved", bool(levels.save_current_level()))


# Returns the door actor a building copy's child actor component made.
def child_door(copy):
    for component in copy.get_components_by_class(unreal.ChildActorComponent):
        return component.get_editor_property("child_actor")
    return None


# Describes a door: its leaf mesh, angle, rooms, lock and how far the leaf is turned.
def describe_door(door):
    if door is None:
        return None
    leaf = door.get_editor_property(gc.LEAF)
    mesh = leaf.get_editor_property("static_mesh")
    return {"class": door.get_class().get_name(), "mesh": mesh.get_path_name() if mesh else None,
            "open_angle": door.get_editor_property("OpenAngle"), "rooms": [str(door.get_editor_property("RoomFront")),
            str(door.get_editor_property("RoomBack"))], "locked": door.get_editor_property("Locked"),
            "yaw": round(leaf.get_editor_property("relative_rotation").yaw, 2),
            "is_open": door.get_editor_property("IsOpenNow")}


# Describes the building's lights: brightness and whether each is shown.
def describe_lights(copy):
    return dict((str(light.get_name()), [round(light.get_editor_property("intensity"), 2), light.is_visible()])
                for light in copy.get_components_by_class(unreal.PointLightComponent))


# Returns the building copy in the playing world.
def playing_copy():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if world is None:
        worlds = list(unreal.EditorLevelLibrary.get_pie_worlds(False) or [])
        world = worlds[0] if worlds else None
    if world is None:
        return None
    # The editor's asset library refuses to work while the level plays, so the class is the one noted before play.
    found = unreal.GameplayStatics.get_all_actors_of_class(world, STATE["class"])
    return found[0] if found else None


# Returns the copy's light switch component.
def switch_of(copy):
    for component in copy.get_components_by_class(unreal.ActorComponent):
        if str(component.get_name()).startswith(gc.SWITCH_COMPONENT):
            return component
    return None


# Moves the play check on by one stage each time the wait of the stage before is over.
def tick(delta):
    try:
        now = time.monotonic()
        if now > STATE["deadline"]:
            note("timeout at stage", STATE["stage"])
            stop()
            return
        if now < STATE["at"]:
            return
        stage = STATE["stage"]
        if stage == "start":
            unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_request_begin_play()
            advance("wait_play", 2.0)
        elif stage == "wait_play":
            copy = playing_copy()
            if copy is None:
                note("waiting for the playing world", now)
                STATE["at"] = now + 5.0
                return
            door = child_door(copy)
            note("play door", describe_door(door))
            note("play lights", describe_lights(copy))
            door.call_method("Open")
            advance("opened", 1.5)
        elif stage == "opened":
            copy = playing_copy()
            door = child_door(copy)
            note("after Open", describe_door(door))
            note("IsOpen", door.call_method("IsOpen"))
            door.call_method("Lock")
            door.call_method("Close")
            advance("locked", 1.5)
        elif stage == "locked":
            door = child_door(playing_copy())
            note("after Lock then Close", describe_door(door))
            door.call_method("Unlock")
            door.call_method("Close")
            advance("closed", 1.5)
        elif stage == "closed":
            copy = playing_copy()
            note("after Unlock then Close", describe_door(child_door(copy)))
            switch = switch_of(copy)
            note("switch", None if switch is None else switch.get_class().get_name())
            switch.call_method("SetLevel", (unreal.Name("Room.Kitchen"), 0.5))
            note("after SetLevel Room.Kitchen 0.5", describe_lights(copy))
            switch.call_method("TurnOff", (unreal.Name("None"),))
            note("after TurnOff all", describe_lights(copy))
            switch.call_method("TurnOn", (unreal.Name("Room.Hall"),))
            note("after TurnOn Room.Hall", describe_lights(copy))
            stop()
    except Exception as error:
        note("error at stage %s" % STATE["stage"], "%s: %s" % (type(error).__name__, error))
        unreal.log_warning(traceback.format_exc())
        stop()


# Goes to the next stage after a wait in seconds.
def advance(stage, wait):
    STATE["stage"] = stage
    STATE["at"] = time.monotonic() + wait


# Ends play and closes the editor.
def stop():
    try:
        unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_request_end_play()
    except Exception:
        pass
    finish()


# Makes everything, then plays the level through the tick callback.
def main():
    try:
        unreal.AssetRegistryHelpers.get_asset_registry().wait_for_completion()
        make()
    except Exception as error:
        note("error in make", "%s: %s" % (type(error).__name__, error))
        unreal.log_warning(traceback.format_exc())
        finish()
        return
    STATE["handle"] = unreal.register_slate_post_tick_callback(tick)


main()
