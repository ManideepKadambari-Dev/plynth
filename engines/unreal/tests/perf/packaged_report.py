"""Writes the report of a packaged game perf run: perf-packaged.md and perf-packaged.json in the run folder.

tests/unreal/run-packaged-perf.ps1 writes packaged.json in the run folder (what the editor session built, the cook, and
for each pass of the game its scalability level, its CSV profile and the memory of the game process), then runs
    python -I packaged_report.py <run folder>
The CSV profile of each pass is split at the shot events of the level sequence, so the measured fixed camera and fly
path read apart from the warm up. The answer is one JSON line on standard output.
"""

import gzip
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from perf_numbers import csv_segments  # noqa: E402

SCALABILITY_NAMES = {0: "Low", 1: "Medium", 2: "High", 3: "Epic", 4: "Cinematic"}
# The values of one phase line, as in perf.md: the key in the CSV stats, the words, and whether it is milliseconds.
PHASE_VALUES = (("gpu_ms", "GPU", True), ("game_thread_ms", "game thread", True), ("render_thread_ms", "render thread", True),
                ("draw_calls", "draw calls", False), ("occlusion_draw_calls", "of them occlusion tests", False),
                ("shadow_draw_calls", "shadow draws", False), ("translucency_draw_calls", "translucent draws", False),
                ("lights", "lights", False), ("primitives", "triangles", False))
TOP_PASSES = 12


# Reads a JSON file.
def read_json(path):
    with open(path, "r", encoding="utf-8") as handle:
        return json.load(handle)


# Reads a text file, also when it is gzip packed.
def read_text(path):
    if path.endswith(".gz"):
        with gzip.open(path, "rt", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        return handle.read()


# Formats a number with the given decimals, or a dash when there is none.
def number(value, decimals=1):
    if value is None:
        return "-"
    return "%.*f" % (decimals, float(value))


# Returns the average of one stat of a phase, or None.
def average(phase, key):
    found = (phase or {}).get(key)
    return found.get("avg") if found else None


# Returns one line about one phase of a pass, in the words of perf.md: frames, frame time and rate from the CSV
# profile, then the GPU, the threads, the draws and the lights.
def phase_line(name, phase):
    if not phase or not phase.get("frames"):
        return "%s: not measured" % name
    frame = phase.get("frame_ms") or {}
    fps = 1000.0 / frame["avg"] if frame.get("avg") else None
    parts = ["%s: %d frames, frame %s ms avg, %s ms p95, %s ms p99, %s fps" % (
        name, phase["frames"], number(frame.get("avg"), 2), number(frame.get("p95"), 2), number(frame.get("p99"), 2),
        number(fps, 1))]
    for key, words, milliseconds in PHASE_VALUES:
        value = average(phase, key)
        if value is not None:
            parts.append("%s %s%s" % (words, number(value, 2 if milliseconds else 0), " ms" if milliseconds else ""))
    return ", ".join(parts)


# Returns one line with the GPU time of the costliest render passes of a phase, or None when it has none.
def gpu_pass_line(name, phase):
    passes = (phase or {}).get("gpu_passes") or {}
    ranked = sorted(((pass_name, value["avg"]) for pass_name, value in passes.items() if pass_name != "Total"),
                    key=lambda item: item[1], reverse=True)[:TOP_PASSES]
    if not ranked:
        return None
    return "%s GPU by pass: %s" % (name, ", ".join("%s %s ms" % (pass_name, number(value, 2)) for pass_name, value in ranked))


# Returns the lines on what the copies hold, from the census of the editor session, or none without one: the mesh
# components, those hidden for good (never drawn, so never tested), those drawn without Nanite with their reasons, and
# the unique materials.
def census_lines(census):
    if not census:
        return []
    lines = ["- %d mesh components in %d copies, %d of them hidden for good (%d of those without Nanite, never drawn "
             "and never tested), %d drawn without Nanite, %d without distance field lighting, %d without collision" % (
                 census.get("components", 0), census.get("copies", 0), census.get("hidden", 0),
                 census.get("hidden_not_nanite", 0), census.get("not_nanite", 0), census.get("no_distance_field", 0),
                 census.get("no_collision", 0))]
    reasons = census.get("not_nanite_by_reason") or {}
    if reasons:
        lines.append("- drawn without Nanite by reason: %s" % ", ".join(
            "%s %d" % (reason, count) for reason, count in sorted(reasons.items())))
    lines.append("- %d unique materials, %d of them material instances, %d shared between buildings" % (
        census.get("materials", 0), census.get("material_instances", 0), census.get("shared_material_instances", 0)))
    return lines


# Reads the CSV profile of one pass and splits it at the shot events: the measured fixed camera and fly path, and the
# warm up shots. Gives the parts by camera, or an empty dict without a profile.
def pass_phases(entry, sequence):
    path = entry.get("csv_file")
    if not path or not os.path.isfile(path):
        return {}
    marks = [shot["name"] for shot in sequence.get("shots", [])]
    parts = csv_segments(read_text(path), set(marks))
    measured = sequence.get("measure_shots", {})
    phases = dict((view, parts.get(mark)) for view, mark in measured.items())
    phases["warmup"] = dict((mark, parts[mark]) for mark in marks if mark in parts and mark not in measured.values()
                            and mark != sequence.get("stop_shot"))
    return phases


# Returns the title of a pass from its name and scalability level.
def pass_title(entry):
    level = entry.get("scalability")
    words = SCALABILITY_NAMES.get(level, "scalability %s" % level)
    return "%s settings (scalability %s)" % (words, level)


# Returns the lines of perf-packaged.md for the whole run.
def report_lines(run):
    package = run.get("package") or {}
    sequence = package.get("sequence") or {}
    shots = dict((shot["name"], shot) for shot in sequence.get("shots", []))
    measured = sequence.get("measure_shots", {})
    hold = (sequence.get("shots") or [{}])[0]
    measure = shots.get(measured.get("fixed"), {})
    seconds = (measure.get("end_s", 0.0) - measure.get("start_s", 0.0)) if measure else None
    names = [path.rsplit("/", 1)[-1] for path in package.get("blueprints", [])]
    shares = package.get("per_blueprint", [])
    mix = ", ".join("%s x%s" % (name, shares[index] if index < len(shares) else "?") for index, name in enumerate(names))
    lines = ["# %s Plynth buildings in a packaged game" % package.get("placed", "?"), "",
             "Unreal %s, a Development Win64 build cooked and staged from a copy of the kept perf project, run at %s "
             "without a window (-RenderOffscreen), below normal priority. %s Blueprint copies of %s on a grid %s m across, "
             "%s m apart, random turns (seed %s), every copy always loaded (no streaming, no HLOD), as in the editor "
             "run." % (run.get("engine_version", "?"), run.get("resolution", "?"), package.get("count", "?"), mix,
                       number(package.get("grid_m"), 0), number(package.get("spacing_m"), 1), package.get("seed", "?")),
             "A level sequence flies the editor run's fixed camera and fly path (%s degrees across): a %s s hold, both "
             "once to warm up, then both again, measured for %s s each from the CSV profile of the game." % (
                 number(sequence.get("field_of_view"), 0), number(hold.get("end_s"), 0), number(seconds, 0)), ""]
    for entry in run.get("passes", []):
        phases = entry.get("phases") or {}
        lines.append("## " + pass_title(entry))
        for view, words in (("fixed", "fixed camera"), ("fly", "fly path")):
            lines.append("- " + phase_line(words, phases.get(view)))
            gpu = gpu_pass_line(words, phases.get(view))
            if gpu:
                lines.append("  - " + gpu)
        warm = phases.get("warmup") or {}
        if warm:
            lines.append("- warm up: " + ", ".join("%s frame %s ms avg, %s ms max" % (
                mark, number(average(part, "frame_ms"), 2), number((part.get("frame_ms") or {}).get("max"), 1))
                for mark, part in warm.items()))
        memory = entry.get("memory") or {}
        fly = phases.get("fly") or {}
        lines.append("- memory: game process private bytes %s MB at most, working set %s MB at most; physical memory "
                     "used on the fly path %s MB (CSV)" % (number(memory.get("private_mb"), 0),
                                                           number(memory.get("working_set_mb"), 0),
                                                           number(average(fly, "physical_used_mb"), 0)))
        lines.append("- the game ran %s s and ended with %s" % (
            number(entry.get("seconds"), 0), "a timeout" if entry.get("timed_out") else "code %s" % entry.get("exit_code")))
        lines += census_lines(package.get("census"))
        lines.append("")
    cook = run.get("cook") or {}
    if cook:
        lines.append("Cooking and staging took %s minutes." % number((cook.get("seconds") or 0) / 60.0, 1))
    placing = package.get("placement") or {}
    lines.append("The copies were placed with %s." % ("a PCG graph" if placing.get("used") == "pcg" else "Python"))
    for note in package.get("notes", []):
        lines.append("Skipped engine call: %s" % note)
    return lines


# Reads packaged.json in the run folder, splits each pass's profile, writes perf-packaged.json and perf-packaged.md,
# and gives the answer: for each pass whether its fixed camera and fly path were measured.
def write_report(folder):
    run = read_json(os.path.join(folder, "packaged.json"))
    sequence = (run.get("package") or {}).get("sequence") or {}
    measured = {}
    for entry in run.get("passes", []):
        entry["phases"] = pass_phases(entry, sequence)
        measured[entry.get("name")] = dict((view, bool((entry["phases"].get(view) or {}).get("frames")))
                                           for view in ("fixed", "fly"))
    with open(os.path.join(folder, "perf-packaged.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(run, handle, indent=2)
        handle.write("\n")
    lines = report_lines(run)
    with open(os.path.join(folder, "perf-packaged.md"), "w", encoding="utf-8", newline="\r\n") as handle:
        handle.write("\n".join(lines) + "\n")
    return {"measured": measured, "lines": len(lines)}


# Runs the report from the command line and prints its answer as one JSON line. Gives the exit code.
def main(argv):
    try:
        answer = write_report(argv[0])
    except (IndexError, OSError, ValueError, KeyError) as error:
        print(json.dumps({"ok": False, "error": "%s: %s" % (type(error).__name__, error)}))
        return 1
    answer["ok"] = True
    print(json.dumps(answer))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
