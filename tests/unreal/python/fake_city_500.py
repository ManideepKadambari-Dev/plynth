"""Runs the 500 building perf level script against a stand-in editor, as a dry run of the real PC run.

Run it on its own with an output folder to get the city.json a real run would write:
    python -I fake_city_500.py <output folder>
or, with package, the package.json of the packaged game run and two CSV profiles such a game would write:
    python -I fake_city_500.py <output folder> package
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
import fake_unreal  # noqa: E402
import city_500  # noqa: E402

UNREAL = fake_engine.UNREAL
FRAME_SECONDS = 1.0 / 60.0
BLUEPRINTS = ["/Game/Plynth/House/BP_House", "/Game/Plynth/Apartment/BP_Apartment",
              "/Game/Plynth/Modern_Villa/BP_Modern_Villa"]
CSV_HEADER = ("FrameTime,GameThreadTime,RenderThreadTime,RHIThreadTime,GPUTime,RHI/DrawCalls,RHI/PrimitivesDrawn,"
              "PhysicalUsedMB,VirtualUsedMB,GPU/Basepass,GPU/Lights,EVENTS")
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


class Part:
    # A component or asset with editor properties. A mesh component also has its collision and its materials.
    def __init__(self, path="", **props):
        self.path = path
        self.props = props

    def get_editor_property(self, name):
        return self.props[name]

    def get_path_name(self):
        return self.path

    def get_collision_enabled(self):
        return self.props["collision"]

    def get_materials(self):
        return list(self.props["materials"])


MaterialInstanceConstant = type("MaterialInstanceConstant", (Part,), {})
Material = type("Material", (Part,), {})
BRICK = MaterialInstanceConstant("/Game/Plynth/Shared/Materials/MI_Brick_0a1b2c3d")
GLASS = MaterialInstanceConstant("/Game/Plynth/House/Materials/MI_Glass")
STEEL = Material("/Game/Plynth/Library/M_Steel")


# Returns the settings of a mesh component the census reads: in distance field lighting or not, its collision and its
# materials.
def piece(distance=True, collision="CollisionEnabled.QUERY_AND_PHYSICS", materials=(BRICK,)):
    return {"affect_distance_field_lighting": distance, "collision": collision, "materials": list(materials)}


class Light(Part):
    # A light component that can be hidden, by its visible flag or in the game. It is in the scene when it is both
    # visible and not hidden in the game.
    def set_visibility(self, visible, propagate):
        self.props["visible"] = visible

    def is_visible(self):
        return self.props["visible"] and not self.props.get("hidden_in_game", False)


class Instanced(Part):
    # An instanced mesh component with a number of instances.
    def get_instance_count(self):
        return self.props["count"]


# Returns a mesh asset that uses Nanite or not.
def mesh(path, nanite):
    return Part(path, nanite_settings=Part(enabled=nanite))


class Doors:
    # The holder a building makes near the player: two real doors.
    def get_components_by_class(self, cls):
        if cls.__name__ == "ChildActorComponent":
            return [Part(child_actor=object()), Part(child_actor=object())]
        return []


class Switch(Part):
    # The near openings component of a copy: watching the copy itself fills its holder, watching another empties it.
    def __init__(self, owner):
        super().__init__()
        self.owner = owner

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value
        self.owner.parts["ChildActorComponent"][1].props["child_actor"] = Doors() if value is self.owner else None


OPENINGS = type("BPC_PlynthNearOpenings", (), {})


class NearLights(Part):
    # The near lights component of a copy: watching the copy itself shows its lights in the game, watching another
    # hides them, as when the copy is far from the watcher.
    def __init__(self, owner):
        super().__init__(NearDistance=9000.0, FarDistance=9500.0)
        self.owner = owner

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value
        for light in self.owner.parts["LightComponent"]:
            light.props["hidden_in_game"] = value is not self.owner


NEAR_LIGHTS = type("BPC_PlynthNearLights", (), {})


class Leaf:
    # The child actor of a window: one glass leaf without Nanite.
    def get_components_by_class(self, cls):
        if cls.__name__ == "StaticMeshComponent":
            return [Part(static_mesh=mesh("/Game/P/SM_Sash", False), mobility="ComponentMobility.MOVABLE", cast_shadow=True,
                         **piece(materials=(GLASS,)))]
        return []


class Actor:
    # A placed copy of a building with a label, a folder, tags, a size and the parts it draws: a shell, an instanced kit
    # piece, a small prop with no shadow, a still door leaf, the still copy of a sash of glass alone hidden for good,
    # the far glass twin of the building's glass, the merged small parts of a floor, a window child actor, the holder of
    # the real doors and windows near the player with the component that fills it, and two lights, one of them casting
    # shadows, with the near lights component that hides them in the game.
    def __init__(self, cls, location, rotation):
        self.cls = cls
        self.location = location
        self.rotation = rotation
        self.label = ""
        self.folder = ""
        self.props = {"tags": ["Plynth", "Plynth:" + cls.name]}
        self.parts = {
            "StaticMeshComponent": [
                Part(static_mesh=mesh("/Game/P/SM_Shell", True), mobility="ComponentMobility.STATIC", cast_shadow=True,
                     **piece(materials=(BRICK, GLASS))),
                Instanced(static_mesh=mesh("/Game/P/SM_Kit_Wall", True), mobility="ComponentMobility.STATIC",
                          cast_shadow=True, count=40, **piece()),
                Part(static_mesh=mesh("/Game/P/SM_Cup", True), mobility="ComponentMobility.STATIC", cast_shadow=False,
                     **piece(distance=False, collision="CollisionEnabled.NO_COLLISION", materials=(STEEL,))),
                Part(static_mesh=mesh("/Game/P/SM_Leaf", True), mobility="ComponentMobility.MOVABLE",
                     cast_shadow=True, component_tags=[city_500.STATIC_LEAF_TAG], **piece()),
                Part(static_mesh=mesh("/Game/P/Openings/SM_Glass_Sash", False), mobility="ComponentMobility.STATIC",
                     cast_shadow=True, visible=False, hidden_in_game=True, component_tags=[city_500.STATIC_LEAF_TAG],
                     **piece(materials=(GLASS,))),
                Part(static_mesh=mesh("/Game/P/SM_House_Glass", False), mobility="ComponentMobility.STATIC",
                     cast_shadow=True, component_tags=[city_500.FAR_GLASS_TAG], **piece(materials=(GLASS,))),
                Part(static_mesh=mesh("/Game/P/Meshes/Parts/SM_House_Merged_f1", True),
                     mobility="ComponentMobility.STATIC", cast_shadow=True,
                     component_tags=[city_500.PART_TAG, city_500.MERGED_TAG, "Plynth.Outside"], **piece())],
            "ChildActorComponent": [Part(child_actor=Leaf()),
                                    Part(child_actor=None, component_tags=[city_500.HOLDER_TAG])],
            "BPC_PlynthNearOpenings": [Switch(self)],
            "BPC_PlynthNearLights": [NearLights(self)],
            "LightComponent": [Light(cast_shadows=True, max_draw_distance=4000.0, visible=True, intensity=800.0),
                               Light(cast_shadows=False, max_draw_distance=0.0, visible=True, intensity=400.0)]}

    def get_components_by_class(self, cls):
        return list(self.parts.get(cls.__name__, []))

    def get_class(self):
        return self.cls

    def get_actor_location(self):
        return self.location

    def get_actor_bounds(self, only_colliding):
        return Vector(), Vector(*self.cls.extent)

    def set_actor_label(self, label):
        self.label = label

    def get_actor_label(self):
        return self.label

    def set_folder_path(self, path):
        self.folder = path

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


class VolumetricCloud:
    # The open world template's volumetric cloud, with its one cloud component.
    def __init__(self):
        self.cloud = Light(visible=True)
        self.props = {"tags": []}

    def get_components_by_class(self, cls):
        return [self.cloud] if cls.__name__ == "VolumetricCloudComponent" else []

    def get_class(self):
        return VolumetricCloud

    def get_editor_property(self, name):
        return self.props[name]


class Placed:
    # A camera or a sequence actor the package run places: a label, a folder and properties, a lens for the camera
    # and playback settings for the sequence actor.
    def __init__(self, cls, location, rotation):
        self.cls = cls
        self.location = location
        self.rotation = rotation
        self.label = ""
        self.folder = ""
        self.sequence = None
        self.props = {"tags": [], "camera_component": fake_unreal.Plain(), "playback_settings": fake_unreal.Plain()}

    def get_class(self):
        return self.cls

    def set_actor_label(self, label):
        self.label = label

    def set_folder_path(self, path):
        self.folder = path

    def set_sequence(self, sequence):
        self.sequence = sequence

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


class Channel:
    # One channel of a transform section, with its name and the keys put on it as (frame, value, interpolation).
    def __init__(self, name):
        self.props = {"channel_name": name}
        self.keys = []

    def get_editor_property(self, name):
        return self.props[name]

    def add_key(self, frame, value, sub_frame, unit, interpolation):
        self.keys.append((frame.args[0], value, interpolation))


class Section:
    # A section of a sequence track: its range, its channels when it moves a transform, and the camera, sub sequence
    # and shot name it may be given.
    def __init__(self, kind):
        self.kind = kind
        self.range = None
        self.values = {}
        names = ("Location.X", "Location.Y", "Location.Z", "Rotation.X", "Rotation.Y", "Rotation.Z", "Scale.X",
                 "Scale.Y", "Scale.Z")
        self.channels = [Channel(name) for name in names] if kind == "MovieScene3DTransformTrack" else []

    def set_range(self, start, end):
        self.range = (start, end)

    def get_all_channels(self):
        return list(self.channels)

    def set_camera_binding_id(self, value):
        self.values["camera"] = value

    def set_sequence(self, sequence):
        self.values["sequence"] = sequence

    def set_shot_display_name(self, name):
        self.values["shot_name"] = name


class Track:
    # A track of a sequence or of a binding, with its sections.
    def __init__(self, kind):
        self.kind = kind
        self.sections = []

    def add_section(self):
        self.sections.append(Section(self.kind))
        return self.sections[-1]


class Binding:
    # A binding of a sequence to an actor of the level, with its tracks.
    def __init__(self, actor):
        self.actor = actor
        self.tracks = []

    def add_track(self, cls):
        self.tracks.append(Track(cls.__name__))
        return self.tracks[-1]


class Sequence:
    # A level sequence asset: its path, rate, playback range, bindings and tracks.
    def __init__(self, path):
        self.path = path
        self.rate = None
        self.start = None
        self.end = None
        self.bindings = []
        self.tracks = []

    def get_name(self):
        return self.path.rsplit("/", 1)[-1]

    def set_display_rate(self, rate):
        self.rate = rate.args

    def set_playback_start(self, frame):
        self.start = frame

    def set_playback_end(self, frame):
        self.end = frame

    def add_possessable(self, actor):
        self.bindings.append(Binding(actor))
        return self.bindings[-1]

    def add_track(self, cls):
        self.tracks.append(Track(cls.__name__))
        return self.tracks[-1]

    def get_portable_binding_id(self, root, binding):
        return ("binding", root.path, self.bindings.index(binding))

    # Gives the tracks of one kind.
    def tracks_of(self, kind):
        return [track for track in self.tracks if track.kind == kind]


class Landscape:
    # A piece of the open world template's landscape. The template has the landscape and its streaming pieces.
    def __init__(self, guid):
        self.guid = guid

    def get_editor_property(self, name):
        return {"tags": []}[name]


class LandscapeStreamingProxy(Landscape):
    pass


class ActorDesc:
    # What World Partition knows of an actor of the level, loaded or not.
    def __init__(self, guid, native):
        self.values = {"guid": guid, "native_class": type("Class", (), {"get_name": lambda self: native})()}

    def get_editor_property(self, name):
        return self.values[name]


class StaticMeshActor:
    # A placed static mesh, as the flat ground is: its mesh, scale, label and properties.
    def __init__(self, location):
        self.location = location
        self.mesh = None
        self.scale = None
        self.label = ""
        self.props = {"tags": [], "static_mesh_component": self}

    def set_static_mesh(self, mesh):
        self.mesh = mesh

    def get_class(self):
        return StaticMeshActor

    def set_actor_scale3d(self, scale):
        self.scale = (scale.x, scale.y, scale.z)

    def set_actor_label(self, label):
        self.label = label

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


class PcgSettings(fake_unreal.Plain):
    # The settings of one node of a PCG graph.
    pass


class PcgGraph:
    # A PCG graph asset: its nodes' settings and its edges.
    def __init__(self, path):
        self.path = path
        self.nodes = []
        self.edges = []

    def add_node_of_type(self, cls):
        settings = PcgSettings(kind=cls.__name__)
        self.nodes.append(settings)
        return len(self.nodes) - 1, settings

    def add_edge(self, source, source_pin, target, target_pin):
        self.edges.append((source, source_pin, target, target_pin))
        return target


class PcgComponentNoGenerate:
    # The PCG component of a volume as Unreal Engine 5.9 gives it to scripts: without generate or generate_local, so the
    # PCG editor subsystem generates it. Generating hands the graph's spawns to the editor, which makes them a batch at
    # a time, as PCG does over several frames. short spawns only half of them.
    def __init__(self, editor):
        self.editor = editor
        self.props = {}
        self.graph = None
        self.cleaned = 0

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value

    def set_graph(self, graph):
        self.graph = graph

    def spawn(self):
        spawns = []
        for source, _, target, _ in self.graph.edges:
            points = self.graph.nodes[source].values["points_to_create"]
            spawner = self.graph.nodes[target].values
            for point in points:
                spawns.append((spawner["template_actor_class"], point.values["transform"],
                               list(spawner.get("tags_to_add_on_actors") or [])))
        if self.editor.pcg == "short":
            spawns = spawns[:len(spawns) // 2]
        self.editor.pcg_spawns.extend(spawns)

    def cleanup(self, remove_components):
        self.cleaned += 1


class PcgComponent(PcgComponentNoGenerate):
    # The PCG component of a volume as Unreal Engine 5.4 to 5.8 give it to scripts, with generate.
    def generate(self, force):
        self.spawn()


class PcgEditor:
    # The PCG editor subsystem of Unreal Engine 5.9: it generates a component and gives a record of the generation,
    # finished at once, with the error the editor's pcg_error holds.
    def __init__(self, editor):
        self.editor = editor
        self.runs = 0

    def execute_graph_instance(self, source):
        self.runs += 1
        if not self.editor.pcg_error:
            source.spawn()
        return Part(is_complete=True, error=self.editor.pcg_error)


class PcgVolume:
    # A PCG volume with its component.
    def __init__(self, editor, location):
        self.location = location
        self.label = ""
        self.folder = ""
        kind = PcgComponentNoGenerate if editor.pcg_api == "subsystem" else PcgComponent
        self.props = {"tags": [], "pcg_component": kind(editor)}

    def get_class(self):
        return PcgVolume

    def set_actor_label(self, label):
        self.label = label

    def set_folder_path(self, path):
        self.folder = path

    def get_editor_property(self, name):
        return self.props[name]

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value


CameraActor = type("CameraActor", (), {})
LevelSequenceActor = type("LevelSequenceActor", (), {})
LevelSequence = type("LevelSequence", (), {})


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
        self.destroyed_kinds = []
        self.cameras = []
        self.commands = []
        self.variables = {"r.HZBOcclusion": 0}
        self.levels = []
        self.saved = []
        self.loaded = []
        self.unloaded = {}
        self.load_requests = []
        self.reentered = 0
        self.simulating = False
        self.simulate_calls = 0
        self.ended = 0
        self.properties = {}
        self.csv = None
        self.pcg = "works"
        self.pcg_api = "component"
        self.pcg_error = ""
        self.pcg_editor = PcgEditor(self)
        self.pcg_spawns = []
        self.graphs = []
        self.sequences = []
        self.camera_at_command = []
        self.command_times = []
        self.ticks = 0
        self.frame_seconds = FRAME_SECONDS
        self.classes = {path: BlueprintClass(path.rsplit("_", 1)[-1], (600.0 + 300.0 * number, 500.0, 400.0))
                        for number, path in enumerate(BLUEPRINTS)}
        self.classes[city_500.OPENINGS_CLASS] = OPENINGS
        self.classes[city_500.NEAR_LIGHTS_CLASS] = NEAR_LIGHTS

    # Places an actor.
    def spawn_actor_from_class(self, cls, location, rotation):
        if cls is PcgVolume:
            if self.pcg == "missing":
                return None
            actor = PcgVolume(self, location)
        elif cls is StaticMeshActor:
            actor = StaticMeshActor(location)
        elif cls in (CameraActor, LevelSequenceActor):
            actor = Placed(cls, location, rotation)
        else:
            actor = Actor(cls, location, rotation)
        self.actors.append(actor)
        return actor

    # Lists the level's actors. PCG works between the frames, so each listing first lets it spawn its next batch.
    def get_all_level_actors(self):
        batch, self.pcg_spawns = self.pcg_spawns[:100], self.pcg_spawns[100:]
        for cls, transform, tags in batch:
            actor = Actor(cls, transform.location, transform.rotation)
            actor.props["tags"] += [str(tag) for tag in tags]
            self.actors.append(actor)
        return list(self.actors)

    # Makes an asset, as the asset tools do: a PCG graph or a level sequence.
    def create_asset(self, name, folder, cls, factory):
        if cls is LevelSequence:
            self.sequences.append(Sequence(folder + "/" + name))
            return self.sequences[-1]
        graph = PcgGraph(folder + "/" + name)
        self.graphs.append(graph)
        return graph

    def destroy_actor(self, actor):
        self.actors.remove(actor)
        self.destroyed += 1
        self.destroyed_kinds.append(type(actor).__name__)
        return True

    # Makes a level from a template. Like the open world template, it has a landscape and its streaming pieces, one of
    # them not loaded in the editor.
    def new_level_from_template(self, path, template):
        self.levels.append((path, template))
        self.actors.extend([Landscape("L"), LandscapeStreamingProxy("P1"), LandscapeStreamingProxy("P2"), VolumetricCloud()])
        self.unloaded = {"P3": LandscapeStreamingProxy("P3")}
        return True

    # What World Partition knows of the level's actors, loaded or not, as the engine gives it: a flag and a list.
    def get_actor_descs(self):
        found = [ActorDesc(actor.guid, type(actor).__name__) for actor in self.actors if isinstance(actor, Landscape)]
        found += [ActorDesc(guid, type(actor).__name__) for guid, actor in self.unloaded.items()]
        return True, found + [ActorDesc("C", "Actor")]

    def load_actors(self, guids):
        self.load_requests.append(list(guids))
        for guid in guids:
            if guid in self.unloaded:
                self.actors.append(self.unloaded.pop(guid))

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

    def get_game_world(self):
        return self if self.simulating else None

    def editor_play_simulate(self):
        self.simulate_calls += 1

    # The simulation starts a few frames after it is asked for, as in the engine.
    def is_in_play_in_editor(self):
        if self.simulate_calls and not self.simulating:
            self.simulating = self.ticks > 0
            return False
        return self.simulating

    def editor_request_end_play(self):
        self.ended += 1
        self.simulating = False

    # Saves a level. Like the engine's progress window, it draws a frame while it saves, which calls the tick callback.
    def save_map(self, world, path):
        self.saved.append(path)
        if self.callbacks:
            self.reentered += 1
            self.callbacks[1](self.frame_seconds)
        return True

    def save_dirty_packages(self, maps, content):
        self.saved.append("dirty")
        return True

    def load_map(self, path):
        self.loaded.append(path)
        return self

    def get_world_partition(self):
        return object()

    # Gives how many lights of the placed copies are shown now.
    def shown_lights(self):
        return sum(1 for actor in self.actors if isinstance(actor, Actor)
                   for light in actor.parts["LightComponent"] if light.props["visible"])

    # Runs a console command, writing the files the engine writes for a profile and a memory report. The lights pass of
    # the profile costs a little for each light shown.
    def execute_console_command(self, world, command):
        self.commands.append(command)
        name, _, value = command.partition(" ")
        if name in self.variables:
            self.variables[name] = int(value)
        self.camera_at_command.append(self.cameras[-1] if self.cameras else None)
        self.command_times.append(self.clock["now"])
        if command == "csvprofile start":
            folder = os.path.join(self.folder, "CSV")
            os.makedirs(folder, exist_ok=True)
            self.csv = os.path.join(folder, "Profile(%d).csv" % len(self.commands))
            with open(self.csv, "w", encoding="utf-8") as handle:
                handle.write(CSV_HEADER + "\n")
        elif command == "csvprofile stop":
            draws = 900 + 40 * len(self.actors)
            lights = 0.01 * self.shown_lights()
            with open(self.csv, "a", encoding="utf-8") as handle:
                for number in range(600):
                    handle.write("%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d,%.1f,%.1f,%.2f,%.2f,\n" % (
                        16.0 + number % 5, 9.0, 8.0, 3.0, 12.0 + number % 3, draws, draws * 300, 6100.0, 9000.0,
                        2.0 + number % 2, lights))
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
    names["PCGEditorSubsystem"] = type("PCGEditorSubsystem", (), {})
    subsystems[names["PCGEditorSubsystem"]] = editor.pcg_editor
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
        "find_object": lambda outer, path: defaults if path == city_500.SETTINGS_OBJECT or path in city_500.ENGINE_OBJECTS else None,
        "StaticMeshActor": StaticMeshActor,
        "CameraActor": CameraActor,
        "LevelSequenceActor": LevelSequenceActor,
        "LevelSequence": LevelSequence,
        "LevelSequenceFactoryNew": fake_unreal.Plain,
        "MovieScene3DTransformTrack": type("MovieScene3DTransformTrack", (), {}),
        "MovieSceneCameraCutTrack": type("MovieSceneCameraCutTrack", (), {}),
        "MovieSceneCinematicShotTrack": type("MovieSceneCinematicShotTrack", (), {}),
        "FrameRate": fake_unreal.Plain,
        "FrameNumber": fake_unreal.Plain,
        "SequenceTimeUnit": fake_unreal.EnumStandIn("SequenceTimeUnit"),
        "MovieSceneKeyInterpolation": fake_unreal.EnumStandIn("MovieSceneKeyInterpolation"),
        "VolumetricCloudComponent": type("VolumetricCloudComponent", (), {}),
        "PCGVolume": PcgVolume,
        "PCGPoint": fake_unreal.Plain,
        "PCGGraph": type("PCGGraph", (), {}),
        "PCGGraphFactory": fake_unreal.Plain,
        "PCGCreatePointsSettings": type("PCGCreatePointsSettings", (), {}),
        "PCGSpawnActorSettings": type("PCGSpawnActorSettings", (), {}),
        "PCGCoordinateSpace": fake_unreal.EnumStandIn("PCGCoordinateSpace"),
        "PCGSpawnActorOption": fake_unreal.EnumStandIn("PCGSpawnActorOption"),
        "PCGAttachOptions": fake_unreal.EnumStandIn("PCGAttachOptions"),
        "PCGComponentGenerationTrigger": fake_unreal.EnumStandIn("PCGComponentGenerationTrigger"),
        "AssetToolsHelpers": type("AssetToolsHelpers", (), {"get_asset_tools": staticmethod(lambda: editor)}),
        "WorldPartitionBlueprintLibrary": type("WorldPartition", (), {
            "get_data_layer_manager": staticmethod(lambda world: object()),
            "get_actor_descs": staticmethod(editor.get_actor_descs),
            "load_actors": staticmethod(editor.load_actors)}),
        "register_slate_post_tick_callback": register,
        "unregister_slate_post_tick_callback": unregister,
        "log_warning": lambda message: None,
        "Paths": type("Paths", (), {"profiling_dir": staticmethod(lambda: editor.folder),
                                    "convert_relative_path_to_full": staticmethod(lambda path: path)}),
        "SystemLibrary": type("SystemLibrary", (), {
            "execute_console_command": staticmethod(editor.execute_console_command),
            "get_console_variable_int_value": staticmethod(lambda name: editor.variables[name]),
            "get_console_variable_float_value": staticmethod(lambda name: float(editor.variables.get(name, 1.0)))}),
        "EditorAssetLibrary": type("EditorAssetLibrary", (), {"load_blueprint_class": staticmethod(editor.classes.get),
                                                              "load_asset": staticmethod(lambda path: path)}),
        "AutomationLibrary": type("AutomationLibrary", (), {"finish_loading_before_screenshot": staticmethod(lambda: None)}),
        "EditorLoadingAndSavingUtils": type("Saving", (), {"save_map": staticmethod(editor.save_map),
                                                           "save_dirty_packages": staticmethod(editor.save_dirty_packages),
                                                           "load_map": staticmethod(editor.load_map)}),
        "GameplayStatics": type("GameplayStatics", (), {
            "get_all_actors_with_tag": staticmethod(lambda world, tag: [
                actor for actor in editor.actors if tag in actor.get_editor_property("tags")][:120]),
            "get_all_actors_of_class": staticmethod(lambda world, cls: [object()] * 16)}),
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


# Runs the script against the stand-in until it ends or a frame limit is reached, and gives the editor. With stream on,
# the streaming session follows in the same stand-in, as the runner starts it after the HLOD build.
def drive(out, max_frames=200000, stream=False, **changes):
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder, stand_in(folder) as editor:
        settings = write_settings(out, **changes)
        entries = [city_500.run] + ([city_500.stream] if stream else [])
        for entry in entries:
            entry(settings)
            while editor.callbacks and editor.ticks < max_frames:
                editor.clock["now"] += editor.frame_seconds
                editor.ticks += 1
                editor.callbacks[1](editor.frame_seconds)
        return editor


# Runs the package session against the stand-in until it ends, and gives the editor.
def drive_package(out, max_frames=200000, **changes):
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder, stand_in(folder) as editor:
        city_500.package(write_settings(out, **changes))
        while editor.callbacks and editor.ticks < max_frames:
            editor.clock["now"] += editor.frame_seconds
            editor.ticks += 1
            editor.callbacks[1](editor.frame_seconds)
        return editor


# Writes the CSV profile a packaged game would write for a sequence: a few frames before the sequence starts, then each
# shot's frames with the shot's name as an event on its first frame, up to the stop shot, then the details row. The
# frame and GPU time grow with cost, a number for the scalability level.
def write_game_csv(path, sequence, cost=1.0, rate=60.0):
    header = "FrameTime,GameThreadTime,RenderThreadTime,GPUTime,RHI/DrawCalls,DrawCall/BeginOcclusionTests,PhysicalUsedMB,GPU/Basepass,GPU/Lumen,EVENTS"
    rows = ["%.2f,4.00,3.00,%.2f,5000,800,4100.0,1.00,2.00," % (40.0, 30.0)] * 5
    for shot in sequence["shots"]:
        frames = max(1, int(round((shot["end_s"] - shot["start_s"]) * rate)))
        warm = shot["name"].startswith("PlynthWarm")
        for number in range(frames):
            event = "%s##%.6f" % (shot["name"], 0.0021) if number == 0 else ""
            frame = (9.0 if warm else 7.0) * cost + (number % 3) * 0.1
            rows.append("%.2f,4.00,3.50,%.2f,%d,%d,4200.0,%.2f,%.2f,%s" % (
                frame, frame - 1.0, 6000, 900, 1.5 * cost, 2.5 * cost, event))
            if shot["name"] == sequence["stop_shot"]:
                break
        if shot["name"] == sequence["stop_shot"]:
            break
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(header + "\n" + "\n".join(rows) + "\n[HasHeaderRowAtEnd],1,[platform],Windows\n" + header + "\n")
    return path


# Reads the result file of a run, city.json or stream.json.
def read_result(out, name="city.json"):
    with open(os.path.join(out, name), "r", encoding="utf-8") as handle:
        return json.load(handle)


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["package"]):
        print("Usage: python -I fake_city_500.py <output folder> [package]")
        sys.exit(2)
    target = os.path.abspath(sys.argv[1])
    if sys.argv[2:] == ["package"]:
        # The package session, then the profiles two passes of the packaged game would write, Epic and a lower level.
        ran = drive_package(target)
        built = read_result(target, "package.json")
        games = os.path.join(target, "fake-game")
        os.makedirs(games, exist_ok=True)
        if built["ok"]:
            write_game_csv(os.path.join(games, "epic.csv"), built["sequence"], cost=1.0)
            write_game_csv(os.path.join(games, "lower.csv"), built["sequence"], cost=0.7)
        print("%s after %d frames: %d copies placed, sequence of %s s" % (
            "ok" if built["ok"] else "failed: %s" % built["error"], ran.ticks, built.get("placed", 0),
            (built.get("sequence") or {}).get("seconds")))
        sys.exit(0 if built["ok"] else 1)
    ran = drive(target, stream=True)
    result = read_result(target)
    streamed = read_result(target, "stream.json")
    print("%s after %d frames: %d copies placed; streaming %s" % (
        "ok" if result["ok"] else "failed: %s" % result["error"], ran.ticks, result.get("placed", 0),
        "ok" if streamed["ok"] else "failed: %s" % streamed["error"]))
    sys.exit(0 if result["ok"] and streamed["ok"] else 1)
