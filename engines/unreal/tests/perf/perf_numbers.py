"""Reads the numbers of a perf run: CSV profiles, memory reports and frame times. Plain Python with no engine module,
so the level script in the editor (city_500.py) and the packaged game report (packaged_report.py) share it.
"""

import math

# The CSV columns written to the result, by the name used there and the column names the engine may give them.
CSV_COLUMNS = {
    "frame_ms": ("FrameTime",),
    "game_thread_ms": ("GameThreadTime", "GameThread"),
    "render_thread_ms": ("RenderThreadTime", "RenderThread"),
    "rhi_thread_ms": ("RHIThreadTime", "RHIThread"),
    "gpu_ms": ("GPUTime", "GPU/Total", "GPU/total"),
    "draw_calls": ("RHI/DrawCalls",),
    "primitives": ("RHI/PrimitivesDrawn",),
    "physical_used_mb": ("PhysicalUsedMB",),
    "virtual_used_mb": ("VirtualUsedMB",),
    "occlusion_draw_calls": ("DrawCall/BeginOcclusionTests",),
    "base_pass_draw_calls": ("DrawCall/Basepass",),
    "shadow_draw_calls": ("DrawCall/ShadowDepths",),
    "translucency_draw_calls": ("DrawCall/Translucency",),
    "lights": ("LightCount/All",),
    "shadow_map_updates": ("LightCount/UpdatedShadowMaps",),
}
GPU_PREFIX = "GPU/"
EVENTS_COLUMN = "EVENTS"


# Returns the average, middle, 95th and 99th percentile and largest value of a list of numbers, or None.
def stats(values):
    values = sorted(float(value) for value in values)
    if not values:
        return None

    def percentile(share):
        return values[min(len(values) - 1, int(math.ceil(share * len(values))) - 1)]

    return {"avg": round(sum(values) / len(values), 3), "p50": round(percentile(0.5), 3),
            "p95": round(percentile(0.95), 3), "p99": round(percentile(0.99), 3), "max": round(values[-1], 3)}


# Returns what a list of frame times in seconds says: frame count, seconds, frame milliseconds and frames a second.
def frame_summary(deltas):
    milliseconds = [delta * 1000.0 for delta in deltas if delta > 0.0]
    total = sum(deltas)
    return {"frames": len(milliseconds), "seconds": round(total, 3), "frame_ms": stats(milliseconds),
            "fps": round(len(milliseconds) / total, 2) if total > 0.0 else None}


# Returns the header and the frame rows of a CSV profile. The engine ends the file with a row of capture details and
# may repeat the header; both end the rows.
def csv_rows(text):
    rows = [line.split(",") for line in text.splitlines() if line.strip()]
    if not rows:
        return [], []
    header = [name.strip() for name in rows[0]]
    frames = []
    for row in rows[1:]:
        first = row[0].strip()
        if first.startswith("[") or [cell.strip() for cell in row] == header:
            break
        frames.append(row)
    return header, frames


# Returns the stats of the columns in CSV_COLUMNS that some frame rows have, with the frame count, and the average
# and 95th percentile milliseconds of each GPU pass column under gpu_passes, by pass name.
def column_stats(header, rows):
    columns = dict((name, []) for name in header)
    for row in rows:
        for name, cell in zip(header, row):
            try:
                columns[name].append(float(cell))
            except ValueError:
                pass
    found = {"frames": len(rows)}
    for key, names in CSV_COLUMNS.items():
        for name in names:
            if columns.get(name):
                found[key] = stats(columns[name])
                break
    passes = {}
    for name, values in columns.items():
        if name.startswith(GPU_PREFIX) and values:
            found_stats = stats(values)
            passes[name[len(GPU_PREFIX):]] = {"avg": found_stats["avg"], "p95": found_stats["p95"]}
    if passes:
        found["gpu_passes"] = passes
    return found


# Reads a CSV profile and returns the stats of all its frames, as column_stats gives them.
def parse_csv(text):
    header, rows = csv_rows(text)
    if not header:
        return {"frames": 0}
    return column_stats(header, rows)


# Returns the events written in one frame row, by the EVENTS column. The engine joins several with a semicolon, puts
# the category before an event of any category but the global one ("Category/Event") and the time after it
# ("Event##0.004512"); both are taken off.
def row_events(header, row):
    if EVENTS_COLUMN not in header:
        return []
    at = header.index(EVENTS_COLUMN)
    if at >= len(row):
        return []
    events = []
    for part in row[at].split(";"):
        text = part.split("##", 1)[0].strip()
        if text:
            events.append(text.rsplit("/", 1)[-1])
    return events


# Splits a CSV profile at the frames whose events name one of the marks, and returns the stats of each part by its
# mark, with the frames before the first mark left out. A mark seen twice starts its part again.
def csv_segments(text, marks):
    header, rows = csv_rows(text)
    parts = {}
    current = None
    for row in rows:
        for event in row_events(header, row):
            if event in marks:
                current = event
                parts[current] = []
        if current is not None:
            parts[current].append(row)
    return dict((mark, column_stats(header, found)) for mark, found in parts.items())


# Returns the numbers in a piece of text, in order.
def numbers_in(text):
    numbers = []
    for word in text.replace(",", " ").split():
        try:
            numbers.append(float(word))
        except ValueError:
            pass
    return numbers


# Reads a memory report and returns the process memory and the texture memory in megabytes, where it has them.
def parse_memreport(text):
    found = {}
    for line in text.splitlines():
        line = line.strip()
        for prefix, key in (("Process Physical Memory:", "process_physical"), ("Process Virtual Memory:", "process_virtual")):
            if line.startswith(prefix) and key + "_mb" not in found:
                numbers = numbers_in(line[len(prefix):])
                if len(numbers) >= 2:
                    found[key + "_mb"] = numbers[0]
                    found[key + "_peak_mb"] = numbers[1]
        if line.startswith("Total size: InMem=") and "textures_mb" not in found:
            numbers = numbers_in(line[len("Total size: InMem="):])
            if numbers:
                found["textures_mb"] = numbers[0]
    return found


# Frame times in milliseconds that a limit, not the work, would hold a frame at: 60, 120 and 30 frames a second, and
# 64 a second, the step of the default Windows timer that a sleep or a coarse clock rounds to.
FRAME_CAPS_MS = (1000.0 / 60.0, 1000.0 / 120.0, 1000.0 / 30.0, 1000.0 / 64.0)
CAP_TOLERANCE = 0.03
# A frame near a cap counts as held there only while the GPU and the game thread each use less than this share of it.
CAP_WORK_SHARE = 0.75


# Returns the cap in milliseconds an average frame time sits at, or None: within CAP_TOLERANCE of one of the caps
# while the GPU and the game thread both stay well below the frame.
def frame_cap(frame_ms, gpu_ms, game_thread_ms, caps=FRAME_CAPS_MS):
    if not frame_ms or gpu_ms is None or game_thread_ms is None:
        return None
    if max(gpu_ms, game_thread_ms) >= CAP_WORK_SHARE * frame_ms:
        return None
    for cap in caps:
        if abs(frame_ms - cap) <= CAP_TOLERANCE * cap:
            return round(cap, 3)
    return None


# Returns whether one measured camera phase sat at a frame rate cap, from the frames the script counted and from the
# engine's own frame time in the CSV profile, each checked against the GPU and game thread time of the profile.
def phase_cap(entry, caps=FRAME_CAPS_MS):
    csv = (entry or {}).get("csv") or {}

    def average(found, key):
        return ((found or {}).get(key) or {}).get("avg")

    gpu = average(csv, "gpu_ms")
    game = average(csv, "game_thread_ms")
    sources = (("script", average(entry, "frame_ms")), ("engine", average(csv, "frame_ms")))
    found = {"measured": gpu is not None and game is not None, "cap_ms": None, "source": None}
    for source, frame in sources:
        cap = frame_cap(frame, gpu, game, caps)
        if cap is not None:
            found.update(cap_ms=cap, source=source, frame_ms=frame, gpu_ms=gpu, game_thread_ms=game)
            break
    return found
