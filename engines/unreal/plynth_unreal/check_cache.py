import hashlib
import json
import os

from . import ue
from .context import MAKER_VERSION

CACHE_FORMAT = "plynth-unreal-check-results"


# Returns the stored check results of the project, or None when the job turns reuse off. Every caller of one send
# gets the same cache, so what a check keeps is saved with the rest.
def open_cache(ctx):
    if ctx.job.get("reuse", True) is False:
        return None
    found = getattr(ctx, "check_results", None)
    if found is None:
        found = CheckCache(os.path.join(ctx.job["project_folder"], "build", "unreal-check-results.json"), ctx.building)
        ctx.check_results = found
    return found


# Returns the key of a check's inputs, or None when the check has no inputs function, an input asset is missing
# was not made by Plynth, has unsaved changes or has no saved file. The key holds the check id and version, the engine version, every input asset's
# source hash, the saved state of its package file and the extra values.
def key_for(ctx, entry):
    if entry.inputs is None:
        return None
    try:
        found = entry.inputs(ctx)
        if found is None:
            return None
        paths, extra = found
        digest = hashlib.sha1()
        digest.update(json.dumps([MAKER_VERSION, entry.id, entry.version, ue.engine_version(), extra],
                                 sort_keys=True).encode("utf-8"))
        dirty = ue.dirty_packages()
        for path in sorted(set(paths)):
            asset = ue.load(path)
            source = ue.get_tag(asset, ue.TAG_SOURCE) if asset is not None else ""
            state = ue.package_state(path, dirty)
            if not source or state is None:
                return None
            digest.update(("%s=%s@%s;" % (path, source, state)).encode("utf-8"))
    except Exception:
        return None
    return digest.hexdigest()


# Returns the job values that decide how a mesh or texture is judged: the quality switches, the materials file,
# the slot names, the library meshes and the instance meshes.
def settings_of(ctx):
    return [ctx.quality, ctx.pack, ctx.doc, ctx.slot_keys, sorted(str(item) for item in ctx.library_meshes.items()),
            ctx.instance_meshes, ctx.job.get("grouped", False)]


class CheckCache:
    # Reads the results file when it is there and readable; a broken file counts as empty.
    def __init__(self, path, building):
        self.path = path
        self.building = building
        self.entries = {}
        self.changed = False
        try:
            with open(path, "r", encoding="utf-8") as handle:
                doc = json.load(handle)
            if doc.get("format") == CACHE_FORMAT and isinstance(doc.get("entries"), dict):
                self.entries = doc["entries"]
        except (OSError, ValueError, AttributeError):
            pass

    # Returns the stored (status, message) when the key is the same, else None.
    def lookup(self, check_id, key):
        found = self.entries.get(self.building + "/" + check_id)
        if isinstance(found, dict) and found.get("key") == key:
            return found.get("status"), found.get("message")
        return None

    # Keeps a result that passed or warned. A failure is never kept, so a fix is always looked at again.
    def store(self, check_id, key, status, message):
        name = self.building + "/" + check_id
        if status in ("pass", "warning"):
            self.entries[name] = {"key": key, "status": status, "message": message}
        elif name in self.entries:
            del self.entries[name]
        else:
            return
        self.changed = True

    # Returns a value a check kept under a name with the same key, else None.
    def recall(self, name, key):
        found = self.entries.get(self.building + "/" + name)
        if isinstance(found, dict) and found.get("key") == key and "value" in found:
            return found["value"]
        return None

    # Keeps a value of a check under a name and key, to be saved with the results.
    def remember(self, name, key, value):
        entry = {"key": key, "value": value}
        name = self.building + "/" + name
        if self.entries.get(name) != entry:
            self.entries[name] = entry
            self.changed = True

    # Writes the results file when something changed. A file that cannot be written is not an error.
    def save(self):
        if not self.changed:
            return
        try:
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
            with open(self.path, "w", encoding="utf-8") as handle:
                json.dump({"format": CACHE_FORMAT, "version": 1, "entries": self.entries}, handle, indent=1,
                          sort_keys=True)
        except OSError:
            pass
