import hashlib
import json
import os

VERSION = 1


# Returns the cache folder of the job, or None when the job asks for no cache.
def folder_of(ctx):
    cache = ctx.params.get("cache")
    if not isinstance(cache, dict) or cache.get("version") != VERSION or not cache.get("folder"):
        return None
    return cache["folder"]


# Returns a part that stands for a file: its size and change time, so a changed file gives another key.
def file_part(path):
    try:
        stat = os.stat(path)
    except OSError:
        return ["file", str(path), "missing"]
    return ["file", os.path.abspath(path).replace("\\", "/"), stat.st_size, stat.st_mtime_ns]


# Returns the path of the cache file for a kind and its parts: sha1 over the parts as JSON with sorted keys.
def entry_path(folder, kind, parts):
    text = json.dumps([kind, parts], sort_keys=True, separators=(",", ":"), default=str)
    return os.path.join(folder, kind, hashlib.sha1(text.encode("utf-8")).hexdigest() + ".json")


# Returns the result stored for these parts, or None when there is none or the entry cannot be read. A hit is
# counted for the build report.
def lookup(ctx, kind, parts):
    folder = folder_of(ctx)
    if folder is None:
        return None
    try:
        with open(entry_path(folder, kind, parts), "r", encoding="utf-8") as handle:
            entry = json.load(handle)
    except (OSError, ValueError):
        return None
    if not isinstance(entry, dict) or entry.get("version") != VERSION or "data" not in entry:
        return None
    ctx.state["reused_results"] = ctx.state.get("reused_results", 0) + 1
    return entry["data"]


# Stores a result for these parts. A write that fails only loses the shortcut.
def store(ctx, kind, parts, data):
    folder = folder_of(ctx)
    if folder is None:
        return
    path = entry_path(folder, kind, parts)
    temporary = path + ".tmp"
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(temporary, "w", encoding="utf-8") as handle:
            json.dump({"version": VERSION, "data": data}, handle)
        os.replace(temporary, path)
    except OSError:
        try:
            os.remove(temporary)
        except OSError:
            pass
