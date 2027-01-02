"""Tests of the 500 building perf level script with a stand-in editor: the grid, the camera path, the readers of
the CSV profile and the memory report, and a whole dry run from settings file to city.json."""
import math
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_city_500  # noqa: E402
from fake_city_500 import city_500  # noqa: E402


class GridTests(unittest.TestCase):
    def test_spacing_fits_the_widest_building_turned_any_way(self):
        spacing = city_500.spacing_for([(300.0, 400.0), (100.0, 100.0)], 8.0)
        self.assertAlmostEqual(spacing, 1000.0 + 800.0)

    def test_every_building_gets_an_equal_share_and_no_spots_overlap(self):
        spots = city_500.grid_spots(500, 3, 1800.0, 243)
        self.assertEqual(len(spots), 500)
        shares = sorted(sum(1 for spot in spots if spot[0] == kind) for kind in range(3))
        self.assertEqual(shares, [166, 167, 167])
        places = set((round(x), round(y)) for _, x, y, _ in spots)
        self.assertEqual(len(places), 500)
        xs = sorted(set(round(x) for _, x, _, _ in spots))
        self.assertTrue(all(b - a >= 1800 for a, b in zip(xs, xs[1:])))
        self.assertTrue(all(0.0 <= yaw < 360.0 for _, _, _, yaw in spots))

    def test_the_grid_is_centred_and_the_same_for_the_same_seed(self):
        spots = city_500.grid_spots(500, 3, 1000.0, 243)
        self.assertEqual(spots, city_500.grid_spots(500, 3, 1000.0, 243))
        self.assertNotEqual(spots, city_500.grid_spots(500, 3, 1000.0, 7))
        xs = [x for _, x, _, _ in spots]
        self.assertAlmostEqual(min(xs), -max(xs))
        self.assertEqual(city_500.grid_spots(0, 3, 1000.0, 1), [])

    def test_the_cameras_look_at_the_grid(self):
        location, (pitch, yaw) = city_500.fixed_camera(10000.0)
        self.assertEqual(location[:2], (-10000.0, -10000.0))
        self.assertLess(pitch, 0.0)
        self.assertEqual(yaw, 45.0)
        start, _ = city_500.fly_camera(10000.0, 0.0)
        middle, _ = city_500.fly_camera(10000.0, 0.5)
        end, _ = city_500.fly_camera(10000.0, 2.0)
        self.assertEqual(start[:2], (-10000.0, -10000.0))
        self.assertEqual(middle[:2], (0.0, 0.0))
        self.assertEqual(end[:2], (10000.0, 10000.0))


class ReaderTests(unittest.TestCase):
    def test_stats_and_frame_summary(self):
        found = city_500.stats(range(1, 101))
        self.assertEqual(found["avg"], 50.5)
        self.assertEqual(found["p50"], 50.0)
        self.assertEqual(found["p95"], 95.0)
        self.assertEqual(found["max"], 100.0)
        self.assertIsNone(city_500.stats([]))
        summary = city_500.frame_summary([0.02] * 50)
        self.assertEqual(summary["frames"], 50)
        self.assertEqual(summary["fps"], 50.0)
        self.assertEqual(summary["frame_ms"]["avg"], 20.0)

    def test_csv_stops_at_the_details_row_and_takes_known_columns(self):
        text = ("FrameTime,GPU/Total,RHI/DrawCalls,Other,EVENTS\n"
                "10,8,100,x,\n20,9,300,y,Hitch\n"
                "[HasHeaderRowAtEnd],1,[platform],Windows\n"
                "FrameTime,GPU/Total,RHI/DrawCalls,Other,EVENTS\n")
        found = city_500.parse_csv(text)
        self.assertEqual(found["frames"], 2)
        self.assertEqual(found["frame_ms"]["avg"], 15.0)
        self.assertEqual(found["gpu_ms"]["max"], 9.0)
        self.assertEqual(found["draw_calls"]["avg"], 200.0)
        self.assertNotIn("render_thread_ms", found)
        self.assertEqual(city_500.parse_csv(""), {"frames": 0})

    def test_csv_gives_the_time_of_every_gpu_pass(self):
        text = ("FrameTime,GPUTime,GPU/Total,GPU/ShadowDepths,GPU/Translucency,EVENTS\n"
                "10,8,8,3,1,\n20,9,9,5,2,\n"
                "[HasHeaderRowAtEnd],1,[platform],Windows\n")
        found = city_500.parse_csv(text)
        self.assertEqual(found["gpu_ms"]["avg"], 8.5)
        self.assertEqual(found["gpu_passes"], {"Total": {"avg": 8.5, "p95": 9.0}, "ShadowDepths": {"avg": 4.0, "p95": 5.0},
                                               "Translucency": {"avg": 1.5, "p95": 2.0}})
        self.assertNotIn("gpu_passes", city_500.parse_csv("FrameTime,GPUTime\n10,8\n"))

    def test_memreport_gives_process_and_texture_memory(self):
        found = city_500.parse_memreport(fake_city_500.MEMREPORT % (5123.5, 5400.25))
        self.assertEqual(found["process_physical_mb"], 5123.5)
        self.assertEqual(found["process_physical_peak_mb"], 5400.25)
        self.assertEqual(found["process_virtual_mb"], 9000.0)
        self.assertEqual(found["textures_mb"], 812.5)
        self.assertEqual(city_500.parse_memreport("nothing here"), {})


class SettingTests(unittest.TestCase):
    def test_a_setting_is_set_by_its_engine_name_when_the_python_name_is_unknown(self):
        class Settings:
            values = {"bThrottleCPUWhenNotForeground": True}

            def set_editor_property(self, name, value, notify=None):
                if name not in self.values:
                    raise Exception("Failed to find property '%s'" % name)
                self.values[name] = value

            def get_editor_property(self, name):
                return self.values[name]

        settings = Settings()
        names = ("throttle_cpu_when_not_foreground", "bThrottleCPUWhenNotForeground")
        self.assertIs(city_500.set_setting(settings, names, False), False)
        self.assertEqual(settings.values["bThrottleCPUWhenNotForeground"], False)
        self.assertEqual(city_500.set_setting(settings, ("a", "b"), False), "not set")
        self.assertTrue(any(note.startswith("setting a:") for note in city_500.NOTES))
        del city_500.NOTES[:]


class DryRunTests(unittest.TestCase):
    def test_a_whole_run_places_the_copies_and_measures_both_states(self):
        with tempfile.TemporaryDirectory() as out:
            editor = fake_city_500.drive(out)
            result = fake_city_500.read_result(out)
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(editor.callbacks, {})
            self.assertEqual(editor.levels, [("/Game/PlynthPerf/L_City500", city_500.TEMPLATE)])
            # The sends level is saved before the city level is made, and the city level with its copies at the end.
            self.assertEqual(editor.saved, ["/Game/PlynthPerf/L_Sends", "/Game/PlynthPerf/L_City500", "dirty"])
            # Saving draws a frame that calls the tick again; that call is skipped, so the result still has the save.
            self.assertGreater(editor.reentered, 0)
            self.assertIs(result["saved_level"], True)
            cost = result["per_blueprint_cost"][fake_city_500.BLUEPRINTS[0]]
            self.assertEqual((cost["meshes"], cost["nanite"], cost["static"], cost["no_shadow"]), (7, 5, 6, 1))
            self.assertEqual((cost["instanced"], cost["instances"], cost["still_openings"]), (1, 40, 2))
            # The merged small parts of a floor count as a part and as merged; the instanced wall as a kit piece.
            self.assertEqual((cost["parts"], cost["merged"], cost["kit"]), (1, 1, 1))
            self.assertEqual((cost["child_parts"], cost["child_merged"], cost["child_kit"]), (0, 0, 0))
            # The still copy of the sash of glass alone is hidden for good.
            self.assertEqual((cost["hidden"], cost["child_hidden"]), (1, 0))
            # The holder of the real doors near the player is not a door of its own.
            self.assertEqual((cost["child_actors"], cost["child_meshes"], cost["child_nanite"]), (1, 1, 0))
            self.assertEqual((cost["lights"], cost["shadowed_lights"], cost["faded_lights"]), (2, 1, 1))
            self.assertEqual((cost["mesh_assets"], cost["nanite_mesh_assets"]), (8, 5))
            # The template's cloud, the flat ground and the PCG volume that scattered the copies are the three actors
            # beside them.
            self.assertEqual(result["level_counts"], {"actors": 503, "real_openings": 500})
            self.assertEqual(result["placement"], {"asked": "pcg", "used": "pcg", "note": None})
            self.assertTrue(result["world_partition"])
            self.assertEqual(editor.properties["throttle_cpu_when_not_foreground"], False)
            self.assertEqual(editor.properties["monitor_editor_performance"], False)
            self.assertTrue(editor.properties["realtime"])
            self.assertEqual(result["editor_settings"]["throttle_cpu_when_not_foreground"], False)
            # The engine's frame rate smoothing, which capped the editor at 62 frames a second, is off.
            self.assertEqual(editor.properties["bSmoothFrameRate"], False)
            self.assertEqual(result["editor_settings"]["smooth_frame_rate"], False)
            for command in ("t.MaxFPS 1000", "r.VSync 0", "r.VSyncEditor 0"):
                self.assertIn(command, result["editor_settings"]["console"])
            self.assertEqual(result["editor_settings"]["use_fixed_frame_rate"], False)
            self.assertEqual(editor.properties["enable_v_sync"], False)
            # The stand-in draws at 60 frames a second with a busy GPU, which is the work and not a cap.
            for phase in ("fixed", "fly"):
                cap = result["measures"]["empty"][phase]["frame_cap"]
                self.assertTrue(cap["measured"])
                self.assertIsNone(cap["cap_ms"])
            self.assertEqual(result["notes"], [])
            # The three probe copies that measured the buildings are gone and so is the template's landscape, the
            # piece World Partition had not loaded too, the landscape that owns the pieces last; the 500 copies stay.
            self.assertEqual(result["landscape_removed"], 4)
            self.assertEqual(editor.load_requests, [["L", "P1", "P2", "P3"]])
            self.assertEqual(editor.destroyed_kinds[:4], ["LandscapeStreamingProxy"] * 3 + ["Landscape"])
            self.assertEqual(editor.destroyed, 7)
            copies = [actor for actor in editor.actors if isinstance(actor, fake_city_500.Actor)]
            self.assertEqual(len(copies), 500)
            self.assertEqual(len(editor.actors), 503)
            # PCG put each copy on the grid spot, turn and building Python would have used, and the labels follow the spots.
            self.assert_copies_on_the_grid(result, copies, editor)
            volume = [actor for actor in editor.actors if isinstance(actor, fake_city_500.PcgVolume)][0]
            component = volume.props["pcg_component"]
            self.assertIs(component.props["is_component_partitioned"], False)
            self.assertEqual(component.props["generation_trigger"], "PCGComponentGenerationTrigger.GENERATE_ON_DEMAND")
            graph = editor.graphs[0]
            self.assertEqual(graph.path, city_500.PCG_GRAPH)
            spawners = [node.values for node in graph.nodes if node.values["kind"] == "PCGSpawnActorSettings"]
            self.assertEqual(len(spawners), 3)
            self.assertTrue(all(spawner["option"] == "PCGSpawnActorOption.NO_MERGING" and
                                spawner["attach_options"] == "PCGAttachOptions.NOT_ATTACHED" for spawner in spawners))
            self.assertEqual(result["placed"], 500)
            self.assertEqual(sorted(result["per_blueprint"]), [166, 167, 167])
            labels = set(actor.label for actor in copies)
            self.assertEqual(len(labels), 500)
            self.assertTrue(all(city_500.COPY_TAG in actor.props["tags"] for actor in copies))
            self.assertTrue(all("Plynth" in actor.props["tags"] for actor in copies))
            self.assertTrue(all(actor.folder == city_500.FOLDER for actor in copies))
            # The flat ground lies just below the copies, the engine's plane a quarter wider than the grid, always
            # loaded, and is no copy.
            ground = [actor for actor in editor.actors if isinstance(actor, fake_city_500.StaticMeshActor)][0]
            self.assertEqual(ground.mesh, city_500.GROUND_MESH)
            self.assertEqual(ground.label, city_500.GROUND_LABEL)
            self.assertLess(ground.location.z, 0.0)
            self.assertAlmostEqual(result["ground_m"], round(result["grid_m"] * city_500.GROUND_MARGIN, 1), places=1)
            self.assertEqual(ground.scale, (result["ground_m"], result["ground_m"], 1.0))
            self.assertIs(ground.props["is_spatially_loaded"], False)
            self.assertNotIn(city_500.COPY_TAG, ground.props["tags"])
            widest = 2.0 * math.hypot(1200.0, 500.0) + 800.0
            self.assertAlmostEqual(result["spacing_m"], round(widest / 100.0, 2))
            # Empty, every copy loaded, every copy loaded with the copies' lights hidden, with only the lights the near
            # lights would keep, with the template's cloud hidden and with the pieces tested in one pass; the last four
            # need no memory report. The GPU stats go to the profile, and one ProfileGPU tree of the full city's fixed
            # camera to the log.
            self.assertEqual(editor.commands.count("csvprofile start"), 12)
            self.assertEqual(editor.commands.count("csvprofile stop"), 12)
            self.assertEqual(editor.commands.count("memreport -full"), 2)
            self.assertIn("r.GPUCsvStatsEnabled 1", editor.commands)
            self.assertEqual(editor.commands.count(city_500.PROFILE_GPU), 1)
            quiet = (city_500.LIGHTS_OFF_LABEL, city_500.NEAR_LIGHTS_LABEL, city_500.CLOUDS_OFF_LABEL, city_500.HZB_LABEL)
            for label in ("empty", "city") + quiet:
                measure = result["measures"][label]
                for phase in ("fixed", "fly"):
                    self.assertGreaterEqual(measure[phase]["frames"], 590)
                    self.assertEqual(measure[phase]["csv"]["frames"], 600)
                    self.assertEqual(set(measure[phase]["csv"]["gpu_passes"]), {"Basepass", "Lights"})
                if label not in quiet:
                    self.assertIn("process_physical_mb", measure["memory"])
                else:
                    self.assertNotIn("memory", measure)
            self.assertEqual(result["measures"]["city"]["fixed"]["profile_gpu"], "editor log")
            self.assertNotIn("profile_gpu", result["measures"]["city"]["fly"])
            # The camera holds still after ProfileGPU, so its frame is one of the fixed camera.
            at = editor.commands.index(city_500.PROFILE_GPU)
            self.assertEqual(editor.commands[at + 1], "csvprofile start")
            self.assertEqual(editor.camera_at_command[at], editor.camera_at_command[at - 1])
            self.assertGreaterEqual(editor.command_times[at + 1] - editor.command_times[at],
                                    city_500.PROFILE_GPU_HOLD_SECONDS)
            # Every light of the copies is hidden for the third measure and shown again before the picture and the save,
            # as after the fourth.
            self.assertEqual((result["lights_hidden"], result["lights_shown"]), (1000, 1000))
            self.assertEqual(editor.shown_lights(), 1000)
            # The template's cloud is hidden for the fourth measure and shown again after it.
            self.assertEqual((result["clouds_hidden"], result["clouds_shown"]), (1, 1))
            cloud = [actor for actor in editor.actors if isinstance(actor, fake_city_500.VolumetricCloud)][0]
            self.assertIs(cloud.cloud.props["visible"], True)
            # The fifth measure tests the pieces without Nanite in one pass, and the editor's own value comes back
            # after it, before the picture.
            hzb = editor.commands.index("r.HZBOcclusion 1")
            back = editor.commands.index("r.HZBOcclusion 0")
            self.assertEqual(editor.commands[hzb:back].count("csvprofile start"), 2)
            self.assertEqual((result["hzb_before"], result["hzb_set"]), (0, True))
            self.assertEqual(editor.variables["r.HZBOcclusion"], 0)
            self.assertEqual(result["project"]["hzb_occlusion"], 0)
            # The census counts every copy's mesh components, door and window leaves included. The hidden sash is never
            # drawn, so it is counted apart from those drawn without Nanite: the window's leaf and the far glass twin,
            # each with its reason. The cup has no distance field lighting and no collision. Brick is shared between
            # the buildings, glass is the building's own, steel a plain material.
            census = result["census"]
            self.assertEqual((census["copies"], census["components"], census["not_nanite"]), (500, 4000, 1000))
            self.assertEqual((census["hidden"], census["hidden_not_nanite"]), (500, 500))
            self.assertEqual(census["not_nanite_by_reason"], {"far glass twin": 500, "other": 500})
            self.assertNotIn("no_occlusion_test", census)
            self.assertEqual((census["no_distance_field"], census["no_collision"]), (500, 500))
            self.assertEqual((census["materials"], census["material_instances"], census["shared_material_instances"]),
                             (3, 2, 1))
            lit = result["measures"]["city"]["fixed"]["csv"]["gpu_passes"]["Lights"]["avg"]
            dark = result["measures"][city_500.LIGHTS_OFF_LABEL]["fixed"]["csv"]["gpu_passes"]["Lights"]["avg"]
            self.assertEqual((lit, dark), (10.0, 0.0))
            # The near lights measure keeps only the lights of the copies near the fixed camera, as their components
            # would in the game, counts them as the engine holds them and as the rule gives them, and along the fly
            # path, and shows every light again after it.
            near = result["near_lights"]
            self.assertEqual((near["copies"], near["lights"], near["draw_scale"]), (500, 1000, 1.0))
            self.assertEqual(near["registered_fixed"], near["rule_fixed"])
            self.assertGreater(near["registered_fixed"], 0)
            self.assertLess(near["registered_fixed"], 100)
            self.assertLessEqual(near["fly"]["fewest"], near["fly"]["mean"])
            self.assertLessEqual(near["fly"]["mean"], near["fly"]["most"])
            self.assertLess(near["fly"]["most"], 1000)
            some = result["measures"][city_500.NEAR_LIGHTS_LABEL]["fixed"]["csv"]["gpu_passes"]["Lights"]["avg"]
            self.assertGreater(some, dark)
            self.assertLess(some, lit)
            self.assertEqual(city_500.CAMERA_FOLLOWERS, [])
            empty, city = result["measures"]["empty"], result["measures"]["city"]
            self.assertGreater(city["fixed"]["csv"]["draw_calls"]["avg"], empty["fixed"]["csv"]["draw_calls"]["avg"])
            self.assertGreater(city["memory"]["process_physical_mb"], empty["memory"]["process_physical_mb"])
            # The fly path moves the camera across the grid; the fixed camera stays put.
            heights = set(round(camera[2]) for camera in editor.cameras)
            self.assertEqual(heights, {round(city_500.FIXED_HEIGHT_CM), round(city_500.FLY_HEIGHT_CM)})
            self.assertGreater(len(set(camera[0] for camera in editor.cameras)), 100)
            self.assertTrue(os.path.isfile(result["picture"]))

    # Checks that every copy stands on its own grid spot with its turn and building, labelled by the spot's number.
    def assert_copies_on_the_grid(self, result, copies, editor):
        spots = city_500.grid_spots(result["count"], 3, result["spacing_m"] * 100.0, result["seed"])
        for actor in copies:
            kind, x, y, yaw = spots[int(actor.label[len("Perf_"):])]
            self.assertAlmostEqual(actor.location.x, x)
            self.assertAlmostEqual(actor.location.y, y)
            self.assertAlmostEqual(actor.rotation.yaw, yaw)
            self.assertIs(actor.cls, editor.classes[fake_city_500.BLUEPRINTS[kind]])
        self.assertEqual(len(set(actor.label for actor in copies)), len(copies))

    def test_python_places_the_copies_when_pcg_is_missing_or_falls_short(self):
        for case, why in (("missing", "the PCG volume could not be placed"), ("short", "PCG spawned 15 of 30 copies")):
            with tempfile.TemporaryDirectory() as out:
                with tempfile.TemporaryDirectory() as folder, fake_city_500.stand_in(folder) as editor:
                    editor.pcg = case
                    city_500.run(fake_city_500.write_settings(out, count=30, warmup_seconds=1.0, measure_seconds=1.0))
                    while editor.callbacks and editor.ticks < 100000:
                        editor.clock["now"] += editor.frame_seconds
                        editor.ticks += 1
                        editor.callbacks[1](editor.frame_seconds)
                result = fake_city_500.read_result(out)
                self.assertTrue(result["ok"], result["error"])
                self.assertEqual(result["placement"]["used"], "python")
                self.assertIn(why, result["placement"]["note"])
                # What PCG made is gone: no volume, and only the 30 copies Python placed, beside the ground and the
                # template's cloud.
                copies = [actor for actor in editor.actors if isinstance(actor, fake_city_500.Actor)]
                self.assertEqual(len(copies), 30)
                self.assertFalse(any(isinstance(actor, fake_city_500.PcgVolume) for actor in editor.actors))
                self.assertEqual(result["level_counts"]["actors"], 32)
                self.assert_copies_on_the_grid(result, copies, editor)

    def test_unreal_5_9_generates_with_the_pcg_editor_subsystem(self):
        with tempfile.TemporaryDirectory() as out:
            with tempfile.TemporaryDirectory() as folder, fake_city_500.stand_in(folder) as editor:
                editor.pcg_api = "subsystem"
                city_500.run(fake_city_500.write_settings(out, count=30, warmup_seconds=1.0, measure_seconds=1.0))
                while editor.callbacks and editor.ticks < 100000:
                    editor.clock["now"] += editor.frame_seconds
                    editor.ticks += 1
                    editor.callbacks[1](editor.frame_seconds)
            result = fake_city_500.read_result(out)
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(result["placement"], {"asked": "pcg", "used": "pcg", "note": None})
            self.assertEqual(editor.pcg_editor.runs, 1)
            copies = [actor for actor in editor.actors if isinstance(actor, fake_city_500.Actor)]
            self.assert_copies_on_the_grid(result, copies, editor)

    def test_a_pcg_generation_that_fails_falls_back_to_python_with_the_editors_error(self):
        with tempfile.TemporaryDirectory() as out:
            with tempfile.TemporaryDirectory() as folder, fake_city_500.stand_in(folder) as editor:
                editor.pcg_api = "subsystem"
                editor.pcg_error = "Error: Execution source is already generating."
                city_500.run(fake_city_500.write_settings(out, count=30, warmup_seconds=1.0, measure_seconds=1.0))
                while editor.callbacks and editor.ticks < 100000:
                    editor.clock["now"] += editor.frame_seconds
                    editor.ticks += 1
                    editor.callbacks[1](editor.frame_seconds)
            result = fake_city_500.read_result(out)
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(result["placement"]["used"], "python")
            self.assertIn("PCG did not generate: Error: Execution source is already generating.",
                          result["placement"]["note"])
            copies = [actor for actor in editor.actors if isinstance(actor, fake_city_500.Actor)]
            self.assertEqual(len(copies), 30)

    def test_python_placement_can_be_asked_for(self):
        with tempfile.TemporaryDirectory() as out:
            editor = fake_city_500.drive(out, count=30, warmup_seconds=1.0, measure_seconds=1.0, placement="python")
            result = fake_city_500.read_result(out)
            self.assertEqual(result["placement"], {"asked": "python", "used": "python", "note": None})
            self.assertEqual(editor.graphs, [])
        with tempfile.TemporaryDirectory() as out:
            with self.assertRaisesRegex(ValueError, "pcg or python"):
                fake_city_500.drive(out, count=3, placement="stamps")

    def test_the_streaming_session_opens_the_saved_level_and_measures_the_street_and_the_roofs(self):
        with tempfile.TemporaryDirectory() as out:
            editor = fake_city_500.drive(out, stream=True, count=30, warmup_seconds=1.0, measure_seconds=1.0)
            city = fake_city_500.read_result(out)
            result = fake_city_500.read_result(out, "stream.json")
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(result["format"], city_500.STREAM_FORMAT)
            self.assertEqual(editor.loaded, ["/Game/PlynthPerf/L_City500"])
            self.assertEqual(editor.simulate_calls, 1)
            self.assertEqual(editor.ended, 1)
            self.assertIn("wp.Runtime.EnableSimulationStreamingSource 1", editor.commands)
            for label in ("street", "above"):
                measure = result["measures"][label]
                for phase in ("fixed", "fly"):
                    self.assertGreater(measure[phase]["frames"], 0)
                    self.assertTrue(measure[phase]["csv"])
                # One copy stands for the player, so its doors and windows are real and every other copy's are still,
                # and only its two lights are in the scene.
                self.assertEqual(result["counts"][label], {"copies": 30, "hlod_actors": 16, "actors": 16,
                                                           "near_copies": 1, "real_openings": 32, "lights": 60,
                                                           "registered_lights": 2})
                self.assertEqual((result["watch"][label]["copies"], result["watch"][label]["light_copies"]), (30, 30))
            # The street camera stands at eye height in a street, never inside a building column.
            street = [camera for camera in editor.cameras if round(camera[2]) == round(city_500.STREET_HEIGHT_CM)]
            self.assertTrue(street)
            spacing = city["spacing_m"] * 100.0
            columns = set(x for _, x, _, _ in city_500.grid_spots(30, 3, spacing, city["seed"]))
            self.assertAlmostEqual(min(abs(street[0][0] - x) for x in columns), spacing / 2.0, places=3)
            self.assertGreater(len(set(camera[1] for camera in street)), 10)
            self.assertIn(round(city_500.FIXED_HEIGHT_CM), set(round(camera[2]) for camera in editor.cameras))

    def test_the_street_camera_walks_along_the_street(self):
        self.assertEqual(city_500.street_camera(100.0, 0.0), ((100.0, -city_500.STREET_PATH_CM / 2.0,
                                                               city_500.STREET_HEIGHT_CM), (0.0, 90.0)))
        self.assertEqual(city_500.street_camera(100.0, 2.0)[0][1], city_500.STREET_PATH_CM / 2.0)
        spots = city_500.grid_spots(9, 3, 1000.0, 1)
        self.assertEqual(city_500.street_x(spots, 1000.0), 500.0)
        spots = city_500.grid_spots(4, 2, 1000.0, 1)
        self.assertEqual(abs(city_500.street_x(spots, 1000.0)), 0.0)

    def test_engine_calls_the_run_can_do_without_are_noted_and_skipped(self):
        def missing(*args):
            raise AttributeError("module 'unreal' has no attribute 'Missing'")

        with tempfile.TemporaryDirectory() as out:
            with tempfile.TemporaryDirectory() as folder, fake_city_500.stand_in(folder) as editor:
                unreal = fake_city_500.UNREAL
                unreal.find_object = missing
                unreal.load_class = missing
                unreal.WorldPartitionBlueprintLibrary.get_data_layer_manager = staticmethod(missing)
                unreal.WorldPartitionBlueprintLibrary.get_actor_descs = staticmethod(missing)
                unreal.AutomationLibrary.finish_loading_before_screenshot = staticmethod(missing)
                editor.set_level_viewport_camera_info = missing
                city_500.run(fake_city_500.write_settings(out, count=6, warmup_seconds=1.0, measure_seconds=1.0))
                while editor.callbacks and editor.ticks < 100000:
                    editor.clock["now"] += editor.frame_seconds
                    editor.ticks += 1
                    editor.callbacks[1](editor.frame_seconds)
                unreal.__dict__.pop("load_class", None)
            result = fake_city_500.read_result(out)
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(result["placed"], 6)
            self.assertIsNone(result["world_partition"])
            # Without the list of the level's actors only the landscape pieces already loaded are taken out.
            self.assertEqual(result["landscape_removed"], 3)
            self.assertIn("not set", result["editor_settings"]["throttle_cpu_when_not_foreground"])
            notes = " | ".join(result["notes"])
            for what in ("finding the editor performance settings", "checking for World Partition",
                         "loading the landscape", "waiting for shaders and textures", "moving the viewport camera"):
                self.assertIn(what, notes)
            self.assertEqual(len(result["notes"]), len(set(result["notes"])))

    def test_the_cloud_and_hzb_measures_can_be_left_out_and_the_census_notes_missing_settings(self):
        with tempfile.TemporaryDirectory() as out:
            with tempfile.TemporaryDirectory() as folder, fake_city_500.stand_in(folder) as editor:
                bare = fake_city_500.Part(static_mesh=fake_city_500.mesh("/Game/P/SM_Bare", False))
                # Each copy gets one more mesh component, which has none of the settings the census reads.
                original = fake_city_500.Actor.__init__

                def with_bare(actor, cls, location, rotation):
                    original(actor, cls, location, rotation)
                    actor.parts["StaticMeshComponent"].append(bare)
                fake_city_500.Actor.__init__ = with_bare
                try:
                    city_500.run(fake_city_500.write_settings(out, count=4, warmup_seconds=1.0, measure_seconds=1.0,
                                                              clouds_off=False, hzb=False))
                    while editor.callbacks and editor.ticks < 100000:
                        editor.clock["now"] += editor.frame_seconds
                        editor.ticks += 1
                        editor.callbacks[1](editor.frame_seconds)
                finally:
                    fake_city_500.Actor.__init__ = original
            result = fake_city_500.read_result(out)
            self.assertTrue(result["ok"], result["error"])
            self.assertNotIn(city_500.CLOUDS_OFF_LABEL, result["measures"])
            self.assertNotIn("clouds_hidden", result)
            self.assertNotIn(city_500.HZB_LABEL, result["measures"])
            self.assertNotIn("r.HZBOcclusion 1", editor.commands)
            self.assertEqual(result["census"]["not_nanite"], 12)
            notes = " | ".join(result["notes"])
            for what in ("distance field lighting", "collision", "materials"):
                self.assertIn("the census found no %s setting" % what, notes)

    def test_a_missing_blueprint_ends_the_run_with_an_error(self):
        with tempfile.TemporaryDirectory() as out:
            editor = fake_city_500.drive(out, blueprints=["/Game/Plynth/Missing/BP_Missing"])
            result = fake_city_500.read_result(out)
            self.assertFalse(result["ok"])
            self.assertIn("BP_Missing", result["error"])
            self.assertEqual(editor.callbacks, {})
            self.assertEqual(editor.ticks, 0)

    def test_a_profile_file_that_never_comes_is_given_up_after_the_wait(self):
        with tempfile.TemporaryDirectory() as out:
            with tempfile.TemporaryDirectory() as folder, fake_city_500.stand_in(folder) as editor:
                editor.execute_console_command = lambda world, command: editor.commands.append(command)
                fake_city_500.UNREAL.SystemLibrary.execute_console_command = staticmethod(editor.execute_console_command)
                city_500.run(fake_city_500.write_settings(out, count=4, warmup_seconds=1.0, measure_seconds=1.0))
                while editor.callbacks and editor.ticks < 100000:
                    editor.clock["now"] += editor.frame_seconds
                    editor.ticks += 1
                    editor.callbacks[1](editor.frame_seconds)
            result = fake_city_500.read_result(out)
            self.assertTrue(result["ok"], result["error"])
            self.assertIsNone(result["measures"]["city"]["fixed"]["csv"])
            self.assertIsNone(result["measures"]["city"]["memory"])


class FrameCapTests(unittest.TestCase):
    def test_the_run_lifts_every_cap_on_the_editor_frame_rate(self):
        for command in ("t.MaxFPS 1000", "r.VSync 0", "r.VSyncEditor 0"):
            self.assertIn(command, city_500.CONSOLE_SETUP)
        self.assertIn(("smooth_frame_rate", "bSmoothFrameRate", False), city_500.ENGINE_SETTINGS)

    def test_the_runner_starts_the_editor_with_smoothing_off(self):
        runner = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "perf-editor.ps1")
        with open(runner, "r", encoding="utf-8") as handle:
            text = handle.read()
        self.assertIn("-ini:Engine:[/Script/Engine.Engine]:bSmoothFrameRate=False", text)
        for entry in ("[/Script/Engine.Engine]:bUseFixedFrameRate=False", "[/Script/UnrealEd.EditorEngine]:bSmoothFrameRate=False",
                      "[ConsoleVariables]:t.MaxFPS=1000", "[ConsoleVariables]:r.VSync=0", "[ConsoleVariables]:r.VSyncEditor=0",
                      "[/Script/UnrealEd.EditorPerformanceSettings]:bEnableVSync=False"):
            self.assertIn(entry, text)

    def test_the_run_uncaps_the_project_and_checks_the_empty_level(self):
        runner = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "run-perf.ps1")
        with open(runner, "r", encoding="utf-8") as handle:
            text = handle.read()
        self.assertEqual(text.count("Invoke-PerfProject @('uncap', $project)"), 2)
        self.assertIn("Add-Step 'empty: the frame time sits at no frame rate cap'", text)
        self.assertIn("'frame_cap'", text)

    def test_the_frames_are_timed_with_a_fine_clock(self):
        # time.monotonic steps in 15.6 ms in the editor's Python 3.11, which held the count at 64 frames a second.
        self.assertIs(city_500.clock, city_500.time.perf_counter)
        self.assertIn(1.0, city_500.CAPS_MS)

    def test_a_frame_held_at_a_cap_while_the_work_idles_is_found(self):
        cap = city_500.frame_cap
        self.assertAlmostEqual(cap(16.6, 4.0, 9.0), 16.667)
        self.assertAlmostEqual(cap(8.4, 3.0, 4.0), 8.333)
        self.assertAlmostEqual(cap(33.0, 5.0, 10.0), 33.333)
        # The 0.5.5 run: 64 frames a second counted, GPU 4.07 ms, game thread 9.67 ms.
        self.assertAlmostEqual(cap(15.62, 4.07, 9.67), 15.625)
        # Busy frames near a cap are the work, and frames off every cap are free.
        self.assertIsNone(cap(16.6, 14.0, 9.0))
        self.assertIsNone(cap(16.6, 4.0, 13.0))
        self.assertIsNone(cap(12.0, 4.0, 9.0))
        self.assertIsNone(cap(17.5, 4.0, 9.0))
        self.assertIsNone(cap(16.6, None, 9.0))
        self.assertIsNone(cap(None, 4.0, 9.0))

    def test_a_phase_is_checked_by_the_script_frames_and_the_engine_frames(self):
        def entry(script, engine, gpu=4.0, game=6.0):
            csv = {"frame_ms": {"avg": engine}, "gpu_ms": {"avg": gpu}, "game_thread_ms": {"avg": game}}
            return {"frame_ms": {"avg": script}, "csv": csv}
        free = city_500.phase_cap(entry(6.3, 6.3))
        self.assertEqual((free["measured"], free["cap_ms"]), (True, None))
        clock = city_500.phase_cap(entry(15.62, 6.3))
        self.assertEqual((clock["cap_ms"], clock["source"]), (15.625, "script"))
        engine = city_500.phase_cap(entry(12.0, 8.33))
        self.assertEqual((engine["cap_ms"], engine["source"]), (8.333, "engine"))
        self.assertEqual(city_500.phase_cap(entry(1.0, 1.0, 0.2, 0.3), city_500.CAPS_MS)["cap_ms"], 1.0)
        self.assertFalse(city_500.phase_cap({"frame_ms": {"avg": 16.6}, "csv": None})["measured"])


if __name__ == "__main__":
    unittest.main()
