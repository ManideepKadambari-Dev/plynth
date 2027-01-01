import json

import unreal

from . import assembly, components, link_bundle, looks, mesh_settings, openings_near, ue, user_slots
from . import blueprint_plan as bp

# Changed meshes of the building shown live: walls, slabs, ceilings, the glass, and shut doors and windows of the floors a
# change touches. Each one is built as an asset of its own beside the one a full send made, and the components show it
# instead. The sent meshes stay as they are, so undo only puts them back, and the next full send deletes the live ones.

# The tag of a finished live mesh, holding its own name, so a half made one is made again.
TAG_DONE = "PlynthLiveMesh"
# Where the plugin builds the meshes, inside the building's content folder.
MESHES = "/Meshes/"


# The key of the material that hides a slot of the sent glass while its new panes show as a mesh of their own.
HIDDEN = "PlynthHidden"
HIDDEN_NAME = "M_Plynth_Hidden_Live"
# The new meshes that still have to be saved.
_unsaved = []
_saving = []


# A live change that only a full build and send can show.
class NeedsBuild(Exception):
    pass


# Returns the package path of a live mesh.
def path_of(message, asset):
    return message["content_path"] + MESHES + asset


# Returns (components, what paint knows, message, new meshes) with the changed meshes of a message on top of some components. base is
# the components of the last full send. It reads nothing from the editor, so the same message always gives the same
# components. new meshes is path to {"asset", "keys", "from", "names", "was"}.
def changed(specs, message, known, base=None):
    floors = message.get("floors")
    if not floors:
        return specs, known, message, {}
    if known is None or "plain" not in known:
        raise NeedsBuild("Walls, windows and doors show live after the next build and sync.")
    return Change(specs, message, known, specs if base is None else base).run(floors)


# The work of changed on one message.
class Change:
    # Starts from the components with everything else of the message on top.
    def __init__(self, specs, message, known, base):
        self.specs = list(specs)
        self.base = base
        self.message = message
        self.known = known
        self.meshes = dict((mesh["asset"], mesh) for mesh in message["floors"].get("meshes") or [])
        self.looks = set(look["slot"] for look in message["floors"].get("looks") or [])
        self.new = {}
        self.copied = set()
        self.by_name = dict((item["name"], index) for index, item in enumerate(self.specs))
        self.base_by_name = dict((item["name"], item) for item in base)

    # Returns a component that may be changed.
    def own(self, index):
        if index not in self.copied:
            self.specs[index] = json.loads(json.dumps(self.specs[index]))
            self.copied.add(index)
        return self.specs[index]

    def run(self, floors):
        for swap in floors.get("swaps") or []:
            for index in self.at_place(self.specs, swap["mesh"], assembly.unreal_transform(swap["from"])):
                if swap.get("hide"):
                    self.beside(index, swap)
                    continue
                item = self.own(index)
                self.show(item, swap)
                item["values"]["transform"] = assembly.unreal_transform(swap["to"])
        for add in floors.get("added") or []:
            found = self.at_place(self.base, add["like_mesh"], assembly.unreal_transform(add["like"]), True)
            if len(found) != 1:
                raise NeedsBuild("A new part needs something that was not sent yet.")
            self.add(self.base[found[0]], bp.component_name(add["name"]), add)
        gone = set()
        for leaf in floors.get("leaves") or []:
            self.leaf(leaf, gone)
        kept = self.kept_slots()
        known = dict(self.known, meshes=dict(self.known["meshes"], **dict((path, mesh["keys"]) for path, mesh in self.new.items())))
        message = dict(self.message, kept_slots=kept) if kept else self.message
        return [item for index, item in enumerate(self.specs) if index not in gone], known, message, self.new

    # Returns the numbers of the components that show a mesh of the building at a place: the part, and its far glass.
    def at_place(self, specs, mesh, place, copies=False):
        from .live import same_place

        found = []
        for index, item in enumerate(specs):
            values = item["values"]
            if item["kind"] not in looks.MESH_KINDS or values.get("far") or str(values.get("mesh") or "").rsplit("/", 1)[-1] != mesh:
                continue
            places = values["instances"] if item["kind"] == "instanced" and copies else [values["transform"]]
            if (item["kind"] == "mesh" or copies) and any(same_place(at, place) for at in places):
                found.append(index)
        if not found:
            raise NeedsBuild("A changed part is not in the building as it was sent.")
        return found

    # Puts one more part in, drawn like another one.
    def add(self, like, name, change):
        if name in self.by_name:
            raise NeedsBuild("A new part has the name of one that was sent.")
        item = json.loads(json.dumps(like))
        values = item["values"]
        for key in ("instances", "instance_data"):
            values.pop(key, None)
        item.update(name=name, kind="mesh")
        values["transform"] = assembly.unreal_transform(change["to"])
        if change.get("tags"):
            gone = change.get("like_tags") or []
            values["tags"] = [tag for tag in values.get("tags") or [] if tag not in gone] + [str(tag) for tag in change["tags"]]
        self.show(item, change)
        self.by_name[name] = len(self.specs)
        self.copied.add(len(self.specs))
        self.specs.append(item)

    # Hides some slots of a part and shows their new panes as a small part beside it, so the big mesh stays as it is.
    def beside(self, index, swap):
        like = self.specs[index]
        if swap.get("new"):
            name = bp.component_name("%s_%s" % (like["name"], swap["new"]))
            self.add(like, name, swap)
        self.hide(self.own(index), swap["hide"], swap["was_slots"])

    # Puts the hidden material on some slots of a part.
    def hide(self, item, slots, was):
        values = item["values"]
        named = list(values.get("materials") or [])
        names = list(values.get("slots") or []) if named else []
        for slot in slots:
            index = was.index(slot)
            if names:
                if slot not in names:
                    raise NeedsBuild("The glass of the changed part shows after the next build and sync.")
                index = names.index(slot)
            named += [""] * (index + 1 - len(named))
            named[index] = HIDDEN
        looks.set_materials(values, named, names)

    # Changes the still version of a door leaf or window sash, which is what the editor shows.
    def leaf(self, change, gone):
        name = bp.component_name(openings_near.STATIC_PREFIX + change["name"])
        index = self.by_name.get(name)
        if change.get("like"):
            like = self.base_by_name.get(bp.component_name(openings_near.STATIC_PREFIX + change["like"]))
            if like is None or index is not None:
                raise NeedsBuild("The new door or window shows after the next build and sync.")
            item = json.loads(json.dumps(like))
            self.hidden_alike(item, change)
            tags = item["values"].get("tags") or []
            item["values"]["tags"] = [name if tag == item["name"] else tag for tag in tags]
            self.add(item, name, change)
            return
        if index is None:
            raise NeedsBuild("The changed door or window shows after the next build and sync.")
        if change.get("to") is None:
            gone.add(index)
            return
        item = self.own(index)
        self.hidden_alike(item, change)
        item["values"]["transform"] = assembly.unreal_transform(change["to"])
        self.show(item, change)

    # A leaf of glass alone is hidden, since the building's glass shows its panes. One that becomes or stops being one waits.
    def hidden_alike(self, item, change):
        if bool(item["values"].get("hidden")) != bool(change.get("glass_only")):
            raise NeedsBuild("The changed door or window shows after the next build and sync.")

    # Gives a component its new mesh, its new materials or both.
    def show(self, item, change):
        values = item["values"]
        named = list(values.get("materials") or [])
        names = list(values.get("slots") or []) if named else []
        own = list(self.known["meshes"].get(values.get("mesh")) or [])
        was = change.get("was_slots") or names
        keys = list(change.get("keys") or [])
        if not change.get("new"):
            if any(keys):
                self.materials(item, keys, named, names, was)
            return
        # What each slot of the old mesh shows: its own material and the version the component puts over it.
        shown, versions = {}, {}
        for index, slot in enumerate(was):
            over = dict(zip(names, named)).get(slot, "") if names else (named[index] if index < len(named) else "")
            base, version = looks.split_key(over or (own[index] if index < len(own) else ""))
            shown[slot] = base
            if version is not None:
                versions[base] = over
        mesh = self.meshes.get(change["new"])
        if mesh is None or looks.is_kit(item):
            raise NeedsBuild("A changed part shows after the next build and sync.")
        slots = mesh["slot_names"]
        keys = [(keys[index] if index < len(keys) else "") or shown.get(slot) or "" for index, slot in enumerate(slots)]
        if not all(keys) or not all(self.sent(key) for key in keys):
            raise NeedsBuild("A material of the changed part was not sent yet, so it shows after the next build and sync.")
        if mesh.get("panes") and versions and not all(key in versions for key in keys):
            raise NeedsBuild("The glass of the changed part was not sent yet, so it shows after the next build and sync.")
        path = path_of(self.message, change["new"])
        self.new.setdefault(path, {"asset": change["new"], "keys": keys, "names": slots, "from": values["mesh"], "was": was})
        values["mesh"] = path
        over = [versions.get(key, "") for key in keys]
        while over and not over[-1]:
            over.pop()
        values.pop("materials", None)
        values.pop("slots", None)
        if over:
            values["materials"] = over

    # Puts other materials on a component that keeps its mesh. An empty key leaves its slot alone.
    def materials(self, item, keys, named, names, was):
        kit = looks.is_kit(item)
        if names:
            over = list(named)
        else:
            over = named + [""] * (len(keys) - len(named))
        for index, key in enumerate(keys):
            if not key:
                continue
            if names:
                if index >= len(was) or was[index] not in names:
                    raise NeedsBuild("A changed part shows after the next build and sync.")
                index = names.index(was[index])
            if kit:
                version = looks.variant_key(key, looks.KIT)
                if key in self.looks or version in self.known["instances"]:
                    key = version
                elif key not in self.known["instances"]:
                    raise NeedsBuild("A material of the changed part was not sent yet, so it shows after the next build and sync.")
            elif not self.sent(key):
                raise NeedsBuild("A material of the changed part was not sent yet, so it shows after the next build and sync.")
            over[index] = key
        while over and not over[-1] and not names:
            over.pop()
        looks.set_materials(item["values"], over, names)
        if not over:
            item["values"].pop("materials", None)

    # True when a material is in the project, or the message says how to make it.
    def sent(self, key):
        return key in self.looks or bool(self.known["plain"].get(key))

    # Returns the slots that show the user's own material, with the ones of the new meshes, by mesh path.
    def kept_slots(self):
        kept = dict(self.message.get("kept_slots") or {})
        for path, mesh in self.new.items():
            mine = set(mesh["was"][index] for index in kept.get(mesh["from"]) or [] if index < len(mesh["was"]))
            found = [index for index, slot in enumerate(mesh["names"]) if slot in mine]
            if found:
                kept[path] = found
        return kept


# Builds the new meshes that are not there yet, with the plugin, and gives them what a full send gives theirs: the
# materials of their slots, Nanite and collision like the mesh they stand in for, and the building's tag. Nothing the
# building shows has changed yet, so a failure leaves it as it was.
def build(message, new, paints):
    known = paints.known
    wanted = dict((path, mesh) for path, mesh in new.items() if not done(path, mesh))
    if not wanted:
        return
    file = message["floors"].get("bundle") or ""
    bundle = link_bundle.read_json(file) if file else None
    if bundle is None or not link_bundle.plugin_ready() or bundle.get("version") != link_bundle.PROTOCOL_VERSION:
        raise NeedsBuild("The meshes of the change could not be read, so it shows after the next build and sync.")
    entries = dict((entry["asset"], entry) for entry in bundle.get("meshes") or [])
    if any(mesh["asset"] not in entries for mesh in wanted.values()):
        raise NeedsBuild("The meshes of the change could not be read, so it shows after the next build and sync.")
    try:
        result = link_bundle.run_plugin(file, [entries[mesh["asset"]]["id"] for mesh in wanted.values()], False)
    except Exception as error:
        raise NeedsBuild("The Plynth Link plugin failed: %s" % error)
    states = dict((mesh.get("id"), mesh.get("state")) for mesh in (result or {}).get("meshes") or [])
    for path, mesh in wanted.items():
        entry = entries[mesh["asset"]]
        asset = ue.load(path) if states.get(entry["id"], "failed") != "failed" else None
        if asset is None:
            raise NeedsBuild("Unreal could not make a mesh of the change, so it shows after the next build and sync.")
        finish(path, asset, mesh, entry, known, paints)


# True when a component hides a slot.
def hides(specs):
    return any(HIDDEN in (item["values"].get("materials") or []) for item in specs)


# Returns the material that draws nothing. It stands in the building's own folder, and the next full send deletes it.
def hidden_material(known):
    folder = known["content_path"] + "/Materials"
    path = folder + "/" + HIDDEN_NAME
    found = ue.load(path)
    if found is not None and ue.get_tag(found, TAG_DONE) == HIDDEN:
        return found
    if found is None:
        ue.make_folder(folder)
        found = unreal.AssetToolsHelpers.get_asset_tools().create_asset(HIDDEN_NAME, folder, unreal.Material,
                                                                         unreal.MaterialFactoryNew())
    masked, mask = ue.enum_value("BlendMode", "BLEND_MASKED"), ue.enum_value("MaterialProperty", "MP_OPACITY_MASK")
    if found is None or masked is None or mask is None:
        raise NeedsBuild("Unreal could not hide the old glass, so the change shows after the next build and sync.")
    library = unreal.MaterialEditingLibrary
    library.delete_all_material_expressions(found)
    found.set_editor_property("blend_mode", masked)
    nothing = library.create_material_expression(found, unreal.MaterialExpressionConstant, -200, 0)
    nothing.set_editor_property("r", 0.0)
    if not library.connect_material_property(nothing, "", mask):
        raise NeedsBuild("Unreal could not hide the old glass, so the change shows after the next build and sync.")
    library.recompile_material(found)
    ue.set_tag(found, ue.TAG_BUILDING, known["building"])
    ue.set_tag(found, TAG_DONE, HIDDEN)
    save_soon(path)
    return found


# Saves an asset once the change is on screen, one for each frame, so a Blueprint the user saves never points at one that
# is not on disk and nobody waits for the saving.
def save_soon(path):
    start = getattr(unreal, "register_slate_post_tick_callback", None)
    if start is None:
        save_now(path)
        return
    if path not in _unsaved:
        _unsaved.append(path)
    if not _saving:
        _saving.append(start(save_next))


# Saves the next asset that waits, and stops when none is left.
def save_next(_seconds):
    if _unsaved:
        path = _unsaved.pop(0)
        try:
            save_now(path)
        except Exception as error:
            ue.warn("could not save %s: %s" % (path, error))
    if not _unsaved and _saving:
        unreal.unregister_slate_post_tick_callback(_saving.pop())


# Saves an asset that is still there.
def save_now(path):
    asset = ue.load(path)
    if asset is not None:
        ue.assets().save_loaded_asset(asset, False)


# True when an earlier live change made this mesh. Its name says its shape and its materials.
def done(path, mesh):
    asset = ue.load(path) if ue.exists(path) else None
    return asset is not None and ue.get_tag(asset, TAG_DONE) == mesh["asset"]


# Gives one new mesh its materials and settings, and saves it, so a Blueprint the user saves never points at a mesh that is
# not on disk.
def finish(path, asset, mesh, entry, known, paints):
    old = ue.load(mesh["from"])
    if old is None:
        raise NeedsBuild("A mesh of the last send is gone from the project.")
    mine = {}
    for slot in ue.try_get(old, "static_materials", []) or []:
        material = ue.try_get(slot, "material_interface")
        if material is not None and user_slots.is_user_material(paints.context(), material):
            mine[str(ue.try_get(slot, "material_slot_name"))] = material
    keys = dict(zip(mesh["names"], mesh["keys"]))
    changed_slots = []
    for index, name in enumerate(components.mesh_slot_names(asset)):
        material = mine.get(name) or paints.get(keys.get(name))
        if material is None:
            raise NeedsBuild("A material of the changed part is not in this Unreal project.")
        changed_slots.append((index, material))
    if not link_bundle.set_materials(asset, changed_slots):
        for index, material in changed_slots:
            asset.set_material(index, material)
    enabled = mesh_settings.nanite_enabled(old)
    if enabled is not None and mesh_settings.nanite_enabled(asset) != enabled:
        mesh_settings.set_nanite(asset, enabled)
    flag = ue.try_get(ue.try_get(old, "body_setup"), "collision_trace_flag")
    setup = ue.try_get(asset, "body_setup")
    if flag is not None and setup is not None and ue.try_get(setup, "collision_trace_flag") != flag:
        ue.try_set(setup, "collision_trace_flag", flag)
    if openings_near.GLASS_MESH.search(mesh["asset"]):
        ue.set_tag(asset, openings_near.LEAF_MARKS_TAG, "1" if link_bundle.has_pane_marks(entry) else "0")
    ue.set_tag(asset, ue.TAG_BUILDING, known["building"])
    ue.set_tag(asset, TAG_DONE, mesh["asset"])
    save_soon(path)
