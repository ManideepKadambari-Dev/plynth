"""Tests of the packaged game perf run: the level and camera sequence the editor session builds with a stand-in editor,
the split of the game's CSV profile at the sequence's shot events, and the report packaged_report.py writes."""
import contextlib
import io
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_city_500  # noqa: E402
from fake_city_500 import city_500  # noqa: E402
import packaged_report  # noqa: E402
import perf_numbers  # noqa: E402

RUNNERS = os.path.join(HERE, "..")


# Reads one of the PowerShell runners as text.
def runner_text(name):
    with open(os.path.join(RUNNERS, name), "r", encoding="utf-8") as handle:
        return handle.read()


class CsvSplitTests(unittest.TestCase):
    def test_the_profile_splits_at_the_shot_events_without_their_time_or_category(self):
        text = "\n".join([
            "FrameTime,GPUTime,GPU/Basepass,EVENTS",
            "50.0,40.0,9.0,",
            "10.0,8.0,1.0,Warm##0.000100",
            "10.0,8.0,1.0,",
            "6.0,5.0,2.0,Cmd: stat unit;Fixed##0.002000",
            "6.0,5.0,2.0,",
            "6.0,5.0,2.0,",
            "4.0,3.0,1.5,Movie/Fly##0.000300",
            "4.0,3.0,1.5,",
            "[HasHeaderRowAtEnd],1,[platform],Windows",
            "FrameTime,GPUTime,GPU/Basepass,EVENTS"])
        parts = perf_numbers.csv_segments(text, {"Warm", "Fixed", "Fly"})
        self.assertEqual(sorted(parts), ["Fixed", "Fly", "Warm"])
        self.assertEqual((parts["Warm"]["frames"], parts["Fixed"]["frames"], parts["Fly"]["frames"]), (2, 3, 2))
        self.assertEqual(parts["Fixed"]["frame_ms"]["avg"], 6.0)
        self.assertEqual(parts["Fly"]["gpu_ms"]["avg"], 3.0)
        self.assertEqual(parts["Fixed"]["gpu_passes"]["Basepass"]["avg"], 2.0)
        # The frames before the first mark, such as loading, belong to no part.
        self.assertNotIn(50.0, [parts[mark]["frame_ms"]["max"] for mark in parts])
        self.assertEqual(perf_numbers.row_events(["A", "EVENTS"], ["1", "X##0.1; Cat/Y##0.2"]), ["X", "Y"])
        self.assertEqual(perf_numbers.csv_segments("FrameTime\n5.0\n", {"Warm"}), {})

    def test_the_whole_profile_reads_as_before(self):
        text = "FrameTime,GPUTime,EVENTS\n10.0,8.0,\n20.0,9.0,Mark##0.1\n"
        found = perf_numbers.parse_csv(text)
        self.assertEqual((found["frames"], found["frame_ms"]["avg"], found["gpu_ms"]["max"]), (2, 15.0, 9.0))


class SequencePlanTests(unittest.TestCase):
    def test_the_shots_warm_up_then_measure_then_end(self):
        plan = city_500.shot_plan(30.0, 10.0)
        self.assertEqual([shot["name"] for shot in plan], [name for name, _, _ in city_500.SHOTS])
        self.assertEqual([shot["end"] - shot["start"] for shot in plan], [900, 300, 300, 300, 300, 60])
        self.assertTrue(all(plan[index]["end"] == plan[index + 1]["start"] for index in range(len(plan) - 1)))
        self.assertEqual(plan[0]["start"], 0)
        self.assertEqual(plan[-1]["name"], city_500.STOP_SHOT)
        measured = [shot["name"] for shot in plan if shot["name"] in city_500.MEASURE_SHOTS.values()]
        self.assertEqual(measured, ["PlynthMeasureFixed", "PlynthMeasureFly"])
        # The warm up and the measure play the same cameras.
        self.assertEqual([shot["view"] for shot in plan[1:3]], [shot["view"] for shot in plan[3:5]])

    def test_the_camera_holds_the_fixed_view_and_flies_the_editor_path(self):
        half = 39000.0
        plan = city_500.shot_plan(30.0, 10.0)
        keys = city_500.sequence_keys(half, plan)
        fixed = city_500.fixed_camera(half)
        start, end = city_500.fly_camera(half, 0.0), city_500.fly_camera(half, 1.0)
        fly = [shot for shot in plan if shot["name"] == "PlynthMeasureFly"][0]
        self.assertIn((fly["start"], start[0], start[1], "LINEAR"), keys)
        self.assertIn((fly["end"] - 1, end[0], end[1], "CONSTANT"), keys)
        measure = [shot for shot in plan if shot["name"] == "PlynthMeasureFixed"][0]
        self.assertIn((measure["start"], fixed[0], fixed[1], "CONSTANT"), keys)
        frames = [key[0] for key in keys]
        self.assertEqual(frames, sorted(frames))
        self.assertEqual(len(frames), len(set(frames)))


class PackageRunTests(unittest.TestCase):
    def test_the_package_session_saves_the_city_with_its_sequence_and_measures_nothing(self):
        with tempfile.TemporaryDirectory() as out:
            editor = fake_city_500.drive_package(out)
            result = fake_city_500.read_result(out, "package.json")
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(result["format"], city_500.PACKAGE_FORMAT)
            self.assertEqual(editor.callbacks, {})
            self.assertEqual(result["notes"], [])
            # The same copies on the same grid as the editor run, every one always loaded, as is the PCG volume.
            self.assertEqual((result["placed"], result["placement"]["used"]), (500, "pcg"))
            copies = [actor for actor in editor.actors if isinstance(actor, fake_city_500.Actor)]
            self.assertTrue(all(actor.props["is_spatially_loaded"] is False for actor in copies))
            volume = [actor for actor in editor.actors if isinstance(actor, fake_city_500.PcgVolume)][0]
            self.assertIs(volume.props["is_spatially_loaded"], False)
            self.assertEqual(result["kept_loaded"], 501)
            self.assertEqual(result["census"]["copies"], 500)
            # Nothing is measured in the editor, and the level is saved with the sequence assets.
            self.assertNotIn("csvprofile start", editor.commands)
            self.assertEqual(result["measures"], {})
            self.assertEqual(editor.saved, ["/Game/PlynthPerf/L_Sends", "/Game/PlynthPerf/L_City500", "dirty"])
            self.assertIs(result["saved_level"], True)

            sequence = result["sequence"]
            self.assertEqual((sequence["rate"], sequence["frames"], sequence["seconds"]), (30, 2160, 72.0))
            self.assertEqual(sequence["stop_shot"], "PlynthEnd")
            self.assertEqual(sequence["measure_shots"], {"fixed": "PlynthMeasureFixed", "fly": "PlynthMeasureFly"})
            main = editor.sequences[0]
            self.assertEqual(main.path, "/Game/PlynthPerf/LS_PlynthPerf_Packaged")
            self.assertEqual((main.rate, main.start, main.end), ((30, 1), 0, 2160))
            # The camera sees as wide as the editor's, fills the screen and stays loaded.
            camera = main.bindings[0].actor
            self.assertEqual(camera.label, city_500.CAMERA_LABEL)
            lens = camera.props["camera_component"].values
            self.assertEqual((lens["field_of_view"], lens["constrain_aspect_ratio"]), (90.0, False))
            self.assertIs(camera.props["is_spatially_loaded"], False)
            # Its transform holds the fixed camera and flies the editor's path; the camera cut follows it all along.
            moves = main.bindings[0].tracks[0].sections[0]
            self.assertEqual(moves.range, (0, 2160))
            channels = dict((channel.props["channel_name"], channel) for channel in moves.channels)
            heights = set(value for _, value, _ in channels["Location.Z"].keys)
            self.assertEqual(heights, {city_500.FIXED_HEIGHT_CM, city_500.FLY_HEIGHT_CM})
            self.assertEqual(set(value for _, value, _ in channels["Rotation.Z"].keys), {45.0})
            self.assertEqual(channels["Scale.X"].keys, [])
            self.assertIn("MovieSceneKeyInterpolation.LINEAR", [mode for _, _, mode in channels["Location.X"].keys])
            cut = main.tracks_of("MovieSceneCameraCutTrack")[0].sections[0]
            self.assertEqual((cut.range, cut.values["camera"]), ((0, 2160), ("binding", main.path, 0)))
            # One shot for each name, each its own sub sequence of that name, so the game writes the name as an event.
            shots = main.tracks_of("MovieSceneCinematicShotTrack")[0].sections
            names = [name for name, _, _ in city_500.SHOTS]
            self.assertEqual([shot.values["shot_name"] for shot in shots], names)
            self.assertEqual([shot.values["sequence"].get_name() for shot in shots], names)
            self.assertEqual([shot.values["sequence"].path.rsplit("/", 1)[0] for shot in shots], [city_500.SHOT_FOLDER] * 6)
            self.assertEqual([shot.range for shot in shots],
                             [(int(item["start_s"] * 30), int(item["end_s"] * 30)) for item in sequence["shots"]])
            # The sequence actor plays it as the game starts, with the player hidden and still, always loaded.
            player = [actor for actor in editor.actors if isinstance(actor, fake_city_500.Placed)
                      and actor.cls is fake_city_500.LevelSequenceActor][0]
            self.assertIs(player.sequence, main)
            playback = player.props["playback_settings"].values
            for name in ("auto_play", "disable_movement_input", "disable_look_at_input", "hide_player", "hide_hud"):
                self.assertIs(playback[name], True)
            self.assertIs(player.props["is_spatially_loaded"], False)


class ReportTests(unittest.TestCase):
    # Runs the package session, writes the profiles of two game passes and a packaged.json as the runner does, and
    # gives the run folder's answer and report text.
    def report(self, folder, lower_csv=True):
        out = os.path.join(folder, "package")
        fake_city_500.drive_package(out)
        package = fake_city_500.read_result(out, "package.json")
        passes = []
        for name, level, cost in (("epic", 3, 1.0), ("lower", 2, 0.7)):
            csv = os.path.join(folder, "packaged-%s.csv" % name)
            if name == "epic" or lower_csv:
                fake_city_500.write_game_csv(csv, package["sequence"], cost=cost)
            passes.append({"name": name, "scalability": level, "csv_file": csv, "exit_code": 0, "timed_out": False,
                           "seconds": 140.5, "memory": {"private_mb": 6100.0, "working_set_mb": 5800.0, "samples": 70}})
        run = {"engine_version": "5.8.0", "resolution": "1920x1080", "dry_run": True, "package": package,
               "cook": {"seconds": 2400, "ok": True}, "passes": passes}
        with open(os.path.join(folder, "packaged.json"), "w", encoding="utf-8") as handle:
            json.dump(run, handle)
        answer = packaged_report.write_report(folder)
        with open(os.path.join(folder, "perf-packaged.md"), "r", encoding="utf-8") as handle:
            return answer, handle.read()

    def test_the_report_gives_each_pass_its_measured_cameras_apart_from_the_warm_up(self):
        with tempfile.TemporaryDirectory() as folder:
            answer, text = self.report(folder)
            self.assertEqual(answer["measured"], {"epic": {"fixed": True, "fly": True}, "lower": {"fixed": True, "fly": True}})
            self.assertIn("## Epic settings (scalability 3)", text)
            self.assertIn("## High settings (scalability 2)", text)
            self.assertIn("1920x1080", text)
            # The measured frames cost 7 ms at Epic, the warm up 9 ms, so the two read apart.
            self.assertIn("- fixed camera: 600 frames, frame 7.10 ms avg", text)
            self.assertIn("- fly path: 600 frames, frame 7.10 ms avg", text)
            self.assertIn("PlynthWarmFly frame 9.10 ms avg", text)
            self.assertIn("fixed camera GPU by pass: Lumen 2.50 ms, Basepass 1.50 ms", text)
            self.assertIn("of them occlusion tests 900", text)
            self.assertIn("private bytes 6100 MB at most", text)
            self.assertIn("4000 mesh components in 500 copies, 500 of them hidden for good", text)
            self.assertIn("1000 drawn without Nanite", text)
            self.assertIn("- drawn without Nanite by reason: far glass twin 500, other 500", text)
            self.assertIn("3 unique materials, 2 of them material instances, 1 shared between buildings", text)
            self.assertIn("Cooking and staging took 40.0 minutes.", text)
            with open(os.path.join(folder, "perf-packaged.json"), "r", encoding="utf-8") as handle:
                whole = json.load(handle)
            self.assertEqual(whole["passes"][0]["phases"]["fixed"]["frames"], 600)

    def test_a_pass_without_a_profile_is_not_measured(self):
        with tempfile.TemporaryDirectory() as folder:
            answer, text = self.report(folder, lower_csv=False)
            self.assertEqual(answer["measured"]["lower"], {"fixed": False, "fly": False})
            self.assertIn("- fixed camera: not measured", text)

    def test_the_command_line_answers_with_one_json_line(self):
        printed = io.StringIO()
        with tempfile.TemporaryDirectory() as folder, contextlib.redirect_stdout(printed):
            self.assertEqual(packaged_report.main([folder]), 1)
        answer = json.loads(printed.getvalue())
        self.assertIs(answer["ok"], False)
        self.assertIn("packaged.json", answer["error"])


class RunnerTests(unittest.TestCase):
    def test_the_game_profile_stops_on_the_end_shot_and_ends_the_game(self):
        text = runner_text("run-packaged-perf.ps1")
        for part in ("-csvStopOnEvent=$stopShot", "-ExitAfterCsvProfiling", "-csvGpuStats", "-RenderOffscreen",
                     "scalability $scalability", "bSmoothFrameRate=False", "'-clientconfig=Development'", "'-cook'",
                     "city_500.package(", "@('epic', 3), @('lower', $LowerScalability)"):
            self.assertIn(part, text)
        self.assertIn("stop_shot", text)

    def test_both_runners_give_the_editor_the_shared_readers(self):
        for name in ("run-perf.ps1", "run-packaged-perf.ps1"):
            text = runner_text(name)
            self.assertIn("Copy-Item (Join-Path $perfScripts 'perf_numbers.py') $scripts", text)
            self.assertIn(". (Join-Path $PSScriptRoot 'perf-editor.ps1')", text)


if __name__ == "__main__":
    unittest.main()
