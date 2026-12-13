import os
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

from plynth_unreal import lod_rules, ue  # noqa: E402
from plynth_unreal.registry import STEPS, discover  # noqa: E402
from plynth_unreal import steps as all_steps  # noqa: E402
from plynth_unreal.steps import lightmaps, lods  # noqa: E402


class Extent:
    # Holds the half size of a mesh's box.
    def __init__(self, x, y, z):
        self.x, self.y, self.z = x, y, z


class Bounds:
    # Holds the box of a mesh.
    def __init__(self, extent):
        self.box_extent = extent


class Settings:
    # One level's build settings, with the lightmap switch.
    def __init__(self):
        self.properties = {"generate_lightmap_u_vs": True, "generate_distance_field_as_if_two_sided": True}

    # Returns a property.
    def get_editor_property(self, name):
        return self.properties[name]

    # Sets a property.
    def set_editor_property(self, name, value):
        self.properties[name] = value


class NaniteSettings:
    # Nanite settings with the on switch.
    def __init__(self, enabled):
        self.enabled = enabled

    # Returns a property.
    def get_editor_property(self, name):
        return getattr(self, name)


class Mesh:
    # A static mesh with a number of levels, UV channels and a size.
    def __init__(self, levels=1, channels=2, half=(100.0, 100.0, 100.0), nanite=False):
        self.levels = levels
        self.channels = channels
        self.half = half
        self.properties = {"light_map_coordinate_index": 0, "light_map_resolution": 64,
                           "auto_compute_lod_screen_size": True, "nanite_settings": NaniteSettings(nanite)}
        self.settings = [Settings() for _ in range(levels)]

    # Returns the box.
    def get_bounds(self):
        return Bounds(Extent(*self.half))

    # Returns a property.
    def get_editor_property(self, name):
        return self.properties[name]

    # Sets a property.
    def set_editor_property(self, name, value):
        self.properties[name] = value

    # Returns the mesh's name.
    def get_name(self):
        return "SM_Test"


class Tools:
    # A stand in for the static mesh editing subsystem.
    def __init__(self, mesh):
        self.mesh = mesh
        self.sizes = []
        self.imported = []
        self.removed = 0

    # Returns the UV channels of a level.
    def get_num_uv_channels(self, mesh, level):
        return mesh.channels

    # Returns the number of levels.
    def get_lod_count(self, mesh):
        return mesh.levels

    # Returns the build settings of a level.
    def get_lod_build_settings(self, mesh, level):
        return mesh.settings[level]

    # Stores the build settings of a level.
    def set_lod_build_settings(self, mesh, level, settings):
        mesh.settings[level] = settings

    # Returns the screen sizes.
    def get_lod_screen_sizes(self, mesh):
        return self.sizes

    # Stores the screen sizes.
    def set_lod_screen_sizes(self, mesh, sizes):
        self.sizes = list(sizes)
        return True

    # Removes every level but the first.
    def remove_lods(self, mesh):
        self.removed += 1
        mesh.levels = 1
        mesh.settings = mesh.settings[:1]
        return True

    # Imports a file as a level.
    def import_lod(self, mesh, level, filename):
        self.imported.append((level, filename))
        mesh.levels = max(mesh.levels, level + 1)
        mesh.settings.append(Settings())
        return level


class Context:
    # A stand in for the delivery context: where source files are.
    def __init__(self, folder):
        self.folder = folder

    # Returns the absolute path of a file in the export folder.
    def source(self, relative):
        return self.folder + "/" + relative


class RuleTests(unittest.TestCase):
    # Screen sizes start at 1 and fall, past the list the last one halves.
    def test_screen_sizes(self):
        self.assertEqual(lod_rules.lod_screen_sizes(1), [1.0])
        self.assertEqual(lod_rules.lod_screen_sizes(3), [1.0, 0.5, 0.25])
        sizes = lod_rules.lod_screen_sizes(7)
        self.assertEqual(len(sizes), 7)
        self.assertEqual(sizes, sorted(sizes, reverse=True))
        self.assertEqual(lod_rules.lod_screen_sizes(0), [])

    # The lightmap map is the last channel, and a mesh with one channel has none of its own.
    def test_lightmap_index(self):
        self.assertEqual(lod_rules.lightmap_index(2), 1)
        self.assertEqual(lod_rules.lightmap_index(3), 2)
        self.assertIsNone(lod_rules.lightmap_index(1))
        self.assertIsNone(lod_rules.lightmap_index(0))

    # The resolution is the export's rule applied to centimetres.
    def test_resolution(self):
        self.assertEqual(lod_rules.lightmap_resolution([10, 10, 10]), 32)
        self.assertEqual(lod_rules.lightmap_resolution([1000, 800, 600]), 512)
        self.assertEqual(lod_rules.lightmap_resolution([100000, 100000, 5000]), 2048)

    # A version file is named after its mesh and level.
    def test_file_name(self):
        self.assertEqual(lod_rules.lod_file("SM_Furniture", 2), "Textures/Lods/SM_Furniture_LOD2.fbx")


class LightmapStepTests(unittest.TestCase):
    # A mesh with two channels gets the index of the second, no generation on any level, and a resolution.
    def test_two_channels(self):
        mesh = Mesh(levels=2, channels=2, half=(500.0, 400.0, 300.0))
        changed = lightmaps.apply(mesh, Tools(mesh), 1)
        self.assertTrue(changed)
        self.assertEqual(mesh.get_editor_property("light_map_coordinate_index"), 1)
        self.assertEqual(mesh.get_editor_property("light_map_resolution"), 512)
        self.assertEqual([s.properties["generate_lightmap_u_vs"] for s in mesh.settings], [False, False])

    # The same mesh again changes nothing.
    def test_again_changes_nothing(self):
        mesh = Mesh(levels=2)
        tools = Tools(mesh)
        lightmaps.apply(mesh, tools, 1)
        self.assertFalse(lightmaps.apply(mesh, tools, 1))

    # A mesh with one channel keeps Unreal's own generation and its index.
    def test_one_channel(self):
        mesh = Mesh(channels=1)
        self.assertFalse(lightmaps.apply(mesh, Tools(mesh), None))
        self.assertTrue(mesh.settings[0].properties["generate_lightmap_u_vs"])
        self.assertEqual(mesh.get_editor_property("light_map_coordinate_index"), 0)


class DistanceFieldTests(unittest.TestCase):
    # A mesh whose first level builds a one sided distance field gets a two sided one in the same build as its
    # lightmap settings, and only on the first level (issue 212: one sided ceilings got no bounced light).
    def test_two_sided_distance_field(self):
        mesh = Mesh(levels=2, channels=2)
        for settings in mesh.settings:
            settings.properties[lightmaps.TWO_SIDED_FIELD] = False
        tools = Tools(mesh)
        self.assertTrue(lightmaps.apply(mesh, tools, 1))
        self.assertEqual([s.properties[lightmaps.TWO_SIDED_FIELD] for s in mesh.settings], [True, False])
        self.assertFalse(lightmaps.apply(mesh, tools, 1))

    # A mesh whose lightmap is already right still gets the two sided distance field.
    def test_only_the_distance_field_changes(self):
        mesh = Mesh(channels=1)
        mesh.settings[0].properties[lightmaps.TWO_SIDED_FIELD] = False
        self.assertTrue(lightmaps.apply(mesh, Tools(mesh), None))
        self.assertTrue(mesh.settings[0].properties[lightmaps.TWO_SIDED_FIELD])
        self.assertTrue(mesh.settings[0].properties["generate_lightmap_u_vs"])


    # A setting the engine does not read back is written anyway, not taken as already on.
    def test_an_unread_setting_is_written(self):
        mesh = Mesh(channels=1)
        del mesh.settings[0].properties[lightmaps.TWO_SIDED_FIELD]
        self.assertTrue(lightmaps.apply(mesh, Tools(mesh), None))
        self.assertTrue(mesh.settings[0].properties[lightmaps.TWO_SIDED_FIELD])


class LodStepTests(unittest.TestCase):
    # Makes version files in a temporary export folder.
    def make_files(self, folder, asset, count):
        os.makedirs(folder + "/Textures/Lods", exist_ok=True)
        for level in range(1, count + 1):
            with open(folder + "/" + lod_rules.lod_file(asset, level), "w") as handle:
                handle.write("x")

    # The files of a mesh are found up to the first gap.
    def test_version_files(self):
        with tempfile.TemporaryDirectory() as folder:
            self.make_files(folder, "SM_A", 2)
            self.make_files(folder, "SM_B", 0)
            self.assertEqual(len(lods.version_files(Context(folder), "SM_A")), 2)
            self.assertEqual(lods.version_files(Context(folder), "SM_B"), [])
            os.remove(folder + "/" + lod_rules.lod_file("SM_A", 1))
            self.assertEqual(lods.version_files(Context(folder), "SM_A"), [])

    # The quality target's count limits the files brought in; a job without a target takes every one up to 3.
    def test_quality_lod_count(self):
        with tempfile.TemporaryDirectory() as folder:
            self.make_files(folder, "SM_A", 3)
            self.assertEqual(len(lods.wanted_files(Context(folder), "SM_A")), 3)
            limited = Context(folder)
            limited.quality = {"target": "mobile", "nanite": False, "lod_count": 1, "collision": "simple", "extras": []}
            self.assertEqual(len(lods.wanted_files(limited, "SM_A")), 1)
            limited.quality["lod_count"] = 0
            self.assertEqual(lods.wanted_files(limited, "SM_A"), [])

    # Files are imported as levels and the sizes follow the count.
    def test_bring_in_and_sizes(self):
        mesh = Mesh(levels=1)
        tools = Tools(mesh)
        files = ["a_LOD1.fbx", "a_LOD2.fbx"]
        self.assertTrue(lods.bring_in(tools, mesh, files))
        self.assertEqual([level for level, _ in tools.imported], [1, 2])
        self.assertTrue(lods.set_sizes(tools, mesh))
        self.assertEqual(tools.sizes, [1.0, 0.5, 0.25])
        self.assertFalse(mesh.get_editor_property("auto_compute_lod_screen_size"))
        self.assertFalse(lods.bring_in(tools, mesh, files))
        self.assertFalse(lods.set_sizes(tools, mesh))

    # On an engine without the automatic sizing property (5.9) sizes that are already right are no change, so the
    # mesh is not marked updated on every send.
    def test_sizes_without_auto_property(self):
        mesh = Mesh(levels=3)
        del mesh.properties["auto_compute_lod_screen_size"]
        tools = Tools(mesh)
        tools.sizes = [1.0, 0.5, 0.25]
        self.assertFalse(lods.set_sizes(tools, mesh))
        tools.sizes = [1.0, 0.4, 0.25]
        self.assertTrue(lods.set_sizes(tools, mesh))

    # A mesh whose version files went away loses its levels.
    def test_levels_removed(self):
        mesh = Mesh(levels=3)
        tools = Tools(mesh)
        self.assertTrue(lods.bring_in(tools, mesh, []))
        self.assertEqual(tools.removed, 1)
        self.assertEqual(mesh.levels, 1)
        self.assertFalse(lods.set_sizes(tools, mesh))

    # Runs the step over one mesh SM_A whose send action is given, with the mesh's tags kept on a dict.
    def run_step(self, folder, mesh, tools, tags, action="unchanged"):
        class Send(Context):
            result = type("Result", (), {"asset_action": lambda inner, path: action})()
            touched_paths = []

            def group_assets(self):
                return [("building", {"asset": "SM_A"})]

            def mesh_path(self, name):
                return "/Game/Plynth/House/Meshes/" + name

            def touched(self, asset, path):
                self.touched_paths.append(path)
        ctx = Send(folder)
        with mock.patch.object(ue, "mesh_tools", lambda: tools), mock.patch.object(ue, "load", lambda path: mesh), \
                mock.patch.object(ue, "get_tag", lambda asset, tag: tags.get(tag, "")), \
                mock.patch.object(ue, "set_tag", lambda asset, tag, value: tags.__setitem__(tag, value)):
            lods.run(ctx)
        return ctx

    # The levels are imported again when the mesh was imported again this send or its version files changed, though
    # the count of levels stays the same; an unchanged mesh with the same files keeps them.
    def test_levels_follow_a_changed_mesh(self):
        with tempfile.TemporaryDirectory() as folder:
            self.make_files(folder, "SM_A", 2)
            mesh = Mesh(levels=1)
            tools = Tools(mesh)
            tags = {}
            self.run_step(folder, mesh, tools, tags, "created")
            self.assertEqual(len(tools.imported), 2)
            self.assertIn(lods.FILES_TAG, tags)
            self.run_step(folder, mesh, tools, tags)
            self.assertEqual(len(tools.imported), 2)
            self.run_step(folder, mesh, tools, tags, "updated")
            self.assertEqual(len(tools.imported), 4)
            with open(folder + "/" + lod_rules.lod_file("SM_A", 2), "w") as handle:
                handle.write("a new shape")
            ctx = self.run_step(folder, mesh, tools, tags)
            self.assertEqual(len(tools.imported), 6)
            self.assertEqual(ctx.touched_paths, ["/Game/Plynth/House/Meshes/SM_A"])
            self.assertEqual(mesh.levels, 3)

    # Nanite is read from the mesh.
    def test_nanite(self):
        self.assertTrue(lods.nanite_on(Mesh(nanite=True)))
        self.assertFalse(lods.nanite_on(Mesh(nanite=False)))


class LightmapOrderTests(unittest.TestCase):
    # The step runs after every step that imports meshes, so kit pieces, door leaves and library meshes a send imports
    # get the two sided distance field on that send.
    def test_runs_after_every_import(self):
        discover(all_steps)
        order = dict((entry.name, entry.order) for entry in STEPS.ordered())
        for name in ("meshes", "parts", "lods", "far_proxy", "kit", "openings", "library_meshes"):
            self.assertLess(order[name], order["lightmaps"], name)
        self.assertLess(order["lightmaps"], order["master"])

    # A send walks the building's meshes with their lightmap settings and the library meshes it uses for the distance
    # field alone, each once.
    def test_library_meshes_get_the_distance_field_only(self):
        own, library = Mesh(channels=2), Mesh(channels=2)
        for mesh in (own, library):
            mesh.settings[0].properties[lightmaps.TWO_SIDED_FIELD] = False
        meshes = {"/Game/Plynth/House/Meshes/SM_House": own, "/Game/Plynth/Library/Assets/Sofa/SM_Sofa": library}

        class Context:
            library_meshes = {("sofa", "", "SM_Sofa"): "/Game/Plynth/Library/Assets/Sofa/SM_Sofa",
                              ("sofa", "blue", "SM_Sofa"): "/Game/Plynth/Library/Assets/Sofa/SM_Sofa"}
            touched_paths = []

            def all_mesh_paths(self):
                return ["/Game/Plynth/House/Meshes/SM_House"]

            def touched(self, asset, path):
                self.touched_paths.append(path)
        ctx = Context()
        with mock.patch.object(ue, "mesh_tools", lambda: Tools(own)), mock.patch.object(ue, "load", meshes.get):
            lightmaps.run(ctx)
        self.assertEqual(ctx.touched_paths, ["/Game/Plynth/House/Meshes/SM_House",
                                             "/Game/Plynth/Library/Assets/Sofa/SM_Sofa"])
        self.assertTrue(library.settings[0].properties[lightmaps.TWO_SIDED_FIELD])
        self.assertTrue(library.settings[0].properties["generate_lightmap_u_vs"])
        self.assertEqual(library.get_editor_property("light_map_coordinate_index"), 0)
        self.assertEqual(own.get_editor_property("light_map_coordinate_index"), 1)


if __name__ == "__main__":
    unittest.main()
