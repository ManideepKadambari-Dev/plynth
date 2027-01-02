import copy
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import assembly, components, older_job, ue  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal.checks import blueprint as blueprint_check, lights as lights_check  # noqa: E402
from plynth_unreal.checks import placements as placements_check  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import blueprint as step  # noqa: E402
from plynth_unreal.steps import exterior_blueprint as exterior_step  # noqa: E402
from plynth_unreal.checks import exterior as exterior_check  # noqa: E402

CONTENT = "/Game/Plynth/Square"


class Template:
    # A component template that remembers its properties and its instances.
    def __init__(self, class_name):
        self.class_name = class_name
        self.props = {"component_tags": []}
        self.instances = []
        self.color = None
        self.points = None

    def set_editor_property(self, name, value, notify=None):
        self.props[name] = value
        if name == "child_actor_class":
            self.props["child_actor_template"] = ChildActor(value)

    def get_editor_property(self, name):
        if name not in self.props:
            raise AttributeError(name)
        return self.props[name]

    def get_name(self):
        return self.class_name

    def set_collision_enabled(self, value):
        self.props["collision"] = value

    def clear_instances(self):
        self.instances = []

    def add_instances(self, transforms, return_indices):
        self.instances += list(transforms)

    def get_instance_count(self):
        return len(self.instances)

    def set_light_color(self, color, update):
        self.color = color.values

    def set_spline_points(self, points, space, update):
        self.points = points

    def set_closed_loop(self, closed, update):
        self.props["closed"] = closed


class ChildActor:
    # The actor a child actor component makes, with the variables of Plynth's door class when its class is that
    # one and none for any other class.
    def __init__(self, actor_class):
        door = getattr(getattr(actor_class, "blueprint", None), "name", "") == "BP_PlynthDoor"
        self.props = dict((name, None) for name in gc.opening_data("x", 90.0, "o", [])) if door else {}

    def set_editor_property(self, name, value, notify=None):
        if name not in self.props:
            raise AttributeError(name)
        self.props[name] = value

    def get_editor_property(self, name):
        if name not in self.props:
            raise AttributeError(name)
        return self.props[name]


class Handle:
    # A component of a fake Blueprint: its name, template and parent.
    def __init__(self, name, template, parent=None):
        self.name, self.template, self.parent = name, template, parent


class Blueprint:
    # A Blueprint asset that holds its components, the first one being the actor's root.
    def __init__(self, name):
        self.name = name
        self.handles = [Handle("DefaultSceneRoot", Template("SceneComponent"))]
        self.compiles = 0
        self.default_tags = []

    def get_name(self):
        return self.name


class ActorClass:
    # The class a Blueprint makes.
    def __init__(self, blueprint):
        self.blueprint = blueprint

    def __eq__(self, other):
        return isinstance(other, ActorClass) and other.blueprint is self.blueprint

    def __hash__(self):
        return id(self.blueprint)


class Default:
    # The default object of a Blueprint's class, holding its actor tags.
    def __init__(self, blueprint):
        self.blueprint = blueprint

    def get_editor_property(self, name):
        return self.blueprint.default_tags

    def set_editor_property(self, name, value, notify=None):
        self.blueprint.default_tags = list(value)


class Actor:
    # A placed copy of a class.
    def __init__(self, actor_class):
        self.actor_class = actor_class
        self.label = ""
        self.tags = []
        self.folder = None

    def get_class(self):
        return self.actor_class

    def set_actor_label(self, label):
        self.label = label

    def get_actor_label(self):
        return self.label

    def get_editor_property(self, name):
        return self.tags

    def set_editor_property(self, name, value, notify=None):
        self.tags = list(value)

    def set_folder_path(self, path):
        self.folder = path


class Editor:
    # The fake editor: assets by package path, the open level and the subobject calls.
    def __init__(self):
        self.assets = {}
        self.actors = []
        self.removed = []

    def asset_tools(self):
        editor = self

        class Tools:
            def create_asset(self, name, folder, cls, factory):
                made = Blueprint(name)
                editor.assets[folder + "/" + name] = made
                return made
        return Tools()

    def rename_asset(self, old, new):
        self.assets[new] = self.assets.pop(old)
        return True

    def gather(self, blueprint):
        return list(blueprint.handles)

    def add(self, params):
        values = params.values
        blueprint = values["blueprint_context"]
        handle = Handle("New", Template(values["new_class"].__name__), values["parent_handle"])
        blueprint.handles.append(handle)
        return handle, ""

    def delete(self, context, handle, blueprint):
        blueprint.handles.remove(handle)
        self.removed.append(handle.name)
        return 1

    def load_class(self, path):
        found = self.assets.get(path)
        return ActorClass(found) if isinstance(found, Blueprint) else None

    def spawn(self, actor_class, location, rotation):
        actor = Actor(actor_class)
        actor.tags = list(actor_class.blueprint.default_tags)
        self.actors.append(actor)
        return actor


class Library:
    # The subobject data library: a handle is its own data.
    @staticmethod
    def get_data(handle):
        return handle

    @staticmethod
    def get_object(data):
        return data.template

    @staticmethod
    def get_variable_name(data):
        return data.name

    @staticmethod
    def is_handle_valid(handle):
        return handle is not None


def mesh_spec(name, mesh="/Game/Plynth/Square/Meshes/SM_Square", group="shell"):
    return bp.spec(name, "mesh", group, mesh=mesh, materials=[])


class PlanTests(unittest.TestCase):
    # Names keep letters, digits and underscores, and long names stay apart.
    def test_component_names(self):
        self.assertEqual(bp.component_name("Door o1-Leaf"), "Door_o1_Leaf")
        self.assertEqual(bp.component_name("3rd"), "P_3rd")
        long_a, long_b = bp.component_name("A" * 200), bp.component_name("A" * 199 + "B")
        self.assertLessEqual(len(long_a), bp.NAME_LIMIT)
        self.assertNotEqual(long_a, long_b)

    # The same values give the same fingerprint; a moved instance gives another.
    def test_hash_follows_values(self):
        one = bp.spec("Inst", "instanced", "shell", mesh="/Game/A", instances=[bp.transform([1.0, 2.0, 3.0])])
        same = bp.spec("Inst", "instanced", "shell", mesh="/Game/A", instances=[bp.transform([1.00001, 2.0, 3.0])])
        moved = bp.spec("Inst", "instanced", "shell", mesh="/Game/A", instances=[bp.transform([1.0, 2.0, 4.0])])
        self.assertEqual(bp.spec_hash(one), bp.spec_hash(same))
        self.assertNotEqual(bp.spec_hash(one), bp.spec_hash(moved))

    # New paint under the same slot key gives the slot another material instance, so the part counts as changed.
    def test_new_paint_changes_the_part(self):
        from plynth_unreal import kept
        from plynth_unreal.steps import blueprint as step
        ctx = mock.Mock(instances=kept.Assets({"Wall@copy0": kept.Kept("/Game/M/MI_Wall_Copy_1")}))
        item = bp.spec("Shell", "mesh", "shell", mesh="/Game/A", materials=["Wall@copy0", ""])
        step.note_shown(ctx, [item])
        self.assertEqual(item["values"]["shown"], ["/Game/M/MI_Wall_Copy_1", ""])
        before = bp.spec_hash(item)
        step.note_shown(ctx, [item])
        self.assertEqual(bp.spec_hash(item), before)
        ctx.instances["Wall@copy0"] = kept.Kept("/Game/M/MI_Wall_Copy_2")
        step.note_shown(ctx, [item])
        self.assertNotEqual(bp.spec_hash(item), before)

    # An unknown kind, group or light type is refused.
    def test_spec_refuses_unknown_values(self):
        with self.assertRaises(ValueError):
            bp.spec("X", "cloud", "shell")
        with self.assertRaises(ValueError):
            bp.spec("X", "mesh", "garden")
        with self.assertRaises(ValueError):
            bp.spec("X", "light", "props", light="laser")

    # The diff keeps equal components, writes changed ones, adds new ones, removes gone ones of the groups sent,
    # never touches the user's own, and remakes one whose class changed. A component of a group the send leaves out
    # is neither added nor changed, and one there is kept.
    def test_diff(self):
        keep = mesh_spec("Keep")
        change = mesh_spec("Change")
        light = bp.spec("Lamp", "light", "props", light="spot", lumens=1.0, color=[1, 1, 1], radius=1.0, shadows=True,
                        outer=30.0, inner=20.0)
        old_change = mesh_spec("Change", mesh="/Game/Plynth/Square/Meshes/Old")
        old_lamp = bp.spec("Lamp", "light", "props", light="point", lumens=1.0, color=[1, 1, 1], radius=1.0,
                           shadows=True)
        existing = {
            "Keep": bp.read_tags(bp.spec_tags(keep)),
            "Change": bp.read_tags(bp.spec_tags(old_change)),
            "Lamp": bp.read_tags(bp.spec_tags(old_lamp)),
            "GoneShell": bp.read_tags(bp.spec_tags(mesh_spec("GoneShell"))),
            "GoneProp": bp.read_tags(bp.spec_tags(mesh_spec("GoneProp", group="props"))),
            "UsersOwn": bp.read_tags(["Mine"]),
            "Root": bp.read_tags([bp.MADE_TAG]),
        }
        plan = bp.diff(existing, [keep, change, light, mesh_spec("New")], {"shell", "props"})
        self.assertEqual([item["name"] for item in plan["add"]], ["Lamp", "New"])
        self.assertEqual([item["name"] for item in plan["change"]], ["Change"])
        self.assertEqual(sorted(plan["remove"]), ["GoneProp", "GoneShell", "Lamp"])
        self.assertNotIn("UsersOwn", plan["keep"] + plan["remove"])
        self.assertTrue(bp.changes_anything(plan))
        shell_only = bp.diff(existing, [keep, change, light, mesh_spec("New")], {"shell"})
        self.assertEqual([item["name"] for item in shell_only["add"]], ["New"])
        self.assertEqual(sorted(shell_only["remove"]), ["GoneShell"])
        self.assertIn("GoneProp", shell_only["keep"])
        self.assertIn("Lamp", shell_only["keep"])

    # A planned name the user already uses is blocked, and a name planned twice is refused.
    def test_diff_blocks_and_refuses(self):
        plan = bp.diff({"Wall": bp.read_tags([])}, [mesh_spec("Wall")], {"shell"})
        self.assertEqual([item["name"] for item in plan["blocked"]], ["Wall"])
        self.assertFalse(bp.changes_anything(plan))
        with self.assertRaises(ValueError):
            bp.diff({}, [mesh_spec("Wall"), mesh_spec("wall")], {"shell"})

    # The send picks the groups: all, the shell or the parts, and the new form's three switches.
    def test_groups(self):
        self.assertEqual(assembly.groups_of({"send": "all"}), {"shell", "openings", "props"})
        self.assertEqual(assembly.groups_of({"send": "shell"}), {"shell"})
        self.assertEqual(assembly.groups_of({"send": "parts"}), {"openings", "props"})
        self.assertEqual(assembly.groups_of({"send": {"shell": False, "openings": True, "props": False}}),
                         {"openings"})


# Returns an assembly document with a mesh, a kit piece placed twice, a door, a light, a footprint and a marker.
def make_assembly():
    return {"format": "plynth-export-assembly", "version": 1, "building": "Square",
            "meshes": [{"id": "shell_f1", "role": "shell", "asset": "SM_Square_Shell_f1", "folder": "Meshes/Shell"},
                       {"id": "kit:wall", "role": "kit", "asset": "SM_Kit_Wall_300x300x20_a1b2c3d4e5f6", "folder": "Wall"},
                       {"id": "leaf_o3", "role": "opening", "asset": "SM_Square_Leaf_o3", "folder": "Meshes/Openings"}],
            "components": [
                {"name": "Shell_f1", "kind": "mesh", "mesh": "shell_f1", "materials": ["brick"], "group": "shell",
                 "transform": {"location": [0, 0, 0]}},
                {"name": "Kit_Wall_0", "kind": "instanced", "mesh": "kit:wall", "materials": ["brick"], "group": "shell",
                 "instances": [{"transform": {"location": [1, 2, 0], "rotation_z_degrees": 90}},
                               {"transform": {"location": [4, 2, 0]}}]},
                {"name": "Door_o3", "kind": "door", "opening": "o3", "leaf_mesh": "leaf_o3", "hinge": [1, 2, 0],
                 "open_angle": 90, "group": "openings", "tags": ["Plynth.Door", "Room:r1", "Room.Kitchen", "Room:Outside"],
                 "transform": {"location": [1, 2, 0]}},
                {"name": "Light_l4", "kind": "light", "light": "point", "intensity_lm": 800, "color": [1, 0.9, 0.8],
                 "radius": 6, "cast_shadows": True, "group": "props", "transform": {"location": [2, 2, 2.5]},
                 "tags": ["Plynth.Light", "Room:r1", "Room.Kitchen"]},
                {"name": "Footprint", "kind": "spline", "points": [[0, 0, 0], [5, 0, 0], [5, 4, 0]], "closed": True,
                 "tags": ["PCG.Footprint"], "group": "shell"},
                {"name": "FrontDoor", "kind": "marker", "transform": {"location": [1, 0, 0]}, "tags": ["PCG.FrontDoor"],
                 "group": "shell"}]}


class AssemblyTests(unittest.TestCase):
    def job(self):
        return {"content_path": CONTENT, "kit": {"content_path": "/Game/Plynth/Kit"}, "blueprint": {
            "name": "BP_Square", "route": "blueprint", "classes": {"door": None, "window": None, "light": None}}}

    # Every assembly component kind becomes its spec, kit pieces come from the shared kit folder, places go to
    # centimetres with Y mirrored, a door is a copy of Plynth's door class with its leaf mesh, angle and rooms, and
    # the lights get the building's light switch.
    def test_from_assembly(self):
        specs, pieces = assembly.from_assembly(self.job(), make_assembly(), "Square")
        named = dict((item["name"], item) for item in specs)
        self.assertEqual(named["Shell_f1"]["values"]["mesh"], CONTENT + "/Meshes/Shell/SM_Square_Shell_f1")
        kit = named["Kit_Wall_0"]["values"]
        self.assertEqual(kit["mesh"], "/Game/Plynth/Kit/Wall/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6_c3")
        self.assertEqual(kit["instances"][0]["location"], [100.0, -200.0, 0.0])
        self.assertAlmostEqual(kit["instances"][0]["rotation"][1], -90.0)
        self.assertEqual(kit["materials"], ["brick"])
        door = named["Door_o3"]
        self.assertEqual(door["kind"], "child")
        self.assertEqual(door["values"]["actor_class"], "/Game/Plynth/Classes/BP_PlynthDoor")
        self.assertEqual(door["values"]["transform"]["location"], [100.0, -200.0, 0.0])
        self.assertEqual(door["values"]["data"], {"LeafMesh": CONTENT + "/Meshes/Openings/SM_Square_Leaf_o3",
                                                  "OpenAngle": -90.0, "Opening": "o3", "RoomFront": "r1",
                                                  "RoomBack": "Outside"})
        self.assertEqual(door["values"]["tags"], ["Plynth.Door", "Room:r1", "Room.Kitchen", "Room:Outside"])
        self.assertEqual(pieces, [])
        self.assertEqual(named["LightSwitch"]["kind"], "switch")
        self.assertEqual(named["LightSwitch"]["values"]["component_class"], "/Game/Plynth/Classes/BPC_PlynthLightSwitch")
        self.assertEqual(named["Light_l4"]["values"]["tags"], ["Plynth.Light", "Room:r1", "Room.Kitchen"])
        light = named["Light_l4"]["values"]
        self.assertEqual((light["light"], light["lumens"], light["radius"]), ("point", 800.0, 600.0))
        self.assertEqual(named["Footprint"]["values"]["points"][2], [500.0, -400.0, 0.0])
        self.assertEqual(named["FrontDoor"]["values"]["tags"], ["PCG.FrontDoor"])

    # The user's own door class is placed in place of Plynth's with the same place and values, and no piece
    # Blueprint is made for it.
    def test_user_door_class(self):
        job = self.job()
        job["blueprint"]["classes"]["door"] = "/Game/MyDoors/BP_MyDoor"
        specs, pieces = assembly.from_assembly(job, make_assembly(), "Square")
        door = [item for item in specs if item["name"] == "Door_o3"][0]
        self.assertEqual(door["values"]["actor_class"], "/Game/MyDoors/BP_MyDoor")
        self.assertEqual(door["values"]["data"]["LeafMesh"], CONTENT + "/Meshes/Openings/SM_Square_Leaf_o3")
        self.assertEqual(door["values"]["transform"]["location"], [100.0, -200.0, 0.0])
        self.assertEqual(pieces, [])

    # The user's own light class takes the place of each light as a child actor with the light's values, and the
    # building then needs no light switch of Plynth's.
    def test_user_light_class(self):
        job = self.job()
        job["blueprint"]["classes"]["light"] = "/Game/MyLights/BP_MyLamp"
        specs, _ = assembly.from_assembly(job, make_assembly(), "Square")
        named = dict((item["name"], item) for item in specs)
        lamp = named["Light_l4"]
        self.assertEqual(lamp["kind"], "child")
        self.assertEqual(lamp["values"]["actor_class"], "/Game/MyLights/BP_MyLamp")
        self.assertEqual(lamp["values"]["data"], {"Intensity": 800.0, "LightColor": [1.0, 0.9, 0.8, 1.0],
                                                  "AttenuationRadius": 600.0, "CastShadows": True, "Room": "r1"})
        self.assertNotIn("LightSwitch", named)

    # A broken assembly file is refused, as is a component of a kind this version does not know.
    def test_refuses(self):
        broken = make_assembly()
        broken["components"][0]["mesh"] = "nowhere"
        with self.assertRaises(LinkError):
            assembly.validate(broken)
        odd = make_assembly()
        odd["components"].append({"name": "Cloud", "kind": "cloud"})
        with self.assertRaises(LinkError):
            assembly.from_assembly(self.job(), odd, "Square")
        with self.assertRaises(LinkError):
            assembly.validate({"format": "plynth-export-assembly", "version": 2, "meshes": [], "components": []})

    # With the import places of a send, building meshes come from Meshes, moving pieces from Openings and library
    # meshes from the shared library by their tags; a door without a leaf mesh and no class of the user's is left out.
    def test_import_places(self):
        doc = make_assembly()
        doc["meshes"].append({"id": "library:sofa:blue", "role": "library", "asset": "Sofa", "folder": "Library"})
        doc["components"].append({"name": "Lib_sofa_blue", "kind": "instanced", "mesh": "library:sofa:blue",
                                  "materials": [], "group": "props", "tags": ["Library.Asset:sofa", "Library.Variant:blue"],
                                  "instances": [{"transform": {"location": [0, 0, 0]}}]})
        doc["components"].append({"name": "Door_o9", "kind": "door", "opening": "o9", "leaf_mesh": None, "hinge": [0, 0, 0],
                                  "open_angle": 90, "group": "openings", "transform": {"location": [0, 0, 0]}})
        places = {"shell": CONTENT + "/Meshes", "opening": CONTENT + "/Openings",
                  "library": lambda mesh, tags: "/Game/Plynth/Library/Assets/%s/%s" % (mesh["asset"], tags[-1])}
        specs, pieces = assembly.from_assembly(self.job(), doc, "Square", places)
        named = dict((item["name"], item) for item in specs)
        self.assertEqual(named["Shell_f1"]["values"]["mesh"], CONTENT + "/Meshes/SM_Square_Shell_f1")
        self.assertEqual(named["Door_o3"]["values"]["data"]["LeafMesh"], CONTENT + "/Openings/SM_Square_Leaf_o3")
        self.assertNotIn("Door_o9", named)
        self.assertEqual(pieces, [])
        self.assertEqual(named["Lib_sofa_blue"]["values"]["mesh"], "/Game/Plynth/Library/Assets/Sofa/Library.Variant:blue")
        self.assertNotIn("Door_o9", named)

    # A rect light reads its size and a spot light its cone from the keys the export writes.
    def test_light_sizes_and_cones(self):
        doc = make_assembly()
        doc["components"] = [
            {"name": "Light_r", "kind": "light", "light": "rect", "intensity_lm": 100, "rect_size": [0.6, 0.3],
             "group": "props", "transform": {"location": [0, 0, 2]}},
            {"name": "Light_s", "kind": "light", "light": "spot", "intensity_lm": 100, "cone_angles": [15, 30],
             "group": "props", "transform": {"location": [0, 0, 2]}}]
        specs, _ = assembly.from_assembly(self.job(), doc, "Square")
        named = dict((item["name"], item["values"]) for item in specs)
        self.assertEqual((named["Light_r"]["width"], named["Light_r"]["height"]), (60.0, 30.0))
        self.assertEqual((named["Light_s"]["inner"], named["Light_s"]["outer"]), (15.0, 30.0))
        self.assertNotIn("source_radius", named["Light_s"])

    # Issue 294: a lamp's bulb size reaches the light in centimetres; a rect light has none.
    def test_bulb_sizes(self):
        doc = make_assembly()
        doc["components"] = [
            {"name": "Light_p", "kind": "light", "light": "point", "intensity_lm": 100, "source_radius": 0.03,
             "soft_source_radius": 0.03, "source_length": 1.2, "group": "props", "transform": {"location": [0, 0, 2]}},
            {"name": "Light_r", "kind": "light", "light": "rect", "intensity_lm": 100, "rect_size": [0.6, 0.3],
             "source_radius": 0.03, "group": "props", "transform": {"location": [0, 0, 2]}}]
        specs, _ = assembly.from_assembly(self.job(), doc, "Square")
        named = dict((item["name"], item["values"]) for item in specs)
        self.assertEqual((named["Light_p"]["source_radius"], named["Light_p"]["soft_source_radius"],
                          named["Light_p"]["source_length"]), (3.0, 3.0, 120.0))
        self.assertNotIn("source_radius", named["Light_r"])

    # A mesh with a cull distance in the placements file, and every mesh when the building has a far version, gets a
    # farthest draw distance in centimetres; the far version is one more component that draws only beyond its distance.
    def test_draw_distances(self):
        class Stub:
            instance_doc = {"meshes": [{"mesh": "SM_Big", "cull_distance": 30.0}, {"mesh": "SM_Far_Off", "cull_distance": 500.0}]}
            far_proxy = None

            def mesh_path(self, name):
                return CONTENT + "/Meshes/" + name
        ctx = Stub()
        specs = [mesh_spec("Shell", CONTENT + "/Meshes/SM_Square"), mesh_spec("Big", CONTENT + "/Meshes/SM_Big"),
                 bp.spec("Many", "instanced", "props", mesh=CONTENT + "/Meshes/SM_Far_Off", instances=[], materials=[])]
        assembly.add_draw_distances(ctx, specs)
        self.assertNotIn("max_draw_cm", specs[0]["values"])
        self.assertEqual(specs[1]["values"]["max_draw_cm"], 3000.0)
        self.assertEqual(specs[2]["values"]["max_draw_cm"], 50000.0)
        self.assertEqual(len(specs), 3)
        ctx.far_proxy = {"mesh": CONTENT + "/Meshes/Far/SM_Square_Far", "distance_cm": 20000.0}
        assembly.add_draw_distances(ctx, specs)
        self.assertEqual(specs[0]["values"]["max_draw_cm"], 20000.0)
        self.assertEqual(specs[1]["values"]["max_draw_cm"], 3000.0)
        self.assertEqual(specs[2]["values"]["max_draw_cm"], 20000.0)
        far = specs[3]
        self.assertEqual((far["name"], far["kind"], far["group"]), ("FarVersion", "instanced", "shell"))
        self.assertEqual(far["values"]["instances"], [bp.transform()])
        self.assertEqual(far["values"]["min_draw_cm"], 20000.0)
        self.assertNotIn("max_draw_cm", far["values"])

    # The route is the Blueprint unless the job asks for another.
    def test_route(self):
        self.assertEqual(assembly.route_of({}), "blueprint")
        self.assertEqual(assembly.route_of({"blueprint": {"route": "level_instance"}}), "level_instance")


# Returns an older job with one group mesh and the given send.
def older(source, send="all"):
    return {"format": "plynth-unreal-job", "version": 3, "job_id": "link-0a0b0c0d", "plynth_version": "0.5.2",
            "building": "Square", "project_folder": "C:/Projects/Square", "content_path": CONTENT,
            "source_folder": source, "pack_materials": False, "grouped": False, "send": send, "library": None,
            "parts": None, "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                                       "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "kit": None, "materials_file": None, "data_files": [],
            "level": {"place_actors": True, "tag": "Plynth:Square"}, "checks": None,
            "result_file": source + "/result.json"}


class StepTests(unittest.TestCase):
    # Opens a fake editor with the job's mesh and a moving piece's mesh, and patches the engine calls the steps use.
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.source = folder.name.replace("\\", "/")
        self.editor = editor = Editor()
        editor.assets[CONTENT + "/Meshes/SM_Square"] = "mesh square"
        editor.assets[CONTENT + "/Meshes/SM_Big"] = "mesh big"
        self.compiled = []
        subsystem = mock.Mock()
        subsystem.k2_gather_subobject_data_for_blueprint.side_effect = editor.gather
        subsystem.add_new_subobject.side_effect = editor.add
        subsystem.rename_subobject.side_effect = lambda handle, name: setattr(handle, "name", str(name))
        subsystem.delete_subobject.side_effect = editor.delete
        assets = mock.Mock()
        assets.rename_asset.side_effect = editor.rename_asset
        actors = mock.Mock()
        actors.spawn_actor_from_class.side_effect = editor.spawn
        actors.get_all_level_actors.side_effect = lambda: list(editor.actors)
        compiler = mock.Mock()
        compiler.compile_blueprint.side_effect = lambda made: self.compiled.append(made.name)
        loader = mock.Mock()
        loader.load_blueprint_class.side_effect = editor.load_class
        tools = mock.Mock()
        tools.get_asset_tools.side_effect = editor.asset_tools
        patches = [
            mock.patch.object(unreal, "get_engine_subsystem", lambda cls: subsystem, create=True),
            mock.patch.object(unreal, "SubobjectDataBlueprintFunctionLibrary", Library, create=True),
            mock.patch.object(unreal, "Text", str, create=True),
            mock.patch.object(unreal, "BlueprintEditorLibrary", compiler, create=True),
            mock.patch.object(unreal, "EditorAssetLibrary", loader, create=True),
            mock.patch.object(unreal, "AssetToolsHelpers", tools, create=True),
            mock.patch.object(unreal, "BlueprintFactory", mock.Mock, create=True),
            mock.patch.object(unreal, "LightUnits", fake_unreal.EnumStandIn("LightUnits"), create=True),
            mock.patch.object(unreal, "ComponentMobility", fake_unreal.EnumStandIn("ComponentMobility"), create=True),
            mock.patch.object(unreal, "get_default_object", lambda cls: Default(cls.blueprint), create=True),
            mock.patch.object(ue, "load", lambda path: editor.assets.get(path)),
            mock.patch.object(ue, "exists", lambda path: path in editor.assets),
            mock.patch.object(ue, "list_folder", lambda path, recursive=True: sorted(
                p for p in editor.assets if p.startswith(path + "/"))),
            mock.patch.object(ue, "delete", lambda path: editor.assets.pop(path, None) or True),
            mock.patch.object(ue, "make_folder", lambda path: None),
            mock.patch.object(ue, "assets", lambda: assets),
            mock.patch.object(ue, "actors", lambda: actors),
            mock.patch.object(ue, "set_tag", lambda asset, tag, value: None),
            mock.patch.object(ue, "get_tag", lambda asset, tag: ""),
            mock.patch.object(ue, "kind_of", lambda asset: "file"),
        ]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def context(self, send="all", job=None):
        ctx = Context(job or older(self.source, send), Result("link-0a0b0c0d"))
        return ctx

    # Runs the plan and the Blueprint step the way a send runs them.
    def send(self, ctx):
        step.gather(ctx)
        if ctx.piece_specs:
            step.make_pieces(ctx)
        step.run(ctx)
        if ctx.exterior_components:
            exterior_step.run(ctx)
        return ctx

    def blueprint(self):
        return self.editor.assets[CONTENT + "/BP_Square"]

    def names(self):
        return [handle.name for handle in self.blueprint().handles]

    # The first send makes BP_Square with a Root and one mesh component, compiles it once under a temporary name
    # that it then drops, and places one copy tagged with the building.
    def test_first_send(self):
        ctx = self.send(self.context())
        self.assertEqual(self.names(), ["DefaultSceneRoot", "Root", "Shell_Square"])
        shell = self.blueprint().handles[2]
        self.assertEqual(shell.template.props["static_mesh"], "mesh square")
        self.assertEqual(shell.parent.name, "Root")
        self.assertEqual(len(self.editor.actors), 1)
        actor = self.editor.actors[0]
        self.assertEqual(actor.label, "Square")
        self.assertEqual(actor.tags, ["Plynth", "Plynth:Square", "Plynth.Building"])
        self.assertEqual(actor.folder, "Plynth")
        self.assertEqual(ctx.result.asset_action(CONTENT + "/BP_Square"), "created")
        self.assertFalse(any("_Making_" in path for path in self.editor.assets))
        self.assertEqual(blueprint_check.run(ctx)[0], "pass")
        answer = ctx.result.to_json()
        self.assertEqual(answer["version"], 2)
        self.assertEqual(answer["blueprint"], CONTENT + "/BP_Square")
        self.assertEqual((answer["components_added"], answer["components_changed"], answer["components_removed"]),
                         (1, 0, 0))

    # Unreal holds the Blueprint while its parts are added, and lets it go once at the end, also when a part fails.
    def test_blueprint_is_held_while_parts_are_added(self):
        calls = []
        add = step.components.add

        def add_root_only(blueprint, parent, key, name):
            if name != "Root":
                raise ValueError("no")
            return add(blueprint, parent, key, name)

        def hold(blueprint, held, changed=False):
            calls.append((held, changed, len(blueprint.handles)))

        with mock.patch.object(step.link_bundle, "hold_blueprint", hold):
            self.send(self.context())
            self.assertEqual(calls, [(True, False, 2), (False, True, 3)])
            del calls[:]
            self.editor.assets.pop(CONTENT + "/BP_Square")
            with mock.patch.object(step.components, "add", add_root_only):
                with self.assertRaises(Exception):
                    self.send(self.context())
        self.assertEqual([held for held, _, _ in calls][-1], False)

    # A held Blueprint keeps the names of removed parts, so it is let go once before a part is made again under its name.
    def test_a_part_made_again_finds_its_name_free(self):
        calls = []
        plan = {"remove": ["Lamp"], "change": [], "add": [{"name": "Lamp", "kind": "light"}]}
        blueprint = mock.Mock()
        with mock.patch.object(step.link_bundle, "hold_blueprint", lambda made, held, changed=False: calls.append((held, changed))), \
                mock.patch.object(step.ue, "get_tag", return_value=""), \
                mock.patch.object(step.components, "snapshot", return_value={}), \
                mock.patch.object(step.components, "remove", lambda *_: calls.append("remove") or True), \
                mock.patch.object(step.components, "add", lambda *_: calls.append("add") or (None, None)), \
                mock.patch.object(step.components, "guarded_write", return_value=({}, {})), \
                mock.patch.object(step.bp, "class_key", return_value="light_spot"), \
                mock.patch.object(step, "save_record"):
            step.write_parts(self.context(), blueprint, None, None, {"Lamp": (None, None)}, plan)
        self.assertEqual(calls, ["remove", (False, True), (True, False), "add"])

    # Parts under the root are written to the ones the plugin made at once; only the loose ones are added one by one.
    def test_parts_made_at_once_are_written(self):
        singles, written = [], []
        plan = {"remove": [], "change": [], "add": [{"name": "Lamp", "kind": "light"}, {"name": "Switch", "kind": "switch"},
                                                    {"name": "Wall", "kind": "mesh"}]}
        with mock.patch.object(step.link_bundle, "add_parts", lambda blueprint, parent, names, classes: [n + "_part" for n in names]), \
                mock.patch.object(step.ue, "get_tag", return_value=""), \
                mock.patch.object(step.components, "engine_class", return_value=None), \
                mock.patch.object(step.components, "add", lambda _, parent, key, name: singles.append((parent, name)) or (None, "one")), \
                mock.patch.object(step.components, "guarded_write",
                                  lambda ctx, part, item, *_: written.append((part, item["name"])) or ({}, {})), \
                mock.patch.object(step.bp, "class_key", return_value="mesh"), \
                mock.patch.object(step, "save_record"):
            step.write_parts(self.context(), mock.Mock(), "actor", "root", {}, plan)
        self.assertEqual([("actor", "Switch")], singles)
        self.assertEqual([("Lamp_part", "Lamp"), ("one", "Switch"), ("Wall_part", "Wall")], written)

    # A second send of the same job changes nothing: no compile, no new copy, the asset unchanged.
    def test_same_send_changes_nothing(self):
        self.send(self.context())
        count = len(self.compiled)
        ctx = self.send(self.context())
        self.assertEqual(len(self.compiled), count)
        self.assertEqual(len(self.editor.actors), 1)
        self.assertEqual(ctx.result.asset_action(CONTENT + "/BP_Square"), "unchanged")
        self.assertEqual(ctx.blueprint_plan["keep"], ["Shell_Square"])

    # A component the user deleted comes back on the next send although nothing changed in the plan, and a send after
    # that skips the comparison again.
    def test_a_deleted_component_comes_back(self):
        tags = {}
        with mock.patch.object(ue, "set_tag", lambda asset, tag, value: tags.__setitem__((id(asset), tag), value)), \
                mock.patch.object(ue, "get_tag", lambda asset, tag: tags.get((id(asset), tag), "")):
            self.send(self.context())
            made = self.blueprint()
            self.assertTrue(tags[(id(made), step.TAG_PLAN)])
            with mock.patch.object(step, "update", side_effect=AssertionError("nothing is missing")):
                self.send(self.context())
            made.handles = [handle for handle in made.handles if handle.name != "Shell_Square"]
            before = len(self.compiled)
            ctx = self.send(self.context())
            self.assertIn("Shell_Square", self.names())
            self.assertEqual([item["name"] for item in ctx.blueprint_plan["add"]], ["Shell_Square"])
            self.assertEqual(len(self.compiled), before + 1)
            self.assertEqual(ctx.result.asset_action(CONTENT + "/BP_Square"), "updated")

    # A changed mesh is written into the same template, the Blueprint object stays the same and is compiled again,
    # a component the user added is kept, and the placed copy stays.
    def test_update_in_place(self):
        self.send(self.context())
        made = self.blueprint()
        made.handles.append(Handle("UsersLamp", Template("PointLightComponent"), made.handles[1]))
        job = older(self.source)
        job["meshes"][0]["assets"][0]["asset"] = "SM_Big"
        job["meshes"][0]["actor"] = "Square"
        before = len(self.compiled)
        ctx = self.send(self.context(job=job))
        self.assertIs(self.blueprint(), made)
        self.assertIn("UsersLamp", self.names())
        self.assertEqual(len(self.compiled), before + 1)
        self.assertEqual(self.blueprint().handles[2].template.props["static_mesh"], "mesh big")
        self.assertEqual(len(self.editor.actors), 1)
        self.assertEqual(ctx.result.asset_action(CONTENT + "/BP_Square"), "updated")
        self.assertIn("1 of the user", blueprint_check.run(ctx)[1])

    # Repeated meshes become one instanced component whose placed copies follow the Blueprint, written again from
    # scratch on a change; the placements check counts them.
    def test_instances(self):
        ctx = self.context()
        with mock.patch("plynth_unreal.steps.placements.plan", lambda c: [
                {"label": "Square_Chair", "path": CONTENT + "/Meshes/SM_Big",
                 "transforms": [([0.0, 0.0, 0.0], (0.0, 90.0, 0.0), [1.0, 1.0, 1.0])] * 3}]):
            self.send(ctx)
            chairs = [h for h in self.blueprint().handles if h.name == "Inst_Square_Chair"][0].template
            self.assertEqual(chairs.get_instance_count(), 3)
            self.assertFalse(chairs.props["editable_when_inherited"])
            self.assertEqual(placements_check.run(ctx)[0], "pass")
            chairs.instances.pop()
            self.assertEqual(placements_check.run(ctx)[0], "fail")

    # The cull distance of a mesh goes on its instanced component, the far version is a component that draws beyond its
    # swap distance without shadow or collision, and a send without them takes the distances away again.
    def test_cull_and_far_version(self):
        doc = make_assembly()
        doc["components"] = [doc["components"][0], {
            "name": "Chairs", "kind": "instanced", "mesh": "shell_f1", "materials": [], "group": "props",
            "instances": [{"transform": {"location": [1, 2, 0]}}, {"transform": {"location": [3, 2, 0]}}]}]
        with open(self.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
            json.dump(doc, handle)
        job = copy.deepcopy(older(self.source))
        job["assembly_file"] = "Square_assembly.json"
        shell = CONTENT + "/Meshes/SM_Square_Shell_f1"
        self.editor.assets[shell] = "shell f1"
        far_mesh = CONTENT + "/Meshes/Far/SM_Square_Far"
        self.editor.assets[far_mesh] = "far mesh"
        ctx = self.context(job=job)
        ctx.instance_doc = {"meshes": [{"mesh": "SM_Square_Shell_f1", "cull_distance": 40.0}]}
        ctx.far_proxy = {"mesh": far_mesh, "distance_cm": 25000.0}
        with mock.patch.object(unreal, "CollisionEnabled", fake_unreal.EnumStandIn("CollisionEnabled"), create=True):
            self.send(ctx)
        handles = dict((h.name, h.template) for h in self.blueprint().handles)
        self.assertEqual(handles["Chairs"].props["instance_end_cull_distance"], 4000)
        self.assertEqual(handles["Shell_f1"].props["ld_max_draw_distance"], 4000.0)
        far = handles["FarVersion"]
        self.assertEqual(far.props["static_mesh"], "far mesh")
        self.assertEqual(far.props["instance_min_draw_distance"], 25000)
        self.assertEqual(far.props["instance_end_cull_distance"], components.NO_END_CM)
        self.assertEqual(len(far.instances), 1)
        self.assertEqual(far.props["min_draw_distance"], 25000.0)
        self.assertFalse(far.props["cast_shadow"])
        self.assertFalse(far.props["cast_hidden_shadow"])
        self.assertFalse(far.props["affect_distance_field_lighting"])
        self.assertFalse(far.props["affect_dynamic_indirect_lighting"])
        self.assertFalse(far.props["visible_in_ray_tracing"])
        self.assertEqual(far.props["collision"], "CollisionEnabled.NO_COLLISION")
        self.assertNotIn("collision_enabled", far.props)
        again = self.context(job=job)
        self.send(again)
        handles = dict((h.name, h.template) for h in self.blueprint().handles)
        self.assertNotIn("FarVersion", handles)
        self.assertEqual(handles["Chairs"].props["instance_end_cull_distance"], 0)
        self.assertEqual(handles["Shell_f1"].props["ld_max_draw_distance"], 0.0)

    # A light component gets lumens, scaled to the level's sun (the stand-in level has none, so a 10 lux template
    # day: half a percent), its cone and colour (Plynth's warm white sent as a warm lamp), moves, and is counted by
    # its check.
    def test_lights(self):
        ctx = self.context()
        spot = {"label": "Square_Spot_cf1_00", "id": "cf1", "location": [10.0, 20.0, 290.0], "rotation": (-90.0, 0.0, 0.0),
                "outer": 30.0, "inner": 21.0, "lumens": 80.0, "radius": 500.0, "colour": [1.0, 0.9, 0.8]}
        with mock.patch.object(older_job, "plan", lambda c: (older_job.shell_specs(c) + [older_job.spot_spec(spot)], [])):
            ctx.spot_lights = [spot]
            self.send(ctx)
        lamp = [h for h in self.blueprint().handles if h.name == "Spot_cf1_00"][0].template
        self.assertEqual(lamp.class_name, "SpotLightComponent")
        self.assertAlmostEqual(lamp.props["intensity"], 0.4)
        self.assertEqual(ctx.light_scale, 0.005)
        self.assertEqual(lamp.props["outer_cone_angle"], 30.0)
        self.assertEqual(lamp.props["intensity_units"], "LightUnits.LUMENS")
        self.assertEqual(lamp.color, (1.0, 0.47, 0.16, 1.0))
        self.assertEqual(lights_check.count_check(ctx, "spot", 1, "spot lights")[0], "pass")
        self.assertEqual(lights_check.count_check(ctx, "spot", 2, "spot lights")[0], "warning")

    # With openings always, a moving piece is a child actor of Plynth's door class at its hinge, its class set through
    # the property (issue 237), with the leaf mesh and the open angle set on the copy it makes; no piece Blueprint is
    # made.
    def test_moving_piece(self):
        leaf = CONTENT + "/Openings/SM_f1_o1_Leaf"
        self.editor.assets[leaf] = "leaf mesh"
        door_class = Blueprint("BP_PlynthDoor")
        self.editor.assets[gc.class_path("door")] = door_class
        ctx = self.context()
        ctx.job["openings"] = "always"
        ctx.pieces = [{"mesh": "SM_f1_o1_Leaf", "opening": "o1", "kind": "door", "part": "leaf", "hinge": [1.0, 2.0, 0.0],
                       "axis": [0, 0, 1], "open_angle": -90.0, "path": leaf}]
        self.send(ctx)
        self.assertNotIn(CONTENT + "/Blueprints/BP_Square_Door_o1_Leaf", self.editor.assets)
        holder = [h for h in self.blueprint().handles if h.name == "Door_o1_Leaf"][0].template
        self.assertEqual(holder.class_name, "ChildActorComponent")
        self.assertIs(holder.props["child_actor_class"].blueprint, door_class)
        self.assertEqual(holder.props["relative_location"].x, 100.0)
        self.assertEqual(holder.props["relative_location"].y, -200.0)
        copy = holder.props["child_actor_template"].props
        self.assertEqual(copy["LeafMesh"], "leaf mesh")
        self.assertEqual(copy["OpenAngle"], 90.0)
        self.assertEqual(str(copy["Opening"]), "o1")

    # A user's own door class gets only the values it has variables for.
    def test_user_class_gets_what_it_has(self):
        template = Template("ChildActorComponent")
        template.set_editor_property("child_actor_class", ActorClass(Blueprint("BP_MyDoor")))
        components.write_child_data(template, gc.opening_data(None, 90.0, "o1", []))
        self.assertEqual(template.props["child_actor_template"].props, {})

    # A shell send leaves the props as they are, a send of everything removes the ones that are gone.
    def test_groups_keep_other_parts(self):
        self.send(self.context())
        made = self.blueprint()
        old = bp.spec("Slot_Chair", "mesh", "props", mesh=None, materials=[])
        template = Template("StaticMeshComponent")
        template.props["component_tags"] = bp.spec_tags(old)
        made.handles.append(Handle("Slot_Chair", template, made.handles[1]))
        self.send(self.context(send="shell"))
        self.assertIn("Slot_Chair", self.names())
        self.send(self.context(send="all"))
        self.assertNotIn("Slot_Chair", self.names())
        self.assertIn("Slot_Chair", self.editor.removed)

    # Another route is refused with a sentence.
    def test_other_route(self):
        job = older(self.source)
        job["blueprint"] = {"route": "level_instance"}
        with self.assertRaises(LinkError) as caught:
            step.gather(self.context(job=job))
        self.assertIn("Blueprint", caught.exception.message)

    # A send that asks for no actors makes the Blueprint and places nothing.
    def test_no_actors(self):
        job = older(self.source)
        job["level"]["place_actors"] = False
        self.send(self.context(job=job))
        self.assertEqual(self.editor.actors, [])
        self.assertIn(CONTENT + "/BP_Square", self.editor.assets)

    # A send with an outside only mesh makes BP_Square_Exterior beside BP_Square, without a placed copy, and a later
    # send without it leaves the Blueprint unclaimed for the cleanup.
    def test_exterior_blueprint(self):
        with open(self.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
            json.dump(make_split_assembly(), handle)
        job = copy.deepcopy(older(self.source))
        job["assembly_file"] = "Square_assembly.json"
        for name in ("SM_Square_f1", "SM_Square_f1_Inside", "SM_Square_Exterior", "SM_Square_Column", "SM_Square_Chair"):
            self.editor.assets[CONTENT + "/Meshes/" + name] = "mesh " + name
        ctx = self.send(self.context(job=job))
        self.assertNotIn("Shell_f1_Inside", self.names())
        self.assertEqual([item["name"] for item in ctx.interior_components], ["Shell_f1_Inside"])
        self.assertNotIn("Shell_Exterior", self.names())
        made = self.editor.assets[CONTENT + "/BP_Square_Exterior"]
        self.assertEqual([h.name for h in made.handles], ["DefaultSceneRoot", "Root", "Shell_Exterior", "Part_aaaaaa_0",
                                                          "Footprint"])
        self.assertEqual(made.handles[2].template.props["static_mesh"], "mesh SM_Square_Exterior")
        self.assertIn("Plynth.Exterior", made.default_tags)
        self.assertNotIn("Plynth:Square", made.default_tags)
        self.assertEqual(len(self.editor.actors), 1)
        self.assertEqual(ctx.result.asset_action(CONTENT + "/BP_Square_Exterior"), "created")
        self.assertEqual(exterior_check.run(ctx)[0], "pass")
        self.assertEqual(blueprint_check.run(ctx)[0], "pass")
        again = self.send(self.context(job=job))
        self.assertEqual(again.result.asset_action(CONTENT + "/BP_Square_Exterior"), "unchanged")
        doc = make_split_assembly()
        doc["components"] = [c for c in doc["components"] if c["group"] != "exterior"]
        with open(self.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
            json.dump(doc, handle)
        later = self.context(job=job)
        step.gather(later)
        self.assertEqual(later.exterior_components, [])
        self.assertEqual(exterior_check.run(later)[0], "pass")

    # A job with an assembly file is planned from it.
    def test_assembly_file(self):
        doc = make_assembly()
        doc["components"] = [doc["components"][0]]
        with open(self.source + "/Square_assembly.json", "w", encoding="utf-8") as handle:
            json.dump(doc, handle)
        job = copy.deepcopy(older(self.source))
        job["assembly_file"] = "Square_assembly.json"
        self.editor.assets[CONTENT + "/Meshes/SM_Square_Shell_f1"] = "shell f1"
        ctx = self.send(self.context(job=job))
        self.assertIn("Shell_f1", self.names())
        self.assertEqual(ctx.components[0]["values"]["mesh"], CONTENT + "/Meshes/SM_Square_Shell_f1")
        self.assertEqual(ctx.components[0]["values"]["materials"], ["brick"])


# Returns an assembly document of a building with its inside apart and an outside only mesh: an outside and an inside
# shell mesh, the outside only mesh, an outside door, an inside door, a facade part, a piece of furniture and a marker.
def make_split_assembly():
    return {"format": "plynth-export-assembly", "version": 1, "building": "Square",
            "meshes": [{"id": "shell_out", "role": "shell", "asset": "SM_Square_f1", "folder": "Meshes/Shell"},
                       {"id": "shell_in", "role": "shell", "asset": "SM_Square_f1_Inside", "folder": "Meshes/Shell"},
                       {"id": "exterior", "role": "exterior", "asset": "SM_Square_Exterior", "folder": "Meshes/Exterior"},
                       {"id": "part_a", "role": "part", "asset": "SM_Square_Column", "folder": "Meshes/Parts"},
                       {"id": "part_b", "role": "part", "asset": "SM_Square_Chair", "folder": "Meshes/Parts"}],
            "components": [
                {"name": "Shell_f1", "kind": "mesh", "mesh": "shell_out", "group": "shell_outside"},
                {"name": "Shell_f1_Inside", "kind": "mesh", "mesh": "shell_in", "group": "shell_inside"},
                {"name": "Shell_Exterior", "kind": "mesh", "mesh": "exterior", "group": "exterior"},
                {"name": "Part_aaaaaa_0", "kind": "mesh", "mesh": "part_a", "group": "props", "tags": ["Plynth.Outside"]},
                {"name": "Part_bbbbbb_0", "kind": "mesh", "mesh": "part_b", "group": "props"},
                {"name": "Footprint", "kind": "spline", "points": [[0, 0, 0], [5, 0, 0], [5, 4, 0]], "closed": True,
                 "tags": ["PCG.Footprint"], "group": "shell"}]}


class ExteriorPlanTests(unittest.TestCase):
    # The exterior mesh group is its own, the shell halves are sent with the shell, and neither is a send choice.
    def test_groups(self):
        self.assertEqual(bp.send_group("shell_inside"), "shell")
        self.assertEqual(bp.send_group("shell_outside"), "shell")
        self.assertEqual(bp.send_group("exterior"), "shell")
        self.assertEqual(bp.send_group("props"), "props")
        self.assertEqual(assembly.groups_of({"send": "all"}), {"shell", "openings", "props"})

    # The outside only Blueprint takes its own mesh, the outside parts and the markers, and leaves out the inside
    # half of the shell, the furniture and the inside doors. The full building never holds the exterior mesh.
    def test_exterior_specs(self):
        job = {"content_path": CONTENT, "kit": None, "blueprint": {"name": "BP_Square", "route": "blueprint",
                                                                   "classes": {"door": None, "window": None, "light": None}}}
        specs, _ = assembly.from_assembly(job, make_split_assembly(), "Square", {"exterior": CONTENT + "/Meshes"})
        full = [item["name"] for item in bp.full_specs(specs)]
        outer = [item["name"] for item in bp.exterior_specs(specs)]
        self.assertEqual(full, ["Shell_f1", "Shell_f1_Inside", "Part_aaaaaa_0", "Part_bbbbbb_0", "Footprint"])
        self.assertEqual(outer, ["Shell_Exterior", "Part_aaaaaa_0", "Footprint"])
        mesh = [item for item in specs if item["name"] == "Shell_Exterior"][0]["values"]["mesh"]
        self.assertEqual(mesh, CONTENT + "/Meshes/SM_Square_Exterior")

    # A send without an exterior mesh has no outside only Blueprint, whatever else it holds.
    def test_no_exterior_without_mesh(self):
        specs = [bp.spec("Footprint", "spline", "shell", points=[], closed=True),
                 bp.spec("Door_o1", "child", "openings", actor_class="/Game/X")]
        self.assertEqual(bp.exterior_specs(specs), [])

    # A door that stands in an inside wall is left out of the outside only Blueprint.
    def test_inside_doors_stay_out(self):
        outer = bp.spec("Door_o1", "child", "openings", actor_class="/Game/X", tags=["Plynth.Door"])
        inner = bp.spec("Door_o2", "child", "openings", actor_class="/Game/X", tags=["Plynth.Door", "Plynth.Inside"])
        mesh = bp.spec("Shell_Exterior", "mesh", "exterior", mesh="/Game/M", materials=[])
        self.assertEqual([item["name"] for item in bp.exterior_specs([outer, inner, mesh])],
                         ["Door_o1", "Shell_Exterior"])

    # The component of the inside half is removed only by a send that carries the shell.
    def test_diff_keeps_inside_for_parts_send(self):
        old = bp.spec("Shell_f1_Inside", "mesh", "shell_inside", mesh="/Game/M", materials=[])
        existing = {"Shell_f1_Inside": bp.read_tags(bp.spec_tags(old))}
        self.assertEqual(bp.diff(existing, [], {"props"})["remove"], [])
        self.assertEqual(bp.diff(existing, [], {"shell"})["remove"], ["Shell_f1_Inside"])


class KitTests(unittest.TestCase):
    # Materials given for slot names land on the mesh's slots of those names, and a trailing neutral slot is left
    # to the mesh.
    def test_keys_by_slot(self):
        self.assertEqual(components.keys_by_slot(["S1", "S0"], ["S0", "S1"], ["brick", "plaster"]), ["plaster", "brick"])
        self.assertEqual(components.keys_by_slot(["S0", "S1"], ["S0", "S1"], ["brick", ""]), ["brick"])

    # Kit placements become one instanced component for each piece and material set, from the shared kit folder.
    def test_kit_specs(self):
        layout = {"pieces": [{"id": "Wall_300x300x20_a1b2c3d4e5f6", "mesh": "SM_Kit_Wall_300x300x20_a1b2c3d4e5f6",
                              "kind": "wall", "slots": ["S0", "S1"]}],
                  "placements": [
                      {"piece": "Wall_300x300x20_a1b2c3d4e5f6", "location": [1, -2, 0], "rotation_z_degrees": 90,
                       "materials": ["brick", "plaster"]},
                      {"piece": "Wall_300x300x20_a1b2c3d4e5f6", "location": [4, -2, 0], "rotation_z_degrees": 0,
                       "materials": ["brick", "plaster"]},
                      {"piece": "Wall_300x300x20_a1b2c3d4e5f6", "location": [7, -2, 0], "rotation_z_degrees": 0,
                       "materials": ["stone", "plaster"]}]}
        ctx = mock.Mock()
        ctx.job = {"kit": {"content_path": "/Game/Plynth/Kit"}}
        ctx.kit_folder = "/Game/Plynth/Kit"
        ctx.send_shell.return_value = True
        ctx.read_kit_layout.return_value = layout
        specs = older_job.kit_specs(ctx)
        self.assertEqual([item["name"] for item in specs],
                         ["Kit_Wall_300x300x20_a1b2c3d4e5f6_0", "Kit_Wall_300x300x20_a1b2c3d4e5f6_1"])
        first = specs[0]["values"]
        self.assertEqual(first["mesh"], "/Game/Plynth/Kit/Wall/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6_c3")
        self.assertEqual((first["materials"], first["slots"]), (["brick", "plaster"], ["S0", "S1"]))
        self.assertEqual(len(first["instances"]), 2)
        self.assertEqual(first["instances"][0]["location"], [100.0, 200.0, 0.0])
        self.assertEqual(len(specs[1]["values"]["instances"]), 1)


if __name__ == "__main__":
    unittest.main()
