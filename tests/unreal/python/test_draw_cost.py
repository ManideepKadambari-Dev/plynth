import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from plynth_unreal import assembly, components, jobfile, mesh_settings, project_settings  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal.checks import nanite as nanite_check  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import lod_reduction  # noqa: E402

UNREAL = fake_engine.UNREAL


# Returns an enum value as text, the way the tests read them.
def enum_text(name, value):
    return "%s.%s" % (name, value)


class Point:
    # A point of a box.
    def __init__(self, x, y, z):
        self.x, self.y, self.z = x, y, z


class Mesh(fake_engine.StaticMesh):
    # A static mesh with Nanite settings, a box in centimetres, a triangle count and distance versions.
    def __init__(self, path, slots=("Wall",), size=(100.0, 100.0, 100.0), triangles=5000, nanite=False):
        super().__init__(path, list(slots))
        self.props["nanite_settings"] = fake_engine.Obj(enabled=nanite, fallback_relative_error=1.0,
                                                        keep_percent_triangles=1.0, trim_relative_error=0.0,
                                                        fallback_percent_triangles=1.0,
                                                        fallback_target="NaniteFallbackTarget.AUTO")
        self.size = size
        self.triangles = triangles
        self.levels = 1

    # Returns the mesh's box.
    def get_bounding_box(self):
        return fake_engine.Obj(min=Point(0.0, 0.0, 0.0), max=Point(*self.size))

    # Returns the triangles of a level.
    def get_num_triangles(self, level):
        return self.triangles


class Tools:
    # The static mesh editor subsystem, as far as these steps use it.
    def __init__(self):
        self.made = []

    def get_nanite_settings(self, mesh):
        return mesh.props["nanite_settings"]

    def set_nanite_settings(self, mesh, settings, apply):
        mesh.props["nanite_settings"] = settings

    def get_lod_count(self, mesh):
        return mesh.levels

    def remove_lods(self, mesh):
        mesh.levels = 1
        return True

    def set_lods(self, mesh, options):
        settings = options.get_editor_property("reduction_settings")
        self.made.append([(item.get_editor_property("percent_triangles"), item.get_editor_property("screen_size"))
                          for item in settings])
        mesh.levels = len(settings)
        return len(settings)


class Case(unittest.TestCase):
    def setUp(self):
        self.tools = Tools()
        self.store = fake_engine.Store()
        self.patches = [mock.patch.object(mesh_settings.ue, "mesh_tools", lambda: self.tools),
                        mock.patch.object(mesh_settings.ue, "enum_value", enum_text),
                        mock.patch.object(mesh_settings.ue, "engine_version", lambda: "5.8.0")]
        for patch in self.patches:
            patch.start()
        self.engine = fake_engine.engine(self.store)
        self.engine.__enter__()

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        for patch in reversed(self.patches):
            patch.stop()

    # Returns a context with a materials file of a wall paint and a clear glass, and the job changes given.
    def context(self, **changes):
        doc = fake_engine.document([fake_engine.material("Paint"), fake_engine.material("Glass", blend="translucent")],
                                   [("Wall", "Paint"), ("Glass", "Glass")])
        return fake_engine.context("x", doc, **changes)

    # Adds a mesh to the store and returns it.
    def mesh(self, path, **values):
        found = Mesh(path, **values)
        self.store.add(found)
        return found


class NaniteRuleTests(Case):
    # A small opaque mesh gets Nanite now; only glass and the switches keep it off.
    def test_every_opaque_mesh_wants_nanite(self):
        ctx = self.context()
        small = self.mesh("/Game/Plynth/House/Meshes/SM_Trim", triangles=12)
        glass = self.mesh("/Game/Plynth/House/Meshes/SM_Pane", slots=("Glass",), triangles=12)
        self.assertTrue(mesh_settings.wants_nanite(ctx, small, False))
        self.assertFalse(mesh_settings.wants_nanite(ctx, glass, False))
        self.assertFalse(mesh_settings.wants_nanite(ctx, small, True))
        self.assertFalse(mesh_settings.wants_nanite(ctx, small, False, ["Glass"]))
        self.assertTrue(mesh_settings.wants_nanite(ctx, small, False, ["Paint"]))

    # The link's switch turns Nanite off whatever the target says, and a job without it keeps Nanite on.
    def test_the_link_switch(self):
        small = self.mesh("/Game/Plynth/House/Meshes/SM_Trim")
        self.assertFalse(mesh_settings.wants_nanite(self.context(nanite=False), small, False))
        self.assertTrue(mesh_settings.wants_nanite(self.context(nanite=True), small, False))
        self.assertTrue(self.context().quality["nanite"])

    # Turning Nanite on keeps every triangle and builds the fallback by relative error 0.
    def test_set_nanite_keeps_the_full_fallback(self):
        mesh = self.mesh("/Game/Plynth/House/Meshes/SM_Wall")
        self.assertTrue(mesh_settings.set_nanite(mesh, True))
        settings = mesh.props["nanite_settings"].props
        self.assertTrue(settings["enabled"])
        self.assertEqual(settings["fallback_target"], "NaniteFallbackTarget.RELATIVE_ERROR")
        self.assertEqual(settings["fallback_relative_error"], 0.0)
        self.assertEqual(settings["fallback_percent_triangles"], 1.0)
        self.assertEqual(settings["keep_percent_triangles"], 1.0)
        self.assertTrue(mesh_settings.fallback_full(mesh.props["nanite_settings"]))
        self.assertFalse(mesh_settings.set_nanite(mesh, True))

    # apply_nanite notes the choice for the check and marks a changed mesh updated.
    def test_apply_nanite_notes_the_choice(self):
        ctx = self.context()
        mesh = self.mesh("/Game/Plynth/Kit/Wall/SM_Kit_Wall")
        ctx.result.asset("/Game/Plynth/Kit/Wall/SM_Kit_Wall", "static_mesh", "unchanged")
        self.assertTrue(mesh_settings.apply_nanite(ctx, mesh, "/Game/Plynth/Kit/Wall/SM_Kit_Wall", True))
        self.assertIs(ctx.nanite_wanted["/Game/Plynth/Kit/Wall/SM_Kit_Wall"], True)
        self.assertEqual(ctx.result.asset_action("/Game/Plynth/Kit/Wall/SM_Kit_Wall"), "updated")

    # A moving piece is trusted only when the materials file gives every slot.
    def test_blends_known(self):
        ctx = self.context()
        self.assertTrue(mesh_settings.blends_known(ctx, self.mesh("/Game/P/SM_Leaf")))
        self.assertFalse(mesh_settings.blends_known(ctx, self.mesh("/Game/P/SM_Odd", slots=("Brass",))))
        ctx.doc = None
        self.assertFalse(mesh_settings.blends_known(ctx, self.mesh("/Game/P/SM_Leaf2")))

    # The check counts the meshes that use Nanite and names a mesh whose state differs from the choice.
    def test_the_check_counts_nanite_meshes(self):
        ctx = self.context(meshes=[{"group": "walls", "file": "House.fbx", "actor": "House",
                                    "assets": [{"asset": "SM_House", "translucent": False},
                                               {"asset": "SM_House_Glass", "translucent": True}]}])
        house = self.mesh(ctx.mesh_path("SM_House"))
        glass = self.mesh(ctx.mesh_path("SM_House_Glass"), slots=("Glass",))
        kit = self.mesh("/Game/Plynth/Kit/Wall/SM_Kit_Wall")
        mesh_settings.apply_nanite(ctx, house, ctx.mesh_path("SM_House"), True)
        mesh_settings.apply_nanite(ctx, glass, ctx.mesh_path("SM_House_Glass"), False)
        mesh_settings.apply_nanite(ctx, kit, "/Game/Plynth/Kit/Wall/SM_Kit_Wall", True)
        status, message = nanite_check.run(ctx)
        self.assertEqual(status, "pass")
        self.assertIn("2 of 3 meshes", message)
        kit.props["nanite_settings"].props["enabled"] = False
        status, message = nanite_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("SM_Kit_Wall has Nanite off", message)

    # With the link's switch off the check says the link asked for it.
    def test_the_check_names_the_link(self):
        ctx = self.context(nanite=False)
        mesh = self.mesh(ctx.mesh_path("SM_House"))
        mesh_settings.apply_nanite(ctx, mesh, ctx.mesh_path("SM_House"), False)
        status, message = nanite_check.run(ctx)
        self.assertEqual(status, "pass")
        self.assertIn("as the link asks", message)


class JobKeyTests(unittest.TestCase):
    # Returns the message of the bad_job error a job raises, or None when it is valid.
    def problem(self, **changes):
        with fake_engine.temp_folder() as folder:
            try:
                jobfile.validate(fake_engine.job(folder, **changes))
            except LinkError as error:
                return error.message
        return None

    def test_nanite_lods_and_light_distance_are_optional(self):
        self.assertIsNone(self.problem(nanite=False, lods=False, light_distance=30))
        self.assertIsNone(self.problem(light_distance=0))
        self.assertIn("nanite", self.problem(nanite="off"))
        self.assertIn("lods", self.problem(lods=1))
        self.assertIn("light_distance", self.problem(light_distance=-1))
        self.assertIn("light_distance", self.problem(light_distance=20000))
        self.assertIn("light_distance", self.problem(light_distance=True))

    def test_cull_classes_in_the_export_choices(self):
        classes = [{"name": "tiny", "max_side": 0.15, "distance": 0}, {"name": "small", "max_side": 0.5, "distance": 30}]
        self.assertIsNone(self.problem(export_choices={"cull_classes": classes}))
        self.assertIn("max_side", self.problem(export_choices={"cull_classes": [{"name": "tiny", "max_side": "x",
                                                                                 "distance": 1}]}))
        self.assertIn("unknown field", self.problem(export_choices={"cull_classes": [dict(classes[0], extra=1)]}))
        self.assertEqual(jobfile.cull_classes({"export_choices": {"cull_classes": classes}}), classes)
        self.assertIsNone(jobfile.cull_classes({}))


# Returns an instanced kit spec with instances at the x positions given.
def kit(name, xs, materials=("Paint",), tags=()):
    return bp.spec(name, "instanced", "shell", mesh="/Game/Plynth/Kit/Wall/SM_Kit_Wall", materials=list(materials),
                   slots=["Wall"], tags=list(tags), instances=[bp.transform((x, 0.0, 0.0)) for x in xs])


class JoinTests(unittest.TestCase):
    # Components of the same piece with the same materials join into one, in the place of the first.
    def test_equal_kit_components_join(self):
        light = bp.spec("Lamp", "light", "props", light="point", lumens=800.0, color=[1.0, 1.0, 1.0], radius=600.0,
                        shadows=True)
        joined = assembly.join_repeats([kit("Kit_A_0", [0, 50]), light, kit("Kit_A_1", [100]),
                                        kit("Kit_A_2", [200], materials=("Brick",))])
        self.assertEqual([item["name"] for item in joined], ["Kit_A_0", "Lamp", "Kit_A_2"])
        self.assertEqual([place["location"][0] for place in joined[0]["values"]["instances"]], [0.0, 50.0, 100.0])
        self.assertEqual(joined[0]["kind"], "instanced")

    # Mesh components of the same mesh become one instanced component; other tags or groups keep them apart.
    def test_equal_meshes_become_instances(self):
        first = bp.spec("Part_1", "mesh", "props", mesh="/Game/M/SM_Post", materials=["Paint"], slots=["Wall"],
                        tags=["Plynth.Part"], transform=bp.transform((10.0, 0.0, 0.0)))
        second = bp.spec("Part_2", "mesh", "props", mesh="/Game/M/SM_Post", materials=["Paint"], slots=["Wall"],
                         tags=["Plynth.Part"], transform=bp.transform((20.0, 0.0, 0.0), (0.0, 90.0, 0.0)))
        inside = bp.spec("Part_3", "mesh", "props", mesh="/Game/M/SM_Post", materials=["Paint"], slots=["Wall"],
                         tags=["Plynth.Part", "Plynth.Inside"], transform=bp.transform((30.0, 0.0, 0.0)))
        joined = assembly.join_repeats([first, second, inside])
        self.assertEqual([item["name"] for item in joined], ["Part_1", "Part_3"])
        self.assertEqual(joined[0]["kind"], "instanced")
        self.assertEqual(joined[0]["values"]["instances"][1]["rotation"], [0.0, 90.0, 0.0])
        self.assertEqual(joined[0]["values"]["transform"], bp.transform())
        self.assertEqual(joined[1]["kind"], "mesh")

    # Instances with their own data join only with others that have data, and keep it in order.
    def test_instance_data_stays_with_its_instances(self):
        one = kit("Kit_B_0", [0])
        one["values"]["instance_data"] = [[1, 1, 1, 0, 0, 0]]
        two = kit("Kit_B_1", [1])
        two["values"]["instance_data"] = [[2, 2, 2, 0, 0, 0]]
        plain = kit("Kit_B_2", [2])
        joined = assembly.join_repeats([one, two, plain])
        self.assertEqual(len(joined), 2)
        self.assertEqual(joined[0]["values"]["instance_data"], [[1, 1, 1, 0, 0, 0], [2, 2, 2, 0, 0, 0]])


class DrawSettingsTests(Case):
    # Returns a context with the job changes given, and its mobility choice.
    def planned(self, specs, static=True, **changes):
        ctx = self.context(**changes)
        ctx.static_mobility = static
        ctx.parts_doc = {"meshes": [{"library": {"asset": "cup", "variant": ""}, "kind": "item"},
                                    {"library": {"asset": "sofa", "variant": ""}, "kind": "item"},
                                    {"library": {"asset": "door", "variant": ""}, "kind": "door"}]}
        assembly.add_draw_settings(ctx, specs)
        return ctx

    # Returns a library spec of an asset with a mesh of the size given in centimetres.
    def library(self, asset, size, outside=False):
        path = "/Game/Plynth/Library/Assets/%s/SM_%s" % (asset, asset)
        self.mesh(path, size=size)
        tags = ["Plynth.Library", "Library.Asset:" + asset] + (["Plynth.Outside"] if outside else [])
        return bp.spec("Lib_" + asset, "instanced", "props", mesh=path, tags=tags, materials=[], slots=[],
                       instances=[bp.transform()])

    # Building parts that never move are static in a project without baked lighting, movable otherwise.
    def test_static_mobility(self):
        wall = bp.spec("Shell_Main", "mesh", "shell", mesh="/Game/M/SM_House", tags=[])
        self.planned([wall])
        self.assertEqual(wall["values"]["mobility"], "static")
        other = bp.spec("Shell_Main", "mesh", "shell", mesh="/Game/M/SM_House", tags=[])
        self.planned([other], static=False)
        self.assertNotIn("mobility", other["values"])

    # A small prop in a room casts no shadow; a big one, one outside and a door do.
    def test_small_props_inside_cast_no_shadow(self):
        cup = self.library("cup", (10.0, 10.0, 12.0))
        sofa = self.library("sofa", (200.0, 90.0, 80.0))
        outside = self.library("cup", (10.0, 10.0, 12.0), outside=True)
        door = self.library("door", (10.0, 10.0, 12.0))
        self.planned([cup, sofa, outside, door])
        self.assertIs(cup["values"]["cast_shadow"], False)
        for item in (sofa, outside, door):
            self.assertNotIn("cast_shadow", item["values"])

    # Every Plynth light fades out at the light distance, lights outside at twice that, and 0 means no limit.
    def test_light_distances(self):
        def lamp(tags):
            return bp.spec("L", "light", "props", light="point", lumens=800.0, color=[1.0, 1.0, 1.0], radius=600.0,
                           shadows=True, tags=tags)
        room, porch = lamp(["Room:r1"]), lamp(["Room:Outside"])
        self.planned([room, porch])
        self.assertEqual(room["values"]["max_draw_cm"], assembly.DEFAULT_LIGHT_DISTANCE_M * 100.0)
        self.assertEqual(room["values"]["fade_cm"], assembly.DEFAULT_LIGHT_DISTANCE_M * 25.0)
        self.assertEqual(porch["values"]["max_draw_cm"], assembly.DEFAULT_LIGHT_DISTANCE_M * 200.0)
        near = lamp(["Room:r1"])
        self.planned([near], light_distance=30)
        self.assertEqual(near["values"]["max_draw_cm"], 3000.0)
        never = lamp(["Room:r1"])
        self.planned([never], light_distance=0)
        self.assertNotIn("max_draw_cm", never["values"])

    # A room light stays fully on until the windows glow on their own: past the far glass twin's distance (60 m) plus
    # how far it stands from the building, or the far version's when that comes first. Outside lights keep their reach.
    def test_room_lights_reach_the_window_glow(self):
        def lamp(tags, x=0.0):
            found = bp.spec("L", "light", "props", light="point", lumens=800.0, color=[1.0, 1.0, 1.0], radius=600.0,
                            shadows=True, tags=tags)
            found["values"]["transform"]["location"] = [x, 0.0, 0.0]
            return found
        room, porch = lamp(["Room:r1"], 800.0), lamp(["Room:Outside"])
        self.planned([room, porch], looks={"far_glass": {"distance": 60.0}})
        self.assertEqual(room["values"]["fade_cm"], 1000.0)
        self.assertEqual(room["values"]["max_draw_cm"], 6000.0 + 800.0 + 1000.0)
        self.assertEqual(porch["values"]["max_draw_cm"], 8000.0)
        far = lamp(["Room:r1"])
        ctx = self.context(looks={"far_glass": {"distance": 60.0}})
        ctx.static_mobility = True
        ctx.far_proxy = {"distance_cm": 5000.0}
        assembly.add_draw_settings(ctx, [far])
        self.assertEqual(far["values"]["max_draw_cm"], 5000.0 + 1000.0)
        plain = lamp(["Room:r1"])
        self.planned([plain], looks={"far_glass": None})
        self.assertEqual(plain["values"]["max_draw_cm"], 4000.0)
        short = lamp(["Room:r1"])
        self.planned([short], looks={"far_glass": {"distance": 20.0}})
        self.assertEqual(short["values"]["max_draw_cm"], 4000.0)

    # A prop without a cull distance of its own gets its size class's, by default or by the job's classes.
    def test_props_get_the_cull_distance_of_their_size(self):
        cup = self.library("cup", (10.0, 10.0, 12.0))
        sofa = self.library("sofa", (200.0, 90.0, 80.0))
        wall = bp.spec("Shell_Main", "mesh", "shell", mesh="/Game/M/SM_House", tags=[])
        ctx = self.planned([cup, sofa, wall])
        ctx.instance_doc = None
        assembly.add_draw_distances(ctx, [cup, sofa, wall])
        self.assertEqual(cup["values"]["max_draw_cm"], 1000.0)
        self.assertNotIn("max_draw_cm", sofa["values"])
        self.assertNotIn("max_draw_cm", wall["values"])
        cup = self.library("cup", (10.0, 10.0, 12.0))
        ctx = self.planned([cup], export_choices={"cull_classes": [{"name": "tiny", "max_side": 0.15, "distance": 0.0}]})
        ctx.instance_doc = None
        assembly.add_draw_distances(ctx, [cup])
        self.assertNotIn("max_draw_cm", cup["values"])

    # The far version is static too.
    def test_far_version_is_static(self):
        ctx = self.context()
        ctx.static_mobility = True
        ctx.instance_doc = None
        ctx.far_proxy = {"mesh": "/Game/M/Far/SM_Far", "distance_cm": 20000.0}
        specs = []
        assembly.add_draw_distances(ctx, specs)
        self.assertEqual(specs[-1]["values"]["mobility"], "static")


class Template(fake_engine.Obj):
    # A component template.
    pass


class WriteTests(unittest.TestCase):
    def setUp(self):
        self.patch = mock.patch.object(components.ue, "enum_value", enum_text)
        self.patch.start()

    def tearDown(self):
        self.patch.stop()

    # The template takes the mobility and shadow the plan gives, movable with shadows when it gives none.
    def test_write_draw(self):
        template = Template()
        components.write_draw(template, {"mobility": "static", "cast_shadow": False})
        self.assertEqual(template.props["mobility"], "ComponentMobility.STATIC")
        self.assertIs(template.props["cast_shadow"], False)
        components.write_draw(template, {})
        self.assertEqual(template.props["mobility"], "ComponentMobility.MOVABLE")
        self.assertIs(template.props["cast_shadow"], True)

    # A light takes its fade distance, and none takes it away.
    def test_write_light_distance(self):
        template = Template()
        template.set_light_color = lambda color, update: None
        values = {"light": "point", "lumens": 800.0, "radius": 600.0, "shadows": True, "color": [1.0, 1.0, 1.0],
                  "max_draw_cm": 4000.0, "fade_cm": 1000.0}
        components.write_light(template, values)
        self.assertEqual(template.props["max_draw_distance"], 4000.0)
        self.assertEqual(template.props["max_distance_fade_range"], 1000.0)
        components.write_light(template, dict(values, max_draw_cm=None, fade_cm=None))
        self.assertEqual(template.props["max_draw_distance"], 0.0)

    # The root is static when the parts may be, and says when it changed.
    def test_root_mobility(self):
        template = Template(mobility="ComponentMobility.MOVABLE")
        found = {bp.ROOT: ("handle", template)}
        self.assertEqual(components.root(None, None, found, True), ("handle", True))
        self.assertEqual(components.root(None, None, found, True), ("handle", False))
        self.assertEqual(template.props["mobility"], "ComponentMobility.STATIC")
        self.assertTrue(bp.changes_anything({"add": [], "change": [], "remove": [], "root": True}))
        self.assertFalse(bp.changes_anything({"add": [], "change": [], "remove": [], "root": False}))


class LodTests(Case):
    def setUp(self):
        super().setUp()
        self.tag_patch = mock.patch.object(lod_reduction.ue, "get_tag", lambda asset, tag: asset.tags.get(tag, ""))
        self.tag_patch.start()

    def tearDown(self):
        self.tag_patch.stop()
        super().tearDown()

    # A mesh without Nanite gets two versions at half and a quarter, the mesh itself kept whole.
    def test_glass_gets_distance_versions(self):
        ctx = self.context()
        glass = self.mesh("/Game/M/SM_House_Glass", slots=("Glass",), triangles=4000)
        levels = lod_reduction.wanted_levels(ctx, glass)
        self.assertEqual(levels, [0.5, 0.25])
        self.assertTrue(lod_reduction.apply(self.tools, glass, levels))
        self.assertEqual(self.tools.made[-1], [(1.0, 1.0), (0.5, 0.5), (0.25, 0.25)])
        self.assertEqual(glass.tags[lod_reduction.TAG], "0.5,0.25")
        self.assertFalse(lod_reduction.apply(self.tools, glass, levels))

    # A Nanite mesh, a small one and a quality target with no versions get none.
    def test_no_versions(self):
        ctx = self.context()
        wall = self.mesh("/Game/M/SM_House", triangles=4000, nanite=True)
        pane = self.mesh("/Game/M/SM_Pane", slots=("Glass",), triangles=12)
        self.assertEqual(lod_reduction.wanted_levels(ctx, wall), [])
        self.assertEqual(lod_reduction.wanted_levels(ctx, pane), [])
        ctx.quality["lod_count"] = 1
        glass = self.mesh("/Game/M/SM_Glass", slots=("Glass",), triangles=4000)
        self.assertEqual(lod_reduction.wanted_levels(ctx, glass), [0.5])

    # Versions a user or the export made are left; the switch off takes Plynth's own away.
    def test_switch_off_and_foreign_levels(self):
        theirs = self.mesh("/Game/M/SM_Theirs", triangles=4000)
        theirs.levels = 3
        self.assertFalse(lod_reduction.apply(self.tools, theirs, [0.5, 0.25]))
        ours = self.mesh("/Game/M/SM_Ours", triangles=4000)
        lod_reduction.apply(self.tools, ours, [0.5, 0.25])
        self.assertTrue(lod_reduction.apply(self.tools, ours, []))
        self.assertEqual(ours.levels, 1)
        self.assertEqual(ours.tags[lod_reduction.TAG], "")
        self.assertFalse(lod_reduction.lods_on(self.context(lods=False)))
        self.assertTrue(lod_reduction.lods_on(self.context()))


TEMPLATE_INI = """[/Script/Engine.RendererSettings]
r.AllowStaticLighting=False
r.Shadow.Virtual.Enable=1

[/Script/WindowsTargetPlatform.WindowsTargetSettings]
DefaultGraphicsRHI=DefaultGraphicsRHI_DX12
-D3D12TargetedShaderFormats=PCD3D_SM5
+D3D12TargetedShaderFormats=PCD3D_SM6
"""
OLD_INI = """[/Script/Engine.RendererSettings]
; Lumen
r.DynamicGlobalIlluminationMethod=1
"""


class ProjectSettingsTests(unittest.TestCase):
    # A project made from Unreal 5.8's templates has no baked lighting and shader model 6.
    def test_template_project(self):
        self.assertIs(project_settings.static_lighting_in(TEMPLATE_INI), False)
        self.assertIs(project_settings.shader_model_6_in(TEMPLATE_INI), True)

    # A project that never set them allows baked lighting by the engine's default and has shader model 5 only, so
    # Unreal draws the fallback of every Nanite mesh (the 500 building test project).
    def test_project_without_the_settings(self):
        self.assertIsNone(project_settings.static_lighting_in(OLD_INI))
        self.assertIs(project_settings.shader_model_6_in(OLD_INI), False)
        self.assertIs(project_settings.shader_model_6_in(TEMPLATE_INI.replace("+D3D12", "-D3D12")), False)
        self.assertIs(project_settings.static_lighting_in(OLD_INI + "r.AllowStaticLighting=True\n"), True)

    # The ini wins over the editor's settings object, and an unknown project allows baked lighting.
    def test_static_lighting_allowed(self):
        with mock.patch.object(project_settings, "engine_ini", lambda: TEMPLATE_INI):
            self.assertFalse(project_settings.static_lighting_allowed())
            self.assertTrue(assembly.static_lighting_off())
        with mock.patch.object(project_settings, "engine_ini", lambda: None):
            self.assertTrue(project_settings.static_lighting_allowed())
            self.assertIsNone(project_settings.draws_nanite())

    # A send notes how parts move and warns when the project's shaders cannot draw Nanite.
    def test_the_send_notes_how_the_project_draws(self):
        for text, warned in ((OLD_INI, True), (TEMPLATE_INI, False)):
            ctx = fake_engine.context("x")
            ctx.static_mobility = text == TEMPLATE_INI
            with mock.patch.object(project_settings, "engine_ini", lambda: text):
                assembly.note_drawing(ctx)
            notes = " ".join(ctx.result.notes)
            self.assertIn("static" if ctx.static_mobility else "movable", notes)
            self.assertEqual("shader model 5" in notes, warned)
        ctx = fake_engine.context("x", nanite=False)
        with mock.patch.object(project_settings, "engine_ini", lambda: OLD_INI):
            assembly.note_drawing(ctx)
        self.assertNotIn("shader model 5", " ".join(ctx.result.notes))


if __name__ == "__main__":
    unittest.main()
