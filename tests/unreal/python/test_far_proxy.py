import os
import sys
import types
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import UNREAL, Store, StaticMesh, Texture  # noqa: E402
from plynth_unreal import importing, jobfile, link_bundle, night  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import far_proxy  # noqa: E402

FAR = {"file": "House_link.json", "texture": "House_Far_BaseColor.png", "triangles": 2800, "distance": 200.0}


class MaterialLibrary:
    # A stand in for the material editing calls the far material uses; it records what is connected.
    made = []
    links = []
    joins = []
    uses = {}
    held = {}

    @classmethod
    def reset(cls):
        cls.made, cls.links, cls.joins, cls.uses, cls.held = [], [], [], {}, {}

    @classmethod
    def get_material_expressions(cls, material):
        return list(cls.held.get(material.path, []))

    @classmethod
    def set_base_material_usage(cls, material, usage, value=True):
        cls.uses.setdefault(material.path, set()).add(usage)

    @classmethod
    def has_material_usage(cls, material, usage):
        return usage in cls.uses.get(material.path, set())

    @classmethod
    def delete_all_material_expressions(cls, material):
        material.props["cleared"] = True
        cls.held[material.path] = []

    @classmethod
    def create_material_expression(cls, material, expression_class, x, y):
        expression = fake_engine.Obj()
        expression.kind = expression_class
        cls.made.append(expression)
        cls.held.setdefault(material.path, []).append(expression)
        return expression

    @classmethod
    def connect_material_property(cls, source, output, prop):
        cls.links.append((source, output, prop))
        return True

    @classmethod
    def connect_material_expressions(cls, source, output, target, target_input):
        cls.joins.append((source, output, target, target_input))
        return True

    @staticmethod
    def recompile_material(material):
        material.props["compiled"] = True


# Puts the stand in classes the far step needs on the engine module for the length of a test.
def far_engine(store):
    patches = [
        mock.patch.object(UNREAL, "MaterialFactoryNew", lambda: object(), create=True),
        mock.patch.object(UNREAL, "MaterialExpressionTextureSample", type("Sample", (), {}), create=True),
        mock.patch.object(UNREAL, "MaterialExpressionConstant", type("Constant", (), {}), create=True),
        mock.patch.object(UNREAL, "MaterialExpressionCustom", type("Custom", (fake_engine.Obj,), {}), create=True),
        mock.patch.object(UNREAL, "MaterialExpressionScalarParameter", type("Scalar", (fake_engine.Obj,), {}),
                          create=True),
        mock.patch.object(UNREAL, "MaterialExpressionActorPositionWS", type("Place", (fake_engine.Obj,), {}),
                          create=True),
        mock.patch.object(UNREAL, "MaterialExpressionCollectionParameter", type("Param", (fake_engine.Obj,), {}),
                          create=True),
        mock.patch.object(UNREAL, "CustomInput", type("Input", (fake_engine.Obj,), {}), create=True),
        mock.patch.object(UNREAL, "Name", lambda text: text, create=True),
        mock.patch.object(UNREAL, "MaterialProperty", types.SimpleNamespace(
            MP_BASE_COLOR="base", MP_ROUGHNESS="rough", MP_EMISSIVE_COLOR="glow"), create=True),
        mock.patch.object(UNREAL, "MaterialUsage", types.SimpleNamespace(
            MATUSAGE_STATIC_MESH="static_mesh", MATUSAGE_NANITE="nanite", MATUSAGE_INSTANCED_STATIC_MESHES="instanced",
            MATUSAGE_STATIC_LIGHTING="lighting"), create=True),
    ]
    return patches


class FarProxyStepTests(unittest.TestCase):
    # Runs the step in a stand in project and returns the store, the context and the calls to the importer.
    def run_step(self, folder, store=None, job_changes=None, write_files=True, keep_uses=False, glow=False,
                 collection=object(), state=None):
        store = store or Store()
        calls = {"mesh": [], "texture": []}
        if write_files:
            os.makedirs(folder + "/Textures", exist_ok=True)
            for name in ("Textures/" + FAR["texture"],) + (("Textures/House_Far_Glow.png",) if glow else ()):
                with open(folder + "/" + name, "wb") as handle:
                    handle.write(b"far")
        changes = {"export_choices": {"far_proxy": dict(FAR)}}
        changes.update(job_changes or {})
        ctx = fake_engine.context(folder, **changes)
        ctx.far_proxy = None

        # Stands in for the plugin: builds the mesh unless it is there already, or does what state says.
        def prepare(ctx, names, items=()):
            run = link_bundle.Run()
            for name in names:
                path = ctx.mesh_path(name)
                found = state or ("cached" if path in store.assets else "built")
                if found == "failed":
                    continue
                if found == "built":
                    calls["mesh"].append(name)
                    if path not in store.assets:
                        store.add(StaticMesh(path, ["House_Far"]))
                run.meshes[name] = found
                run.hashes[name] = "h" * 40
            ctx.link_run = run
            return run

        def import_texture(filename, target, name):
            calls["texture"].append((filename, target, name))
            # The engine puts a new picture into the texture that is there.
            return store.assets.get(target + "/" + name) or store.add(Texture(target + "/" + name))

        patches = far_engine(store) + [
            mock.patch.object(link_bundle, "prepare", prepare),
            mock.patch.object(importing, "import_texture", import_texture),
            mock.patch.object(far_proxy.texture_settings, "apply", lambda *args: None),
            mock.patch.object(far_proxy.night, "ensure_mpc", lambda ctx: collection),
            mock.patch.object(UNREAL, "MaterialEditingLibrary", MaterialLibrary),
        ]
        uses, held = dict(MaterialLibrary.uses), MaterialLibrary.held
        MaterialLibrary.reset()
        MaterialLibrary.held = held
        if keep_uses:
            MaterialLibrary.uses = uses
        with fake_engine.engine(store):
            for patch in patches:
                patch.start()
            try:
                far_proxy.run(ctx)
            finally:
                for patch in reversed(patches):
                    patch.stop()
        return store, ctx, calls

    # The mesh, the picture and the material are made in the building's folders and claimed.
    def test_imports_the_mesh_the_picture_and_the_material(self):
        with fake_engine.temp_folder() as folder:
            store, ctx, calls = self.run_step(folder)
            base = "/Game/Plynth/House"
            self.assertEqual(calls["mesh"], ["SM_House_Far"])
            self.assertEqual(calls["texture"], [(folder + "/Textures/House_Far_BaseColor.png", base + "/Textures",
                                                 "T_House_Far_BaseColor")])
            for path in (base + "/Meshes/SM_House_Far", base + "/Textures/T_House_Far_BaseColor",
                         base + "/Materials/M_House_Far"):
                self.assertIn(path, store.assets)
                self.assertIn(path, ctx.expected)
                self.assertEqual(ctx.result.asset_action(path), "created")
            material = store.assets[base + "/Materials/M_House_Far"]
            self.assertTrue(material.props["compiled"])
            # Saved with every use a Plynth master has, so a packaged game never shows the default material on it.
            self.assertEqual(MaterialLibrary.uses[material.path], {"static_mesh", "nanite", "instanced", "lighting"})
            self.assertEqual(len(MaterialLibrary.links), 2)
            self.assertEqual(MaterialLibrary.links[0][2], "base")
            self.assertEqual(MaterialLibrary.links[0][1], "RGB")
            mesh = store.assets[base + "/Meshes/SM_House_Far"]
            self.assertIs(mesh.props["static_materials"][0].props["material_interface"], material)
            self.assertAlmostEqual(ctx.far_proxy["distance_cm"], 20000.0)
            self.assertEqual(ctx.far_proxy["mesh"], base + "/Meshes/SM_House_Far")
            self.assertIn("200 m", ctx.result.notes[0])
            self.assertEqual(ctx.result.actors, [])
            self.assertEqual(ctx.far_owned, {base + "/Textures/T_House_Far_BaseColor", base + "/Materials/M_House_Far"})

    # A second send with unchanged files imports nothing and leaves the assets as they are.
    def test_unchanged_files_are_not_imported_again(self):
        with fake_engine.temp_folder() as folder:
            store, _, _ = self.run_step(folder)
            _, ctx, calls = self.run_step(folder, store=store, write_files=False, keep_uses=True)
            self.assertEqual(calls, {"mesh": [], "texture": []})
            for entry in ctx.result.assets:
                self.assertEqual(entry["action"], "unchanged", entry["path"])

    # A far material made before the uses were set is made again once, with them, and the mesh gets it again.
    def test_a_far_material_without_the_uses_is_made_again(self):
        with fake_engine.temp_folder() as folder:
            store, _, _ = self.run_step(folder)
            _, ctx, calls = self.run_step(folder, store=store, write_files=False)
            self.assertEqual(calls, {"mesh": [], "texture": []})
            path = "/Game/Plynth/House/Materials/M_House_Far"
            self.assertEqual(ctx.result.asset_action(path), "updated")
            self.assertEqual(len(MaterialLibrary.uses[path]), 4)
            self.assertIn("/Game/Plynth/House/Meshes/SM_House_Far", ctx.expected)

    # A glow picture beside the far picture is imported as a linear mask and the material glows from it at night only.
    def test_glow_picture_lights_the_material(self):
        with fake_engine.temp_folder() as folder:
            store, ctx, calls = self.run_step(folder, glow=True)
            base = "/Game/Plynth/House"
            self.assertEqual(calls["texture"][1], (folder + "/Textures/House_Far_Glow.png", base + "/Textures",
                                                   "T_House_Far_Glow"))
            self.assertIn(base + "/Textures/T_House_Far_Glow", ctx.expected)
            self.assertIn(base + "/Textures/T_House_Far_Glow", ctx.far_owned)
            material = store.assets[base + "/Materials/M_House_Far"]
            self.assertEqual(material.tags[far_proxy.GLOW_TAG], far_proxy.GLOW_VERSION)
            self.assertEqual([link[2] for link in MaterialLibrary.links], ["base", "rough", "glow", "base"])
            made = MaterialLibrary.links[2][0]
            self.assertIn("saturate(Night)", made.props["code"])
            self.assertIn("0.3000, 0.1410, 0.0480", made.props["code"])
            self.assertEqual([j[3] for j in MaterialLibrary.joins],
                             ["Mask", "Place", "Night", "Share", "Known", "B0", "B1", "B2", "B3", "Lamps", "Base",
                              "Mask", "Night"])
            # The room switch comes from the far version's custom primitive data, as the building glass's: the flag,
            # the four room words, then the number of rooms with lights.
            room = [j[0] for j in MaterialLibrary.joins if j[3] in ("Known", "B0", "B1", "B2", "B3", "Lamps")]
            self.assertEqual([node.props["primitive_data_index"] for node in room], [23, 24, 25, 26, 27, 28])
            self.assertTrue(all(node.props["use_custom_primitive_data"] for node in room))
            self.assertIn("Mask.b * 255.0 >= 0.5", made.props["code"])
            self.assertIn("countbits((uint)B3)", made.props["code"])
            self.assertEqual([j[1] for j in MaterialLibrary.joins][:1], ["RGB"])
            # At night the window glass of the picture turns to the glass twin's dark glass; by day it is the picture.
            dark = MaterialLibrary.links[3][0]
            self.assertIn("lerp(Base, float3(0.0600, 0.0620, 0.0660), Mask.g * saturate(Night))", dark.props["code"])
            fed = dict((j[3], j[0]) for j in MaterialLibrary.joins if j[2] is dark)
            self.assertIs(fed["Base"], MaterialLibrary.links[0][0])
            self.assertIs(fed["Mask"], MaterialLibrary.joins[0][0])
            self.assertIs(fed["Night"], MaterialLibrary.joins[2][0])
            parameters = [j[0].props for j in MaterialLibrary.joins[:4] if j[3] in ("Night", "Share")]
            self.assertEqual([p["parameter_name"] for p in parameters], [night.NIGHT_AMOUNT, night.LIT_SHARE])

    # The glow code lights nothing at a night amount of 0, so the day look is the one of the picture alone.
    def test_day_adds_no_glow(self):
        code = far_proxy.GLOW_CODE
        self.assertIn("Mask.g * lit * dim * saturate(Night)", code)
        self.assertIn("Mask.r + shift) < Share", code)

    # Without the night collection the glow picture is imported but the material keeps its day look, with a note.
    def test_glow_without_the_collection(self):
        with fake_engine.temp_folder() as folder:
            store, ctx, _ = self.run_step(folder, glow=True, collection=None)
            material = store.assets["/Game/Plynth/House/Materials/M_House_Far"]
            self.assertEqual(material.tags[far_proxy.GLOW_TAG], "")
            self.assertEqual(len(MaterialLibrary.links), 2)
            self.assertTrue(any("no night collection" in note for note in ctx.result.notes), ctx.result.notes)

    # No glow picture: no glow links, no tag, and nothing about the day look changes.
    def test_no_glow_picture(self):
        with fake_engine.temp_folder() as folder:
            store, _, calls = self.run_step(folder)
            self.assertEqual(len(calls["texture"]), 1)
            self.assertEqual(MaterialLibrary.joins, [])
            self.assertEqual(store.assets["/Game/Plynth/House/Materials/M_House_Far"].tags.get(far_proxy.GLOW_TAG), "")

    # A glow picture that arrives in a later send makes the material again with the glow; unchanged files are left.
    def test_glow_added_later_and_then_unchanged(self):
        with fake_engine.temp_folder() as folder:
            store, _, _ = self.run_step(folder)
            _, ctx, calls = self.run_step(folder, store=store, glow=True, keep_uses=True)
            self.assertEqual(len(calls["texture"]), 1)
            self.assertEqual([link[2] for link in MaterialLibrary.links[-2:]], ["glow", "base"])
            self.assertEqual(ctx.result.asset_action("/Game/Plynth/House/Materials/M_House_Far"), "updated")
            _, ctx, calls = self.run_step(folder, store=store, glow=True, keep_uses=True)
            self.assertEqual(calls, {"mesh": [], "texture": []})
            self.assertEqual(ctx.result.asset_action("/Game/Plynth/House/Materials/M_House_Far"), "unchanged")

    def test_glow_file_name(self):
        self.assertEqual(far_proxy.glow_file_name("House_Far_BaseColor.png"), "House_Far_Glow.png")

    # A changed picture is imported again and the mesh gets the new material.
    def test_a_changed_picture_updates_the_assets(self):
        with fake_engine.temp_folder() as folder:
            store, _, _ = self.run_step(folder)
            with open(folder + "/Textures/" + FAR["texture"], "wb") as handle:
                handle.write(b"far changed")
            _, ctx, calls = self.run_step(folder, store=store, write_files=False)
            self.assertEqual(len(calls["texture"]), 1)
            self.assertEqual(calls["mesh"], [])
            self.assertEqual(ctx.result.asset_action("/Game/Plynth/House/Textures/T_House_Far_BaseColor"), "updated")

    # A picture with new content keeps its asset, so the material that shows it is not made again.
    def test_a_changed_picture_keeps_the_material(self):
        with fake_engine.temp_folder() as folder:
            store, _, _ = self.run_step(folder)
            with open(folder + "/Textures/" + FAR["texture"], "wb") as handle:
                handle.write(b"far changed")
            _, ctx, calls = self.run_step(folder, store=store, write_files=False, keep_uses=True)
            self.assertEqual(len(calls["texture"]), 1)
            self.assertEqual(ctx.result.asset_action("/Game/Plynth/House/Textures/T_House_Far_BaseColor"), "updated")
            self.assertEqual(ctx.result.asset_action("/Game/Plynth/House/Materials/M_House_Far"), "unchanged")

    # A far mesh the plugin could not build stops the job and names it.
    def test_a_far_mesh_that_was_not_built_is_import_failed(self):
        with fake_engine.temp_folder() as folder:
            with self.assertRaises(LinkError) as caught:
                self.run_step(folder, state="failed")
            self.assertEqual(caught.exception.code, "import_failed")
            self.assertIn("SM_House_Far", caught.exception.message)

    # A far mesh the plugin builds again over the one that is there is an update and keeps its material.
    def test_a_changed_far_mesh_is_updated(self):
        with fake_engine.temp_folder() as folder:
            store, _, _ = self.run_step(folder)
            _, ctx, calls = self.run_step(folder, store=store, write_files=False, keep_uses=True, state="built")
            path = "/Game/Plynth/House/Meshes/SM_House_Far"
            self.assertEqual(calls, {"mesh": ["SM_House_Far"], "texture": []})
            self.assertEqual(ctx.result.asset_action(path), "updated")
            self.assertIs(store.assets[path].props["static_materials"][0].props["material_interface"],
                          store.assets["/Game/Plynth/House/Materials/M_House_Far"])

    # A missing file stops the job with import_failed.
    def test_a_missing_file_is_import_failed(self):
        with fake_engine.temp_folder() as folder:
            with self.assertRaises(LinkError) as caught:
                self.run_step(folder, write_files=False)
            self.assertEqual(caught.exception.code, "import_failed")

    # The step applies only when the job has a far version.
    def test_applies_only_with_a_far_version(self):
        with fake_engine.temp_folder() as folder:
            with_far = fake_engine.context(folder, export_choices={"far_proxy": dict(FAR)})
            without = fake_engine.context(folder)
            only_streaming = fake_engine.context(folder, export_choices={"streaming_textures": ["T.png"]})
            entry = far_proxy.run  # the registered function
            from plynth_unreal.registry import STEPS
            registered = STEPS._entries["far_proxy"]
            self.assertTrue(registered.applies(with_far))
            self.assertFalse(registered.applies(without))
            self.assertFalse(registered.applies(only_streaming))
            self.assertEqual(registered.order, 37)
            self.assertIs(entry, registered.run)

    def test_asset_names(self):
        self.assertEqual(far_proxy.asset_names(FAR), ("SM_House_Far", "T_House_Far_BaseColor", "M_House_Far"))


class FarChecksWithoutPackTests(unittest.TestCase):
    # With Pack with materials off, the far version's own picture and material do not fail the textures and material
    # slot checks, but any other texture or material in the folder still does.
    def run_checks(self, extra):
        from plynth_unreal.checks import material_slots, textures
        base = "/Game/Plynth/House"
        owned = {base + "/Textures/T_House_Far_BaseColor", base + "/Materials/M_House_Far"}
        listed = sorted(owned | set(extra))
        with fake_engine.temp_folder() as folder:
            ctx = fake_engine.context(folder, pack_materials=False, materials_file=None)
            ctx.far_owned = owned
            with mock.patch.object(textures.ue, "list_folder", lambda path: listed), \
                    mock.patch.object(textures.ue, "load", lambda path: path), \
                    mock.patch.object(textures.texture_settings, "is_texture", lambda asset: "/Textures/" in asset), \
                    mock.patch.object(material_slots.ue, "list_folder", lambda path: listed), \
                    mock.patch.object(material_slots.ue, "load", lambda path: path), \
                    mock.patch.object(material_slots, "unreal", mock.Mock(MaterialInterface=type("M", (str,), {}))), \
                    mock.patch.object(material_slots.ue, "load", lambda path: material_slots.unreal.MaterialInterface(path) if "/Materials/" in path else path), \
                    mock.patch.object(ctx, "all_mesh_paths", lambda with_kit=True: []):
                return textures.run(ctx)[0], material_slots.run(ctx)[0]

    def test_the_far_assets_are_not_counted(self):
        self.assertEqual(self.run_checks([]), ("pass", "pass"))

    def test_other_assets_still_fail(self):
        base = "/Game/Plynth/House"
        self.assertEqual(self.run_checks([base + "/Textures/T_Wall", base + "/Materials/MI_Wall"]), ("fail", "fail"))


class FarJobFileTests(unittest.TestCase):
    # Returns the message of the bad_job error a job raises, or None when it is valid.
    def problem(self, choices):
        with fake_engine.temp_folder() as folder:
            try:
                jobfile.validate(fake_engine.job(folder, export_choices=choices))
            except LinkError as error:
                self.assertEqual(error.code, "bad_job")
                return error.message
        return None

    def test_a_job_without_export_choices_is_valid(self):
        with fake_engine.temp_folder() as folder:
            jobfile.validate(fake_engine.job(folder))
            self.assertIsNone(jobfile.far_proxy(fake_engine.job(folder)))

    def test_export_choices_may_hold_streaming_textures_and_a_far_version(self):
        self.assertIsNone(self.problem({}))
        self.assertIsNone(self.problem({"streaming_textures": ["T_A.png", "B.png"]}))
        self.assertIsNone(self.problem({"far_proxy": dict(FAR)}))
        self.assertIsNone(self.problem({"streaming_textures": [], "far_proxy": dict(FAR, distance=150)}))

    def test_bad_export_choices_are_refused(self):
        self.assertIn("not an object", self.problem([]))
        self.assertIn("unknown field", self.problem({"cull": 1}))
        self.assertIn("not a list", self.problem({"streaming_textures": "T.png"}))
        self.assertIn("not a file name", self.problem({"streaming_textures": [".."]}))
        self.assertIn("wrong form", self.problem({"streaming_textures": ["a/b.png"]}))
        self.assertIn("wrong form", self.problem({"far_proxy": dict(FAR, file="House_Far.fbx")}))
        self.assertIn("wrong form", self.problem({"far_proxy": dict(FAR, texture="House.png")}))
        self.assertIn("triangles", self.problem({"far_proxy": dict(FAR, triangles=-1)}))
        self.assertIn("distance", self.problem({"far_proxy": dict(FAR, distance="far")}))
        self.assertIn("stand over the building", self.problem({"far_proxy": dict(FAR, distance=0)}))
        self.assertIn("distance", self.problem({"far_proxy": dict(FAR, distance=-5)}))
        self.assertIn("no field distance", self.problem({"far_proxy": {k: v for k, v in FAR.items() if k != "distance"}}))
        self.assertIn("unknown field", self.problem({"far_proxy": dict(FAR, extra=1)}))


if __name__ == "__main__":
    unittest.main()
