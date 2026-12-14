import copy
import json
import math
import os
import types
import unittest

import bpy

import budget_helpers as scenes
import helpers
import shape_helpers as sh
from export_helpers import ExportTest
from plynth import shading
from plynth.exporting import glass_rules, parts
from plynth.exporting.hidden_faces import is_translucent

GLASS = ["Glass_o1"]
ONE_GROUP = [{"id": "building", "file": "Square.fbx", "kinds": [], "ids": []}]
# An Unreal send always cuts the shell by floor, so the building's glass mesh is named apart from the floor meshes.
ONE_FLOOR = [{"id": "f1", "bottom": 0.0, "top": 3.0}]
# A box with two materials has three faces of each, six triangles; a box of glass alone has twelve.
HALF_GLASS = 6
ALL_GLASS = 12


# Says whether a material name is glass, without the number Blender adds to a name it already has.
def is_glass(name):
    return name.split(".")[0] in GLASS


# Reads an FBX file into an empty scene and returns {mesh name: [material names of its triangles]}, collision left out.
def read_meshes(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    found = {}
    for obj in bpy.data.objects:
        if obj.type != "MESH" or obj.name.startswith("UCX_"):
            continue
        obj.data.calc_loop_triangles()
        names = [m.name if m is not None else "" for m in obj.data.materials]
        found[obj.name] = [names[t.material_index] for t in obj.data.loop_triangles]
    return found


# Puts a material in blended mode, as the build does to a material with an opacity map: the library export and the
# building's export both call a blended material of a library asset glass.
def blend(name):
    material = sh.material(name)
    shading.set_blend(material, True)
    return material


# Adds a library window asset: a frame box and a box of glass, in a collection that is not part of the scene.
def add_window_asset(name):
    collection = bpy.data.collections.new(name)
    blend("Glass_o1")
    sh.add_box(name + "_frame", (0.0, 0.0, 0.5), (0.5, 0.05, 0.5), ["Frame_a"], [collection])
    sh.add_box(name + "_glass", (0.0, 0.0, 0.5), (0.4, 0.01, 0.4), ["Glass_o1"], [collection])
    return collection


# Cuts every edge of an object's mesh six times, so a box of twelve triangles has some six hundred.
def densify(obj):
    import bmesh
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bmesh.ops.subdivide_edges(bm, edges=list(bm.edges), cuts=6, use_grid_fill=True)
    bm.to_mesh(obj.data)
    bm.free()


# Adds a library asset of a wooden body and a box of glass, in a collection that is not part of the scene.
def add_glass_asset(name):
    collection = bpy.data.collections.new(name)
    blend("Glass_o1")
    sh.add_box(name + "_body", (0.0, 0.0, 0.2), (0.2, 0.2, 0.2), ["Wood"], [collection])
    sh.add_box(name + "_glass", (0.0, 0.0, 0.6), (0.15, 0.15, 0.2), ["Glass_o1"], [collection])
    return collection


# Adds a Plynth window with a sash that swings: a frame box and a sash box of frame and glass in one mesh, the sash's
# faces marked as the leaf, and the hinge on the object. With glass_only the sash is all glass, as the build makes it.
def add_opening_window(name, x, glass_only=False):
    import bmesh
    bm = bmesh.new()
    leaf = bm.faces.layers.int.new("plynth_leaf")
    for centre, half, marked in (((x, 0.0, 1.5), (0.55, 0.06, 0.55), 0), ((x, -0.2, 1.5), (0.45, 0.02, 0.45), 1)):
        made = bmesh.ops.create_cube(bm, size=2.0)
        faces = sorted({f for v in made["verts"] for f in v.link_faces}, key=lambda f: f.index)
        for vert in made["verts"]:
            vert.co.x = vert.co.x * half[0] + centre[0]
            vert.co.y = vert.co.y * half[1] + centre[1]
            vert.co.z = vert.co.z * half[2] + centre[2]
        for number, face in enumerate(faces):
            face[leaf] = marked
            face.material_index = (1 if glass_only else number % 2) if marked else 0
    mesh = bpy.data.meshes.new(name)
    mesh.materials.append(sh.material("Frame_a"))
    mesh.materials.append(sh.material("Glass_o1"))
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    obj["plynth_kind"] = "window"
    obj["plynth_id"] = name
    obj["plynth_hinge"] = (x - 0.45, -0.2, 1.05)
    obj["plynth_hinge_open"] = 80.0
    return obj


class LibraryGlassTests(helpers.TempFolderTest):
    # Runs the parts step on a scene with one placed library window and returns its context.
    def run_step(self, merge=True):
        sh.start_scene()
        add_window_asset("win_a")
        sh.place("win_o3", "win_a", "window", "o3", (2.0, 1.0, 0.0), math.radians(90))
        bpy.context.view_layer.update()
        words = {"parts_apart": True, "parts_file": "Square_parts.json"}
        if merge:
            words.update(translucent_apart=True, glass_together=True, translucent_slots=GLASS)
        params = {"groups": ONE_GROUP, "shaping": sh.shaping(**words), "texture_budget": dict(sh.TEXTURE_BUDGET),
                  "output_folder": self.folder, "write": True, "force": False}
        ctx = types.SimpleNamespace(params=params, state={})
        parts.run(ctx)
        return ctx

    # The glass of a library placement stays in the building as an object of glass where the asset stood, marked for
    # the building's glass mesh, while the placement itself leaves for the parts file.
    def test_library_glass_stays_where_the_asset_stood(self):
        ctx = self.run_step()
        self.assertEqual(ctx.state["library_glass"], 1)
        kept = [o for o in bpy.data.objects if o.get(glass_rules.MARK) is not None]
        self.assertEqual(len(kept), 1)
        glass = kept[0]
        self.assertEqual(glass[glass_rules.MARK], "win_a")
        self.assertEqual(glass["plynth_kind"], "window")
        self.assertEqual(glass["plynth_id"], "o3")
        self.assertEqual([m.name for m in glass.data.materials], ["Glass_o1"])
        self.assertEqual(len(glass.data.polygons), 6)
        points = [glass.matrix_world @ v.co for v in glass.data.vertices]
        self.assertAlmostEqual(sum(p.x for p in points) / len(points), 2.0, places=4)
        self.assertAlmostEqual(sum(p.y for p in points) / len(points), 1.0, places=4)
        self.assertAlmostEqual(max(p.x for p in points) - min(p.x for p in points), 0.02, places=4)
        self.assertEqual([o for o in bpy.data.objects if o.type == "EMPTY"], [])

    # One rule for the glass of a library asset: the glass the building keeps is what the library export cuts off, a
    # blended material, whatever the job lists as its own glass slots. A slot of the job's list that is not blended is
    # not glass here, and a blended one that is not in the list is.
    def test_library_glass_follows_the_library_rule(self):
        sh.start_scene()
        collection = bpy.data.collections.new("lamp_a")
        listed = sh.material("Glass_o1")
        shading.set_blend(listed, False)
        pane = sh.material("Pane_x")
        shading.set_blend(pane, True)
        sh.add_box("lamp_a_body", (0.0, 0.0, 0.5), (0.1, 0.1, 0.1), ["Glass_o1"], [collection])
        sh.add_box("lamp_a_shade", (0.0, 0.0, 0.8), (0.1, 0.1, 0.1), ["Pane_x"], [collection])
        sh.place("lamp_o1", "lamp_a", "item", "o1", (1.0, 1.0, 0.0))
        bpy.context.view_layer.update()
        words = {"parts_apart": True, "parts_file": "Square_parts.json", "translucent_apart": True,
                 "glass_together": True, "translucent_slots": GLASS}
        params = {"groups": ONE_GROUP, "shaping": sh.shaping(**words), "texture_budget": dict(sh.TEXTURE_BUDGET),
                  "output_folder": self.folder, "write": True, "force": False}
        ctx = types.SimpleNamespace(params=params, state={})
        parts.run(ctx)
        kept = [o for o in bpy.data.objects if o.get(glass_rules.MARK) is not None]
        self.assertEqual(len(kept), 1)
        self.assertEqual([m.name for m in kept[0].data.materials], ["Pane_x"])
        self.assertFalse(is_translucent(listed, ()))
        self.assertTrue(is_translucent(pane, ()))

    # Without the building glass nothing is kept.
    def test_off_keeps_nothing(self):
        ctx = self.run_step(merge=False)
        self.assertEqual(ctx.state["library_glass"], 0)
        self.assertEqual([o for o in bpy.data.objects if o.get(glass_rules.MARK) is not None], [])


class CollisionSkipTests(unittest.TestCase):
    # The collision check passes a marked object of glass of an item and still fails an item with no hull.
    def test_marked_glass_needs_no_collision(self):
        from plynth.quality import collision
        sh.start_scene()
        glass = sh.add_box("lamp_Glass", (0.0, 0.0, 0.5), (0.1, 0.1, 0.1), ["Glass_o1"])
        glass["plynth_kind"] = "item"
        glass[glass_rules.MARK] = "lamp"
        bare = sh.add_box("bare", (1.0, 0.0, 0.5), (0.1, 0.1, 0.1), ["Wood"])
        bare["plynth_kind"] = "item"
        ctx = types.SimpleNamespace(state={"meshes": [glass, bare], "collision": []})
        found = collision.run(ctx)
        self.assertEqual([f["object"] for f in found["findings"]], ["bare"])


class PartGlassRuleTests(unittest.TestCase):
    # Runs the glass step on a scene of parts and returns its context.
    def run_step(self, parts_made):
        sh.start_scene()
        decal = sh.material("Decal_x")
        shading.set_blend(decal, True)
        shading.set_blend(sh.material("Cutout_y"), True)
        sh.material("Marked_z")["plynth_glass"] = True
        meshes = []
        for number, (kind, materials) in enumerate(parts_made):
            obj = sh.add_box("part_%d" % number, (float(number), 0.0, 0.5), (0.2, 0.2, 0.2), materials)
            obj["plynth_kind"] = kind
            obj["plynth_id"] = "p%d" % number
            meshes.append(obj)
        params = {"shaping": sh.shaping(translucent_apart=True, glass_together=True,
                                        translucent_slots=GLASS + ["Decal_x"]),
                  "write": True, "force": False}
        ctx = types.SimpleNamespace(params=params, state={"meshes": list(meshes), "check_results": []})
        from plynth.exporting import part_glass
        part_glass.run(ctx)
        return ctx, meshes

    # A decal is a blended picture, so it stays out of the building's glass even when its slot is on the job's list of
    # translucent slots, and a blended material nobody marked as glass or listed stays in its part, while the glass the
    # job lists and a material marked as glass is taken out.
    def test_decals_and_cutouts_are_not_glass(self):
        ctx, meshes = self.run_step([("decal", ["Decal_x"]), ("item", ["Cutout_y", "Wood"]),
                                     ("window", ["Frame_a", "Glass_o1"]), ("item", ["Marked_z", "Wood"])])
        self.assertEqual(ctx.state["part_glass"], 2)
        self.assertEqual(len(meshes[0].data.polygons), 6)
        self.assertEqual(len(meshes[1].data.polygons), 6)
        self.assertEqual(len(meshes[2].data.polygons), 3)
        self.assertEqual(len(meshes[3].data.polygons), 3)
        taken = sorted(o[glass_rules.MARK] for o in bpy.data.objects if o.get(glass_rules.MARK) is not None)
        self.assertEqual(taken, ["part_2", "part_3"])


class JoinGlassTests(unittest.TestCase):
    # A zone whose only glass is one object taken out of a part gets the building's tags like a joined mesh, not the
    # tags of that part.
    def test_single_piece_gets_the_group_tags(self):
        from plynth.exporting.profiles import unreal
        sh.start_scene()
        piece = sh.add_box("win_Glass", (0.0, 0.0, 1.0), (0.4, 0.01, 0.4), ["Glass_o1"])
        piece["plynth_kind"] = "window"
        piece["plynth_id"] = "o3"
        piece["plynth_asset"] = "win_a"
        piece[glass_rules.MARK] = "win"
        glass = unreal.join_glass([piece], "SM_Square_Glass", "building", None)
        self.assertEqual(glass.name, "SM_Square_Glass")
        self.assertEqual(glass["plynth_kind"], unreal.JOINED_KIND)
        self.assertEqual(glass["plynth_id"], "building")
        self.assertNotIn("plynth_asset", glass.keys())
        self.assertNotIn(glass_rules.MARK, glass.keys())
        self.assertEqual(glass["plynth_part_kinds"], ["window"])
        two = sh.add_box("a_Glass", (2.0, 0.0, 1.0), (0.4, 0.01, 0.4), ["Glass_o1"])
        two["plynth_kind"] = "item"
        three = sh.add_box("b_Glass", (4.0, 0.0, 1.0), (0.4, 0.01, 0.4), ["Glass_o1"])
        three["plynth_kind"] = "railing"
        both = unreal.join_glass([two, three], "SM_Square_Glass_2", "building", None)
        self.assertEqual(both["plynth_kind"], glass["plynth_kind"])
        self.assertEqual(both["plynth_id"], glass["plynth_id"])


class RulesTests(unittest.TestCase):
    # The merge needs the shell's glass apart and together and a glass slot.
    def test_merges(self):
        self.assertTrue(glass_rules.merges({"glass_together": True, "translucent_apart": True,
                                            "translucent_slots": GLASS}))
        self.assertFalse(glass_rules.merges({"glass_together": True, "translucent_apart": True,
                                             "translucent_slots": []}))
        self.assertFalse(glass_rules.merges({"translucent_apart": True, "translucent_slots": GLASS}))

    # Only a mesh with glass and something else mixes.
    def test_mixed(self):
        self.assertTrue(glass_rules.mixed([True, False]))
        self.assertFalse(glass_rules.mixed([True, True]))
        self.assertFalse(glass_rules.mixed([False]))
        self.assertFalse(glass_rules.mixed([]))

    # The glass a kit piece gives the building has a kind of its own, goes to the group the walls go to, and counts for the
    # bounds of a floor like a wall.
    def test_kit_glass_has_its_own_kind(self):
        from plynth.exporting import groups

        class Thing(dict):
            name = "pane"

        self.assertNotEqual(glass_rules.KIT_GLASS_KIND, "walls")
        self.assertEqual(glass_rules.group_kind(glass_rules.KIT_GLASS_KIND), "walls")
        self.assertEqual(glass_rules.group_kind("window"), "window")
        self.assertIn(glass_rules.KIT_GLASS_KIND, glass_rules.WALL_BOUND_KINDS)
        pane = Thing(plynth_kind=glass_rules.KIT_GLASS_KIND, plynth_id="w1")
        pane[glass_rules.MARK] = "kit"
        layout = [{"id": "structure", "file": "a.fbx", "kinds": ["walls"], "ids": []},
                  {"id": "rest", "file": "b.fbx", "kinds": [], "ids": [], "rest": True}]
        found, left = groups.assign(layout, [pane])
        self.assertEqual([len(found["structure"]), len(found["rest"]), len(left)], [1, 0, 0])
        covered, _ = groups.assign(layout, [pane], (), ["walls"], None)
        self.assertEqual(len(covered["structure"]), 1)

    # A kit placement turns the piece about Z, then moves it.
    def test_kit_matrix(self):
        rows = glass_rules.kit_matrix([1.0, 2.0, 3.0], math.pi / 2)
        point = [sum(rows[r][c] * v for c, v in enumerate((1.0, 0.0, 0.0, 1.0))) for r in range(3)]
        self.assertAlmostEqual(point[0], 1.0)
        self.assertAlmostEqual(point[1], 3.0)
        self.assertAlmostEqual(point[2], 3.0)

    # A kit that does not replace the walls is only listed, so its pieces keep their glass.
    def test_kit_placements(self):
        kit = {"covers": ["walls"], "placements": [{"piece": "A", "location": [0, 0, 0], "rotation_z": 0.0},
                                                   {"piece": "A", "location": [1, 0, 0], "rotation_z": 0.0}]}
        self.assertEqual(len(glass_rules.kit_placements(kit)["A"]), 2)
        self.assertEqual(glass_rules.kit_placements(dict(kit, covers=["floor"])), {})
        self.assertEqual(glass_rules.kit_placements(None), {})

    # The glass of a kit piece is in the generic slots its openings name as glass, whatever their look.
    def test_kit_glass_slots(self):
        piece = {"openings": [{"slots": {"frame": "S6", "glass": "S7"}}, {"slots": {"glass": "S9"}}, {"slots": {}}]}
        self.assertEqual(glass_rules.kit_glass_slots(piece), {"S7", "S9"})
        self.assertEqual(glass_rules.kit_glass_slots({"openings": []}), set())
        self.assertEqual(glass_rules.kit_glass_slots(None), set())

    # The glass of a kit piece takes the building's Glass slot, the one the kit's placements name, else a glass slot of
    # the job.
    def test_kit_glass_slot(self):
        self.assertEqual(glass_rules.kit_glass_slot({"Glass", "Glass_o1"}), "Glass")
        self.assertEqual(glass_rules.kit_glass_slot({"Glass_o2", "Glass_o1"}), "Glass_o1")
        self.assertIsNone(glass_rules.kit_glass_slot(set()))


class PartGlassExportTests(ExportTest):
    profile = "unreal"

    # Saves a building with a wall, a pane of shell glass, two Plynth windows of frame and glass and one library window,
    # and returns the export job params of an Unreal send with the parts apart and the building glass on.
    def scene_params(self, merge=True, sash=False, glass_sash=False, glass_items=False, force=True, dense_pane=False):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0.0, -0.1, 0.0), (4.0, 0.1, 3.0), "walls", material=sh.material("Wall_a"))
        pane = sh.add_box("Pane", (2.0, 1.0, 1.5), (0.5, 0.01, 0.5), ["Glass_o1"])
        pane["plynth_kind"] = "walls"
        if dense_pane:
            densify(pane)
        for name, x in (("win1", 6.0), ("win2", 8.0)):
            window = sh.add_box(name, (x, 0.0, 1.5), (0.5, 0.05, 0.5), ["Frame_a", "Glass_o1"])
            window["plynth_kind"] = "window"
            window["plynth_id"] = name
        add_window_asset("win_lib")
        sh.place("win_o3", "win_lib", "window", "o3", (10.0, 0.0, 1.0))
        if glass_items:
            for name in ("Wall_A", "Pane"):
                hull = sh.add_box(name + "_Collision_00", (0.0, 0.0, 0.0), (0.1, 0.1, 0.1))
                hull["plynth_kind"] = "collision"
                hull["plynth_collision_for"] = name
            for asset, kind, plan_id, x in (("lamp_lib", "item", "i1", 16.0), ("rail_lib", "railing", "r1", 18.0)):
                add_glass_asset(asset)
                sh.add_collision(sh.place("%s_%s" % (kind, plan_id), asset, kind, plan_id, (x, 0.0, 0.0)))
        if sash:
            add_opening_window("o4", 12.0)
        if glass_sash:
            add_opening_window("o5", 14.0, glass_only=True)
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=force)
        params["materials"] = []
        words = dict(remove_hidden_faces=False, parts_apart=True, parts_file="Square_parts.json",
                     translucent_apart=True, translucent_slots=GLASS, split_by_floor=True, floors=ONE_FLOOR)
        if merge:
            words["glass_together"] = True
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), **words)
        return params

    # Returns {file name: {mesh name: triangle materials}} of every FBX file the export wrote.
    def written(self, params):
        folder = params["output_folder"]
        return {name: read_meshes(os.path.join(folder, name)) for name in sorted(os.listdir(folder))
                if name.endswith(".fbx")}

    # No written mesh mixes glass with an opaque surface, so every opaque mesh can be Nanite: the guard against the
    # glass coming back into a part. The building's one glass mesh holds the shell's pane, the glass of both Plynth
    # windows and the glass of the library window, and the parts hold only their frames.
    def test_glass_of_the_parts_joins_the_building_glass(self):
        params = self.scene_params()
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        files = self.written(params)
        self.assertIn("Square.fbx", files)
        self.assertIn("Square_Parts.fbx", files)
        for file_name, meshes in files.items():
            for mesh_name, materials in meshes.items():
                flags = [is_glass(name) for name in set(materials)]
                self.assertFalse(glass_rules.mixed(flags),
                                 "%s in %s mixes glass and opaque faces" % (mesh_name, file_name))
        self.assertIn("SM_Square_Glass", files["Square_Glass.fbx"], sorted(files))
        self.assertNotIn("SM_Square_Glass", files["Square.fbx"])
        glass = files["Square_Glass.fbx"]["SM_Square_Glass"]
        self.assertTrue(all(is_glass(name) for name in glass))
        self.assertEqual(len(glass), ALL_GLASS + 2 * HALF_GLASS + ALL_GLASS)
        for mesh_name, materials in files["Square_Parts.fbx"].items():
            self.assertFalse(any(is_glass(name) for name in materials), mesh_name)
        with open(os.path.join(params["output_folder"], "Square_parts.json"), "r", encoding="utf-8") as handle:
            records = json.load(handle)["meshes"]
        models = [r for r in records if "model" in r]
        self.assertEqual(len(models), 1)
        self.assertEqual(len(models[0]["placements"]), 2)
        library = [r for r in records if r.get("library")]
        self.assertEqual([r["library"]["asset"] for r in library], ["win_lib"])
        parts_file = next(f for f in result["output"]["files"] if f.get("role") == "parts")
        for summary in parts_file["meshes"]:
            self.assertFalse(summary["translucent"], summary["name"])
            self.assertEqual(summary["slot_names"], ["Frame_a"])

    # A sash that swings keeps its glass in the openings file, gets a still copy there without it, and its panes join
    # the building's glass mesh, marked 1 in its second UV map (Plynth_Leaf) while every other pane reads 0.
    def test_sash_panes_join_the_building_glass_marked(self):
        params = self.scene_params(sash=True)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        folder = params["output_folder"]
        with open(os.path.join(folder, "Square_openings.json"), "r", encoding="utf-8") as handle:
            pieces = json.load(handle)["pieces"]
        self.assertEqual(len(pieces), 1)
        sash = pieces[0]
        self.assertIn("Glass_o1", sash["slots"])
        self.assertEqual(sash["still"]["slots"], ["Frame_a"])
        self.assertEqual(sash["still"]["collision"], "box")
        openings = read_meshes(os.path.join(folder, "Square_Openings.fbx"))
        self.assertEqual(sorted(openings), sorted([sash["mesh"], sash["still"]["mesh"]]))
        self.assertTrue(any(is_glass(name) for name in openings[sash["mesh"]]))
        self.assertFalse(any(is_glass(name) for name in openings[sash["still"]["mesh"]]))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=os.path.join(folder, "Square_Glass.fbx"))
        glass = bpy.data.objects["SM_Square_Glass"].data
        self.assertEqual(glass.uv_layers[glass_rules.LEAF_UV_INDEX].name, glass_rules.LEAF_UV)
        marks = [0.0] * (2 * len(glass.loops))
        glass.uv_layers[glass_rules.LEAF_UV_INDEX].data.foreach_get("uv", marks)
        marked = sum(1 for value in marks[0::2] if value > 0.5)
        glass.calc_loop_triangles()
        self.assertEqual(len(glass.loop_triangles), ALL_GLASS + 2 * HALF_GLASS + ALL_GLASS + HALF_GLASS)
        self.assertGreater(marked, 0)
        self.assertLess(marked, len(glass.loops))
        self.assertTrue(all(value in (0.0, 1.0) for value in marks[0::2]))
        # V holds 1 plus each window's lit value, the one the far version bakes, on every upright pane.
        values = marks[1::2]
        self.assertTrue(all(value == 0.0 or 1.0 <= value < 2.0 for value in values))
        self.assertGreater(sum(1 for value in values if value >= 1.0), 0)

    # A sash of glass alone, as every Plynth window has, gets no still copy and no empty mesh: the openings file says it is
    # glass only, the openings FBX holds the sash with its glass and its collision, and its panes join the building's
    # glass mesh, marked as a leaf's.
    def test_sash_of_glass_alone(self):
        params = self.scene_params(glass_sash=True)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        folder = params["output_folder"]
        with open(os.path.join(folder, "Square_openings.json"), "r", encoding="utf-8") as handle:
            pieces = json.load(handle)["pieces"]
        self.assertEqual(len(pieces), 1)
        sash = pieces[0]
        self.assertTrue(sash["glass_only"])
        self.assertNotIn("still", sash)
        self.assertEqual(sash["slots"], ["Glass_o1"])
        self.assertEqual(sash["collision"], "box")
        openings = read_meshes(os.path.join(folder, "Square_Openings.fbx"))
        self.assertEqual(sorted(openings), [sash["mesh"]])
        self.assertTrue(all(is_glass(name) for name in openings[sash["mesh"]]))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=os.path.join(folder, "Square_Glass.fbx"))
        glass = bpy.data.objects["SM_Square_Glass"].data
        glass.calc_loop_triangles()
        self.assertEqual(len(glass.loop_triangles), ALL_GLASS + 2 * HALF_GLASS + ALL_GLASS + ALL_GLASS)
        marks = [0.0] * (2 * len(glass.loops))
        glass.uv_layers[glass_rules.LEAF_UV_INDEX].data.foreach_get("uv", marks)
        self.assertGreater(sum(1 for value in marks[0::2] if value > 0.5), 0)

    # The building's glass mesh gets no distance versions however many triangles it has: simplifying the panes together
    # would break them.
    def test_building_glass_gets_no_distance_versions(self):
        params = self.scene_params(dense_pane=True)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        lods = result["output"]["lods"]
        self.assertEqual([e for e in lods["entries"] if "Glass" in e["mesh"]], [])
        files = self.written(params)
        self.assertIn("SM_Square_Glass", files["Square_Glass.fbx"])
        for file_name, meshes in files.items():
            self.assertEqual([n for n in meshes if "Glass_LOD" in n], [], file_name)
        self.assertEqual([f for f in lods["files"] if "Glass" in str(f)], [])

    # Without the building glass (a plain export) a Plynth window keeps its glass, as before.
    def test_plain_export_keeps_the_glass_in_the_part(self):
        params = self.scene_params(merge=False)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        parts_file = next(f for f in result["output"]["files"] if f.get("role") == "parts")
        self.assertTrue(any(summary["translucent"] for summary in parts_file["meshes"]))


# The floors of the house sample's build (from_core_house), as an Unreal send cuts its shell.
HOUSE_FLOORS = [{"id": "f1", "bottom": 0.0, "top": 3.0}, {"id": "f2", "bottom": 3.2, "top": 6.2}]


class HouseSendTests(helpers.TempFolderTest):
    # Exports the house sample (two floors, real Plynth doors and windows) with the shaping of an Unreal send: the parts
    # apart, the shell cut by floor and the glass of the shell, the parts and the swinging leaves in one glass mesh.
    # Every window's sash is glass alone, as the build makes it, so this is the send that failed on an empty still copy.
    def test_house_send_with_building_glass(self):
        from test_export_from_core import fill, load_job, shared_house
        job = fill(load_job("from_core_house_export"), *shared_house())
        params = job["params"]
        params["output_folder"] = self.path("export", ".staging")
        params["write"] = True
        params["force"] = True
        params["shaping"] = dict(params["shaping"], split_by_floor=True, floors=HOUSE_FLOORS, translucent_apart=True,
                                 translucent_slots=["Glass"], glass_together=True, parts_apart=True,
                                 parts_file="m12c_parts.json")
        result = self.run_task("export", params, job_id=job["job_id"])
        self.assertTrue(result["ok"], result["error"])
        self.assertTrue(result["output"]["written"], [c for c in result["output"]["checks"] if c["status"] == "fail"])
        with open(os.path.join(params["output_folder"], "m12c_openings.json"), "r", encoding="utf-8") as handle:
            pieces = json.load(handle)["pieces"]
        windows = [p for p in pieces if p["kind"] == "window"]
        doors = [p for p in pieces if p["kind"] == "door"]
        self.assertTrue(windows)
        self.assertTrue(doors)
        for sash in windows:
            self.assertTrue(sash.get("glass_only"), sash["mesh"])
            self.assertNotIn("still", sash)
        for door in doors:
            self.assertNotIn("glass_only", door)
            if any(name == "Glass" for name in door["slots"]):
                self.assertNotIn("Glass", door["still"]["slots"])
        openings = read_meshes(os.path.join(params["output_folder"], "m12c_Openings.fbx"))
        self.assertTrue(all(triangles for triangles in openings.values()), sorted(openings))

    # Opens the house sample's built blend, adds a library lamp and a library railing that each have a glass slot (placed
    # with their collision, in the materials the house already has, with UVs in metres), saves it as a copy and returns
    # its path.
    def with_glass_assets(self, source):
        from plynth import meshes
        import bmesh
        bpy.ops.wm.open_mainfile(filepath=source)
        solid = next(m for m in bpy.data.materials if m.name not in ("Glass",) and not is_translucent(m, ()))
        pane = bpy.data.materials.get("Glass") or sh.material("Glass")
        shading.set_blend(pane, True)
        for asset, kind, plan_id, x in (("lamp_lib", "item", "i9", 1.0), ("rail_lib", "railing", "r9", 2.0)):
            collection = bpy.data.collections.new(asset)
            for suffix, z, material in (("body", 0.2, solid), ("glass", 0.6, pane)):
                bm = bmesh.new()
                bmesh.ops.create_cube(bm, size=2.0)
                for vert in bm.verts:
                    vert.co = (vert.co.x * 0.15, vert.co.y * 0.15, vert.co.z * 0.2 + z)
                layer = meshes.uv_layer(bm)
                bm.faces.ensure_lookup_table()
                for face in bm.faces:
                    meshes.project_face(face, layer)
                mesh = bpy.data.meshes.new("%s_%s" % (asset, suffix))
                bm.to_mesh(mesh)
                bm.free()
                mesh.materials.append(material)
                collection.objects.link(bpy.data.objects.new(mesh.name, mesh))
            empty = sh.place("%s_%s" % (kind, plan_id), asset, kind, plan_id, (x, 1.0, 0.0))
            sh.add_collision(empty)
        target = self.path("with_assets", "building.blend")
        os.makedirs(os.path.dirname(target), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=target, copy=True)
        return target

    # The send that failed: a library lamp and railing with glass in an Unreal send that is not forced. Every scene check
    # passes, the files are written, the lamp and the railing keep no glass in their parts, and their glass is in the
    # building's glass mesh (more triangles than the same house has without them).
    def test_glass_of_library_items_and_railings_is_written_without_force(self):
        from test_export_from_core import fill, load_job, shared_house
        plain, extra = {}, {}
        for label, with_assets in (("plain", False), ("extra", True)):
            job = fill(load_job("from_core_house_export"), *shared_house())
            params = job["params"]
            params["output_folder"] = self.path(label, ".staging")
            params["write"] = True
            params["force"] = False
            params["shaping"] = dict(params["shaping"], split_by_floor=True, floors=HOUSE_FLOORS, translucent_apart=True,
                                     translucent_slots=["Glass"], glass_together=True, parts_apart=True,
                                     parts_file="m12c_parts.json")
            if with_assets:
                params["blend_file"] = self.with_glass_assets(params["blend_file"])
            result = self.run_task("export", params, job_id=job["job_id"])
            self.assertTrue(result["ok"], result["error"])
            output = result["output"]
            self.assertEqual([c["id"] for c in output["checks"] if c["status"] == "fail"], [], label)
            self.assertTrue(output["written"], label)
            names = sorted(os.listdir(params["output_folder"]))
            self.assertTrue([n for n in names if n.endswith(".fbx")], names)
            self.assertIn("m12c_parts.json", names)
            meshes_of = {}
            # The building glass is written to a file of its own beside its group's file (issue 285).
            for entry in output["files"]:
                if not entry.get("role"):
                    meshes_of.update(read_meshes(os.path.join(params["output_folder"], entry["file"])))
            glass = [m for n, m in meshes_of.items() if n.endswith("_Glass")]
            self.assertEqual(len(glass), 1, sorted(meshes_of))
            (plain if label == "plain" else extra)["glass"] = len(glass[0])
            (plain if label == "plain" else extra)["folder"] = params["output_folder"]
        self.assertGreaterEqual(extra["glass"], plain["glass"] + 24)
        for name, materials in read_meshes(os.path.join(extra["folder"], "m12c_Parts.fbx")).items():
            self.assertFalse(any(m.split(".")[0] == "Glass" for m in materials), name)


if __name__ == "__main__":
    unittest.main()
