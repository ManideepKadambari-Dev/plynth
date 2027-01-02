import time
import traceback

from . import jobfile
from .errors import LinkError
from .result import Result


# Runs the job in the file, writes the result file it names and prints one line, "plynth_link: ok" or
# "plynth_link: error <code>". Returns 0 when the job worked.
def run(job_path):
    started = time.monotonic()
    result_file, job_id = jobfile.answer_address(job_path)
    result = Result(job_id)
    try:
        job = jobfile.read(job_path)
    except LinkError as error:
        return finish(result, result_file, started, error)
    result_file = job["result_file"]
    result.job_id = job["job_id"]
    result.content_path = job["content_path"]
    try:
        import unreal
        if not hasattr(unreal, "get_editor_subsystem"):
            raise ImportError("no editor subsystems")
    except ImportError:
        return finish(result, result_file, started,
                      LinkError("not_editor", "The Plynth script must run inside the Unreal Editor."))
    return deliver(job, result, result_file, started)


# Runs every delivery step in order, then the self checks and the picture when the job asks for them.
def deliver(job, result, result_file, started):
    from . import checks, facts, link_bundle, stand_ins, steps, ue
    from .context import Context
    from .registry import CHECKS, STEPS, discover

    result.engine_version = ue.engine_version()
    result.project_name = ue.project_name()
    discover(steps)
    discover(checks)
    ctx = Context(job, result)
    # The editor's own check of the saved assets (data validation) loads every one of them again, which for a whole
    # building and its library fills the memory the send worked to keep free, and Plynth runs its own checks. The plugin
    # switches it off while the job runs; it is put back after.
    plugin = link_bundle.plugin_library()
    switch = getattr(plugin, "set_data_validation", None) if plugin is not None else None
    was_on = bool(switch(False)) if switch is not None else False
    ue.log("data validation was %s" % ("on, switched off for this send" if was_on else "off or not available"))
    try:
        return deliver_steps(ctx, job, result, result_file, started)
    finally:
        facts.end()
        stand_ins.show_again(ctx)
        steps.starter_level.put_back(ctx)
        if was_on:
            switch(True)


# Runs the job's action: the delivery steps in order, or the remove and clean up jobs.
def deliver_steps(ctx, job, result, result_file, started):
    from . import checks, facts, stand_ins, steps, ue
    from .registry import CHECKS, STEPS
    if job["action"] == "remove":
        return take_out(ctx, result, result_file, started)
    if job["action"] == "clean_shared":
        return clean_up(ctx, result, result_file, started)
    from . import link_bundle
    if link_bundle.bundle_job(job):
        try:
            link_bundle.require_plugin()
        except LinkError as error:
            return finish(result, result_file, started, error)
    facts.begin(job)
    for entry in STEPS.ordered():
        if not entry.applies(ctx) or stand_ins.step_waits(ctx, entry.name):
            continue
        step_started = time.monotonic()
        facts.book().refresh()
        try:
            entry.run(ctx)
        except LinkError as error:
            result.step(entry.name, (time.monotonic() - step_started) * 1000)
            keep_facts(ctx)
            release_memory(result)
            return finish(result, result_file, started, error)
        except Exception as error:
            result.step(entry.name, (time.monotonic() - step_started) * 1000)
            ue.warn("step %s failed:\n%s" % (entry.name, traceback.format_exc()))
            keep_facts(ctx)
            release_memory(result)
            return finish(result, result_file, started, LinkError(entry.code, "%s failed: %s" % (entry.name, error)))
        result.step(entry.name, (time.monotonic() - step_started) * 1000)
    from . import link_bundle
    result.note(link_bundle.summary(ctx))
    result.stand_ins = len(stand_ins.paths(ctx))
    # A send with boxes is not finished, so the job after it is the one that is checked.
    if job["checks"] is not None and not result.stand_ins:
        checks_started = time.monotonic()
        run_checks(ctx, CHECKS.ordered())
        result.step("checks", (time.monotonic() - checks_started) * 1000)
        if job["checks"]["screenshot"]:
            from . import screenshot
            result.screenshot = screenshot.take(ctx, job["checks"]["screenshot"])
    keep_facts(ctx, check_materials(ctx, result))
    release_memory(result)
    return finish(result, result_file, started, None)


# Says which materials Unreal cannot compile. It shows those as a grey checkerboard, and nothing else in a send notices.
# Returns the names of those materials.
def check_materials(ctx, result):
    from . import link_bundle, ue
    library = link_bundle.plugin_library()
    if library is None or not hasattr(library, "broken_materials"):
        return []
    try:
        broken = [line.split("\t", 1) for line in library.broken_materials("/Game/Plynth")]
    except Exception as error:
        ue.warn("could not look for materials that do not compile: %s" % error)
        return []
    if not broken:
        return []
    names = [entry[0] for entry in broken]
    shown = ", ".join(names[:5]) + (" and %d more" % (len(names) - 5) if len(names) > 5 else "")
    message = ("%d material%s not compile in Unreal and show%s as a grey checkerboard: %s. Unreal says: %s" % (
        len(names), " does" if len(names) == 1 else "s do", "s" if len(names) == 1 else "", shown, broken[0][-1].strip()))
    ue.warn(message)
    result.check("materials_compile", "warning", message)
    return names


# Keeps what the send learned about the assets for the next one. A broken material is left out, so the next send loads it
# and names it again. A failure here only makes the next send look at every asset.
def keep_facts(ctx, broken=()):
    from . import facts, ue
    started = time.monotonic()
    try:
        facts.book().finish(ctx.expected | set(ctx.result.asset_places), broken)
    except Exception as error:
        ue.warn("could not keep the facts of the assets: %s" % error)
    ctx.result.step("keep_facts", (time.monotonic() - started) * 1000)


# Unloads what the send loaded and nothing uses any more, so sending many buildings does not fill the editor's memory.
# A send that stopped does it too: pictures read ahead for it must not reach the next send. A failure here only leaves
# a warning.
def release_memory(result):
    from . import link_bundle, ue
    released = time.monotonic()
    try:
        result.note(link_bundle.release_memory("/Game/Plynth"))
    except Exception as error:
        ue.warn("could not release the memory of the send: %s" % error)
    result.step("release_memory", (time.monotonic() - released) * 1000)


# Takes the building out of the editor for a remove job, then saves the picture when the job asks for one.
def take_out(ctx, result, result_file, started):
    from . import remove, ue
    try:
        remove.run(ctx)
    except LinkError as error:
        return finish(result, result_file, started, error)
    except Exception as error:
        ue.warn("removing failed:\n%s" % traceback.format_exc())
        return finish(result, result_file, started, LinkError("level_failed", "Removing the building failed: %s" % error))
    if ctx.job["checks"] is not None and ctx.job["checks"]["screenshot"]:
        from . import screenshot
        result.screenshot = screenshot.take(ctx, ctx.job["checks"]["screenshot"])
    return finish(result, result_file, started, None)


# Deletes or lists the shared material instances and textures nothing uses, for a clean_shared job (issue 220).
def clean_up(ctx, result, result_file, started):
    from . import shared_clean, ue
    try:
        shared_clean.run(ctx)
    except LinkError as error:
        return finish(result, result_file, started, error)
    except Exception as error:
        ue.warn("cleaning the shared materials failed:\n%s" % traceback.format_exc())
        return finish(result, result_file, started, LinkError("level_failed", "Cleaning the shared materials failed: %s" % error))
    return finish(result, result_file, started, None)


# Runs each self check; a check that breaks counts as failed with what went wrong.
def run_checks(ctx, entries):
    from . import check_cache

    cache = check_cache.open_cache(ctx)
    for entry in entries:
        key = check_cache.key_for(ctx, entry) if cache is not None else None
        found = cache.lookup(entry.id, key) if key else None
        if found is not None:
            ctx.result.check(entry.id, found[0], found[1])
            continue
        try:
            status, message = entry.run(ctx)
        except Exception as error:
            status, message = "fail", "The check could not run: %s" % error
        if key:
            cache.store(entry.id, key, status, message)
        ctx.result.check(entry.id, status, message)
    if cache is not None:
        cache.save()


# Writes the result file and prints the closing line.
def finish(result, result_file, started, error):
    if error is not None:
        result.fail(error.code, error.message)
    result.ms = int((time.monotonic() - started) * 1000)
    if result_file:
        try:
            result.write(result_file)
        except OSError as write_error:
            print("The result file %s could not be written: %s" % (result_file, write_error))
    if error is None:
        print("plynth_link: ok")
        return 0
    print("plynth_link: error %s" % error.code)
    print(error.message)
    return 1
