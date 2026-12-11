"""Builds a test level of many building copies inside the Unreal Editor and measures it.

The buildings are Blueprints Plynth sent before. run() opens a new World Partition level from the open world
template, measures the empty level, places the copies on a grid with mixed buildings and random turns, waits for
shaders and textures, measures again and writes what it found to a JSON file. Each measure records the frame times
of a fixed camera and of a fly path over the grid, a CSV profile of each and one memory report.

The work runs from a tick callback, so the editor keeps drawing while it is measured. Progress goes to
progress.json and the end result to city.json in the output folder named in the settings file.
"""

import glob
import gzip
import json
import math
import os
import random
import time
import traceback

import unreal

FORMAT = "plynth-perf-city"
VERSION = 1
TEMPLATE = "/Engine/Maps/Templates/OpenWorld"
COPY_TAG = "PlynthPerf"
FOLDER = "PlynthPerf"
PLACE_PER_TICK = 25
FILE_WAIT_SECONDS = 60.0
STEADY_SECONDS = 2.0
FIXED_HEIGHT_CM = 6000.0
FLY_HEIGHT_CM = 3000.0
FLY_PITCH = -20.0
PICTURE_FIELD_OF_VIEW = 70.0
# The CSV columns written to the result, by the name used there and the column names the engine may give them.
CSV_COLUMNS = {
    "frame_ms": ("FrameTime",),
    "game_thread_ms": ("GameThreadTime", "GameThread"),
    "render_thread_ms": ("RenderThreadTime", "RenderThread"),
    "rhi_thread_ms": ("RHIThreadTime", "RHIThread"),
    "gpu_ms": ("GPUTime", "GPU/Total", "GPU/total"),
    "draw_calls": ("RHI/DrawCalls",),
    "primitives": ("RHI/PrimitivesDrawn",),
    "physical_used_mb": ("PhysicalUsedMB",),
    "virtual_used_mb": ("VirtualUsedMB",),
}
# Editor settings that stop drawing a window in the background or suggest lower quality when frames are slow;
# both would spoil the numbers of an editor without a window. The settings class is not in the Python module
# in 5.8, so its default object is found by its path, and its properties may only answer to their engine names.
# The runner also sets the first one on the command line.
EDITOR_SETTINGS = (("throttle_cpu_when_not_foreground", "bThrottleCPUWhenNotForeground", False),
                   ("monitor_editor_performance", "bMonitorEditorPerformance", False))
SETTINGS_CLASS = "/Script/UnrealEd.EditorPerformanceSettings"
SETTINGS_OBJECT = "/Script/UnrealEd.Default__EditorPerformanceSettings"
# Half size of a building, in centimetres, used when the engine cannot give its bounds.
FALLBACK_EXTENT_CM = 2000.0
CONSOLE_SETUP = ("csv.CompressionMode 0", "t.MaxFPS 0", "r.VSync 0")

clock = time.monotonic
STATE = {"handle": None}
NOTES = []


# Runs an engine call that the run can do without. Gives its answer, or the fallback when the call or a name it
# uses is missing in this engine, and notes that once in the result.
def optional(what, call, fallback=None):
    try:
        return call()
    except Exception as error:
        note = "%s: %s: %s" % (what, type(error).__name__, error)
        if note not in NOTES:
            NOTES.append(note)
            unreal.log_warning("Plynth perf: " + note)
        return fallback


# Reads the settings file and fills in the defaults.
def read_settings(path):
    with open(path, "r", encoding="utf-8") as handle:
        settings = json.load(handle)
    defaults = {"count": 500, "seed": 243, "street_m": 8.0, "warmup_seconds": 30.0, "measure_seconds": 10.0,
                "level": "/Game/PlynthPerf/L_City500", "sends_level": "/Game/PlynthPerf/L_Sends", "picture": True}
    for key, value in defaults.items():
        settings.setdefault(key, value)
    if not settings.get("blueprints"):
        raise ValueError("the settings name no building Blueprint")
    if not settings.get("out"):
        raise ValueError("the settings name no output folder")
    return settings


# Returns the space from one grid spot to the next, in centimetres: the widest building turned any way, plus
# the street between them. extents are half sizes in centimetres.
def spacing_for(extents, street_m):
    widest = max(2.0 * math.hypot(x, y) for x, y in extents) if extents else 0.0
    return widest + street_m * 100.0


# Returns the grid spots as a list of (blueprint index, x, y, yaw), centred on the origin. Every building gets
# an equal share of the spots, shuffled, and each spot a random turn; the same seed gives the same grid.
def grid_spots(count, kinds, spacing, seed):
    if count <= 0 or kinds <= 0:
        return []
    rng = random.Random(seed)
    columns = int(math.ceil(math.sqrt(count)))
    rows = int(math.ceil(count / float(columns)))
    order = [number % kinds for number in range(count)]
    rng.shuffle(order)
    spots = []
    for number in range(count):
        row, column = divmod(number, columns)
        x = (column - (columns - 1) / 2.0) * spacing
        y = (row - (rows - 1) / 2.0) * spacing
        spots.append((order[number], x, y, rng.uniform(0.0, 360.0)))
    return spots


# Returns the half size of the grid in centimetres for the spots, at least one spacing.
def grid_half_size(spots, spacing):
    if not spots:
        return spacing
    return max(max(abs(x), abs(y)) for _, x, y, _ in spots) + spacing / 2.0


# Returns the fixed camera: high over one corner of the grid, looking at its middle. Gives (location, rotation)
# as (x, y, z) and (pitch, yaw).
def fixed_camera(half):
    location = (-half, -half, FIXED_HEIGHT_CM)
    flat = math.hypot(half, half)
    pitch = -math.degrees(math.atan2(FIXED_HEIGHT_CM, flat))
    return location, (pitch, 45.0)


# Returns the camera on the fly path at a share of the way from 0 to 1: across the grid from one corner to the
# other over the roofs, looking ahead and a little down.
def fly_camera(half, share):
    share = min(1.0, max(0.0, share))
    position = -half + 2.0 * half * share
    return (position, position, FLY_HEIGHT_CM), (FLY_PITCH, 45.0)


# Returns the average, middle, 95th and 99th percentile and largest value of a list of numbers, or None.
def stats(values):
    values = sorted(float(value) for value in values)
    if not values:
        return None

    def percentile(share):
        return values[min(len(values) - 1, int(math.ceil(share * len(values))) - 1)]

    return {"avg": round(sum(values) / len(values), 3), "p50": round(percentile(0.5), 3),
            "p95": round(percentile(0.95), 3), "p99": round(percentile(0.99), 3), "max": round(values[-1], 3)}


# Returns what a list of frame times in seconds says: frame count, seconds, frame milliseconds and frames a second.
def frame_summary(deltas):
    milliseconds = [delta * 1000.0 for delta in deltas if delta > 0.0]
    total = sum(deltas)
    return {"frames": len(milliseconds), "seconds": round(total, 3), "frame_ms": stats(milliseconds),
            "fps": round(len(milliseconds) / total, 2) if total > 0.0 else None}


# Reads a CSV profile and returns the stats of the columns in CSV_COLUMNS that it has, with the frame count.
# The engine ends the file with a row of capture details and may repeat the header; both are left out.
def parse_csv(text):
    rows = [line.split(",") for line in text.splitlines() if line.strip()]
    if not rows:
        return {"frames": 0}
    header = [name.strip() for name in rows[0]]
    columns = dict((name, []) for name in header)
    frames = 0
    for row in rows[1:]:
        first = row[0].strip()
        if first.startswith("[") or [cell.strip() for cell in row] == header:
            break
        frames += 1
        for name, cell in zip(header, row):
            try:
                columns[name].append(float(cell))
            except ValueError:
                pass
    found = {"frames": frames}
    for key, names in CSV_COLUMNS.items():
        for name in names:
            if columns.get(name):
                found[key] = stats(columns[name])
                break
    return found


# Reads a memory report and returns the process memory and the texture memory in megabytes, where it has them.
def parse_memreport(text):
    found = {}
    for line in text.splitlines():
        line = line.strip()
        for prefix, key in (("Process Physical Memory:", "process_physical"), ("Process Virtual Memory:", "process_virtual")):
            if line.startswith(prefix) and key + "_mb" not in found:
                numbers = numbers_in(line[len(prefix):])
                if len(numbers) >= 2:
                    found[key + "_mb"] = numbers[0]
                    found[key + "_peak_mb"] = numbers[1]
        if line.startswith("Total size: InMem=") and "textures_mb" not in found:
            numbers = numbers_in(line[len("Total size: InMem="):])
            if numbers:
                found["textures_mb"] = numbers[0]
    return found


# Returns the numbers in a piece of text, in order.
def numbers_in(text):
    numbers = []
    for word in text.replace(",", " ").split():
        try:
            numbers.append(float(word))
        except ValueError:
            pass
    return numbers


# Returns the files below a folder that match one of the patterns.
def files_in(folder, patterns):
    found = set()
    for pattern in patterns:
        found.update(glob.glob(os.path.join(folder, "**", pattern), recursive=True))
    return found


class FileWait:
    # Waits for a new file below a folder that is no longer growing: the engine writes a profile while it runs
    # and finishes it a few frames after it is stopped.
    def __init__(self, folder, patterns, now):
        self.folder = folder
        self.patterns = patterns
        self.before = files_in(folder, patterns)
        self.started = now
        self.seen = None

    # Gives (done, path): done when a new file kept its size for STEADY_SECONDS or the wait timed out.
    def check(self, now):
        fresh = [path for path in files_in(self.folder, self.patterns) - self.before if os.path.getsize(path) > 0]
        if fresh:
            path = max(fresh, key=os.path.getmtime)
            size = os.path.getsize(path)
            if self.seen is None or self.seen[0] != path or self.seen[1] != size:
                self.seen = (path, size, now)
            elif now - self.seen[2] >= STEADY_SECONDS:
                return True, path
        if now - self.started >= FILE_WAIT_SECONDS:
            return True, self.seen[0] if self.seen else None
        return False, None


# Reads a text file, also when it is gzip packed.
def read_text(path):
    if path.endswith(".gz"):
        with gzip.open(path, "rt", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        return handle.read()


# Writes a JSON file through a temporary file, so a reader never sees half of it.
def write_json(path, value):
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(value, handle, indent=2)
        handle.write("\n")
    os.replace(temporary, path)


# Returns the profiling folder of the open project on disk.
def profiling_folder():
    found = optional("the profiling folder", lambda: unreal.Paths.convert_relative_path_to_full(unreal.Paths.profiling_dir()))
    if found:
        return found
    return os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()), "Profiling")


# Returns the world open in the level editor.
def editor_world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


# Runs one console command in the editor world.
def console(command):
    optional("console command %s" % command,
             lambda: unreal.SystemLibrary.execute_console_command(editor_world(), command))


# Moves the level editor's camera.
def set_camera(location, rotation):
    def move():
        editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
        key = editor.get_active_viewport_config_key()
        pitch, yaw = rotation
        editor.set_level_viewport_camera_info(unreal.Vector(*location), unreal.Rotator(roll=0.0, pitch=pitch, yaw=yaw), key)
    optional("moving the viewport camera", move)


# Returns the default object of the editor performance settings, found by its path, or None.
def performance_settings():
    found = optional("finding the editor performance settings", lambda: unreal.find_object(None, SETTINGS_OBJECT))
    if found is not None:
        return found
    loaded = optional("loading the editor performance settings class", lambda: unreal.load_class(None, SETTINGS_CLASS))
    return unreal.get_default_object(loaded) if loaded is not None else None


# Sets one setting by the first of its names the object answers to, and gives the value it then has, or a note.
def set_setting(settings, names, value):
    problems = []
    for name in names:
        try:
            settings.set_editor_property(name, value)
            return settings.get_editor_property(name)
        except Exception as error:
            problems.append("%s: %s" % (name, error))
    note = "setting %s: %s" % (names[0], "; ".join(problems))
    if note not in NOTES:
        NOTES.append(note)
        unreal.log_warning("Plynth perf: " + note)
    return "not set"


# Turns off what would slow or change the drawing of an editor without a window, and gives what it could set.
def prepare_editor():
    done = {}
    settings = optional("the editor performance settings", performance_settings)
    for name, engine_name, value in EDITOR_SETTINGS:
        if settings is None:
            done[name] = "not set: the settings were not found"
            continue
        done[name] = set_setting(settings, (name, engine_name), value)
    editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    for name, call in (("realtime", lambda: editor.editor_set_viewport_realtime(True)),
                       ("game_view", lambda: editor.editor_set_game_view(True))):
        try:
            call()
            done[name] = True
        except Exception as error:
            done[name] = "not set: %s" % error
    for command in CONSOLE_SETUP:
        console(command)
    done["notes"] = list(NOTES)
    done["console"] = list(CONSOLE_SETUP)
    return done


# Saves the level the sends placed their buildings in, then opens a new World Partition level from the open
# world template. Raises when the level cannot be made.
def open_level(settings):
    try:
        unreal.EditorLoadingAndSavingUtils.save_map(editor_world(), settings["sends_level"])
    except Exception as error:
        unreal.log_warning("Plynth perf: the sends level was not saved: %s" % error)
    editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not editor.new_level_from_template(settings["level"], TEMPLATE):
        raise RuntimeError("the level %s could not be made from the open world template" % settings["level"])
    return has_world_partition()


# Says whether the open level has World Partition, by its data layer manager, which only such a level has:
# True, False, or None when the engine does not tell.
def has_world_partition():
    library = getattr(unreal, "WorldPartitionBlueprintLibrary", None)
    if library is None:
        return None
    return optional("checking for World Partition", lambda: library.get_data_layer_manager(editor_world()) is not None)


# Returns the class of each building Blueprint and its half size in centimetres from one probe copy.
def blueprint_classes(paths):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    classes, extents = [], []
    for path in paths:
        cls = unreal.EditorAssetLibrary.load_blueprint_class(path)
        if cls is None:
            raise RuntimeError("the Blueprint %s was not found" % path)
        probe = tools.spawn_actor_from_class(cls, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
        if probe is None:
            raise RuntimeError("a copy of %s could not be placed" % path)
        extent = optional("the size of %s" % path, lambda: probe.get_actor_bounds(False)[1])
        optional("removing the probe copy of %s" % path, lambda: tools.destroy_actor(probe))
        classes.append(cls)
        if extent is None:
            extents.append((FALLBACK_EXTENT_CM, FALLBACK_EXTENT_CM))
        else:
            extents.append((float(extent.x), float(extent.y)))
    return classes, extents


# Places one copy of a building at a grid spot, labelled and tagged so the run can find it.
def place_copy(cls, number, spot):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    _, x, y, yaw = spot
    actor = tools.spawn_actor_from_class(cls, unreal.Vector(x, y, 0.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
    if actor is None:
        return False
    optional("labelling the copies", lambda: actor.set_actor_label("Perf_%03d" % number))
    optional("putting the copies in an outliner folder", lambda: actor.set_folder_path(FOLDER))

    def tag():
        tags = [str(tag) for tag in actor.get_editor_property("tags")]
        actor.set_editor_property("tags", [unreal.Name(tag) for tag in tags + [COPY_TAG]])
    optional("tagging the copies", tag)
    return True


# Waits until shaders, assets and textures are ready, and gives the seconds it took.
def wait_for_rendering():
    started = clock()
    optional("waiting for shaders and textures", lambda: unreal.AutomationLibrary.finish_loading_before_screenshot())
    return round(clock() - started, 1)


# Saves a picture of the city from a camera, using the link's own picture code, and gives its path or None.
def take_picture(path, location, target):
    def capture():
        from plynth_unreal import screenshot
        return screenshot.capture(path, location, target, PICTURE_FIELD_OF_VIEW)
    return optional("the picture of the city", capture)


class Run:
    # Holds the settings and what the run has found so far.
    def __init__(self, settings):
        self.settings = settings
        self.out = settings["out"]
        self.result = {"format": FORMAT, "version": VERSION, "ok": False, "error": None, "count": settings["count"],
                       "seed": settings["seed"], "blueprints": list(settings["blueprints"]),
                       "level": settings["level"], "measures": {}, "notes": []}
        self.stages = []
        self.stage = None
        self.until = 0.0
        self.measure = None

    # Writes the stage the run is in, so the runner outside can follow it.
    def progress(self, stage):
        self.stage = stage
        write_json(os.path.join(self.out, "progress.json"), {"stage": stage, "at": round(clock(), 3)})

    # Writes the result and ends the run.
    def finish(self, error=None):
        if error:
            self.result["error"] = error
        self.result["ok"] = error is None
        self.result["notes"] = list(NOTES)
        write_json(os.path.join(self.out, "city.json"), self.result)
        self.progress("done" if error is None else "failed")
        stop()

    # Does the work that runs before the first tick: the level, the editor settings and the grid.
    def start(self):
        self.result["world_partition"] = open_level(self.settings)
        self.result["editor_settings"] = prepare_editor()
        classes, extents = blueprint_classes(self.settings["blueprints"])
        self.classes = classes
        spacing = spacing_for(extents, self.settings["street_m"])
        self.spots = grid_spots(self.settings["count"], len(classes), spacing, self.settings["seed"])
        self.half = grid_half_size(self.spots, spacing)
        self.result["spacing_m"] = round(spacing / 100.0, 2)
        self.result["grid_m"] = round(2.0 * self.half / 100.0, 1)
        self.result["per_blueprint"] = [sum(1 for spot in self.spots if spot[0] == number) for number in range(len(classes))]
        self.stages = [("measure", "empty"), ("place", None), ("ready", None), ("warmup", None),
                       ("measure", "city"), ("picture", None)]
        self.placed = 0
        self.progress("started")

    # Moves the run on by one editor frame.
    def tick(self, now):
        if self.measure is not None:
            if self.measure.tick(now):
                self.result["measures"][self.measure.label] = self.measure.found
                self.measure = None
            return
        if self.stage == "place" and self.placed < len(self.spots):
            self.place_some()
            return
        if self.stage == "warmup" and now < self.until:
            return
        if not self.stages:
            self.finish()
            return
        kind, label = self.stages.pop(0)
        self.progress(kind if label is None else "%s-%s" % (kind, label))
        if kind == "measure":
            self.measure = Measure(label, self.half, self.settings["measure_seconds"])
        elif kind == "place":
            self.started_placing = now
            self.place_some()
        elif kind == "ready":
            self.result["place_seconds"] = round(now - self.started_placing, 1)
            self.result["placed"] = self.placed
            self.result["wait_for_rendering_seconds"] = wait_for_rendering()
        elif kind == "warmup":
            self.until = clock() + float(self.settings["warmup_seconds"])
        elif kind == "picture" and self.settings["picture"]:
            location, _ = fixed_camera(self.half)
            self.result["picture"] = take_picture(os.path.join(self.out, "city.png"), location, (0.0, 0.0, 0.0))

    # Places the next few copies.
    def place_some(self):
        for _ in range(PLACE_PER_TICK):
            if self.placed >= len(self.spots):
                break
            spot = self.spots[self.placed]
            if not place_copy(self.classes[spot[0]], self.placed, spot):
                raise RuntimeError("copy %d could not be placed" % self.placed)
            self.placed += 1


class Measure:
    # Measures one state of the level: the fixed camera, then the fly path, then one memory report.
    def __init__(self, label, half, seconds):
        self.label = label
        self.half = half
        self.seconds = float(seconds)
        self.found = {}
        self.phases = ["fixed", "fly"]
        self.phase = None
        self.deltas = []
        self.last = None
        self.waiting = None

    # Starts one camera phase with its CSV profile.
    def begin(self, phase, now):
        self.phase = phase
        self.deltas = []
        self.last = None
        self.phase_start = now
        self.camera(0.0)
        self.csv_wait = FileWait(os.path.join(profiling_folder(), "CSV"), ("*.csv", "*.csv.gz"), now)
        console("csvprofile start")

    # Puts the camera where the phase wants it at a share of its time.
    def camera(self, share):
        if self.phase == "fixed":
            set_camera(*fixed_camera(self.half))
        else:
            set_camera(*fly_camera(self.half, share))

    # Moves the measure on by one frame and gives True when it is done.
    def tick(self, now):
        if self.waiting is not None:
            return self.wait_for_file(now)
        if self.phase is None:
            if not self.phases:
                self.waiting = ("memreport", FileWait(os.path.join(profiling_folder(), "MemReports"),
                                                      ("*.memreport",), now))
                console("memreport -full")
                return self.wait_for_file(now)
            self.begin(self.phases.pop(0), now)
            return False
        if self.last is not None:
            self.deltas.append(now - self.last)
        self.last = now
        share = (now - self.phase_start) / self.seconds
        if share < 1.0:
            self.camera(share)
            return False
        console("csvprofile stop")
        self.found[self.phase] = frame_summary(self.deltas)
        self.waiting = ("csv", self.csv_wait)
        return False

    # Looks for the file the last profile or memory report writes, and reads it when it is done.
    def wait_for_file(self, now):
        kind, wait = self.waiting
        done, path = wait.check(now)
        if not done:
            return False
        self.waiting = None
        if kind == "csv":
            entry = self.found[self.phase]
            entry["csv_file"] = path
            entry["csv"] = parse_csv(read_text(path)) if path else None
            self.phase = None
            return False
        self.found["memory"] = dict(parse_memreport(read_text(path)), file=path) if path else None
        return True


# Called by the editor after every frame: moves the run on and ends it on any error.
def on_tick(delta):
    run = STATE.get("run")
    if run is None:
        return
    try:
        run.tick(clock())
    except Exception as error:
        unreal.log_warning(traceback.format_exc())
        run.finish("%s: %s" % (type(error).__name__, error))


# Removes the tick callback.
def stop():
    if STATE["handle"] is not None:
        unreal.unregister_slate_post_tick_callback(STATE["handle"])
        STATE["handle"] = None
    STATE["run"] = None


# Starts the whole run from a settings file. Returns at once; the run goes on in the tick callback and writes
# city.json when it ends. Errors before the first tick are written there too.
def run(settings_path):
    stop()
    del NOTES[:]
    settings = read_settings(settings_path)
    os.makedirs(settings["out"], exist_ok=True)
    current = Run(settings)
    try:
        current.start()
    except Exception as error:
        unreal.log_warning(traceback.format_exc())
        current.finish("%s: %s" % (type(error).__name__, error))
        return
    STATE["run"] = current
    STATE["handle"] = unreal.register_slate_post_tick_callback(on_tick)
