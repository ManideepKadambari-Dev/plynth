import hashlib
import json
import os
import shutil
import threading

VERSION = 1


# Returns the cache folder of the job, or None when the job asks for no cache.
def folder_of(ctx):
    cache = ctx.params.get("cache")
    if not isinstance(cache, dict) or cache.get("version") != VERSION or not cache.get("folder"):
        return None
    return cache["folder"]


# Returns the library build cache folder of the job, shared by every project of the library, or None when the job
# asks for no cache or names no library folder.
def library_folder_of(ctx):
    if folder_of(ctx) is None:
        return None
    return ctx.params["cache"].get("library_folder") or None


# Returns a temporary name beside the path that no other process or thread writes at the same time, since a library
# cache can be written by two builds at once.
def temporary_of(path):
    return "%s.%d.%d.tmp" % (path, os.getpid(), threading.get_ident())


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


# Returns the stored entry data for these parts, or None when there is none or the entry cannot be read.
def read_entry(folder, kind, parts):
    try:
        with open(entry_path(folder, kind, parts), "r", encoding="utf-8") as handle:
            entry = json.load(handle)
    except (OSError, ValueError):
        return None
    if not isinstance(entry, dict) or entry.get("version") != VERSION or "data" not in entry:
        return None
    return entry["data"]


# Returns the result stored for these parts, or None when there is none or the entry cannot be read. A hit is
# counted for the build report.
def lookup(ctx, kind, parts):
    folder = folder_of(ctx)
    if folder is None:
        return None
    found = read_entry(folder, kind, parts)
    if found is not None:
        ctx.state["reused_results"] = ctx.state.get("reused_results", 0) + 1
    return found


# Stores a result for these parts. A write that fails only loses the shortcut.
def store(ctx, kind, parts, data):
    folder = folder_of(ctx)
    if folder is None:
        return
    write_entry(folder, kind, parts, data)


# Returns the result kept for these parts in the job's cache, else the one kept under library_kind in the library
# cache, or None. A result found only in the library is copied into the job's cache, so the project keeps working
# without the library. A hit is counted for the build report.
def shared_lookup(ctx, kind, library_kind, parts):
    found = lookup(ctx, kind, parts)
    if found is not None:
        return found
    library = library_folder_of(ctx)
    if library is None:
        return None
    found = read_entry(library, library_kind, parts)
    if found is not None:
        ctx.state["reused_results"] = ctx.state.get("reused_results", 0) + 1
        store(ctx, kind, parts, found)
    return found


# Stores a result in the job's cache and under library_kind in the library cache when the job names one.
def shared_store(ctx, kind, library_kind, parts, data):
    store(ctx, kind, parts, data)
    library = library_folder_of(ctx)
    if library is not None:
        write_entry(library, library_kind, parts, data)


# Writes the entry for these parts into a cache folder under a temporary name and renames it. A write that fails
# only loses the shortcut.
def write_entry(folder, kind, parts, data):
    path = entry_path(folder, kind, parts)
    temporary = temporary_of(path)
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


# Returns the path of the file kept for a kind and its parts, with the extension of the target it was made for.
def artifact_path(folder, kind, parts, target):
    name = os.path.basename(entry_path(folder, kind, parts))[:-len(".json")]
    return os.path.join(folder, kind, name + os.path.splitext(target)[1].lower())


# Copies the file stored for these parts to the target and returns True, or returns False when there is none. A file
# that cannot be copied is a miss, so the caller makes it again.
def lookup_file(ctx, kind, parts, target):
    folder = folder_of(ctx)
    if folder is None or not fetch_file(folder, kind, parts, target):
        return False
    ctx.state["reused_results"] = ctx.state.get("reused_results", 0) + 1
    return True


# Keeps a copy of the file the target holds for these parts. A copy that fails only loses the shortcut.
def store_file(ctx, kind, parts, target):
    folder = folder_of(ctx)
    if folder is not None:
        keep_file(folder, kind, parts, target)


# Copies the file a cache folder keeps for these parts to the target and returns True, or returns False when there
# is none or it cannot be copied. It touches nothing but files, so it can run in a worker thread.
def fetch_file(folder, kind, parts, target):
    if read_entry(folder, kind, parts) is None:
        return False
    try:
        shutil.copyfile(artifact_path(folder, kind, parts, target), target)
    except OSError:
        return False
    return True


# Keeps a copy of the target's file in a cache folder for these parts. A copy that fails only loses the shortcut. It
# touches nothing but files, so it can run in a worker thread.
def keep_file(folder, kind, parts, target):
    kept = artifact_path(folder, kind, parts, target)
    temporary = temporary_of(kept)
    try:
        os.makedirs(os.path.dirname(kept), exist_ok=True)
        shutil.copyfile(target, temporary)
        os.replace(temporary, kept)
    except OSError:
        try:
            os.remove(temporary)
        except OSError:
            pass
        return
    write_entry(folder, kind, parts, {})


# Returns the sizes and change times of the files directly in a folder, so a check that reads them gets another key
# when one changed.
def folder_part(folder):
    found = []
    try:
        for name in sorted(os.listdir(folder)):
            path = os.path.join(folder, name)
            if os.path.isfile(path):
                stat = os.stat(path)
                found.append([name, stat.st_size, stat.st_mtime_ns])
    except OSError:
        pass
    return found


_PACKAGE_PART = []


# Returns the sizes and change times of the code of this package, so a result kept by older code is never used.
def package_part():
    if not _PACKAGE_PART:
        root = os.path.dirname(os.path.abspath(__file__))
        found = []
        for folder, names, files in os.walk(root):
            names.sort()
            for name in sorted(files):
                if name.endswith(".py"):
                    stat = os.stat(os.path.join(folder, name))
                    found.append([os.path.relpath(os.path.join(folder, name), root).replace("\\", "/"), stat.st_size,
                                  stat.st_mtime_ns])
        _PACKAGE_PART.append(found)
    return _PACKAGE_PART[0]


_CODE_PARTS = {}


# Returns a hash of the contents of the given files of this package (paths relative to it), so a result kept in the
# library by other code is never used while the same code on another install still finds it.
def code_part(*names):
    if names not in _CODE_PARTS:
        root = os.path.dirname(os.path.abspath(__file__))
        digest = hashlib.sha1()
        for name in names:
            digest.update(name.encode("utf-8") + b"|")
            try:
                with open(os.path.join(root, name), "rb") as handle:
                    digest.update(handle.read())
            except OSError:
                digest.update(b"missing")
        _CODE_PARTS[names] = digest.hexdigest()
    return _CODE_PARTS[names]
