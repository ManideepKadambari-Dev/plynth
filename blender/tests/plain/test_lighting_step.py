"""Tests of the sun and sky build step with stand-ins for Blender, in plain Python: python -I test_lighting_step.py"""
import importlib.util
import json
import math
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
BLENDER = os.path.normpath(os.path.join(HERE, "..", ".."))
LIGHTING_DATA = os.path.join(BLENDER, "tests", "data", "lighting")


class Bag:
    # Holds whatever is set on it, the way a Blender data block does.
    def __init__(self, **fields):
        self.__dict__.update(fields)


class Socket:
    # One input or output of a fake node.
    def __init__(self):
        self.default_value = None


class Sockets(dict):
    # Makes a socket the first time it is asked for, by name or by position.
    def __getitem__(self, key):
        if key not in self:
            self[key] = Socket()
        return dict.__getitem__(self, key)


class Node:
    def __init__(self, kind):
        self.kind = kind
        self.inputs = Sockets()
        self.outputs = Sockets()


class Nodes(list):
    def new(self, kind):
        node = Node(kind)
        self.append(node)
        return node

    def clear(self):
        del self[:]


class Links:
    def __init__(self):
        self.made = []

    def new(self, a, b):
        self.made.append((a, b))


class Tree:
    def __init__(self):
        self.nodes = Nodes()
        self.links = Links()


class Item(Bag):
    # A fake Blender object that keeps custom properties.
    def __init__(self, **fields):
        super().__init__(**fields)
        self.props = {}

    def __setitem__(self, key, value):
        self.props[key] = value

    def __getitem__(self, key):
        return self.props[key]


class Worlds(dict):
    def new(self, name):
        world = Item(name=name, node_tree=Tree())
        self[name] = world
        return world


class Lights(dict):
    def new(self, name, kind):
        light = Item(name=name, type=kind)
        self[name] = light
        return light


class Render:
    # Refuses the engine ids the test lists, as an older Blender would.
    def __init__(self, bad):
        object.__setattr__(self, "bad", bad)

    def __setattr__(self, name, value):
        if name == "engine" and value in self.bad:
            raise TypeError("engine not known")
        object.__setattr__(self, name, value)


# Returns a stand-in for the bpy module with a scene, lights, objects and worlds.
def make_bpy(bad_engines=()):
    linked = []
    scene = Bag(collection=Bag(objects=Bag(link=linked.append)), world=None, render=Render(bad_engines))
    objects = Bag(new=lambda name, data: Item(name=name, data=data))
    return Bag(data=Bag(lights=Lights(), objects=objects, worlds=Worlds()), context=Bag(scene=scene),
               linked=linked)


# Loads the real lighting module against the stand-in bpy and returns it with the registry module. The real
# package files are read one by one, so the package that needs Blender is never imported.
def load_step(bpy):
    names = ("plynth", "plynth.registry", "plynth.building", "plynth.building.lighting")
    files = {"plynth": os.path.join(BLENDER, "plynth", "__init__.py"),
             "plynth.registry": os.path.join(BLENDER, "plynth", "registry.py"),
             "plynth.building": os.path.join(BLENDER, "plynth", "building", "__init__.py"),
             "plynth.building.lighting": os.path.join(BLENDER, "plynth", "building", "lighting.py")}
    saved = {name: sys.modules.get(name) for name in names + ("bpy",)}
    sys.modules["bpy"] = bpy
    try:
        for name in names:
            folder = [os.path.dirname(files[name])] if name in ("plynth", "plynth.building") else None
            spec = importlib.util.spec_from_file_location(name, files[name], submodule_search_locations=folder)
            module = importlib.util.module_from_spec(spec)
            sys.modules[name] = module
            spec.loader.exec_module(module)
        return sys.modules["plynth.building.lighting"], sys.modules["plynth.registry"]
    finally:
        for name, old in saved.items():
            if old is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = old


# Reads a lighting fixture.
def read(name):
    with open(os.path.join(LIGHTING_DATA, name + ".json"), "r", encoding="utf-8") as handle:
        return json.load(handle)


# Turns vector v by the quaternion q = (w, x, y, z).
def rotate(q, v):
    w, x, y, z = q
    vx, vy, vz = v
    tx, ty, tz = (2 * (y * vz - z * vy), 2 * (z * vx - x * vz), 2 * (x * vy - y * vx))
    return (vx + w * tx + (y * tz - z * ty), vy + w * ty + (z * tx - x * tz), vz + w * tz + (x * ty - y * tx))


class Context:
    def __init__(self, lighting):
        self.params = {} if lighting is None else {"lighting": lighting}
        self.state = {}


class LightingStepTests(unittest.TestCase):
    # Makes a fresh fake Blender and the module loaded against it.
    def setUp(self):
        self.bpy = make_bpy()
        self.module, self.registry = load_step(self.bpy)

    # The step is registered under lighting and runs after the lights and before the file is saved.
    def test_registered_after_lights(self):
        step = self.registry.BUILD_STEPS.get("lighting")
        self.assertIsNotNone(step)
        self.assertEqual(step.order, 106)

    # A job without lighting, or with a null sun and sky, changes nothing.
    def test_nothing_asked_adds_nothing(self):
        for lighting in (None, {}, read("none")):
            bpy = make_bpy()
            module, _ = load_step(bpy)
            module.run(Context(lighting))
            self.assertEqual(bpy.linked, [])
            self.assertIsNone(bpy.context.scene.world)
            self.assertEqual(len(bpy.data.worlds), 0)

    # The sun lamp is named Sun, marked as a sun, has the energy and shines along the direction of the job.
    def test_sun_shines_along_direction(self):
        for name in ("sun_9h", "sun_17h", "sun_straight_down"):
            bpy = make_bpy()
            module, _ = load_step(bpy)
            lighting = read(name)
            ctx = Context(lighting)
            module.run(ctx)
            self.assertEqual(len(bpy.linked), 1, name)
            sun = bpy.linked[0]
            self.assertEqual(sun.name, "Sun")
            self.assertEqual(sun["plynth_kind"], "sun")
            self.assertEqual(sun.data.type, "SUN")
            self.assertEqual(sun.data.energy, lighting["sun"]["energy"])
            self.assertEqual(sun.rotation_mode, "QUATERNION")
            shines = rotate(sun.rotation_quaternion, (0.0, 0.0, -1.0))
            for found, wanted in zip(shines, lighting["sun"]["direction"]):
                self.assertAlmostEqual(found, wanted, places=5)
            self.assertNotIn("problems", ctx.state)

    # Strength 0 still makes the lamp, so a later change only has to set the energy.
    def test_strength_zero_keeps_the_lamp(self):
        lighting = read("sun_9h")
        lighting["sun"]["energy"] = 0.0
        self.module.run(Context(lighting))
        self.assertEqual(self.bpy.linked[0].data.energy, 0.0)

    # The turn is right for every way the sun can shine, including straight up and straight down.
    def test_rotation_for_many_directions(self):
        for direction in ((0, 0, -1), (0, 0, 1), (1, 0, 0), (0, -1, 0), (0.3, -0.5, -0.8), (-1, 2, 0.001)):
            unit = self.module.unit_direction(direction)
            q = self.module.shine_rotation(unit)
            self.assertAlmostEqual(math.sqrt(sum(c * c for c in q)), 1.0, places=9)
            for found, wanted in zip(rotate(q, (0.0, 0.0, -1.0)), unit):
                self.assertAlmostEqual(found, wanted, places=6)

    # A direction with no length or the wrong count is a warning and no lamp, and the sky is still made.
    def test_bad_direction_is_reported(self):
        for direction in ([0, 0, 0], [1, 2]):
            bpy = make_bpy()
            module, _ = load_step(bpy)
            lighting = read("sun_9h")
            lighting["sun"]["direction"] = direction
            ctx = Context(lighting)
            module.run(ctx)
            self.assertEqual(bpy.linked, [])
            self.assertEqual([p["code"] for p in ctx.state["problems"]], ["sun_failed"])
            self.assertEqual(ctx.state["problems"][0]["severity"], "warning")
            self.assertIs(bpy.context.scene.world, bpy.data.worlds["Plynth Sky"])

    # The sky is a world with a gradient from the horizon to the top colour, the strength and Eevee.
    def test_sky_world(self):
        lighting = read("sky_only")
        self.module.run(Context(lighting))
        self.assertEqual(self.bpy.linked, [])
        world = self.bpy.context.scene.world
        self.assertIs(world, self.bpy.data.worlds["Plynth Sky"])
        nodes = {n.kind: n for n in world.node_tree.nodes}
        self.assertEqual(set(nodes), {"ShaderNodeTexCoord", "ShaderNodeSeparateXYZ", "ShaderNodeMapRange",
                                      "ShaderNodeMix", "ShaderNodeBackground", "ShaderNodeOutputWorld"})
        sky = lighting["sky"]
        mix = nodes["ShaderNodeMix"]
        self.assertEqual(mix.data_type, "RGBA")
        self.assertEqual(mix.inputs[6].default_value, tuple(sky["horizon_colour"]) + (1.0,))
        self.assertEqual(mix.inputs[7].default_value, tuple(sky["top_colour"]) + (1.0,))
        self.assertEqual(nodes["ShaderNodeBackground"].inputs["Strength"].default_value, sky["strength"])
        self.assertEqual(len(world.node_tree.links.made), 5)
        self.assertEqual(self.bpy.context.scene.render.engine, "BLENDER_EEVEE")

    # The older Eevee id is used when the newer one is refused, and a Blender with neither still gets a sky.
    def test_engine_fallback(self):
        bpy = make_bpy(bad_engines=("BLENDER_EEVEE",))
        module, _ = load_step(bpy)
        module.run(Context(read("sky_only")))
        self.assertEqual(bpy.context.scene.render.engine, "BLENDER_EEVEE_NEXT")
        bpy = make_bpy(bad_engines=("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT"))
        module, _ = load_step(bpy)
        module.run(Context(read("sky_only")))
        self.assertIsNotNone(bpy.context.scene.world)

    # A colour is kept between 0 and 1 and a negative strength is a warning with no sky.
    def test_sky_values_checked(self):
        lighting = read("sky_only")
        lighting["sky"]["top_colour"] = [2.0, -1.0, 0.5]
        self.module.run(Context(lighting))
        nodes = {n.kind: n for n in self.bpy.context.scene.world.node_tree.nodes}
        self.assertEqual(nodes["ShaderNodeMix"].inputs[7].default_value, (1.0, 0.0, 0.5, 1.0))
        bpy = make_bpy()
        module, _ = load_step(bpy)
        lighting["sky"]["strength"] = -1.0
        ctx = Context(lighting)
        module.run(ctx)
        self.assertEqual([p["code"] for p in ctx.state["problems"]], ["sky_failed"])
        self.assertIsNone(bpy.context.scene.world)


class LeftOutOfExportsTests(unittest.TestCase):
    # Reads a worker source file as text.
    def source(self, *parts):
        with open(os.path.join(BLENDER, "plynth", *parts), "r", encoding="utf-8") as handle:
            return handle.read()

    # The build's FBX and the preview parts skip the kind sun, and the export removes the lamp for every profile
    # before it gathers objects.
    def test_sun_is_left_out(self):
        self.assertIn('"sun"', self.source("building", "export_fbx.py"))
        self.assertIn('"sun"', self.source("building", "preview_parts.py"))
        prepare = self.source("exporting", "prepare.py")
        self.assertIn("def drop_sun", prepare)
        self.assertLess(prepare.index("    drop_sun(ctx)"), prepare.index("    show_everything()\n    bpy.context"))
        self.assertNotIn("profile", prepare[prepare.index("def drop_sun"):prepare.index("def drop_lights")])

    # The fixture files have the shape of the contract.
    def test_fixture_shapes(self):
        for name in ("sun_9h", "sun_17h", "sun_straight_down", "sky_only", "none"):
            data = read(name)
            self.assertEqual(set(data), {"sun", "sky"})
            if data["sun"]:
                self.assertEqual(set(data["sun"]), {"direction", "energy", "azimuth", "elevation"})
                self.assertAlmostEqual(sum(c * c for c in data["sun"]["direction"]), 1.0, places=4)
            if data["sky"]:
                self.assertEqual(set(data["sky"]), {"strength", "top_colour", "horizon_colour"})


if __name__ == "__main__":
    unittest.main()
