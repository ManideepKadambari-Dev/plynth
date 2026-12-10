"""Sends a real Plynth building to Unreal through the link in a fresh editor, for the Blueprint route check.

Run it with -ExecutePythonScript in a throwaway project. Environment:
    E2E_SCRIPTS  folder holding plynth_unreal (a copy, so no compiled files land in the source tree)
    E2E_PHASE    send (send the job, then save everything), resend (open the level, add a component of the
                 user's own to the Blueprint, send the job, save the assets but not the level) or verify (open the
                 level and report what the placed copy shows)
    E2E_JOB      the job file for send and resend
    E2E_LEVEL    the level to open for resend and verify
    E2E_OUT      a JSON lines file the phase appends its findings to
"""

import json
import os
import sys
import traceback

import unreal

sys.path.insert(0, os.environ["E2E_SCRIPTS"])

USERS = "UsersLamp"
FINDINGS = []


# Records one finding and prints it.
def note(name, value):
    FINDINGS.append({"phase": os.environ.get("E2E_PHASE", ""), "name": name, "value": value})
    unreal.log("E2E %s: %s" % (name, json.dumps(value)))


# Returns the placed copies of a Blueprint in the open level.
def copies(path):
    actor_class = unreal.EditorAssetLibrary.load_blueprint_class(path)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    return [actor for actor in actors if actor.get_class() == actor_class]


# Describes what a placed copy shows: its components by class, its instance and light counts and child actors.
def describe(actor):
    found = {}
    instances = 0
    children = 0
    child_classes = {}
    names = []
    for component in actor.get_components_by_class(unreal.ActorComponent):
        kind = type(component).__name__
        found[kind] = found.get(kind, 0) + 1
        names.append(str(component.get_name()))
        if isinstance(component, unreal.InstancedStaticMeshComponent):
            instances += component.get_instance_count()
        if isinstance(component, unreal.ChildActorComponent) and component.get_editor_property("child_actor"):
            children += 1
            kind = component.get_editor_property("child_actor").get_class().get_name()
            child_classes[kind] = child_classes.get(kind, 0) + 1
    return {"label": actor.get_actor_label(), "classes": found, "instances": instances, "child_actors": children,
            "has_users_lamp": USERS in names, "tags": [str(tag) for tag in actor.tags], "child_classes": child_classes,
            "spatially_loaded": actor.get_editor_property("is_spatially_loaded"),
            "hlod_layer": str(actor.get_editor_property("hlod_layer"))}


# Adds a point light of the user's own to the Blueprint, as a user would in the Blueprint editor.
def add_users_component(path):
    blueprint = unreal.load_asset(path)
    subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    root = subsystem.k2_gather_subobject_data_for_blueprint(blueprint)[0]
    params = unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.PointLightComponent,
                                          blueprint_context=blueprint)
    handle, _ = subsystem.add_new_subobject(params)
    subsystem.rename_subobject(handle, unreal.Text(USERS))
    unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
    unreal.EditorAssetLibrary.save_loaded_asset(blueprint, False)


# Runs the link on the job and records its answer.
def send(job_path):
    from plynth_unreal import link
    code = link.run(job_path)
    with open(json.load(open(job_path, encoding="utf-8"))["result_file"], encoding="utf-8") as handle:
        result = json.load(handle)
    note("exit", code)
    note("error", result.get("error"))
    note("notes", result.get("notes", []))
    note("checks", [(c["id"], c["status"], c["message"]) for c in result.get("checks", [])])
    note("actors", result.get("actors"))
    note("screenshot", result.get("screenshot"))
    note("ms", result.get("ms"))
    return json.load(open(job_path, encoding="utf-8"))


# Runs the phase named in E2E_PHASE, writes the findings and closes the editor.
def main():
    phase = os.environ.get("E2E_PHASE")
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    try:
        unreal.AssetRegistryHelpers.get_asset_registry().wait_for_completion()
        if phase in ("resend", "verify"):
            note("level loaded", bool(levels.load_level(os.environ["E2E_LEVEL"])))
        if phase in ("send", "resend"):
            job = json.load(open(os.environ["E2E_JOB"], encoding="utf-8"))
            path = job["content_path"] + "/BP_" + job["building"]
            if phase == "resend":
                add_users_component(path)
                note("before resend", [describe(actor) for actor in copies(path)])
            send(os.environ["E2E_JOB"])
            note("after send", [describe(actor) for actor in copies(path)])
            # As a user would: Save All after the first send, and only the assets after the second, so the level
            # file keeps the copy as the first send left it.
            unreal.EditorLoadingAndSavingUtils.save_dirty_packages(phase == "send", True)
            if phase == "send":
                note("level saved", bool(levels.save_current_level()))
                note("level", str(unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
                                  .get_path_name()))
        if phase == "verify":
            path = os.environ["E2E_BLUEPRINT"]
            note("after reload", [describe(actor) for actor in copies(path)])
            shot = os.environ.get("E2E_SHOT")
            if shot:
                from plynth_unreal import screenshot
                from plynth_unreal.context import Context
                from plynth_unreal.result import Result
                job = json.load(open(os.environ["E2E_JOB"], encoding="utf-8"))
                note("verify screenshot", screenshot.take(Context(job, Result(job["job_id"])), shot))
    except Exception as error:
        note("error in phase", "%s: %s" % (type(error).__name__, error))
        unreal.log_warning(traceback.format_exc())
    finally:
        with open(os.environ["E2E_OUT"], "a", encoding="utf-8") as handle:
            for row in FINDINGS:
                handle.write(json.dumps(row) + "\n")
        unreal.SystemLibrary.quit_editor()


main()
