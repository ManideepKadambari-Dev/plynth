"""Runs the 500 building perf level script against a stand-in editor, as a dry run of the real PC run.

Run it on its own with an output folder to get the city.json a real run would write:
    python -I fake_city_500.py <output folder>
The test file test_city_500.py uses the same stand-in.
"""
import contextlib
import json
import os
import sys
import tempfile
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal", "tests", "perf"))

import fake_engine  # noqa: E402,F401
import city_500  # noqa: E402

UNREAL = fake_engine.UNREAL
FRAME_SECONDS = 1.0 / 60.0
BLUEPRINTS = ["/Game/Plynth/House/BP_House", "/Game/Plynth/Apartment/BP_Apartment",
              "/Game/Plynth/Modern_Villa/BP_Modern_Villa"]
CSV_HEADER = "FrameTime,GameThreadTime,RenderThreadTime,RHIThreadTime,GPUTime,RHI/DrawCalls,RHI/PrimitivesDrawn,PhysicalUsedMB,VirtualUsedMB,EVENTS"
MEMREPORT = """MemReport: Begin command "memreport -full"
Platform Memory Stats for Windows
Process Physical Memory: %.2f MB used, %.2f MB peak
Process Virtual Memory: 9000.00 MB used, 9100.00 MB peak
Physical Memory: 20000.00 MB used,  12000.00 MB free, 32000.00 MB total
Listing all textures.
Total size: InMem= 812.50 MB  OnDisk= 1200.00 MB  Count=420, CountApplicableToMin=300
"""


class Vector:
    # Holds three numbers, as the engine's vector does.
    def __init__(self, x=0.0, y=0.0, z=0.0):
        self.x, self.y, self.z = x, y, z


class Actor:
    # A placed copy of a building with a label, a folder, tags and a size.
    def __init__(self, cls, location, rotation):
        self.cls = cls
        self.location = location
        self.rotation = rotation
        self.label = ""
        self.folder = ""
        self.props = {"tags": ["Plynth", "Plynth:" + cls.name]}

    def get_actor_bounds(self, only_colliding):
        return Vector(), Vector(*self.cls.extent)

    def set_actor_label(self, label):
        self.label = label

    def set_folder_path(self, path):
        self.folder = path

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value):
        self.props[name] = value


class BlueprintClass:
    # A building class with a half size in centimetres.
    def __init__(self, name, extent):
        self.name = name
        self.extent = extent


class Editor:
    # The stand-in editor: its level, its placed actors, its camera and the files its commands write.
    def __init__(self, folder):
        self.folder = folder
        self.actors = []
        self.destroyed = 0
        self.cameras = []
        self.commands = []
        self.levels = []
        self.saved = []
        self.properties = {}
        self.csv = None
        self.ticks = 0
        self.frame_seconds = FRAME_SECONDS
        self.classes = {path: BlueprintClass(path.rsplit("_", 1)[-1], (600.0 + 300.0 * number, 500.0, 400.0))
                        for number, path in enumerate(BLUEPRINTS)}

    # Places an actor.
    def spawn_actor_from_class(self, cls, location, rotation):
        actor = Actor(cls, location, rotation)
        self.actors.append(actor)
        return actor

    def destroy_actor(self, actor):
        self.actors.remove(actor)
        self.destroyed += 1

    def new_level_from_template(self, path, template):
        self.levels.append((path, template))
        return True

    def editor_set_viewport_realtime(self, on):
        self.properties["realtime"] = on

    def editor_set_game_view(self, on):
        self.properties["game_view"] = on

    def get_active_viewport_config_key(self):
        return "Viewport.1"

    def set_level_viewport_camera_info(self, location, rotation, key):
        self.cameras.append((location.x, location.y, location.z, rotation.pitch, rotation.yaw))

    def get_editor_world(self):
        return self

    def get_world_partition(self):
        return object()

    # Runs a console command, writing the files the engine writes for a profile and a memory report.
    def execute_console_command(self, world, command):
        self.commands.append(command)
        if command == "csvprofile start":
            folder = os.path.join(self.folder, "CSV")
            os.makedirs(folder, exist_ok=True)
            self.csv = os.path.join(folder, "Profile(%d).csv" % len(self.commands))
            with open(self.csv, "w", encoding="utf-8") as handle:
                handle.write(CSV_HEADER + "\n")
        elif command == "csvprofile stop":
            draws = 900 + 40 * len(self.actors)
            with open(self.csv, "a", encoding="utf-8") as handle:
                for number in range(600):
                    handle.write("%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d,%.1f,%.1f,\n" % (
                        16.0 + number % 5, 9.0, 8.0, 3.0, 12.0 + number % 3, draws, draws * 300, 6100.0, 9000.0))
                handle.write("[HasHeaderRowAtEnd],1,[platform],Windows\n" + CSV_HEADER + "\n")
        elif command == "memreport -full":
            folder = os.path.join(self.folder, "MemReports", "Run-%d" % len(self.commands))
            os.makedirs(folder, exist_ok=True)
            used = 5000.0 + 2.0 * len(self.actors)
            with open(os.path.join(folder, "report.memreport"), "w", encoding="utf-8") as handle:
                handle.write(MEMREPORT % (used, used + 300.0))


@contextlib.contextmanager
def stand_in(folder):
    """Puts the stand-in editor behind the engine calls the perf script makes, for the length of a with block."""
    editor = Editor(os.path.join(folder, "Saved", "Profiling"))
    clock = {"now": 1000.0}
    callbacks = {}
    subsystems = {}
    names = {}
    for name in ("LevelEditorSubsystem", "EditorActorSubsystem", "UnrealEditorSubsystem"):
        names[name] = type(name, (), {})
        subsystems[names[name]] = editor
    # As in 5.8, the editor performance settings are only found by their path, not by a class of the module.
    defaults = type("Defaults", (), {"set_editor_property": lambda self, name, value: editor.properties.__setitem__(name, value),
                                     "get_editor_property": lambda self, name: editor.properties[name]})()

    def register(callback):
        callbacks[1] = callback
        return 1

    def unregister(handle):
        callbacks.pop(handle, None)

    values = dict(names)
    values.update({
        "Vector": Vector,
        "get_editor_subsystem": lambda cls: subsystems[cls],
        "get_default_object": lambda cls: defaults,
        "find_object": lambda outer, path: defaults if path == city_500.SETTINGS_OBJECT else None,
        "WorldPartitionBlueprintLibrary": type("WorldPartition", (), {"get_data_layer_manager": staticmethod(lambda world: object())}),
        "register_slate_post_tick_callback": register,
        "unregister_slate_post_tick_callback": unregister,
        "log_warning": lambda message: None,
        "Paths": type("Paths", (), {"profiling_dir": staticmethod(lambda: editor.folder),
                                    "convert_relative_path_to_full": staticmethod(lambda path: path)}),
        "SystemLibrary": type("SystemLibrary", (), {"execute_console_command": staticmethod(editor.execute_console_command)}),
        "EditorAssetLibrary": type("EditorAssetLibrary", (), {"load_blueprint_class": staticmethod(editor.classes.get)}),
        "AutomationLibrary": type("AutomationLibrary", (), {"finish_loading_before_screenshot": staticmethod(lambda: None)}),
        "EditorLoadingAndSavingUtils": type("Saving", (), {"save_map": staticmethod(lambda world, path: editor.saved.append(path))}),
    })
    saved = dict((name, UNREAL.__dict__.get(name)) for name in values)
    for name, value in values.items():
        setattr(UNREAL, name, value)

    def picture(path, location, target, field_of_view):
        with open(path, "wb") as handle:
            handle.write(b"png")
        return path

    editor.callbacks = callbacks
    editor.clock = clock
    patches = [mock.patch.object(city_500, "clock", lambda: clock["now"])]
    from plynth_unreal import screenshot
    patches.append(mock.patch.object(screenshot, "capture", picture))
    for patch in patches:
        patch.start()
    try:
        yield editor
    finally:
        for patch in reversed(patches):
            patch.stop()
        city_500.stop()
        for name, value in saved.items():
            if value is None:
                UNREAL.__dict__.pop(name, None)
            else:
                setattr(UNREAL, name, value)


# Writes a settings file for a run into the output folder and gives its path.
def write_settings(out, **changes):
    settings = {"blueprints": BLUEPRINTS, "out": out, "count": 500, "seed": 243, "warmup_seconds": 30.0,
                "measure_seconds": 10.0}
    settings.update(changes)
    path = os.path.join(out, "settings.json")
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(settings, handle)
    return path


# Runs the script against the stand-in until it ends or a frame limit is reached, and gives the editor.
def drive(out, max_frames=200000, **changes):
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder, stand_in(folder) as editor:
        city_500.run(write_settings(out, **changes))
        while editor.callbacks and editor.ticks < max_frames:
            editor.clock["now"] += editor.frame_seconds
            editor.ticks += 1
            editor.callbacks[1](editor.frame_seconds)
        return editor


# Reads the result file of a run.
def read_result(out):
    with open(os.path.join(out, "city.json"), "r", encoding="utf-8") as handle:
        return json.load(handle)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("Usage: python -I fake_city_500.py <output folder>")
        sys.exit(2)
    target = os.path.abspath(sys.argv[1])
    ran = drive(target)
    result = read_result(target)
    print("%s after %d frames: %d copies placed" % ("ok" if result["ok"] else "failed: %s" % result["error"],
                                                    ran.ticks, result.get("placed", 0)))
    sys.exit(0 if result["ok"] else 1)
