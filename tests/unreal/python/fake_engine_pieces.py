import contextlib
import copy
import sys
import types

import fake_unreal


class Props:
    # Holds named properties and hands out a fresh holder for a name nobody set, like an engine object whose
    # members are objects themselves.
    def __init__(self, **values):
        self.__dict__["_values"] = dict(values)

    # Sets a property.
    def set_editor_property(self, name, value, notify=None):
        self._values[name] = value

    # Accepts a material for a slot.
    def set_material(self, slot, material):
        self._values["material_%d" % slot] = material

    # Returns a property, making an empty holder the first time.
    def get_editor_property(self, name):
        if name not in self._values:
            self._values[name] = Props()
        return self._values[name]


class Vector:
    # Holds three numbers.
    def __init__(self, x=0.0, y=0.0, z=0.0):
        self.x, self.y, self.z = x, y, z

    # Returns the numbers as a list.
    def as_list(self):
        return [self.x, self.y, self.z]


class Rotator:
    # Holds pitch, yaw and roll.
    def __init__(self, roll=0.0, pitch=0.0, yaw=0.0):
        self.roll, self.pitch, self.yaw = roll, pitch, yaw


class Name(str):
    # A name is text here.
    pass


class Transform:
    # Moves a point by a place.
    def __init__(self, location=None):
        self.location = location or Vector()

    # Returns the point moved by the place.
    def transform_location(self, point):
        return Vector(point.x + self.location.x, point.y + self.location.y, point.z + self.location.z)


class Asset:
    # An asset with a name and its metadata tags.
    def __init__(self, name):
        self.name = name
        self.tags = {}

    # Returns the asset's name.
    def get_name(self):
        return self.name


class StaticMesh(Asset):
    # A static mesh with a size and the number of collision shapes it has.
    def __init__(self, name, collision=1):
        super().__init__(name)
        self.collision = collision
        self.size = (100.0, 100.0, 200.0)

    # Returns the box of the mesh.
    def get_bounding_box(self):
        box = Props()
        box.min = Vector(0.0, 0.0, 0.0)
        box.max = Vector(*self.size)
        return box

    # Returns the material slots, which are empty here.
    def get_editor_property(self, name):
        return []


class Blueprint(Asset):
    # A Blueprint asset that remembers its components.
    def __init__(self, name):
        super().__init__(name)
        self.components = []


class BlueprintClass:
    # The class a Blueprint makes.
    def __init__(self, blueprint):
        self.blueprint = blueprint

    # Two loads of one Blueprint's class are the same class.
    def __eq__(self, other):
        return isinstance(other, BlueprintClass) and other.blueprint is self.blueprint

    def __hash__(self):
        return id(self.blueprint)


class ConstrainComponentPropName:
    # The constraint's name of a component. As in UE 5.8 it takes no values when it is made; the name is set after.
    def __init__(self, *args, **kwargs):
        if args or kwargs:
            raise TypeError("call() takes at most 0 arguments (%d given)" % (len(args) + len(kwargs)))
        self.values = {"component_name": "None"}

    # Sets a property.
    def set_editor_property(self, name, value, notify=None):
        self.values[name] = value

    # Returns a property.
    def get_editor_property(self, name):
        return self.values[name]


class Component(Props):
    # A component that records the calls made on it.
    kind = "component"

    # Starts with no calls.
    def __init__(self, name=""):
        super().__init__()
        self.__dict__["name"] = name
        self.__dict__["calls"] = []
        self.__dict__["mesh"] = None

    # Returns the name, as a template's object name.
    def get_name(self):
        return self.name


class MeshComponent(Component):
    kind = "mesh"

    # Remembers the mesh.
    def set_static_mesh(self, mesh):
        self.__dict__["mesh"] = mesh

    # Remembers the collision profile.
    def set_collision_profile_name(self, name):
        self.calls.append(("set_collision_profile_name", name))

    # Returns the body settings the first time as a holder.
    def get_editor_property(self, name):
        if name == "static_mesh":
            return self.mesh
        return super().get_editor_property(name)


class ConstraintComponent(Component):
    kind = "constraint"

    # Remembers a call.
    def __getattr__(self, name):
        if name.startswith("set_") and name.endswith("_limit"):
            return lambda *args: self.calls.append((name, args))
        raise AttributeError(name)


class Actor(Props):
    # An actor in the level with a label, tags and components.
    def __init__(self, actor_class, location, rotation):
        super().__init__()
        self.__dict__["actor_class"] = actor_class
        self.__dict__["label"] = ""
        self.__dict__["tags"] = []
        self.__dict__["folder"] = None
        self.__dict__["location"] = location
        self.__dict__["rotation"] = rotation
        self.__dict__["parent"] = None
        self.__dict__["components"] = []

    # Returns the label.
    def get_actor_label(self):
        return self.label

    # Sets the label.
    def set_actor_label(self, label):
        self.__dict__["label"] = label

    # Sets the tags, which an actor holds as an attribute.
    def set_editor_property(self, name, value, notify=None):
        if name == "tags":
            self.__dict__["tags"] = list(value)
        else:
            super().set_editor_property(name, value)

    # Remembers the outliner folder.
    def set_folder_path(self, folder):
        self.__dict__["folder"] = folder

    # Returns the class the actor was made from.
    def get_class(self):
        return self.actor_class

    # Returns the place.
    def get_actor_location(self):
        return self.location

    # Returns the components of a kind of class.
    def get_components_by_class(self, component_class):
        return [c for c in self.components if isinstance(c, component_class)]

    # Returns the place.
    def get_actor_transform(self):
        return Transform(self.location)

    # Returns the turn.
    def get_actor_rotation(self):
        return self.rotation

    # Remembers the size.
    def set_actor_scale3d(self, scale):
        self.__dict__["scale"] = scale

    # Remembers what the actor hangs on.
    def attach_to_actor(self, parent, *rest):
        self.__dict__["parent"] = parent


class World:
    # The open editor: the assets, the actors, the level and what was said in the log.
    def __init__(self):
        self.assets = {}
        self.directories = set()
        self.actors = []
        self.level = "/Game/Untitled"
        self.levels_saved = []
        self.dirty_maps = []
        self.warnings = []
        self.blueprint_error = None
        self.new_level_works = True


class AssetSubsystem:
    # The asset part of the editor.
    def __init__(self, world):
        self.world = world

    # Says whether an asset is there.
    def does_asset_exist(self, path):
        return path in self.world.assets

    # Returns an asset.
    def load_asset(self, path):
        return self.world.assets[path]

    # Says whether a folder is there.
    def does_directory_exist(self, path):
        return path in self.world.directories or any(p.startswith(path + "/") for p in self.world.assets)

    # Makes a folder.
    def make_directory(self, path):
        self.world.directories.add(path)

    # Lists the assets under a folder.
    def list_assets(self, path, recursive, include_folders):
        return [p for p in sorted(self.world.assets) if p.startswith(path + "/")]

    # Moves an asset to a new path and name.
    def rename_asset(self, source, destination):
        asset = self.world.assets.pop(source, None)
        if asset is None or destination in self.world.assets:
            return False
        asset.name = destination.rsplit("/", 1)[-1]
        self.world.assets[destination] = asset
        return True

    # Deletes an asset.
    def delete_asset(self, path):
        self.world.assets.pop(path, None)
        return True

    # Deletes a folder.
    def delete_directory(self, path):
        self.world.directories.discard(path)

    # Returns a metadata tag.
    def get_metadata_tag(self, asset, tag):
        return asset.tags.get(tag, "")

    # Sets a metadata tag.
    def set_metadata_tag(self, asset, tag, value):
        asset.tags[tag] = value

    # Pretends to save a folder.
    def save_directory(self, path, only_dirty, recursive):
        return True


class ActorSubsystem:
    # The actor part of the editor.
    def __init__(self, world):
        self.world = world

    # Returns every actor of the level.
    def get_all_level_actors(self):
        return list(self.world.actors)

    # Makes an actor of a class. A Blueprint class gets the Blueprint's components.
    def spawn_actor_from_class(self, actor_class, location, rotation):
        actor = Actor(actor_class, location, rotation)
        if isinstance(actor_class, BlueprintClass):
            for template in actor_class.blueprint.components:
                made = type(template)(template.name)
                made.__dict__["_values"] = copy.deepcopy(template._values)
                actor.components.append(made)
        self.world.actors.append(actor)
        return actor

    # Makes a mesh actor.
    def spawn_actor_from_object(self, asset, location, rotation):
        actor = Actor(MeshComponent, location, rotation)
        component = MeshComponent("StaticMeshComponent0")
        component.set_static_mesh(asset)
        actor.components.append(component)
        self.world.actors.append(actor)
        return actor

    # Removes an actor.
    def destroy_actor(self, actor):
        self.world.actors.remove(actor)


class LevelSubsystem:
    # The level part of the editor.
    def __init__(self, world):
        self.world = world

    # Makes and opens a level.
    def new_level(self, path):
        if not self.world.new_level_works:
            return False
        self.world.level = path
        self.world.assets[path] = Asset(path.rsplit("/", 1)[-1])
        self.world.actors = []
        return True

    # Opens a level that is there.
    def load_level(self, path):
        self.world.level = path
        return True

    # Records a save of the open level.
    def save_current_level(self):
        self.world.levels_saved.append(self.world.level)
        return True


class UnrealEditorSubsystem:
    # The part of the editor that says which level is open.
    def __init__(self, world):
        self.world = world

    # Returns the open level.
    def get_editor_world(self):
        level = self.world.level
        return types.SimpleNamespace(get_path_name=lambda: level + "." + level.rsplit("/", 1)[-1])


class MeshTools:
    # The static mesh part of the editor.
    def __init__(self, world):
        self.world = world

    # Returns how many simple shapes a mesh has.
    def get_simple_collision_count(self, mesh):
        return mesh.collision

    # Returns how many convex shapes a mesh has.
    def get_convex_collision_count(self, mesh):
        return 0


class SubobjectSubsystem:
    # The part of the editor that adds components to a Blueprint.
    def __init__(self, world):
        self.world = world

    # Returns the handles of a Blueprint's components, the root first.
    def k2_gather_subobject_data_for_blueprint(self, blueprint):
        return [types.SimpleNamespace(component=None, blueprint=blueprint)] + [
            types.SimpleNamespace(component=component, blueprint=blueprint) for component in blueprint.components]

    # Adds a component and returns its handle and the reason it failed, if it did.
    def add_new_subobject(self, params):
        if self.world.blueprint_error:
            raise RuntimeError(self.world.blueprint_error)
        component = {"MeshComponent": MeshComponent, "ConstraintComponent": ConstraintComponent}[
            params.new_class.__name__]("")
        params.blueprint_context.components.append(component)
        return types.SimpleNamespace(component=component, blueprint=params.blueprint_context), ""

    # Names a component.
    def rename_subobject(self, handle, name):
        handle.component.__dict__["name"] = name


class SubobjectLibrary:
    # Reads handles.
    @staticmethod
    def is_handle_valid(handle):
        return handle is not None

    # Returns the data of a handle, which is the handle itself here.
    @staticmethod
    def get_data(handle):
        return handle

    # Returns the component of the data.
    @staticmethod
    def get_object(data):
        return data.component


class Factory:
    # Takes the settings a factory takes.
    def set_editor_property(self, name, value, notify=None):
        pass


class AssetTools:
    # Makes assets.
    def __init__(self, world):
        self.world = world

    # Makes a Blueprint asset in a folder.
    def create_asset(self, name, folder, asset_class, factory):
        if self.world.blueprint_error == "create":
            return None
        asset = Blueprint(name)
        self.world.assets[folder + "/" + name] = asset
        return asset


class AssetToolsHelpers:
    # Returns the tools of the world being tested.
    @staticmethod
    def get_asset_tools():
        return AssetTools(CURRENT["world"])


class EditorAssetLibrary:
    # Returns the class of a Blueprint.
    @staticmethod
    def load_blueprint_class(path):
        asset = CURRENT["world"].assets.get(path)
        return BlueprintClass(asset) if isinstance(asset, Blueprint) else None


class LoadingUtils:
    # Returns the maps with changes not saved.
    @staticmethod
    def get_dirty_map_packages():
        return [types.SimpleNamespace(get_name=lambda name=name: name) for name in CURRENT["world"].dirty_maps]

    # Opens an empty level that is not saved.
    @staticmethod
    def new_blank_map(save_existing):
        CURRENT["world"].level = "/Temp/Untitled_1"
        CURRENT["world"].actors = []


class ScopedEditorTransaction:
    # An undo step that does nothing here.
    def __init__(self, description):
        self.description = description

    # Starts the step.
    def __enter__(self):
        return self

    # Ends the step.
    def __exit__(self, *rest):
        return False


CURRENT = {}
LOOKUP = {}


# Returns the editor part for a class of the engine, for the world being tested.
def get_editor_subsystem(subsystem_class):
    return LOOKUP[subsystem_class](CURRENT["world"])


# Adds the classes and functions the module's steps use to a stand-in engine module.
def fill(module):
    module.Vector, module.Rotator, module.Name, module.Transform = Vector, Rotator, Name, Transform
    module.StaticMesh, module.Blueprint = StaticMesh, Blueprint
    module.StaticMeshComponent, module.PhysicsConstraintComponent = MeshComponent, ConstraintComponent
    module.MeshComponent, module.ConstraintComponent = MeshComponent, ConstraintComponent
    module.Actor = Actor
    module.ScopedEditorTransaction = ScopedEditorTransaction
    module.AttachmentRule = fake_unreal.EnumStandIn("AttachmentRule")
    module.BlueprintFactory = Factory
    module.AssetToolsHelpers = AssetToolsHelpers
    module.EditorAssetLibrary = EditorAssetLibrary
    module.EditorLoadingAndSavingUtils = LoadingUtils
    module.SubobjectDataBlueprintFunctionLibrary = SubobjectLibrary
    module.BlueprintEditorLibrary = type("BlueprintEditorLibrary", (), {"compile_blueprint": staticmethod(lambda b: None)})
    module.AddNewSubobjectParams = lambda **kwargs: types.SimpleNamespace(**kwargs)
    module.ConstrainComponentPropName = ConstrainComponentPropName
    for name in ("EditorAssetSubsystem", "EditorActorSubsystem", "UnrealEditorSubsystem", "StaticMeshEditorSubsystem",
                 "LevelEditorSubsystem", "SubobjectDataSubsystem"):
        setattr(module, name, type(name, (), {}))
    LOOKUP.update({module.EditorAssetSubsystem: AssetSubsystem, module.EditorActorSubsystem: ActorSubsystem,
                   module.StaticMeshEditorSubsystem: MeshTools, module.LevelEditorSubsystem: LevelSubsystem,
                   module.SubobjectDataSubsystem: SubobjectSubsystem,
                   module.UnrealEditorSubsystem: UnrealEditorSubsystem})
    module.get_editor_subsystem = get_editor_subsystem
    module.get_engine_subsystem = get_editor_subsystem
    module.log = lambda message: None
    module.log_warning = lambda message: CURRENT["world"].warnings.append(message)
    for name in ("LinearConstraintMotion", "AngularConstraintMotion", "ComponentMobility",
                 "DynamicGlobalIlluminationMethod", "ReflectionMethod"):
        setattr(module, name, fake_unreal.EnumStandIn(name))
    module.SkyAtmosphere = type("SkyAtmosphere", (), {})
    return module


# Makes the stand-in engine and points every loaded module of the Plynth module at it for a block, then puts
# them back and takes out what it added to the stand-in. Yields the world to test against.
@contextlib.contextmanager
def installed():
    module = sys.modules.get("unreal") or fake_unreal.install()
    before = dict(module.__dict__)
    lookup = dict(LOOKUP)
    fill(module)
    world = World()
    CURRENT["world"] = world
    saved = {}
    for name, loaded in list(sys.modules.items()):
        if name.startswith("plynth_unreal") and loaded is not None and hasattr(loaded, "unreal"):
            saved[name] = loaded.unreal
            loaded.unreal = module
    try:
        yield world
    finally:
        for name, old in saved.items():
            sys.modules[name].unreal = old
        for name in [name for name in module.__dict__ if name not in before]:
            del module.__dict__[name]
        module.__dict__.update(before)
        LOOKUP.clear()
        LOOKUP.update(lookup)
        CURRENT.clear()
