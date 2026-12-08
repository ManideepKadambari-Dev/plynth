import traceback

from ..jobs import WorkerError, progress
from ..registry import TASKS

# Kinds of data a reset between entries leaves alone: the window, screens and the scene keep the session running.
KEPT_KINDS = ("window_managers", "workspaces", "screens", "scenes")


class EntryContext:
    # What one entry's export works with: its params, its output and the warnings of the whole job.
    def __init__(self, params, warnings, state):
        self.params = params
        self.output = {}
        self.warnings = warnings
        self.state = state

    # Adds a warning that does not stop the job.
    def warn(self, code, message):
        self.warnings.append({"code": code, "message": message})


# Checks the params of the job: a list of export_library params, each with an id. Raises bad_job otherwise.
def check_params(params):
    entries = params.get("entries")
    if not isinstance(entries, list) or not entries:
        raise WorkerError("bad_job", "The job has no entries.")
    for index, entry in enumerate(entries):
        if not isinstance(entry, dict) or not isinstance(entry.get("id"), str) or not entry["id"]:
            raise WorkerError("bad_job", "Entry %d of the job has no id." % (index + 1))
    return entries


# Runs every entry with export_one, starting each from the data the session had before the first entry, and returns
# the entries of the output in job order. An entry that fails gives its error and the next one still runs. reset
# puts the session's data back; it runs before every entry, so each one sees what a job of its own would see.
def run_entries(entries, export_one, reset, warnings, report=progress):
    results = []
    for index, params in enumerate(entries):
        report("entry", index + 1, len(entries), "Exporting %s" % params["id"])
        reset()
        entry = EntryContext(params, warnings, {})
        try:
            export_one(entry, lambda *args: None)
            results.append({"id": params["id"], "ok": True, "output": entry.output})
        except WorkerError as error:
            results.append({"id": params["id"], "ok": False,
                            "error": {"code": error.code, "message": error.message or "The export failed."}})
        except Exception as error:
            traceback.print_exc()
            results.append({"id": params["id"], "ok": False,
                            "error": {"code": "internal", "message": "%s: %s" % (type(error).__name__, error)}})
    reset()
    return results


# Returns the data of the session as a set of (kind, pointer), so a reset knows what was there before.
def data_snapshot(data):
    found = set()
    for kind, collection in id_collections(data):
        for item in collection:
            found.add((kind, item.as_pointer()))
    return found


# Returns every (kind, collection) of the session's data that a reset may clear.
def id_collections(data):
    import bpy
    out = []
    for kind in dir(data):
        if kind.startswith("_") or kind in KEPT_KINDS:
            continue
        try:
            collection = getattr(data, kind)
        except Exception:
            continue
        if not isinstance(collection, bpy.types.bpy_prop_collection):
            continue
        items = list(collection)
        if items and not isinstance(items[0], bpy.types.ID):
            continue
        out.append((kind, collection))
    return out


# Makes the function that removes every piece of data made after the snapshot, scene links included. User
# preferences are never touched.
def make_reset(data, before):
    def reset():
        made = []
        for kind, collection in id_collections(data):
            for item in collection:
                if (kind, item.as_pointer()) not in before:
                    made.append(item)
        if made:
            data.batch_remove(made)
    return reset


# Exports every library entry of the job in this one Blender session.
def run(ctx):
    import bpy
    from . import export_library
    entries = check_params(ctx.params)
    export_library.clear_scene()
    before = data_snapshot(bpy.data)
    ctx.output = {"entries": run_entries(entries, export_library.export_one, make_reset(bpy.data, before),
                                         ctx.warnings)}


TASKS.register("export_library_many", run)
