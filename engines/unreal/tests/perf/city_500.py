"""Builds a test level of many building copies inside the Unreal Editor and measures it.

The buildings are Blueprints Plynth sent before. run() opens a new World Partition level from the open world
template, takes out its landscape and lays a flat ground under the grid, counts what one copy of each building
draws, measures the empty level, places the copies on a grid with
mixed buildings and random turns, waits for shaders and textures, measures again with every copy loaded, saves the
level and writes what it found to city.json. Each measure records the frame times of a fixed camera and of a fly path
over the grid, a CSV profile of each with the GPU time of every render pass, and one memory report. With every copy
loaded it also writes one ProfileGPU tree of the fixed camera to the editor log, and measures the city once more with
the copies' own lights hidden, so the cost of Plynth's lights shows on its own, once more with the lights each copy's
near lights component would keep in the scene (an editor world does not run it, so the run stands in for it with the
same rule and counts the lights in the scene at the fixed camera and along the fly path), and once more with the template's
volumetric cloud hidden, so the buildings' own cost reads apart from the sky, and once more with r.HZBOcclusion 1, so
the pieces without Nanite are tested in one pass instead of one hardware occlusion query each (issue 278). Once the
copies are placed it counts their mesh components (hidden for good, drawn without Nanite and why, without distance
field lighting, without collision) and the unique materials they draw with.

package() runs in the editor session of the packaged game run (tests/unreal/run-packaged-perf.ps1): it builds the same
level with the same copies, keeps every copy loaded, adds a level sequence that flies the cameras of run() once to warm
up and once to measure, and saves it for the cook. Its result goes to package.json.

stream() runs in a second editor session, after the runner built the level's HLODs: it opens the saved level,
simulates it so World Partition streams the copies around the camera with its normal loading range and shows the
HLODs beyond it, and measures a camera at street level and the same cameras above the roofs as run(). Before each
measure it makes the copy nearest the camera the one every building's doors and windows watch, as a player standing
there would be, and counts the actors, the real doors and windows and the lights in the scene, which the near lights
components decide there. Its result goes to stream.json.

The copies are scattered by a PCG graph the run makes (one Create Points and one Spawn Actor node for each building,
on the same grid spots and turns), then labelled and tagged like before. When PCG is missing, fails or does not spawn
every copy in time, the run takes away what PCG made and places the copies from Python, PLACE_PER_TICK a frame.

The work runs from a tick callback, so the editor keeps drawing while it is measured. Progress goes to
progress.json in the output folder named in the settings file.
"""

import glob
import gzip
import json
import math
import os
import random
import re
import time
import traceback

import unreal

from perf_numbers import (CSV_COLUMNS, FRAME_CAPS_MS, GPU_PREFIX, csv_segments, frame_cap,  # noqa: F401
                          frame_summary, numbers_in, parse_csv, parse_memreport, phase_cap, stats)

FORMAT = "plynth-perf-city"
VERSION = 1
TEMPLATE = "/Engine/Maps/Templates/OpenWorld"
# The template's landscape has a flat middle about 650 m across in hills up to about 110 m high, so most copies placed
# at height 0 stood inside the hills, which shadowed them black once virtual shadow maps reached them. The run takes the
# landscape out and lays the engine's plane under the grid instead, a little wider than the grid and just below it.
LANDSCAPE_CLASSES = ("Landscape", "LandscapeProxy", "LandscapeStreamingProxy")
GROUND_MESH = "/Engine/BasicShapes/Plane"
GROUND_LABEL = "PlynthPerf_Ground"
GROUND_MARGIN = 1.25
GROUND_Z_CM = -2.0
COPY_TAG = "PlynthPerf"
FOLDER = "PlynthPerf"
PLACE_PER_TICK = 25
# The PCG graph the run makes and how long its generation may take before the run places the copies from Python.
PCG_GRAPH = "/Game/PlynthPerf/PCG_PlynthPerf_City"
PCG_LABEL = "PlynthPerf_Scatter"
PCG_WAIT_SECONDS = 180.0
PLACEMENTS = ("pcg", "python")
FILE_WAIT_SECONDS = 60.0
STEADY_SECONDS = 2.0
FIXED_HEIGHT_CM = 6000.0
FLY_HEIGHT_CM = 3000.0
FLY_PITCH = -20.0
PICTURE_FIELD_OF_VIEW = 70.0
# The street camera of the streaming measure: eye height, and how far it travels along the street in one measure.
STREET_HEIGHT_CM = 170.0
STREET_PATH_CM = 20000.0
# How long the simulation may take to start before the streaming measure gives up.
SIMULATE_WAIT_SECONDS = 120.0
STREAM_FORMAT = "plynth-perf-stream"
# The near openings of Plynth's buildings: the component class, the tag of the child actor component that makes the real
# doors and windows, and the tag of the mesh components that show them still.
OPENINGS_CLASS = "/Game/Plynth/Classes/BPC_PlynthNearOpenings"
HOLDER_TAG = "Plynth.OpeningsHolder"
STATIC_LEAF_TAG = "Plynth.StaticLeaf"
# The near lights of Plynth's buildings (0.6.0): the component class that hides a copy's lights in the game while the
# camera is too far for them to show, the measure that stands in for it in the editor and the engine setting that
# scales every light's max draw distance.
NEAR_LIGHTS_CLASS = "/Game/Plynth/Classes/BPC_PlynthNearLights"
NEAR_LIGHTS_LABEL = "city_near_lights"
DRAW_SCALE = "r.LightMaxDrawDistanceScale"
# How many places along the fly path the count of the lights that would be in the scene is taken at.
FLY_SAMPLES = 21
# What tells why a mesh component draws without Nanite: the tags of a far glass twin and of the far version, the shared
# kit and library folders, and the name of the building's glass mesh (SM_<Building>_Glass, with _Inside for the rooms'
# side of a split building).
FAR_GLASS_TAG = "Plynth.FarGlass"
FAR_TAG = "Plynth.Far"
KIT_FOLDER = "/Game/Plynth/Kit/"
LIBRARY_FOLDER = "/Game/Plynth/Library/"
GLASS_NAME = re.compile(r"_Glass(_Inside)?(_[0-9]+)?$")
# What tells the kinds of mesh component of a copy apart in the count of what it draws (0.6.0): the tag of a Plynth-made
# part, the tag of one that joins the small parts of a floor, and the name start of a shared kit piece's mesh.
PART_TAG = "Plynth.Part"
MERGED_TAG = "Part.Kind:merged"
KIT_MESH = "/SM_Kit_"
# Editor settings that stop drawing a window in the background or suggest lower quality when frames are slow;
# both would spoil the numbers of an editor without a window. The settings class is not in the Python module
# in 5.8 (its header is unchanged in 5.9), so its default object is found by its path, and its properties may only answer to
# their engine names.
# The runner also sets the first one on the command line.
EDITOR_SETTINGS = (("throttle_cpu_when_not_foreground", "bThrottleCPUWhenNotForeground", False),
                   ("monitor_editor_performance", "bMonitorEditorPerformance", False),
                   ("enable_v_sync", "bEnableVSync", False))
SETTINGS_CLASS = "/Script/UnrealEd.EditorPerformanceSettings"
SETTINGS_OBJECT = "/Script/UnrealEd.Default__EditorPerformanceSettings"
# Frame rate smoothing and a fixed frame rate both hold the editor at a set rate. Even with smoothing off the editor
# caps itself at the top of SmoothedFrameRateRange (120 frames a second in 5.9) unless t.MaxFPS is above 0
# (UEditorEngine::GetMaxTickRate). Both are turned off on the running editor, found by its path or by its default
# object, in the project ini (perf_project.py uncap) and on the command line of the runner (Start-Editor in
# tests/unreal/perf-editor.ps1, the Engine ini entry [/Script/Engine.Engine]:bSmoothFrameRate=False), which hold from
# the first frame.
ENGINE_SETTINGS = (("smooth_frame_rate", "bSmoothFrameRate", False), ("use_fixed_frame_rate", "bUseFixedFrameRate", False))
ENGINE_OBJECTS = ("/Engine/Transient.UnrealEdEngine_0", "/Script/Engine.Default__Engine")
# Half size of a building, in centimetres, used when the engine cannot give its bounds.
FALLBACK_EXTENT_CM = 2000.0
# The GPU stats go into the CSV profile as one GPU/<pass> column for each render pass, and ProfileGPU writes its tree to
# the log only, without opening a window.
# t.MaxFPS stays above 0 and far above any frame rate the run reaches, see ENGINE_SETTINGS.
MAX_FPS = 1000
CONSOLE_SETUP = ("csv.CompressionMode 0", "t.MaxFPS %d" % MAX_FPS, "r.VSync 0", "r.VSyncEditor 0", "r.GPUCsvStatsEnabled 1",
                 "r.ProfileGPU.ShowUI 0")
# The frame times that mean a limit held the frame: the usual caps and the one t.MaxFPS sets.
CAPS_MS = FRAME_CAPS_MS + (1000.0 / MAX_FPS,)
PROFILE_GPU = "ProfileGPU"
LIGHTS_OFF_LABEL = "city_lights_off"
# The measure with the open world template's volumetric cloud hidden, so the cost of the buildings reads apart from the
# template's sky.
CLOUDS_OFF_LABEL = "city_no_clouds"
CLOUD_CLASSES = ("VolumetricCloud",)
# The measure with every piece without Nanite tested in one pass against the depth of the last frame (r.HZBOcclusion 1)
# instead of one hardware occlusion query each, which draws the same picture. The setting goes back after it.
HZB_LABEL = "city_hzb"
HZB_VARIABLE = "r.HZBOcclusion"
# Where the material instances that several buildings share are kept, and the mesh component setting that keeps a
# piece out of distance field lighting, by the names the engine may give it.
SHARED_PREFIX = "/Game/Plynth/Shared/"
DISTANCE_FIELD_SETTINGS = ("affect_distance_field_lighting", "bAffectDistanceFieldLighting")
# The packaged game run: the level sequence that flies the camera, its shots (each shot's name is written to the CSV
# profile as an event when the shot starts), the camera it moves and the actor that plays it when the game starts.
PACKAGE_FORMAT = "plynth-perf-package"
SHOT_FOLDER = "/Game/PlynthPerf/Shots"
CAMERA_LABEL = "PlynthPerf_Camera"
SEQUENCE_ACTOR_LABEL = "PlynthPerf_Sequence"
SEQUENCE_RATE = 30
# The level editor's camera sees 90 degrees across, so the game camera does too.
CAMERA_FIELD_OF_VIEW = 90.0
# Each shot: its name, its camera and how long it lasts ("hold" the warm up hold, "measure" one measure, "end" a short
# shot whose start stops the profile). The game plays the fixed camera and the fly path once to warm up, then again to
# be measured.
SHOTS = (("PlynthWarmHold", "fixed", "hold"), ("PlynthWarmFixed", "fixed", "measure"), ("PlynthWarmFly", "fly", "measure"),
         ("PlynthMeasureFixed", "fixed", "measure"), ("PlynthMeasureFly", "fly", "measure"), ("PlynthEnd", "fixed", "end"))
MEASURE_SHOTS = {"fixed": "PlynthMeasureFixed", "fly": "PlynthMeasureFly"}
STOP_SHOT = "PlynthEnd"
END_SHOT_SECONDS = 2.0
# How long the camera stays still after ProfileGPU, so the frame it profiles is one of the fixed camera.
PROFILE_GPU_HOLD_SECONDS = 1.0

# time.monotonic steps in 15.6 ms on Windows in the editor's Python 3.11 (Unreal 5.8), so the frames counted with it
# could never pass 64 a second while the engine drew 160; perf_counter has the resolution of the engine's own clock.
clock = time.perf_counter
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
                "level": "/Game/PlynthPerf/L_City500", "sends_level": "/Game/PlynthPerf/L_Sends", "picture": True,
                "save_level": True, "lights_off": True, "near_lights": True, "clouds_off": True, "hzb": True, "settle_seconds": 5.0,
                "placement": "pcg",
                "sequence": "/Game/PlynthPerf/LS_PlynthPerf_Packaged"}
    for key, value in defaults.items():
        settings.setdefault(key, value)
    if not settings.get("blueprints"):
        raise ValueError("the settings name no building Blueprint")
    if not settings.get("out"):
        raise ValueError("the settings name no output folder")
    if settings["placement"] not in PLACEMENTS:
        raise ValueError("the placement %s is not pcg or python" % settings["placement"])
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


# Returns the street camera at a share of the way: at eye height in the street beside the grid's middle column,
# looking along it, travelling STREET_PATH_CM. street_x is the street's x in centimetres.
def street_camera(street_x, share):
    share = min(1.0, max(0.0, share))
    return (street_x, -STREET_PATH_CM / 2.0 + STREET_PATH_CM * share, STREET_HEIGHT_CM), (0.0, 90.0)


# Returns the x of the street next to the grid column nearest the middle, in centimetres.
def street_x(spots, spacing):
    columns = sorted(set(round(x, 3) for _, x, _, _ in spots)) or [0.0]
    middle = min(columns, key=abs)
    return middle + spacing / 2.0


# Returns the cameras of the all loaded measures and of the streaming measure above the roofs: the fixed camera over a
# corner and the fly path across the roofs.
def roof_views(half):
    return {"fixed": lambda share: fixed_camera(half), "fly": lambda share: fly_camera(half, share)}


# Returns the cameras of the streaming measure in the street: standing still, then travelling along the street.
def street_views(x):
    return {"fixed": lambda share: street_camera(x, 0.0), "fly": lambda share: street_camera(x, share)}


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


# What follows the camera each time it moves: the stand-in of the near lights while it measures.
CAMERA_FOLLOWERS = []


# Moves the level editor's camera, and tells what follows the camera where it is now.
def set_camera(location, rotation):
    def move():
        editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
        key = editor.get_active_viewport_config_key()
        pitch, yaw = rotation
        editor.set_level_viewport_camera_info(unreal.Vector(*location), unreal.Rotator(roll=0.0, pitch=pitch, yaw=yaw), key)
    optional("moving the viewport camera", move)
    for follower in list(CAMERA_FOLLOWERS):
        follower.camera_at(location)


# Returns the default object of the editor performance settings, found by its path, or None.
def performance_settings():
    found = optional("finding the editor performance settings", lambda: unreal.find_object(None, SETTINGS_OBJECT))
    if found is not None:
        return found
    loaded = optional("loading the editor performance settings class", lambda: unreal.load_class(None, SETTINGS_CLASS))
    return unreal.get_default_object(loaded) if loaded is not None else None


# Sets one engine setting on the running editor engine and on the engine's default object, and gives what the first
# of them holds, or a note when neither could be set.
def set_engine_setting(name, engine_name, value):
    problems = []
    found = []
    for path in ENGINE_OBJECTS:
        target = optional("finding the engine object %s" % path, lambda: unreal.find_object(None, path))
        if target is None:
            continue
        try:
            target.set_editor_property(engine_name, value)
            found.append(target.get_editor_property(engine_name))
        except Exception as error:
            problems.append("%s: %s" % (path, error))
    if found:
        return found[0]
    note = "setting %s: %s" % (name, "; ".join(problems) or "the engine object was not found")
    if note not in NOTES:
        NOTES.append(note)
        unreal.log_warning("Plynth perf: " + note)
    return "not set"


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
    for name, engine_name, value in ENGINE_SETTINGS:
        done[name] = set_engine_setting(name, engine_name, value)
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


# Loads the pieces of the landscape that World Partition has not loaded in the editor, so none is left in the saved
# level. Gives how many pieces it asked for.
def load_landscape():
    library = unreal.WorldPartitionBlueprintLibrary
    found = library.get_actor_descs()
    if isinstance(found, tuple):
        found = next((part for part in found if isinstance(part, (list, tuple))), [])
    guids = []
    for desc in found or []:
        native = desc.get_editor_property("native_class")
        if native is not None and str(native.get_name()) in LANDSCAPE_CLASSES:
            guids.append(desc.get_editor_property("guid"))
    if guids:
        library.load_actors(guids)
    return len(guids)


# Takes the template's landscape out of the open level and gives how many landscape actors it removed. The streaming
# pieces go first and the landscape that owns them last.
def remove_landscape():
    optional("loading the landscape", load_landscape)
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    found = [actor for actor in tools.get_all_level_actors() if type(actor).__name__ in LANDSCAPE_CLASSES]
    found.sort(key=lambda actor: type(actor).__name__ == "Landscape")
    removed = 0
    for actor in found:
        if tools.destroy_actor(actor) is not False:
            removed += 1
    return removed


# Lays the engine's plane under the whole grid as a flat ground, kept loaded at all times, and gives its width in
# metres. half is the half size of the grid in centimetres.
def make_ground(half):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actor = tools.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, GROUND_Z_CM),
                                         unreal.Rotator(0.0, 0.0, 0.0))
    if actor is None:
        raise RuntimeError("the ground could not be placed")
    plane = unreal.EditorAssetLibrary.load_asset(GROUND_MESH)
    actor.get_editor_property("static_mesh_component").set_static_mesh(plane)
    width = 2.0 * half * GROUND_MARGIN / 100.0
    actor.set_actor_scale3d(unreal.Vector(width, width, 1.0))
    actor.set_actor_label(GROUND_LABEL)
    optional("keeping the ground loaded", lambda: actor.set_editor_property("is_spatially_loaded", False))
    return round(width, 1)


# Says whether the open level has World Partition, by its data layer manager, which only such a level has:
# True, False, or None when the engine does not tell.
def has_world_partition():
    library = getattr(unreal, "WorldPartitionBlueprintLibrary", None)
    if library is None:
        return None
    return optional("checking for World Partition", lambda: library.get_data_layer_manager(editor_world()) is not None)


# Returns the mesh a mesh component shows and whether it uses Nanite, (None, None) when not known.
def mesh_nanite(component):
    mesh = component.get_editor_property("static_mesh")
    if mesh is None:
        return None, None
    settings = mesh.get_editor_property("nanite_settings")
    return mesh, bool(settings.get_editor_property("enabled"))


# Says whether a mesh component is hidden for good, as Plynth hides the still copy of a leaf of glass alone, which only
# keeps its collision: its visible flag is off and it casts no hidden shadow and lights nothing while hidden. The
# engine then makes no scene proxy for it (UPrimitiveComponent::ShouldComponentAddToScene), so it is never drawn and
# never costs an occlusion query, in the editor or in the game.
def is_hidden(component):
    def read(name, default):
        try:
            return component.get_editor_property(name)
        except Exception:
            return default
    return read("visible", True) is False and not read("cast_hidden_shadow", False) and \
        not read("affect_indirect_lighting_while_hidden", False)


# Says why a mesh component draws without Nanite, by its tags and its mesh: the far glass twin of the building's glass,
# a still door or window, a kit piece, a library asset, the building's glass, the far version, or other.
def without_nanite_reason(component, mesh):
    tags = tags_of(component)
    path = mesh.get_path_name() if mesh is not None else ""
    name = path.rsplit("/", 1)[-1].split(".")[0]
    if FAR_GLASS_TAG in tags:
        return "far glass twin"
    if STATIC_LEAF_TAG in tags or "/Openings/" in path:
        return "still door or window"
    if path.startswith(KIT_FOLDER):
        return "kit piece"
    if path.startswith(LIBRARY_FOLDER):
        return "library asset"
    if GLASS_NAME.search(name):
        return "building glass"
    if FAR_TAG in tags or "/Meshes/Far/" in path or path.split(".")[0].endswith("_Far"):
        return "far version"
    return "other"


# Adds the mesh components of an actor to a cost: how many there are, use Nanite, are static, cast no shadow, are
# instanced and hold how many instances, are hidden for good, show Plynth-made parts (and of those, the merged small
# parts of a floor) or shared kit pieces, and the mesh assets they show with how many of those use Nanite.
def add_meshes(cost, actor, prefix, assets):
    for component in actor.get_components_by_class(unreal.StaticMeshComponent):
        cost[prefix + "meshes"] += 1
        mesh, nanite = mesh_nanite(component)
        if nanite:
            cost[prefix + "nanite"] += 1
        if is_hidden(component):
            cost[prefix + "hidden"] += 1
        if mesh is not None:
            assets[mesh.get_path_name()] = nanite
        if "STATIC" in str(component.get_editor_property("mobility")).upper():
            cost[prefix + "static"] += 1
        if not component.get_editor_property("cast_shadow"):
            cost[prefix + "no_shadow"] += 1
        count = getattr(component, "get_instance_count", None)
        if count is not None:
            cost[prefix + "instanced"] += 1
            cost[prefix + "instances"] += int(count())
        tags = tags_of(component)
        if STATIC_LEAF_TAG in tags:
            cost[prefix + "still_openings"] += int(count()) if count is not None else 1
        if PART_TAG in tags:
            cost[prefix + "parts"] += 1
        if MERGED_TAG in tags:
            cost[prefix + "merged"] += 1
        if mesh is not None and KIT_MESH in mesh.get_path_name():
            cost[prefix + "kit"] += 1


# Returns the component tags of a component as text, empty when it has none.
def tags_of(component):
    try:
        return [str(tag) for tag in component.get_editor_property("component_tags") or []]
    except Exception:
        return []


# Returns the child actor components of an actor that hold real doors or windows, without the holder of the near
# openings, which makes them only near the player.
def door_holders(actor):
    return [part for part in actor.get_components_by_class(unreal.ChildActorComponent) if HOLDER_TAG not in tags_of(part)]


# Returns the real doors and windows a building copy has now: the child actors of its own door components and those its
# near openings holder made, and whether that holder has made them.
def real_openings(actor):
    count = sum(1 for part in door_holders(actor) if part.get_editor_property("child_actor") is not None)
    near = False
    for holder in actor.get_components_by_class(unreal.ChildActorComponent):
        if HOLDER_TAG not in tags_of(holder):
            continue
        made = holder.get_editor_property("child_actor")
        if made is not None:
            near = True
            count += sum(1 for part in door_holders(made) if part.get_editor_property("child_actor") is not None)
    return count, near


# Counts what one copy of a building draws: its mesh components, how many use Nanite, are static or cast no shadow,
# its instances, the doors and windows that are still meshes away from the player, the components of parts, merged
# parts and kit pieces, the meshes of its door
# and window child actors, the mesh assets that use Nanite, and its lights with how many cast shadows and fade out at a
# distance.
def building_cost(actor):
    cost = dict((name, 0) for name in ("meshes", "nanite", "static", "no_shadow", "instanced", "instances",
                                       "still_openings", "hidden", "parts", "merged", "kit", "child_actors",
                                       "child_meshes", "child_nanite", "child_static", "child_no_shadow",
                                       "child_instanced", "child_instances", "child_still_openings", "child_hidden",
                                       "child_parts", "child_merged", "child_kit", "lights", "shadowed_lights",
                                       "faded_lights"))
    assets = {}
    add_meshes(cost, actor, "", assets)
    for holder in door_holders(actor):
        cost["child_actors"] += 1
        child = holder.get_editor_property("child_actor")
        if child is not None:
            add_meshes(cost, child, "child_", assets)
    for light in actor.get_components_by_class(unreal.LightComponent):
        cost["lights"] += 1
        if light.get_editor_property("cast_shadows"):
            cost["shadowed_lights"] += 1
        if float(light.get_editor_property("max_draw_distance") or 0.0) > 0.0:
            cost["faded_lights"] += 1
    cost["mesh_assets"] = len(assets)
    cost["nanite_mesh_assets"] = sum(1 for nanite in assets.values() if nanite)
    return cost


# Returns the class of each building Blueprint, its half size in centimetres and what one copy draws, from one probe
# copy of each.
def blueprint_classes(paths):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    classes, extents, costs = [], [], {}
    for path in paths:
        cls = unreal.EditorAssetLibrary.load_blueprint_class(path)
        if cls is None:
            raise RuntimeError("the Blueprint %s was not found" % path)
        probe = tools.spawn_actor_from_class(cls, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
        if probe is None:
            raise RuntimeError("a copy of %s could not be placed" % path)
        extent = optional("the size of %s" % path, lambda: probe.get_actor_bounds(False)[1])
        costs[path] = optional("counting what %s draws" % path, lambda: building_cost(probe))
        optional("removing the probe copy of %s" % path, lambda: tools.destroy_actor(probe))
        classes.append(cls)
        if extent is None:
            extents.append((FALLBACK_EXTENT_CM, FALLBACK_EXTENT_CM))
        else:
            extents.append((float(extent.x), float(extent.y)))
    return classes, extents, costs


# Places one copy of a building at a grid spot, labelled and tagged so the run can find it.
def place_copy(cls, number, spot):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    _, x, y, yaw = spot
    actor = tools.spawn_actor_from_class(cls, unreal.Vector(x, y, 0.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
    if actor is None:
        return False
    mark_copy(actor, number)
    return True


# Labels a copy by its grid number, puts it in the run's outliner folder and tags it so the run can find it.
def mark_copy(actor, number):
    optional("labelling the copies", lambda: actor.set_actor_label("Perf_%03d" % number))
    optional("putting the copies in an outliner folder", lambda: actor.set_folder_path(FOLDER))

    def tag():
        tags = [str(tag) for tag in actor.get_editor_property("tags")]
        if COPY_TAG not in tags:
            actor.set_editor_property("tags", [unreal.Name(tag) for tag in tags + [COPY_TAG]])
    optional("tagging the copies", tag)


# Returns the PCG points of the grid spots of one building, each at its spot with its turn.
def pcg_points(spots, kind):
    points = []
    for number, (spot_kind, x, y, yaw) in enumerate(spots):
        if spot_kind != kind:
            continue
        point = unreal.PCGPoint()
        point.set_editor_property("transform", unreal.Transform(
            location=unreal.Vector(x, y, 0.0), rotation=unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw),
            scale=unreal.Vector(1.0, 1.0, 1.0)))
        point.set_editor_property("seed", number + 1)
        points.append(point)
    return points


# Makes the PCG graph asset that scatters the copies: for each building a Create Points node with its spots in world
# space feeding a Spawn Actor node that places one plain, unattached copy of its class on each point. Gives the graph.
def make_pcg_graph(classes, spots):
    folder, name = PCG_GRAPH.rsplit("/", 1)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    graph = tools.create_asset(name, folder, unreal.PCGGraph, unreal.PCGGraphFactory())
    if graph is None:
        raise RuntimeError("the PCG graph %s could not be made" % PCG_GRAPH)
    for kind, cls in enumerate(classes):
        create, points = graph.add_node_of_type(unreal.PCGCreatePointsSettings)
        points.set_editor_property("points_to_create", pcg_points(spots, kind))
        points.set_editor_property("coordinate_space", unreal.PCGCoordinateSpace.WORLD)
        spawn, spawner = graph.add_node_of_type(unreal.PCGSpawnActorSettings)
        spawner.set_editor_property("template_actor_class", cls)
        spawner.set_editor_property("option", unreal.PCGSpawnActorOption.NO_MERGING)
        spawner.set_editor_property("attach_options", unreal.PCGAttachOptions.NOT_ATTACHED)
        spawner.set_editor_property("tags_to_add_on_actors", [unreal.Name(COPY_TAG)])
        graph.add_edge(create, "Out", spawn, "In")
    return graph


# Returns the actors of the open level that are copies of one of the building classes.
def class_copies(classes):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    found = []
    for actor in tools.get_all_level_actors():
        cls = optional("reading the class of an actor", actor.get_class)
        if cls is not None and any(cls == wanted for wanted in classes):
            found.append(actor)
    return found


# Returns the number of the grid spot nearest an actor.
def spot_number(spots, actor):
    where = actor.get_actor_location()
    return min(range(len(spots)), key=lambda number: math.hypot(spots[number][1] - where.x, spots[number][2] - where.y))


# Asks a PCG component to generate even when it has before, and gives the editor's record of the generation to wait on,
# or None when the component was asked itself. Unreal Engine 5.4 to 5.8 give scripts the component's generate; 5.9
# hides generate and generate_local from scripts (ScriptNoExport in PCGComponent.h), so there the PCG editor subsystem
# runs it (execute_graph_instance, PCGEditorSubsystem.h), which schedules the component's own generation and returns at
# once. Raises when the engine gives neither.
def start_generation(component):
    for name in ("generate", "generate_local"):
        call = getattr(component, name, None)
        if call is not None:
            call(True)
            return None
    kind = getattr(unreal, "PCGEditorSubsystem", None)
    system = unreal.get_editor_subsystem(kind) if kind is not None else None
    run = getattr(system, "execute_graph_instance", None)
    if run is None:
        raise RuntimeError("this Unreal Engine gives scripts no way to generate a PCG component")
    waiting = run(component)
    if waiting is None:
        raise RuntimeError("the PCG editor subsystem did not start the generation")
    return waiting


# Reads one value of the editor's record of a generation, by its script name, or None when it has none.
def record_value(record, name):
    try:
        return record.get_editor_property(name)
    except Exception:
        return getattr(record, name, None)


# Gives (finished, error) of the editor's record of a generation: whether it finished, and the error it ended with,
# empty when none. A component asked itself has no record, so it counts as running without an error.
def generation_state(record):
    if record is None:
        return False, ""
    return bool(record_value(record, "is_complete")), str(record_value(record, "error") or "")


class PcgScatter:
    # Scatters the copies with a PCG graph on a PCG volume that only generates when asked, and waits for them.
    def __init__(self, classes, spots, now):
        self.classes = classes
        self.spots = spots
        self.started = now
        self.volume = None
        self.component = None
        self.waiting = None

    # Makes the graph, places the volume and asks it to generate. Raises when any of it is missing or fails.
    def start(self):
        tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
        graph = make_pcg_graph(self.classes, self.spots)
        self.volume = tools.spawn_actor_from_class(unreal.PCGVolume, unreal.Vector(0.0, 0.0, 0.0),
                                                   unreal.Rotator(0.0, 0.0, 0.0))
        if self.volume is None:
            raise RuntimeError("the PCG volume could not be placed")
        optional("labelling the PCG volume", lambda: self.volume.set_actor_label(PCG_LABEL))
        optional("putting the PCG volume in the outliner folder", lambda: self.volume.set_folder_path(FOLDER))
        self.component = self.volume.get_editor_property("pcg_component")
        self.component.set_editor_property("is_component_partitioned", False)
        self.component.set_editor_property("generation_trigger", unreal.PCGComponentGenerationTrigger.GENERATE_ON_DEMAND)
        self.component.set_graph(graph)
        self.waiting = start_generation(self.component)

    # Gives the copies once PCG has spawned one for every spot, None while it is still at work. Raises when it takes
    # longer than PCG_WAIT_SECONDS, spawns more than asked or the editor says the generation failed.
    def check(self, now):
        complete, error = generation_state(self.waiting)
        if complete and error:
            raise RuntimeError("PCG did not generate: %s" % error)
        copies = class_copies(self.classes)
        if len(copies) > len(self.spots):
            raise RuntimeError("PCG spawned %d copies for %d spots" % (len(copies), len(self.spots)))
        if len(copies) == len(self.spots):
            return copies
        if now - self.started >= PCG_WAIT_SECONDS:
            raise RuntimeError("PCG spawned %d of %d copies in %d s" % (len(copies), len(self.spots), PCG_WAIT_SECONDS))
        return None

    # Takes away what PCG made: its copies and the volume. The graph stays as an unused asset.
    def undo(self):
        if self.component is not None:
            optional("cleaning up the PCG scatter", lambda: self.component.cleanup(True))
        tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
        for actor in class_copies(self.classes):
            optional("removing a copy PCG made", lambda: tools.destroy_actor(actor))
        if self.volume is not None:
            optional("removing the PCG volume", lambda: tools.destroy_actor(self.volume))


# Waits until shaders, assets and textures are ready, and gives the seconds it took.
def wait_for_rendering():
    started = clock()
    optional("waiting for shaders and textures", lambda: unreal.AutomationLibrary.finish_loading_before_screenshot())
    return round(clock() - started, 1)


# Returns how the project draws, as the link reads it: whether it allows baked lighting, whether its shaders include
# shader model 6, without which Unreal draws the fallback of every Nanite mesh, and its r.HZBOcclusion.
def project_drawing():
    def read():
        from plynth_unreal import project_settings
        return {"static_lighting": project_settings.static_lighting_allowed(),
                "shader_model_6": project_settings.draws_nanite(),
                "hzb_occlusion": project_settings.hzb_occlusion()}
    return optional("reading the project's drawing settings", read)


# Saves the city level and the copies in it, so the streaming session can open it and the runner can build its
# HLODs. Gives True when both were saved.
def save_city(level):
    saving = unreal.EditorLoadingAndSavingUtils
    mapped = optional("saving the city level", lambda: saving.save_map(editor_world(), level))
    copies = optional("saving the copies of the city level", lambda: saving.save_dirty_packages(True, True))
    return bool(mapped) and bool(copies)


# Counts the building copies and the HLOD actors the simulated world has loaded, every actor in it, the copies whose
# doors and windows are real now with how many real doors and windows there are, and the copies' lights with how many
# of them are in the scene now (the near lights components run in the simulated world), or None when it cannot tell.
def loaded_counts():
    def count():
        world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
        if world is None:
            return None
        copies = unreal.GameplayStatics.get_all_actors_with_tag(world, COPY_TAG)
        hlods = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.WorldPartitionHLOD)
        found = {"copies": len(copies), "hlod_actors": len(hlods),
                 "actors": len(unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)),
                 "near_copies": 0, "real_openings": 0, "lights": 0, "registered_lights": 0}
        for actor in copies:
            real, near = real_openings(actor)
            found["real_openings"] += real
            found["near_copies"] += 1 if near else 0
            for light in actor.get_components_by_class(unreal.LightComponent):
                found["lights"] += 1
                found["registered_lights"] += 1 if registered(light) else 0
        return found
    return optional("counting the loaded copies", count)


# Counts the actors of the open level and the real doors and windows of the placed copies, as the editor holds them.
def level_counts():
    def count():
        actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
        copies = [actor for actor in actors if COPY_TAG in [str(tag) for tag in actor.get_editor_property("tags")]]
        return {"actors": len(actors), "real_openings": sum(real_openings(actor)[0] for actor in copies)}
    return optional("counting the actors of the level", count)


# Returns the light components of a building copy: its own and those of the actors its child actor components made,
# such as a user's light class.
def copy_lights(actor):
    found = list(actor.get_components_by_class(unreal.LightComponent))
    for holder in actor.get_components_by_class(unreal.ChildActorComponent):
        child = holder.get_editor_property("child_actor")
        if child is not None:
            found += list(child.get_components_by_class(unreal.LightComponent))
    return found


# Shows or hides every light of the placed copies; a hidden light leaves the scene, with its shadows. Gives how many
# lights it changed.
def show_copy_lights(visible):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    changed = 0
    for actor in tools.get_all_level_actors():
        if COPY_TAG not in [str(tag) for tag in actor.get_editor_property("tags")]:
            continue
        for light in copy_lights(actor):
            light.set_visibility(visible, False)
            changed += 1
    return changed


# Says whether a light is in the scene: shown, not hidden in the game, and with some brightness, as the engine decides
# when it adds a light to the scene (ULightComponent::CreateRenderState_Concurrent).
def registered(light):
    try:
        return bool(light.is_visible()) and float(light.get_editor_property("intensity")) > 0.0
    except Exception:
        return bool(light.get_editor_property("visible"))


# Returns the near lights component of a building copy, or None when it has none.
def near_lights_of(actor, near_class):
    if near_class is None:
        return None
    found = list(actor.get_components_by_class(near_class))
    return found[0] if found else None


# Gives the engine's max draw distance scale of lights, 1 when it cannot be read.
def draw_scale():
    return optional("reading %s" % DRAW_SCALE,
                    lambda: float(unreal.SystemLibrary.get_console_variable_float_value(DRAW_SCALE)), 1.0) or 1.0


# Says whether a copy's lights show with the camera at a distance in centimetres, as its near lights component decides:
# within NearDistance while hidden, within FarDistance while shown, both scaled up by a draw distance scale above 1.
def lights_show(near, far, distance, lit, scale):
    limit = far if lit else near
    if scale > 1.0:
        limit *= scale
    return limit > distance


class NearLightsStandIn:
    # Does in the editor what each copy's near lights component does in the game, which an editor world never runs:
    # every half second of the measure it hides the lights of each copy whose origin is beyond its distances from the
    # camera and shows them again within them, with the same rule. The editor ignores the hidden in game flag, so it
    # hides them with their visible flag, as the lights off measure does; the picture is the same, since a light that
    # far has faded out. Holds every copy with the component: (location, NearDistance, FarDistance, lights, lit).
    def __init__(self):
        near_class = optional("loading the near lights class",
                              lambda: unreal.EditorAssetLibrary.load_blueprint_class(NEAR_LIGHTS_CLASS))
        self.scale = draw_scale()
        self.copies = []
        self.lights = 0
        self.last = None
        tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
        for actor in tools.get_all_level_actors():
            if COPY_TAG not in [str(tag) for tag in actor.get_editor_property("tags")]:
                continue
            lights = list(actor.get_components_by_class(unreal.LightComponent))
            self.lights += len(lights)
            component = near_lights_of(actor, near_class)
            if component is None or not lights:
                continue
            spot = actor.get_actor_location()
            self.copies.append({"at": (spot.x, spot.y, spot.z), "lights": lights, "lit": True,
                                "near": float(component.get_editor_property("NearDistance")),
                                "far": float(component.get_editor_property("FarDistance"))})

    # Gives how many lights of the copies would show at each of the camera's locations in turn, every light shown at
    # the start as at the start of play, without changing anything.
    def counts_along(self, locations):
        lit = [True] * len(self.copies)
        counts = []
        for location in locations:
            for index, entry in enumerate(self.copies):
                lit[index] = lights_show(entry["near"], entry["far"], math.dist(entry["at"], location), lit[index],
                                         self.scale)
            counts.append(sum(len(entry["lights"]) for index, entry in enumerate(self.copies) if lit[index]))
        return counts

    # Applies the rule with the camera at a location: hides or shows the lights of each copy whose state changes.
    def apply(self, location):
        for entry in self.copies:
            lit = lights_show(entry["near"], entry["far"], math.dist(entry["at"], location), entry["lit"], self.scale)
            if lit != entry["lit"]:
                for light in entry["lights"]:
                    light.set_visibility(lit, False)
                entry["lit"] = lit
        self.last = clock()

    # Follows the camera: looks again when half a second has gone since the last look, as the component's timer does.
    def camera_at(self, location):
        if self.last is None or clock() - self.last >= 0.5:
            self.apply(tuple(location))

    # Gives how many lights of the placed copies are in the scene now, as the engine holds them.
    def registered_now(self):
        return sum(1 for entry in self.copies for light in entry["lights"] if registered(light))

    # Shows every light it hid.
    def undo(self):
        for entry in self.copies:
            if not entry["lit"]:
                for light in entry["lights"]:
                    light.set_visibility(True, False)
                entry["lit"] = True


# Starts the near lights stand-in at the fixed camera and gives what it found: the copies with the component, their
# lights, how many lights are in the scene at the fixed camera as the engine holds them after the first look and as the
# rule counts them, the fewest, the mean and the most along the fly path, and the draw distance scale.
def start_near_lights(half):
    stand_in = NearLightsStandIn()
    location, _ = fixed_camera(half)
    rule = stand_in.counts_along([location])[0]
    fly = stand_in.counts_along([fly_camera(half, index / float(FLY_SAMPLES - 1))[0] for index in range(FLY_SAMPLES)])
    stand_in.apply(location)
    found = {"copies": len(stand_in.copies), "lights": stand_in.lights, "registered_fixed": stand_in.registered_now(),
             "rule_fixed": rule, "draw_scale": stand_in.scale,
             "fly": {"fewest": min(fly), "mean": round(sum(fly) / float(len(fly)), 1), "most": max(fly)}}
    CAMERA_FOLLOWERS.append(stand_in)
    return stand_in, found


# Stops the near lights stand-in and shows every light again.
def stop_near_lights(stand_in):
    if stand_in in CAMERA_FOLLOWERS:
        CAMERA_FOLLOWERS.remove(stand_in)
    stand_in.undo()


# Shows or hides the open world template's volumetric cloud. Gives how many cloud components it changed.
def show_clouds(visible):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    changed = 0
    for actor in tools.get_all_level_actors():
        if type(actor).__name__ not in CLOUD_CLASSES:
            continue
        for cloud in actor.get_components_by_class(unreal.VolumetricCloudComponent):
            cloud.set_visibility(visible, False)
            changed += 1
    return changed


# Reads the first of a component's settings that it answers to, or None when it answers to none of them.
def first_setting(component, names):
    for name in names:
        try:
            return component.get_editor_property(name)
        except Exception:
            continue
    return None


# Says whether a component has no collision, or None when the engine does not tell.
def without_collision(component):
    try:
        value = component.get_collision_enabled()
    except Exception:
        return None
    return str(value).upper().endswith("NO_COLLISION")


# Returns the materials a mesh component draws with.
def component_materials(component):
    reader = getattr(component, "get_materials", None)
    if reader is not None:
        return [material for material in reader() if material is not None]
    count = component.get_num_materials()
    return [material for material in (component.get_material(index) for index in range(count)) if material is not None]


# Returns a building copy and the actors its child actor components made, such as its doors and windows.
def copy_and_children(actor):
    found = [actor]
    for holder in actor.get_components_by_class(unreal.ChildActorComponent):
        child = holder.get_editor_property("child_actor")
        if child is not None:
            found.append(child)
    return found


# Counts over every placed copy: the mesh components, those hidden for good (no scene proxy, so never drawn and never
# tested), those drawn without Nanite (each one costs a hardware occlusion query while r.HZBOcclusion is 0) with how
# many for each reason (without_nanite_reason) and how many of the hidden ones lack Nanite, the components without
# distance field lighting and without collision, and the unique materials they draw with, with how many are material
# instances and shared ones.
def census():
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    found = dict((name, 0) for name in ("copies", "components", "hidden", "not_nanite", "hidden_not_nanite",
                                        "no_distance_field", "no_collision"))
    reasons = {}
    unknown = set()
    materials = {}
    for actor in tools.get_all_level_actors():
        if COPY_TAG not in [str(tag) for tag in actor.get_editor_property("tags")]:
            continue
        found["copies"] += 1
        for owner in copy_and_children(actor):
            for component in owner.get_components_by_class(unreal.StaticMeshComponent):
                found["components"] += 1
                try:
                    mesh, nanite = mesh_nanite(component)
                except Exception:
                    mesh, nanite = None, None
                hidden = is_hidden(component)
                found["hidden"] += 1 if hidden else 0
                if nanite is not True and hidden:
                    found["hidden_not_nanite"] += 1
                elif nanite is not True:
                    found["not_nanite"] += 1
                    reason = without_nanite_reason(component, mesh)
                    reasons[reason] = reasons.get(reason, 0) + 1
                distance = first_setting(component, DISTANCE_FIELD_SETTINGS)
                if distance is None:
                    unknown.add("distance field lighting")
                found["no_distance_field"] += 1 if distance is False else 0
                collision = without_collision(component)
                if collision is None:
                    unknown.add("collision")
                found["no_collision"] += 1 if collision else 0
                try:
                    for material in component_materials(component):
                        materials[material.get_path_name()] = type(material).__name__
                except Exception:
                    unknown.add("materials")
    found["not_nanite_by_reason"] = dict(sorted(reasons.items()))
    found["materials"] = len(materials)
    found["material_instances"] = sum(1 for kind in materials.values() if "MaterialInstance" in kind)
    found["shared_material_instances"] = sum(1 for path in materials if path.startswith(SHARED_PREFIX))
    for what in sorted(unknown):
        note = "the census found no %s setting on some mesh components" % what
        if note not in NOTES:
            NOTES.append(note)
    return found


# Makes the copy nearest a point the actor every loaded copy's doors and windows and its near lights measure their
# distance from, as the player would be there, since a simulated world has no player or camera of its own. Gives the
# copy's label and how many copies watch it for their doors and for their lights.
def watch_from(point):
    def watch():
        world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
        if world is None:
            return None
        copies = unreal.GameplayStatics.get_all_actors_with_tag(world, COPY_TAG)
        if not copies:
            return None

        # Returns how far a copy stands from the point, along the ground.
        def away(actor):
            spot = actor.get_actor_location()
            return math.hypot(spot.x - point[0], spot.y - point[1])
        nearest = min(copies, key=away)
        watching = {}
        for key, path in (("copies", OPENINGS_CLASS), ("light_copies", NEAR_LIGHTS_CLASS)):
            switch = unreal.EditorAssetLibrary.load_blueprint_class(path)
            watching[key] = 0
            for actor in copies if switch is not None else []:
                for component in actor.get_components_by_class(switch):
                    component.set_editor_property("Watcher", nearest)
                    watching[key] += 1
        return dict(watcher=nearest.get_actor_label(), **watching)
    return optional("setting the actor the doors and windows watch", watch)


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
        self.scatter = None
        self.result_name = "city.json"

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
        write_json(os.path.join(self.out, self.result_name), self.result)
        self.progress("done" if error is None else "failed")
        stop()

    # Does the work that runs before the first tick: the level, the editor settings and the grid.
    def start(self):
        self.result["world_partition"] = open_level(self.settings)
        self.result["landscape_removed"] = optional("taking out the landscape", remove_landscape)
        self.result["editor_settings"] = prepare_editor()
        self.result["project"] = project_drawing()
        classes, extents, costs = blueprint_classes(self.settings["blueprints"])
        self.result["per_blueprint_cost"] = costs
        self.classes = classes
        spacing = spacing_for(extents, self.settings["street_m"])
        self.spots = grid_spots(self.settings["count"], len(classes), spacing, self.settings["seed"])
        self.half = grid_half_size(self.spots, spacing)
        self.result["spacing_m"] = round(spacing / 100.0, 2)
        self.result["grid_m"] = round(2.0 * self.half / 100.0, 1)
        self.result["ground_m"] = optional("laying the flat ground", lambda: make_ground(self.half))
        self.result["per_blueprint"] = [sum(1 for spot in self.spots if spot[0] == number) for number in range(len(classes))]
        self.stages = [("measure", "empty"), ("place", None), ("ready", None), ("warmup", None), ("measure", "city")]
        if self.settings["lights_off"]:
            self.stages += [("lights", "off"), ("settle", None), ("measure", LIGHTS_OFF_LABEL), ("lights", "on")]
        if self.settings["near_lights"]:
            self.stages += [("near_lights", "on"), ("settle", None), ("measure", NEAR_LIGHTS_LABEL),
                            ("near_lights", "off")]
        if self.settings["clouds_off"]:
            self.stages += [("clouds", "off"), ("settle", None), ("measure", CLOUDS_OFF_LABEL), ("clouds", "on")]
        if self.settings["hzb"]:
            self.stages += [("occlusion", "hzb"), ("settle", None), ("measure", HZB_LABEL), ("occlusion", "back")]
        self.stages += [("picture", None), ("save", None)]
        self.placed = 0
        self.progress("started")

    # Moves the run on by one editor frame.
    def tick(self, now):
        if self.measure is not None:
            if self.measure.tick(now):
                self.result["measures"][self.measure.label] = self.measure.found
                self.measure = None
            return
        if self.stage == "place" and self.scatter is not None:
            self.scatter_check(now)
            return
        if self.stage == "place" and self.placed < len(self.spots):
            self.place_some()
            return
        if self.stage in ("warmup", "settle") and now < self.until:
            return
        if not self.stages:
            self.finish()
            return
        kind, label = self.stages.pop(0)
        self.progress(kind if label is None else "%s-%s" % (kind, label))
        self.do(kind, label, now)

    # Does one stage of the all loaded session. The city with every copy loaded gets the ProfileGPU tree; the measures with
    # the lights or the cloud hidden or the other occlusion test skip the memory report, which none of them changes.
    def do(self, kind, label, now):
        if kind == "measure":
            self.measure = Measure(label, roof_views(self.half), self.settings["measure_seconds"],
                                   memory=label not in (LIGHTS_OFF_LABEL, NEAR_LIGHTS_LABEL, CLOUDS_OFF_LABEL, HZB_LABEL),
                                   profile_gpu=label == "city")
        elif kind == "occlusion":
            self.switch_occlusion(label == "hzb")
        elif kind == "clouds":
            key = "clouds_hidden" if label == "off" else "clouds_shown"
            self.result[key] = optional("showing or hiding the template's volumetric cloud",
                                        lambda: show_clouds(label == "on"))
        elif kind == "lights":
            key = "lights_hidden" if label == "off" else "lights_shown"
            self.result[key] = optional("showing or hiding the lights of the copies",
                                        lambda: show_copy_lights(label == "on"))
        elif kind == "near_lights":
            self.near_lights(label == "on")
        elif kind == "settle":
            self.until = clock() + float(self.settings["settle_seconds"])
        elif kind == "place":
            self.started_placing = now
            self.result["placement"] = {"asked": self.settings["placement"], "used": "python", "note": None}
            if self.settings["placement"] == "pcg":
                self.scatter = PcgScatter(self.classes, self.spots, now)
                try:
                    self.scatter.start()
                    self.result["placement"]["used"] = "pcg"
                    return
                except Exception as error:
                    self.pcg_failed(error)
            self.place_some()
        elif kind == "ready":
            self.result["place_seconds"] = round(now - self.started_placing, 1)
            self.result["placed"] = self.placed
            self.result["wait_for_rendering_seconds"] = wait_for_rendering()
            self.result["level_counts"] = level_counts()
            self.result["census"] = optional("counting the components and materials of the copies", census)
        elif kind == "warmup":
            self.until = clock() + float(self.settings["warmup_seconds"])
        elif kind == "picture" and self.settings["picture"]:
            location, _ = fixed_camera(self.half)
            self.result["picture"] = take_picture(os.path.join(self.out, "city.png"), location, (0.0, 0.0, 0.0))
        elif kind == "save" and self.settings["save_level"]:
            self.result["saved_level"] = save_city(self.settings["level"])

    # Starts the stand-in of the copies' near lights components at the fixed camera, noting how many lights are in the
    # scene, or stops it and shows every light again.
    def near_lights(self, on):
        if on:
            started = optional("starting the near lights", lambda: start_near_lights(self.half))
            self.near_stand_in, self.result["near_lights"] = started if started else (None, None)
        elif getattr(self, "near_stand_in", None) is not None:
            optional("stopping the near lights", lambda: stop_near_lights(self.near_stand_in))
            self.near_stand_in = None

    # Tests the pieces without Nanite in one pass (r.HZBOcclusion 1), noting the value the editor had, or puts that
    # value back.
    def switch_occlusion(self, hzb):
        if hzb:
            self.result["hzb_before"] = optional(
                "reading r.HZBOcclusion", lambda: int(unreal.SystemLibrary.get_console_variable_int_value(HZB_VARIABLE)))
            console("%s 1" % HZB_VARIABLE)
            self.result["hzb_set"] = True
        else:
            console("%s %d" % (HZB_VARIABLE, self.result.get("hzb_before") or 0))

    # Looks whether PCG has spawned every copy; then labels and tags them by their grid spot. Any problem takes away
    # what PCG made and leaves the copies to Python.
    def scatter_check(self, now):
        try:
            copies = self.scatter.check(now)
        except Exception as error:
            self.pcg_failed(error)
            return
        if copies is None:
            return
        for actor in copies:
            mark_copy(actor, spot_number(self.spots, actor))
        self.placed = len(copies)
        self.scatter = None

    # Notes why PCG could not scatter the copies, takes away what it made and goes back to placing from Python.
    def pcg_failed(self, error):
        note = "%s: %s" % (type(error).__name__, error)
        unreal.log_warning("Plynth perf: PCG did not scatter the copies, placing them from Python: " + note)
        if self.scatter is not None:
            self.scatter.undo()
        self.scatter = None
        self.placed = 0
        self.result["placement"]["used"] = "python"
        self.result["placement"]["note"] = note

    # Places the next few copies.
    def place_some(self):
        for _ in range(PLACE_PER_TICK):
            if self.placed >= len(self.spots):
                break
            spot = self.spots[self.placed]
            if not place_copy(self.classes[spot[0]], self.placed, spot):
                raise RuntimeError("copy %d could not be placed" % self.placed)
            self.placed += 1


class StreamRun(Run):
    # Measures the saved city level while the editor simulates it, so World Partition streams the copies around the
    # camera and shows the HLODs beyond the loading range.
    def __init__(self, settings):
        super().__init__(settings)
        self.result["format"] = STREAM_FORMAT
        self.result["counts"] = {}
        self.result["watch"] = {}
        self.result_name = "stream.json"

    # Opens the saved level, reads the grid of the first session from city.json and plans the stages.
    def start(self):
        with open(os.path.join(self.out, "city.json"), "r", encoding="utf-8") as handle:
            city = json.load(handle)
        world = unreal.EditorLoadingAndSavingUtils.load_map(self.settings["level"])
        if world is None:
            raise RuntimeError("the saved level %s could not be opened" % self.settings["level"])
        self.result["world_partition"] = has_world_partition()
        self.result["editor_settings"] = prepare_editor()
        console("wp.Runtime.EnableSimulationStreamingSource 1")
        spacing = float(city["spacing_m"]) * 100.0
        self.half = float(city["grid_m"]) * 50.0
        spots = grid_spots(int(city["count"]), max(1, len(city["blueprints"])), spacing, int(city["seed"]))
        self.street = street_x(spots, spacing)
        self.result["street_x_m"] = round(self.street / 100.0, 2)
        self.stages = [("simulate", None), ("view", "street"), ("watch", "street"), ("warmup", None),
                       ("count", "street"), ("measure", "street"), ("view", "above"), ("watch", "above"),
                       ("warmup", None), ("count", "above"), ("measure", "above"), ("end", None)]
        self.progress("started")

    # Moves the run on by one editor frame.
    def tick(self, now):
        if self.stage == "simulate" and not self.simulating(now):
            return
        super().tick(now)

    # Gives True once the simulation runs; fails the run when it does not start in time.
    def simulating(self, now):
        editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
        if optional("asking whether the simulation runs", lambda: editor.is_in_play_in_editor(), True):
            return True
        if now - self.simulate_started >= SIMULATE_WAIT_SECONDS:
            raise RuntimeError("the simulation did not start within %d s" % SIMULATE_WAIT_SECONDS)
        return False

    # Does one stage of the streaming session.
    def do(self, kind, label, now):
        if kind == "simulate":
            self.simulate_started = now
            unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_play_simulate()
        elif kind == "view":
            views = street_views(self.street) if label == "street" else roof_views(self.half)
            set_camera(*views["fixed"](0.0))
        elif kind == "warmup":
            self.until = clock() + float(self.settings["warmup_seconds"])
        elif kind == "watch":
            views = street_views(self.street) if label == "street" else roof_views(self.half)
            point = views["fixed"](0.0)[0] if label == "street" else (0.0, 0.0, 0.0)
            self.result["watch"][label] = watch_from(point)
        elif kind == "count":
            self.result["counts"][label] = loaded_counts()
        elif kind == "measure":
            views = street_views(self.street) if label == "street" else roof_views(self.half)
            self.measure = Measure(label, views, self.settings["measure_seconds"])
        elif kind == "end":
            editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
            optional("ending the simulation", lambda: editor.editor_request_end_play())


# Returns the shots of the packaged sequence in order, each with its name, its camera ("fixed" or "fly") and its first
# and end frame at rate frames a second: a warm up hold, the fixed camera and the fly path to warm up, the same two to
# measure, and a short end shot.
def shot_plan(hold_seconds, measure_seconds, rate=SEQUENCE_RATE):
    lengths = {"hold": float(hold_seconds), "measure": float(measure_seconds), "end": END_SHOT_SECONDS}
    plan = []
    start = 0
    for name, view, length in SHOTS:
        frames = max(1, int(round(lengths[length] * rate)))
        plan.append({"name": name, "view": view, "start": start, "end": start + frames})
        start += frames
    return plan


# Returns the camera keys of the packaged sequence: (frame, location, (pitch, yaw), interpolation). A fixed shot holds
# the fixed camera from its first frame; a fly shot moves in a straight line from the start of the fly path at its first
# frame to the end of it at its last frame, as the editor's fly path does.
def sequence_keys(half, plan):
    keys = []
    for shot in plan:
        if shot["view"] == "fixed":
            location, rotation = fixed_camera(half)
            keys.append((shot["start"], location, rotation, "CONSTANT"))
            continue
        location, rotation = fly_camera(half, 0.0)
        keys.append((shot["start"], location, rotation, "LINEAR"))
        location, rotation = fly_camera(half, 1.0)
        keys.append((shot["end"] - 1, location, rotation, "CONSTANT"))
    return keys


# Makes a level sequence asset that plays frames frames at SEQUENCE_RATE. Raises when it cannot be made.
def new_sequence(folder, name, frames):
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    sequence = tools.create_asset(name, folder, unreal.LevelSequence, unreal.LevelSequenceFactoryNew())
    if sequence is None:
        raise RuntimeError("the level sequence %s/%s could not be made" % (folder, name))
    sequence.set_display_rate(unreal.FrameRate(SEQUENCE_RATE, 1))
    sequence.set_playback_start(0)
    sequence.set_playback_end(frames)
    return sequence


# Places the camera the sequence moves, at the fixed camera, seeing as wide as the level editor's camera, always loaded.
def place_camera(half):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    location, (pitch, yaw) = fixed_camera(half)
    camera = tools.spawn_actor_from_class(unreal.CameraActor, unreal.Vector(*location),
                                          unreal.Rotator(roll=0.0, pitch=pitch, yaw=yaw))
    if camera is None:
        raise RuntimeError("the camera of the sequence could not be placed")
    optional("labelling the camera", lambda: camera.set_actor_label(CAMERA_LABEL))
    optional("putting the camera in the outliner folder", lambda: camera.set_folder_path(FOLDER))
    lens = camera.get_editor_property("camera_component")
    lens.set_editor_property("field_of_view", CAMERA_FIELD_OF_VIEW)
    optional("letting the camera fill the screen", lambda: lens.set_editor_property("constrain_aspect_ratio", False))
    optional("keeping the camera loaded", lambda: camera.set_editor_property("is_spatially_loaded", False))
    return camera


# Keys the location and turn of the camera on a transform section: Location.X, Y, Z and Rotation.X (roll), Y (pitch)
# and Z (yaw), found by their channel names, else in that order.
def key_transform(section, keys):
    channels = list(section.get_all_channels())
    named = {}
    for channel in channels:
        name = optional("reading a channel name", lambda: str(channel.get_editor_property("channel_name")), "")
        named[name] = channel
    order = ("Location.X", "Location.Y", "Location.Z", "Rotation.X", "Rotation.Y", "Rotation.Z")
    wanted = [named.get(name) for name in order]
    if None in wanted:
        if len(channels) < len(order):
            raise RuntimeError("the camera's transform section has %d channels, not 6 or more" % len(channels))
        wanted = channels[:len(order)]
    for frame, location, (pitch, yaw), interpolation in keys:
        mode = getattr(unreal.MovieSceneKeyInterpolation, interpolation)
        for channel, value in zip(wanted, (location[0], location[1], location[2], 0.0, pitch, yaw)):
            channel.add_key(unreal.FrameNumber(frame), float(value), 0.0, unreal.SequenceTimeUnit.DISPLAY_RATE, mode)


# Returns the id the camera cut track uses to find a binding of the sequence.
def binding_id(sequence, binding):
    try:
        return sequence.get_portable_binding_id(sequence, binding)
    except Exception:
        return sequence.get_binding_id(binding)


# Places the actor that plays the sequence once as soon as the game starts, with the player hidden and still, always
# loaded.
def place_sequence_actor(sequence):
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actor = tools.spawn_actor_from_class(unreal.LevelSequenceActor, unreal.Vector(0.0, 0.0, 0.0),
                                         unreal.Rotator(0.0, 0.0, 0.0))
    if actor is None:
        raise RuntimeError("the actor that plays the sequence could not be placed")
    actor.set_sequence(sequence)
    playback = actor.get_editor_property("playback_settings")
    playback.set_editor_property("auto_play", True)
    for name in ("disable_movement_input", "disable_look_at_input", "hide_player", "hide_hud"):
        optional("the sequence setting %s" % name, lambda: playback.set_editor_property(name, True))
    actor.set_editor_property("playback_settings", playback)
    optional("labelling the sequence actor", lambda: actor.set_actor_label(SEQUENCE_ACTOR_LABEL))
    optional("putting the sequence actor in the outliner folder", lambda: actor.set_folder_path(FOLDER))
    optional("keeping the sequence actor loaded", lambda: actor.set_editor_property("is_spatially_loaded", False))
    return actor


# Makes the level sequence the packaged game plays: a camera keyed along the shots, a camera cut to it for the whole
# sequence, a shot track whose shots carry the names the CSV profile gets as events, and the actor that plays it.
# Gives what the runner needs to know of it.
def build_sequence(settings, half):
    plan = shot_plan(settings["warmup_seconds"], settings["measure_seconds"])
    end = plan[-1]["end"]
    folder, name = settings["sequence"].rsplit("/", 1)
    sequence = new_sequence(folder, name, end)
    camera = place_camera(half)
    binding = sequence.add_possessable(camera)
    moves = binding.add_track(unreal.MovieScene3DTransformTrack).add_section()
    moves.set_range(0, end)
    key_transform(moves, sequence_keys(half, plan))
    cut = sequence.add_track(unreal.MovieSceneCameraCutTrack).add_section()
    cut.set_range(0, end)
    cut.set_camera_binding_id(binding_id(sequence, binding))
    shots = sequence.add_track(unreal.MovieSceneCinematicShotTrack)
    for shot in plan:
        section = shots.add_section()
        section.set_sequence(new_sequence(SHOT_FOLDER, shot["name"], shot["end"] - shot["start"]))
        section.set_range(shot["start"], shot["end"])
        optional("naming the shot %s" % shot["name"], lambda: section.set_shot_display_name(shot["name"]))
    place_sequence_actor(sequence)
    return {"path": settings["sequence"], "rate": SEQUENCE_RATE, "frames": end, "seconds": round(end / float(SEQUENCE_RATE), 2),
            "shots": [{"name": shot["name"], "view": shot["view"], "start_s": round(shot["start"] / float(SEQUENCE_RATE), 2),
                       "end_s": round(shot["end"] / float(SEQUENCE_RATE), 2)} for shot in plan],
            "measure_shots": dict(MEASURE_SHOTS), "stop_shot": STOP_SHOT, "camera": CAMERA_LABEL,
            "field_of_view": CAMERA_FIELD_OF_VIEW}


# Keeps the copies and the PCG volume that scattered them loaded at all times, as the copies are in the editor run, so
# World Partition does not stream them in the game. Gives how many actors it changed.
def keep_loaded():
    tools = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    changed = 0
    for actor in tools.get_all_level_actors():
        copy = COPY_TAG in [str(tag) for tag in actor.get_editor_property("tags")]
        if copy or isinstance(actor, unreal.PCGVolume):
            actor.set_editor_property("is_spatially_loaded", False)
            changed += 1
    return changed


class PackageRun(Run):
    # Builds the level the packaged game measures: the same copies on the same grid as the editor run, every copy
    # always loaded, and the level sequence that flies the editor run's cameras. Saves it and writes package.json.
    def __init__(self, settings):
        super().__init__(settings)
        self.result["format"] = PACKAGE_FORMAT
        self.result_name = "package.json"

    # Plans the stages after the level and the grid are made as in the editor run.
    def start(self):
        super().start()
        self.stages = [("place", None), ("ready", None), ("keep", None), ("sequence", None), ("save", None)]

    # Does one stage of the package session.
    def do(self, kind, label, now):
        if kind == "keep":
            self.result["kept_loaded"] = keep_loaded()
        elif kind == "sequence":
            self.result["sequence"] = build_sequence(self.settings, self.half)
        else:
            super().do(kind, label, now)


class Measure:
    # Measures one state of the level: the fixed camera, then the fly path, then one memory report unless memory is off.
    # views gives the camera of each phase at a share of its time. With profile_gpu on, ProfileGPU writes the tree of
    # one frame of the fixed camera to the editor log once its profile is read, before the fly path starts.
    def __init__(self, label, views, seconds, memory=True, profile_gpu=False):
        self.label = label
        self.views = views
        self.seconds = float(seconds)
        self.memory = memory
        self.profile_gpu = profile_gpu
        self.hold_until = 0.0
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
        set_camera(*self.views[self.phase](share))

    # Moves the measure on by one frame and gives True when it is done.
    def tick(self, now):
        if self.waiting is not None:
            return self.wait_for_file(now)
        if self.phase is None:
            if now < self.hold_until:
                return False
            if not self.phases:
                if not self.memory:
                    return True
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
            entry["frame_cap"] = phase_cap(entry, CAPS_MS)
            if self.profile_gpu and self.phase == "fixed":
                console(PROFILE_GPU)
                entry["profile_gpu"] = "editor log"
                self.hold_until = now + PROFILE_GPU_HOLD_SECONDS
            self.phase = None
            return False
        self.found["memory"] = dict(parse_memreport(read_text(path)), file=path) if path else None
        return True


# Called by the editor after every frame: moves the run on and ends it on any error.
# Saving a level or waiting for shaders lets the editor draw frames, which calls this again before the stage that
# started it is done; such a call is skipped, or the run would finish before the stage wrote its result.
def on_tick(delta):
    run = STATE.get("run")
    if run is None or STATE.get("busy"):
        return
    STATE["busy"] = True
    try:
        run.tick(clock())
    except Exception as error:
        unreal.log_warning(traceback.format_exc())
        run.finish("%s: %s" % (type(error).__name__, error))
    finally:
        STATE["busy"] = False


# Removes the tick callback.
def stop():
    if STATE["handle"] is not None:
        unreal.unregister_slate_post_tick_callback(STATE["handle"])
        STATE["handle"] = None
    STATE["run"] = None


# Starts the whole run from a settings file. Returns at once; the run goes on in the tick callback and writes
# city.json when it ends. Errors before the first tick are written there too.
def run(settings_path):
    begin(Run, settings_path)


# Starts the streaming session from the same settings file, after run() saved the level and the runner built its
# HLODs. Returns at once and writes stream.json when it ends.
def stream(settings_path):
    begin(StreamRun, settings_path)


# Builds and saves the level of the packaged game run from the same settings file, with the copies placed as in run()
# and the level sequence the game plays. Returns at once and writes package.json when it ends.
def package(settings_path):
    begin(PackageRun, settings_path)


# Starts a run of the class given from a settings file.
def begin(kind, settings_path):
    stop()
    del NOTES[:]
    settings = read_settings(settings_path)
    os.makedirs(settings["out"], exist_ok=True)
    current = kind(settings)
    try:
        current.start()
    except Exception as error:
        unreal.log_warning(traceback.format_exc())
        current.finish("%s: %s" % (type(error).__name__, error))
        return
    STATE["run"] = current
    STATE["handle"] = unreal.register_slate_post_tick_callback(on_tick)
