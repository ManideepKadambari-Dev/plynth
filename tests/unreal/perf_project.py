"""Keeps one Unreal project for the 500 building perf runs, so its derived data and compiled shaders stay between runs.

run-perf.ps1 makes the project once in the folder given by -PerfProject and calls this script to decide whether the
buildings sent in an earlier run can be used again. They can when plynth.com, the samples, the Unreal scripts and the
send switches are all the same as when they were sent, and every Blueprint is still in the project. The answer of
each command is one JSON line on standard output.

    python -I perf_project.py init <project> <project settings>
    python -I perf_project.py key <inputs file>
    python -I perf_project.py check <project> <key> [--resend]
    python -I perf_project.py record <project> <key> <blueprint>...
    python -I perf_project.py clear-level <project>
    python -I perf_project.py uncap <project>
"""

import hashlib
import json
import os
import shutil
import sys

STAMP = "plynth-perf-project.json"
FORMAT = "plynth-perf-project"
VERSION = 1
# The folders the level script writes its level, its copies and its PCG graph to. Each run starts without them.
LEVEL_FOLDERS = ("Content/PlynthPerf", "Content/__ExternalActors__/PlynthPerf", "Content/__ExternalObjects__/PlynthPerf")
SKIPPED_FOLDERS = ("__pycache__",)
# The settings that lift every limit on the editor's frame rate, written into the project's ini files between two
# marker lines, so a run measures the frames the work takes. A t.MaxFPS above 0 keeps the editor from capping itself at
# the top of SmoothedFrameRateRange, which the open top bound lifts too.
UNCAP_START = "; Plynth perf: no frame rate limit"
UNCAP_END = "; Plynth perf: end of no frame rate limit"
UNCAP_RANGE = ('SmoothedFrameRateRange=(LowerBound=(Type="ERangeBoundTypes::Inclusive",Value=22),'
               'UpperBound=(Type="ERangeBoundTypes::Open"))')
UNCAP_SETTINGS = {
    "Config/DefaultEngine.ini": (
        "[/Script/Engine.Engine]", "bSmoothFrameRate=False", "bUseFixedFrameRate=False", UNCAP_RANGE, "",
        "[/Script/UnrealEd.EditorEngine]", "bSmoothFrameRate=False", "bUseFixedFrameRate=False", UNCAP_RANGE, "",
        "[ConsoleVariables]", "t.MaxFPS=1000", "r.VSync=0", "r.VSyncEditor=0", "r.DontLimitOnBattery=1"),
    "Config/DefaultEditorSettings.ini": (
        "[/Script/UnrealEd.EditorPerformanceSettings]", "bThrottleCPUWhenNotForeground=False",
        "bMonitorEditorPerformance=False", "bEnableVSync=False"),
}
SKIPPED_ENDINGS = (".pyc",)


# Returns the SHA-256 of a file's bytes as hex text.
def file_hash(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


# Returns one hash of every file below a folder, by their paths inside it and their bytes. Compiled Python is left out.
def folder_hash(folder):
    digest = hashlib.sha256()
    for root, folders, files in os.walk(folder):
        folders[:] = sorted(name for name in folders if name not in SKIPPED_FOLDERS)
        for name in sorted(files):
            if name.endswith(SKIPPED_ENDINGS):
                continue
            path = os.path.join(root, name)
            inside = os.path.relpath(path, folder).replace(os.sep, "/")
            digest.update(("%s %s\n" % (inside, file_hash(path))).encode("utf-8"))
    return digest.hexdigest()


# Returns the hash of a file or a folder.
def path_hash(path):
    return folder_hash(path) if os.path.isdir(path) else file_hash(path)


# Returns the key of a send: one hash of plynth.com, each sample project in order, the Unreal scripts and the send
# switches. inputs holds "plynth" (a path), "samples" (a list of [name, folder]), "scripts" (paths) and "switches".
def send_key(inputs):
    parts = {"plynth": file_hash(inputs["plynth"]),
             "samples": [[name, folder_hash(folder)] for name, folder in inputs["samples"]],
             "scripts": [path_hash(path) for path in inputs["scripts"]],
             "switches": inputs.get("switches") or {}}
    return hashlib.sha256(json.dumps(parts, sort_keys=True).encode("utf-8")).hexdigest()


# Reads the project's stamp, or None when it has none or it cannot be read.
def read_stamp(project):
    path = os.path.join(project, STAMP)
    try:
        with open(path, "r", encoding="utf-8") as handle:
            stamp = json.load(handle)
    except (OSError, ValueError):
        return None
    return stamp if isinstance(stamp, dict) and stamp.get("format") == FORMAT else None


# Writes the project's stamp through a temporary file.
def write_stamp(project, stamp):
    path = os.path.join(project, STAMP)
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as handle:
        json.dump(stamp, handle, indent=2)
        handle.write("\n")
    os.replace(path + ".tmp", path)


# Gives the stamp of a project made for these renderer settings, writing a new one when it has none. Raises when the
# project was made for other settings, which only a new project can change.
def init(project, project_settings):
    stamp = read_stamp(project)
    if stamp is None:
        stamp = {"format": FORMAT, "version": VERSION, "project_settings": project_settings, "sends": None}
        write_stamp(project, stamp)
    elif stamp.get("project_settings") != project_settings:
        raise ValueError("The perf project %s was made with -ProjectSettings %s, not %s. Give another -PerfProject "
                         "folder." % (project, stamp.get("project_settings"), project_settings))
    return stamp


# Returns the file of a Blueprint in the project, from its /Game path.
def blueprint_file(project, path):
    if not path.startswith("/Game/"):
        return None
    return os.path.join(project, "Content", *path[len("/Game/"):].split("/")) + ".uasset"


# Says whether the buildings of the last send can be used again: {"reuse", "why", "blueprints"}.
def check(project, key, resend=False):
    stamp = read_stamp(project)
    sends = (stamp or {}).get("sends")
    if resend:
        return {"reuse": False, "why": "-Resend asks for new sends", "blueprints": []}
    if not sends:
        return {"reuse": False, "why": "the project has no recorded sends", "blueprints": []}
    if sends.get("key") != key:
        return {"reuse": False, "why": "plynth.com, the samples, the Unreal scripts or the send switches changed",
                "blueprints": []}
    blueprints = list(sends.get("blueprints") or [])
    missing = [path for path in blueprints if not os.path.isfile(blueprint_file(project, path) or "")]
    if not blueprints or missing:
        return {"reuse": False, "why": "the Blueprints %s are missing" % ", ".join(missing), "blueprints": []}
    return {"reuse": True, "why": "nothing changed since the sends", "blueprints": blueprints}


# Records the sends of this run in the stamp, so a later run can use them again.
def record(project, key, blueprints):
    stamp = read_stamp(project)
    if stamp is None:
        raise ValueError("The perf project %s has no stamp; run init first." % project)
    stamp["sends"] = {"key": key, "blueprints": list(blueprints)}
    write_stamp(project, stamp)
    return stamp


# Removes the level, copies and PCG graph an earlier run left in the project. Gives the folders it removed.
def clear_level(project):
    removed = []
    for folder in LEVEL_FOLDERS:
        path = os.path.join(project, *folder.split("/"))
        if os.path.isdir(path):
            shutil.rmtree(path)
            removed.append(folder)
    return removed


# Writes the settings without a frame rate limit into the project's ini files, in place of the ones an earlier run
# wrote. Gives the files it wrote.
def uncap(project):
    written = []
    for name, lines in UNCAP_SETTINGS.items():
        path = os.path.join(project, *name.split("/"))
        text = ""
        if os.path.isfile(path):
            with open(path, "r", encoding="utf-8-sig") as handle:
                text = handle.read()
        kept = []
        inside = False
        for line in text.splitlines():
            if line.strip() == UNCAP_START:
                inside = True
            elif line.strip() == UNCAP_END:
                inside = False
            elif not inside:
                kept.append(line)
        while kept and not kept[-1].strip():
            kept.pop()
        block = [UNCAP_START] + list(lines) + [UNCAP_END]
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\r\n") as handle:
            handle.write("\n".join(kept + ([""] if kept else []) + block) + "\n")
        written.append(name)
    return written


# Runs one command from the command line and prints its answer as one JSON line. Gives the exit code.
def main(argv):
    try:
        command, rest = argv[0], argv[1:]
        if command == "init":
            answer = {"stamp": init(rest[0], rest[1])}
        elif command == "key":
            with open(rest[0], "r", encoding="utf-8") as handle:
                answer = {"key": send_key(json.load(handle))}
        elif command == "check":
            answer = check(rest[0], rest[1], "--resend" in rest[2:])
        elif command == "record":
            answer = {"stamp": record(rest[0], rest[1], rest[2:])}
        elif command == "clear-level":
            answer = {"removed": clear_level(rest[0])}
        elif command == "uncap":
            answer = {"written": uncap(rest[0])}
        else:
            raise ValueError("unknown command %s" % command)
    except (IndexError, OSError, ValueError, KeyError) as error:
        print(json.dumps({"ok": False, "error": str(error) or type(error).__name__}))
        return 1
    answer["ok"] = True
    print(json.dumps(answer))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
