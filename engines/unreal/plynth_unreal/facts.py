import hashlib
import json
import os

from . import mesh_settings, openings_near, parameters, ue, user_slots

# What a send needs to know about the assets in the project, kept from one send to the next so an asset that did not
# change is not loaded again only to be looked at. Each asset's facts are kept with the size and change time of its
# package file. They count only while the file is the same and the asset has no unsaved changes in the editor, so an
# asset the user edited, moved or deleted is looked at again. Nothing here decides what a send does: the steps ask for
# facts and decide from them as they would from the asset itself.
FORMAT = "plynth-asset-facts"
VERSION = 1
FILE_NAME = "Saved/PlynthLink/asset-facts.json"

# The metadata tags that are kept.
TAGS = (ue.TAG_PROJECT, ue.TAG_BUILDING, ue.TAG_SOURCE, "PlynthLibrary", "PlynthKit", "PlynthKitTranslucent",
        "PlynthKitContent", openings_near.LEAF_MARKS_TAG)
TAG_KEY = "tag:"


# Returns each slot of a mesh as its name, every name it is known by and the package path of its material.
def read_slots(mesh):
    return [[str(ue.try_get(slot, "material_slot_name", "")), user_slots.slot_names(slot),
             user_slots.material_path(ue.try_get(slot, "material_interface"))]
            for slot in ue.try_get(mesh, "static_materials", []) or []]


# Says whether the Nanite fallback of a mesh is the full mesh.
def read_fallback(mesh):
    settings = mesh_settings.nanite_settings(mesh)
    return settings is not None and mesh_settings.fallback_full(settings)


# Returns how a mesh answers traces, as the name of its collision trace flag, or an empty text without a collision setup.
def read_trace(mesh):
    setup = ue.try_get(mesh, "body_setup")
    return "" if setup is None else mesh_settings.flag_name(ue.try_get(setup, "collision_trace_flag"))


# Returns the radius of a mesh around its own middle in centimetres, 0 when it is not known.
def read_radius(mesh):
    try:
        return float(mesh.get_bounds().sphere_radius)
    except Exception:
        return 0.0


# Says whether a material instance no longer holds the values Plynth wrote to it.
def read_edited(instance):
    from . import instance_state
    return instance_state.values_changed(instance)


# Says whether a material instance binds a picture of its own.
def read_bound(instance):
    from . import slot_audit
    return slot_audit.has_bound_texture(instance)


# Each fact with the kind of asset that has it and the function that reads it from the loaded asset.
READERS = {
    "slots": ("static_mesh", read_slots),
    "nanite": ("static_mesh", lambda mesh: mesh_settings.nanite_enabled(mesh)),
    "fallback": ("static_mesh", read_fallback),
    "trace": ("static_mesh", read_trace),
    "shapes": ("static_mesh", lambda mesh: int(ue.collision_count(mesh))),
    "side_m": ("static_mesh", lambda mesh: mesh_settings.largest_side_m(mesh)),
    "radius_cm": ("static_mesh", read_radius),
    "edited": ("material_instance", read_edited),
    "bound": ("material_instance", read_bound),
}


# Reads one fact from a loaded asset.
def read_one(asset, key):
    if key == "kind":
        return ue.kind_of(asset)
    if key.startswith(TAG_KEY):
        return ue.get_tag(asset, key[len(TAG_KEY):])
    return READERS[key][1](asset)


# Reads every fact of a loaded asset. A fact that cannot be read is left out, so it is asked for again.
def read_all(asset):
    kind = ue.kind_of(asset)
    found = {"kind": kind}
    for tag in TAGS:
        found[TAG_KEY + tag] = ue.get_tag(asset, tag)
    for key, (wanted, reader) in READERS.items():
        if kind == wanted:
            try:
                found[key] = reader(asset)
            except Exception:
                continue
    return found


# Returns the other assets the facts of an asset rest on: package path to "here" when it only has to be there, or to
# "same" when its file must not change either. None when they rest on something that cannot be watched, such as an
# instance of another instance.
def rests_on(asset, facts):
    found = {}
    if facts["kind"] == "static_mesh":
        for _, _, material in facts.get("slots", []):
            found[material] = "here"
    elif facts["kind"] == "material_instance":
        import unreal
        parent = ue.try_get(asset, "parent")
        if not isinstance(parent, unreal.Material):
            return None
        for value in ue.try_get(asset, "texture_parameter_values", []) or []:
            found[user_slots.material_path(ue.try_get(value, "parameter_value"))] = "here"
        found[user_slots.material_path(parent)] = "same"
    found = dict((path, how) for path, how in found.items() if path and not path.startswith("/Engine/"))
    return found if all(path.startswith("/Game/") for path in found) else None


class FactBook:
    # Opens the facts of a project. Without a file nothing is kept and every fact is read from the asset itself. A file
    # that is missing, broken or made by another version of the scripts or the engine counts as empty.
    def __init__(self, path=None, stamp="", reuse=True):
        self.path = path
        self.stamp = stamp
        self.entries, self.files = read_file(path, stamp) if path and reuse else ({}, {})
        self.hashed = {}       # the files this send asked the content hash of
        self.changed = False
        self.asked = set()     # the assets the steps asked about
        self.checked = {}      # package path to its entry when that still holds or None, until something changes
        self.open = set()      # the assets this send changes, which are read from the asset itself until they are saved
        self.notes = {}        # what the steps note on an asset, kept with its facts at the end of the send
        self.states = {}
        self.dirty = None
        self.refresh()

    # Looks again at which assets have unsaved changes. Called before each step.
    def refresh(self):
        self.states = {}
        self.checked = {}
        self.dirty = None
        if self.path:
            try:
                self.dirty = ue.dirty_packages() | ue.dirty_maps()
            except Exception as error:
                ue.warn("could not ask which assets have unsaved changes, so every asset is looked at again: %s" % error)

    # Returns the size and change time of an asset's file whatever the editor holds of it, or None without a file.
    def file_state(self, path):
        if path not in self.states:
            self.states[path] = ue.package_state(path, ()) or ue.package_state(path, (), ".umap")
        return self.states[path]

    # Returns the state of an asset's file, or None when its facts cannot be kept now.
    def state(self, path):
        if self.dirty is None or path in self.open or path in self.dirty:
            return None
        return self.file_state(path)

    # Returns what make gives for a file, such as the hash of its content, and keeps it while the file's size and change
    # time stay the same.
    def file_hash(self, filename, make):
        name = os.path.normcase(os.path.normpath(filename))
        if name in self.hashed:
            return self.hashed[name][1]
        info = os.stat(filename)
        state = "%d:%d" % (info.st_size, info.st_mtime_ns)
        kept = self.files.get(name)
        if kept is None or kept[0] != state:
            kept = [state, make(filename)]
            self.files[name] = kept
            self.changed = True
        self.hashed[name] = kept
        return kept[1]

    # Says whether an asset is there, saved or not.
    def here(self, path):
        return self.dirty is not None and (path in self.dirty or self.file_state(path) is not None)

    # Returns the kept facts of an asset when they still hold, else None.
    def entry(self, path):
        if path not in self.entries or self.dirty is None:
            return None
        if path not in self.checked:
            self.checked[path] = self.entries[path] if self.still_holds(path, self.entries[path]) else None
        return self.checked[path]

    # Says whether an asset's file and the assets its facts rest on are as they were when the facts were read.
    def still_holds(self, path, found):
        if found["state"] != self.state(path):
            return False
        return all(self.here(other) if wanted == "here" else self.state(other) == wanted
                   for other, wanted in found["rests"].items())

    # True when every fact asked for is known without loading the asset.
    def knows(self, path, *keys):
        found = self.entry(path)
        return found is not None and all(key in found["facts"] for key in keys)

    # Returns one fact of an asset, loading the asset only when the fact is not known. None when there is no such asset.
    def get(self, path, key):
        self.asked.add(path)
        found = self.entry(path)
        if found is not None and key in found["facts"]:
            return found["facts"][key]
        asset = ue.load(path)
        if asset is None:
            return None
        self.learn(path, asset)
        found = self.entry(path)
        return found["facts"][key] if found is not None and key in found["facts"] else read_one(asset, key)

    # Returns a metadata tag of an asset, an empty text when it has none and None when there is no such asset.
    def tag(self, path, name):
        return self.get(path, TAG_KEY + name)

    # Keeps the facts of a loaded asset that has no unsaved changes.
    def learn(self, path, asset):
        state = self.state(path)
        if state is None:
            return
        found = self.reading(path, asset)
        if found is not None:
            self.keep(path, state, found)

    # Reads the facts of a loaded asset and what they rest on, or None when they cannot be kept. An asset found through
    # a redirector is another asset than the one asked for, and is never kept.
    def reading(self, path, asset):
        if ue.package_path(asset.get_path_name()) != path:
            return None
        facts = read_all(asset)
        rests = rests_on(asset, facts)
        return None if rests is None else (facts, rests)

    # Keeps facts for the state of the asset's file. Notes made for the same state stay.
    def keep(self, path, state, found):
        facts, rests = found
        held = {}
        for other, how in rests.items():
            held[other] = "here" if how == "here" else self.state(other)
            if held[other] is None:
                return
        old = self.entries.get(path)
        notes = old["notes"] if old is not None and old["state"] == state else {}
        self.entries[path] = {"state": state, "facts": facts, "rests": held, "notes": notes}
        self.checked = {}
        self.changed = True

    # Says that this send changes an asset, so what was known of it no longer counts.
    def change(self, path):
        self.open.add(path)
        self.checked = {}

    # Reads the facts of the loaded assets among some paths just before they are saved and freed. Give the answer to saved.
    def before_save(self, paths):
        found = {}
        if self.dirty is None:
            return found
        self.refresh()
        for path in paths:
            if self.entry(path) is not None:
                continue
            asset = ue.loaded(path)
            reading = self.reading(path, asset) if asset is not None else None
            if reading is not None:
                found[path] = (reading, self.file_state(path), path in self.dirty)
        return found

    # Keeps the facts read before a save for the files the save wrote. An asset with changes whose file is still the old
    # one was not saved, so nothing is kept of it.
    def saved(self, found):
        if not found:
            return
        self.refresh()
        self.open.difference_update(found)
        for path, (reading, before, had_changes) in found.items():
            state = self.state(path)
            if state is not None and (state != before) == had_changes:
                self.keep(path, state, reading)

    # Notes something on an asset that holds for as long as its file stays as it is at the end of this send.
    def note(self, path, name, value):
        self.notes.setdefault(path, {})[name] = value

    # True when an earlier send noted this value on the asset and its file is still the same.
    def holds(self, path, name, value):
        found = self.entry(path)
        return found is not None and value is not None and found["notes"].get(name) == value

    # Learns what is loaded of the assets of a finished send, adds the notes and writes the file. forget names assets
    # that must be looked at again in the next send.
    def finish(self, paths, forget=()):
        if self.dirty is None:
            return
        self.open.clear()
        self.refresh()
        for path in sorted(set(paths) | self.asked):
            if self.entry(path) is None:
                asset = ue.loaded(path)
                if asset is not None:
                    self.learn(path, asset)
        asset = None
        for path, notes in self.notes.items():
            state = self.state(path)
            if state is None:
                continue
            if self.entry(path) is None:
                self.entries[path] = {"state": state, "facts": {}, "rests": {}, "notes": {}}
                self.checked.pop(path, None)
            held = self.entries[path]["notes"]
            if any(held.get(name) != value for name, value in notes.items()):
                held.update(notes)
                self.changed = True
        names = set(forget)
        for path in [path for path in self.entries if path.rsplit("/", 1)[-1] in names]:
            del self.entries[path]
            self.changed = True
        self.write()

    # Writes the file when something changed, without the assets that are gone. A file that cannot be written only means
    # the next send looks at every asset again.
    def write(self):
        if not self.changed:
            return
        entries = dict((path, found) for path, found in self.entries.items() if self.here(path))
        files = dict((name, kept) for name, kept in self.files.items() if name in self.hashed or os.path.isfile(name))
        try:
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
            temporary = self.path + ".tmp"
            with open(temporary, "w", encoding="utf-8") as handle:
                json.dump({"format": FORMAT, "version": VERSION, "stamp": self.stamp, "assets": entries,
                           "files": files}, handle,
                          separators=(",", ":"))
            os.replace(temporary, self.path)
            self.changed = False
        except OSError as error:
            ue.warn("could not keep what this send learned about the assets: %s" % error)


# Says whether an entry of the facts file has the form this version writes.
def valid(found):
    return isinstance(found, dict) and isinstance(found.get("state"), str) and all(
        isinstance(found.get(key), dict) for key in ("facts", "rests", "notes"))


# Reads the facts file and the hashes of the sent files, or returns none when it is missing, broken or of another version.
def read_file(path, stamp):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            doc = json.load(handle)
        if doc.get("format") != FORMAT or doc.get("version") != VERSION or doc.get("stamp") != stamp:
            return {}, {}
        files = dict((name, kept) for name, kept in doc.get("files", {}).items()
                     if isinstance(kept, list) and len(kept) == 2 and all(isinstance(part, str) for part in kept))
        return dict((name, found) for name, found in doc["assets"].items() if valid(found)), files
    except (OSError, ValueError, AttributeError, KeyError, TypeError):
        return {}, {}


# Returns the fingerprint of what reads the facts: these scripts and the engine. After an update of either, every asset
# is looked at once more.
def reader_stamp():
    digest = hashlib.sha1()
    digest.update(("%s;%s;" % (ue.engine_version(), sorted(parameters.expected_parameters()))).encode("utf-8"))
    folder = os.path.dirname(os.path.abspath(__file__))
    for root, folders, names in os.walk(folder):
        folders[:] = sorted(name for name in folders if name != "__pycache__")
        for name in sorted(names):
            if name.endswith(".py"):
                with open(os.path.join(root, name), "rb") as handle:
                    digest.update(name.encode("utf-8") + hashlib.sha1(handle.read()).digest())
    return digest.hexdigest()


_current = FactBook()


# Returns the facts of the running send. Outside a send nothing is kept and every fact comes from the asset itself.
def book():
    return _current


# Opens the project's facts for a send. A job that turns reuse off looks at every asset again.
def begin(job):
    global _current
    try:
        path = ue.project_folder_on_disk() + "/" + FILE_NAME
        _current = FactBook(path, reader_stamp(), job.get("reuse", True) is not False)
    except Exception as error:
        ue.warn("the facts of earlier sends are not used: %s" % error)
        _current = FactBook()
    return _current


# Closes the facts after a send.
def end():
    global _current
    _current = FactBook()
