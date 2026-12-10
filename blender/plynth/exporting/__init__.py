import os
import re
import traceback
from collections import namedtuple

from .. import cache, quality

# What each export module registers: where it runs in the order, the sentence shown as progress, and a
# function run(ctx).
Step = namedtuple("Step", "order message run")

COLLISION_KIND = "collision"
CHANNEL_WORDS = {"base_color": "BaseColor", "normal": "Normal", "roughness": "Roughness",
                 "metallic": "Metallic", "opacity": "Opacity", "occlusion": "Occlusion"}
for _channel in ("emission", "height", "specular", "specular_tint", "transmission", "subsurface", "subsurface_radius",
                 "sheen", "sheen_tint", "sheen_roughness", "coat", "coat_roughness", "coat_normal"):
    CHANNEL_WORDS[_channel] = "".join(part.capitalize() for part in _channel.split("_"))


# Returns the text with every character other than a letter, digit or "_" replaced by "_".
def sanitize(text):
    return re.sub(r"[^A-Za-z0-9_]", "_", text or "")


# Turns a snake case word into PascalCase, for example paint_a into PaintA.
def pascal(text):
    parts = [p for p in re.split(r"[^A-Za-z0-9]+", text or "") if p]
    return "".join(p[:1].upper() + p[1:] for p in parts)


# Returns the name without the number Blender adds to a repeated name, such as ".001".
def strip_suffix(name):
    return re.sub(r"\.\d{3}$", "", name)


# Returns the name, or the name with _2, _3 and so on when taken (compared without case). Adds it to taken.
def unique_name(name, taken):
    candidate = name
    number = 2
    while candidate.lower() in taken:
        candidate = "%s_%d" % (name, number)
        number += 1
    taken.add(candidate.lower())
    return candidate


# Returns the job params a scene check's answer can depend on: all but the force switch, which only decides whether
# files are written after the checks ran. A forced export after a blocked one then reuses the blocked one's answers.
def key_params(params):
    return {key: value for key, value in params.items() if key != "force"}


# Returns what a scene check's answer depends on, or None when the job keeps no cache or the check reads files that
# change at every export: the code, the job, building.blend and the build folder beside it, the pictures the
# textures step planned and wrote, and the Blender version.
def check_parts(ctx, check_id, check):
    if check.phase != "scene" or cache.folder_of(ctx) is None:
        return None
    try:
        import bpy
        params = ctx.params
        sources = []
        for entry in ctx.state.get("texture_plan", []):
            for path in ([entry["source"]] if entry.get("source") else []) + list((entry.get("sources") or {}).values()):
                sources.append(cache.file_part(path))
        return [check_id, bpy.app.version_string, cache.package_part(), key_params(params),
                cache.file_part(params["blend_file"]),
                cache.folder_part(os.path.dirname(params["blend_file"])), sources,
                ctx.state.get("texture_files", []), sorted(ctx.state.get("texture_missing", []))]
    except Exception:
        return None


# Runs one registered quality check and returns its entry for the result. A scene check whose inputs are the same as
# in an earlier export gives the answer kept then. A check that raises gets the status "error" with a sentence that
# names it and the log: the check broke, not the building, so it never blocks the files, and it never passes by
# accident. Such an answer is never kept.
def run_check(ctx, check_id, check):
    parts = check_parts(ctx, check_id, check)
    if parts is not None:
        stored = cache.lookup(ctx, "check", parts)
        if isinstance(stored, dict) and stored.get("id") == check_id:
            return stored
    try:
        answer = check.run(ctx)
        status = answer["status"]
        if status not in quality.STATUSES:
            raise ValueError("unknown status %r" % status)
        message = answer.get("message") or "Done."
        findings = list(answer.get("findings") or [])
        failed = False
    except Exception as error:
        traceback.print_exc()
        status, message, findings = quality.ERROR, error_message(ctx, check, error), []
        failed = True
    answer = quality.result(status, message, findings)
    entry = {"id": check_id, "name": check.name, "phase": check.phase, "status": answer["status"],
             "message": answer["message"], "findings": answer["findings"]}
    if parts is not None and not failed:
        cache.store(ctx, "check", parts, entry)
    return entry


# The sentence of a check that raised: which check, what went wrong and where the details are.
def error_message(ctx, check, error):
    log = os.path.join(getattr(ctx, "work_folder", "") or "", "blender.log")
    return ("The check %s could not run: %s. This is a fault in the check, not in the building, so it does not "
            "stop the export. The details are in %s." % (check.name, error, log))


# Returns the registered checks of one phase that run for the profile, as (id, check) pairs, in order.
def checks_of(phase, profile_id):
    from ..registry import QUALITY_CHECKS
    found = [(check_id, check) for check_id, check in QUALITY_CHECKS.all()
             if check.phase == phase and quality.applies(check, profile_id)]
    return sorted(found, key=lambda pair: pair[1].order)


# Says whether the files will be written: the job writes, and no scene check failed or the job is forced.
def will_write(ctx):
    params = ctx.params
    failed = [c for c in ctx.state.get("check_results", []) if c["status"] == "fail"]
    return bool(params["write"]) and (not failed or bool(params["force"]))


# Says whether the kit file is written: the profile makes a kit, and either a group file was written or the kit
# covers part of the building and the job writes. A building made only of what the kit covers has no group file left,
# and the kit still goes out.
def kit_will_write(ctx):
    kit = ctx.params.get("kit")
    if not kit or not ctx.state["profile"].kit:
        return False
    return bool(ctx.state.get("written")) or (bool(kit.get("covers")) and will_write(ctx))
