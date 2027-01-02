import hashlib
import json
import os
import time

import unreal

from . import assembly, component_state, components, live_meshes, live_paint, ue
from . import blueprint_plan as bp
from .context import value_hash
from .live_meshes import NeedsBuild

FORMAT = "plynth-live"
FORMAT_VERSION = 1
# The tag on the Blueprint with the fingerprint of the components it holds (steps/blueprint.py).
TAG_PLAN = "PlynthPlanHash"
# How far apart two places may be, in centimetres, degrees and scale, and still be the same one: the files between the
# build and the Blueprint round to different digits.
NEAR = (0.02, 0.02, 0.0002)
# What the last full send planned for each building, by content path, so a live change does not read its file again.
_bases = {}
# The specs each Blueprint holds now, by content path, with the fingerprint they were noted under.
_current = {}
# How many of a building's newest live changes are kept on disk.
KEPT_CHANGES = 50


# Returns the file that keeps what the last full send planned for a building.
def base_file(content_path):
    name = hashlib.sha1(content_path.encode("utf-8")).hexdigest()[:16]
    folder = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())
    return os.path.join(folder, "PlynthLink", "live", name + ".json")


# Returns the file that keeps the live changes made since the last full send, by the fingerprint each one gave.
def changes_file(content_path):
    return base_file(content_path)[:-len(".json")] + "-changes.json"


# Returns the live changes kept for a building since its last full send.
def kept_changes(content_path, job):
    try:
        with open(changes_file(content_path), encoding="utf-8") as handle:
            found = json.load(handle)
        if found.get("version") == FORMAT_VERSION and found.get("job") == job:
            return dict(found["changes"])
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass
    return {}


# Keeps a live change on disk, so the next one can go on from it after another building was sent or Unreal started again.
def keep_change(content_path, job, fingerprint, message):
    changes = kept_changes(content_path, job)
    changes.pop(fingerprint, None)
    changes[fingerprint] = message
    for old in list(changes)[:-KEPT_CHANGES]:
        del changes[old]
    path = changes_file(content_path)
    try:
        with open(path + ".tmp", "w", encoding="utf-8") as handle:
            json.dump({"version": FORMAT_VERSION, "job": job, "changes": changes}, handle, separators=(",", ":"))
        os.replace(path + ".tmp", path)
    except OSError as error:
        ue.warn("could not keep the live change: %s" % error)


# Returns the fingerprint a Blueprint with these components is noted under, the one a full send of them gives it.
def fingerprint_of(specs, groups, static):
    return value_hash("blueprint-plan", [bp.spec_hash(item) for item in specs], [], sorted(groups), bool(static))


# Keeps what a full send planned for the building's Blueprint, so later live changes start from it. A building with its
# inside in Blueprints of its own has no live changes, which is noted so a change can say why it waits. A failure only means the next change needs a full send.
def remember(ctx, blueprint, fingerprint):
    _bases.pop(ctx.content_path, None)
    _current.pop(ctx.content_path, None)
    try:
        path = base_file(ctx.content_path)
        try:
            with open(path, encoding="utf-8") as handle:
                before = json.load(handle).get("paint")
        except (OSError, ValueError, AttributeError):
            before = None
        if os.path.exists(changes_file(ctx.content_path)):
            os.remove(changes_file(ctx.content_path))
        if ctx.interior_components:
            write_base(path, {"format": FORMAT, "version": FORMAT_VERSION, "job": ctx.job.get("job_id"), "split": True})
            return
        base = {"format": FORMAT, "version": FORMAT_VERSION, "job": ctx.job.get("job_id"), "blueprint": blueprint,
                "fingerprint": fingerprint,
                "groups": sorted(ctx.groups), "static": bool(getattr(ctx, "static_mobility", False)),
                "components": ctx.components, "paint": remember_paint(ctx, before)}
        write_base(path, base)
        _bases[ctx.content_path] = base
    except Exception as error:
        ue.warn("could not keep the plan for live changes: %s" % error)


# Writes the file live changes start from, whole or not at all.
def write_base(path, base):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="utf-8") as handle:
        json.dump(base, handle, separators=(",", ":"))
    os.replace(temporary, path)


# Returns what live paint needs of a full send, or None when it cannot be worked out, so paint waits for the next send.
def remember_paint(ctx, before):
    try:
        return live_paint.remember(ctx, before)
    except Exception as error:
        ue.warn("could not keep the materials for live changes: %s" % error)
        return None


# Returns what the last full send planned for a building.
def base_of(content_path):
    found = _bases.get(content_path)
    if found is None:
        try:
            with open(base_file(content_path), encoding="utf-8") as handle:
                found = json.load(handle)
        except (OSError, ValueError):
            raise NeedsBuild("The building was not sent to this project by this version yet.")
        if not isinstance(found, dict) or found.get("format") != FORMAT or found.get("version") != FORMAT_VERSION:
            raise NeedsBuild("The last send was made by another version of Plynth.")
        if found.get("split"):
            raise NeedsBuild("The rooms of this building are Blueprints of their own, so changes show after the next "
                             "build and sync.")
        _bases[content_path] = found
    return found


# True when two planned transforms are the same place.
def same_place(a, b):
    for key, near in zip(("location", "rotation", "scale"), NEAR):
        for left, right in zip(a[key], b[key]):
            apart = abs(left - right)
            if key == "rotation":
                apart = min(apart % 360.0, 360.0 - apart % 360.0)
            if apart > near:
                return False
    return True


# The base components with the changes of one message on top. Only the components a change touches are copied.
class Patch:
    # Starts from the components of the last full send.
    def __init__(self, specs):
        self.specs = list(specs)
        self.copied = set()
        self.by_mesh = {}
        self.by_name = {}
        for index, item in enumerate(self.specs):
            self.by_name[item["name"]] = index
            mesh = item["values"].get("mesh")
            if mesh and item["kind"] in ("mesh", "instanced"):
                self.by_mesh.setdefault(mesh.rsplit("/", 1)[-1], []).append(index)

    # Returns a component that may be changed.
    def own(self, index):
        if index not in self.copied:
            self.specs[index] = json.loads(json.dumps(self.specs[index]))
            self.copied.add(index)
        return self.specs[index]

    # Returns (index of the component, index of the copy or None) of the mesh that stands at a place in the base.
    def find(self, base, mesh, place, taken):
        for index in self.by_mesh.get(mesh, []):
            item = base[index]
            if item["kind"] == "mesh":
                if (index, None) not in taken and same_place(item["values"]["transform"], place):
                    return index, None
                continue
            for copy, at in enumerate(item["values"]["instances"]):
                if (index, copy) not in taken and same_place(at, place):
                    return index, copy
        raise NeedsBuild("A moved part is not in the building as it was sent.")


# Returns the components the Blueprint should hold: the base with every change of the message.
def patched(base, message):
    patch = Patch(base)
    taken = set()
    gone = {}
    for move in message.get("parts") or []:
        found = patch.find(base, move["mesh"], assembly.unreal_transform(move["from"]), taken)
        taken.add(found)
        index, copy = found
        if move.get("to") is None:
            gone.setdefault(index, set()).add(copy)
            continue
        place = assembly.unreal_transform(move["to"])
        item = patch.own(index)
        if copy is None:
            item["values"]["transform"] = place
        else:
            item["values"]["instances"][copy] = place
    for add in message.get("added") or []:
        index, copy = patch.find(base, add["mesh"], assembly.unreal_transform(add["like"]), ())
        add_copy(patch.own(index), base[index], copy, assembly.unreal_transform(add["to"]))
    for light in message.get("lights") or []:
        index = patch.by_name.get(bp.component_name(light["name"]))
        if index is None:
            raise NeedsBuild("The light %s is not in the building as it was sent." % light["name"])
        if light.get("to") is None:
            gone[index] = {None}
            continue
        patch.own(index)["values"]["transform"] = assembly.unreal_transform(light["to"])
    return without(patch, gone)


# Returns the components the Blueprint should hold for a message: the base with its moved parts and its paint on top.
def wanted_of(base, message):
    return planned(base, message)[0]


# Returns (components, new meshes) of a message: the base with its moved parts, its changed meshes and its paint on top.
def planned(base, message):
    specs, known, message, new = live_meshes.changed(patched(base["components"], message), message, base.get("paint"),
                                                     base["components"])
    return live_paint.painted(specs, message, known), new


# Returns a message without its changed meshes. Parts of the building the message moves or takes out with them stay too.
def without_floors(message):
    out = dict(message)
    shell = out.pop("floors")
    for key, count in (("parts", shell.get("moved") or 0), ("added", shell.get("copied") or 0)):
        found = list(out.get(key) or [])
        out[key] = found[:len(found) - count]
    return out


# Adds one more copy of a part to its component. A single part becomes an instanced one, as a full send makes it.
def add_copy(item, base, copy, place):
    values = item["values"]
    if item["kind"] == "mesh":
        item.update(assembly.joined([item, {"kind": "mesh", "values": dict(values, transform=place)}]))
        return
    values["instances"].append(place)
    data = base["values"].get("instance_data") or []
    if len(data) > (copy or 0):
        values["instance_data"].append(list(data[copy or 0]))


# Returns the components without the parts that were taken out. A component with no copies left goes too.
def without(patch, gone):
    drop = set()
    for index, copies in gone.items():
        item = patch.specs[index]
        if None in copies and item["kind"] != "instanced":
            drop.add(index)
            continue
        values = patch.own(index)["values"]
        keep = [i for i in range(len(values["instances"])) if i not in copies]
        if not keep:
            drop.add(index)
            continue
        for key in ("instances", "instance_data"):
            if key in values:
                values[key] = [values[key][i] for i in keep]
    return [item for index, item in enumerate(patch.specs) if index not in drop]


# Returns what differs between two lists of components: (added, changed as (before, after), removed names).
def difference(before, after):
    old = dict((item["name"], item) for item in before)
    added, changed = [], []
    names = set()
    for item in after:
        names.add(item["name"])
        was = old.get(item["name"])
        if was is item:
            continue
        if was is None or was["kind"] != item["kind"]:
            added.append(item)
        elif was != item:
            changed.append((was, item))
    removed = [item["name"] for item in before if item["name"] not in names]
    return added, changed, removed


# True when two versions of a component differ in their places and materials only, which need no compile of the Blueprint.
def only_places(was, item):
    moving = ("transform", "instances", "instance_data", "materials", "slots")
    return (dict((k, v) for k, v in was["values"].items() if k not in moving) ==
            dict((k, v) for k, v in item["values"].items() if k not in moving))


# Runs one live message and returns its answer: {"ok", "changed", "needs_build", "message", "ms"}. The building
# is not saved; the Blueprint is left with unsaved changes, as after an edit by hand, and the next full send saves it. Only
# a new material instance is saved, so a Blueprint the user saves never points at one that is not on disk.
def run(message):
    started = time.monotonic()
    answer = {"ok": False, "changed": 0, "needs_build": False, "message": ""}
    try:
        if message.get("format") != FORMAT or message.get("version") != FORMAT_VERSION:
            raise NeedsBuild("The live change is of another version of Plynth.")
        answer["changed"], note, left = apply(message)
        answer.update(ok=True, needs_build=bool(left), message=" ".join(text for text in (left, note) if text))
    except NeedsBuild as error:
        answer.update(needs_build=True, message=str(error))
    except Exception as error:
        _current.pop(message.get("content_path"), None)
        answer.update(needs_build=True, message="The live change failed: %s" % error)
        ue.warn(answer["message"])
    answer["ms"] = round((time.monotonic() - started) * 1000, 1)
    return answer


# Brings the building's Blueprint and its placed copies to what the message describes. Returns (how many components
# changed, a note on values the user set that stayed, why some of the paint waits for a full send).
def apply(message):
    content_path = message["content_path"]
    base = base_of(content_path)
    if message.get("base_job") != base["job"]:
        raise NeedsBuild("The building in Unreal is not the one Plynth sent last.")
    blueprint = ue.load(base["blueprint"])
    if blueprint is None:
        raise NeedsBuild("The building's Blueprint is not in this project.")
    now = held(content_path, base, ue.get_tag(blueprint, TAG_PLAN))
    paints = live_paint.Paints(message, base)
    message = paints.message
    try:
        wanted, new = planned(base, message)
        if new or (message.get("floors") or {}).get("looks"):
            why = paints.make_looks(message["floors"].get("looks") or [], wanted,
                                    set(key for mesh in new.values() for key in mesh["keys"]))
            if why:
                raise NeedsBuild(why)
            live_meshes.build(message, new, paints)
        if live_meshes.hides(wanted):
            paints.made[live_meshes.HIDDEN] = live_meshes.hidden_material(paints.known)
    except NeedsBuild as error:
        if not message.get("floors"):
            raise
        # The rest of the change still shows.
        paints.left = paints.left or str(error)
        message = without_floors(message)
        wanted = wanted_of(base, message)
    paints.make(wanted)
    added, changed, removed = difference(now, wanted)
    if not (added or changed or removed):
        return 0, "", paints.left
    try:
        if added or removed or not all(only_places(was, item) for was, item in changed):
            kept = rebuild(blueprint, base, now, added, changed, removed, paints)
        else:
            kept = move(blueprint, base, changed, paints)
    except Exception:
        # Some parts may be written and some not, so only a full send may go on from here.
        ue.set_tag(blueprint, TAG_PLAN, "")
        raise
    fingerprint = fingerprint_of(wanted, base["groups"], base["static"])
    if fingerprint != base["fingerprint"]:
        keep_change(content_path, base["job"], fingerprint, message)
    ue.set_tag(blueprint, TAG_PLAN, fingerprint)
    blueprint.modify()
    _current[content_path] = wanted
    note = component_state.kept_sentence(blueprint.get_name(), kept) if kept else ""
    return len(added) + len(changed) + len(removed), note, paints.left


# Returns the components the Blueprint holds now: the base, or what a live change since the last full send made of it.
# A Blueprint with any other fingerprint was changed by something else, which only a full send can sort out.
def held(content_path, base, tag):
    if tag == base["fingerprint"]:
        return base["components"]
    found = _current.get(content_path)
    if found is not None and tag == fingerprint_of(found, base["groups"], base["static"]):
        return found
    message = kept_changes(content_path, base["job"]).get(tag)
    if message is not None:
        found = wanted_of(base, message)
        if tag == fingerprint_of(found, base["groups"], base["static"]):
            return found
    raise NeedsBuild("The building in Unreal is not the one Plynth sent last.")


# Writes new places and materials without compiling: first into every placed copy, so it shows on screen, then into the
# Blueprint. The other way round Unreal would copy the value over without showing anything. Returns the values the user
# changed in Unreal, which stay.
def move(blueprint, base, changed, paints):
    record = component_state.parse(ue.get_tag(blueprint, component_state.TAG_VALUES))
    copies = placed(base["blueprint"])
    templates = [template_of(base["blueprint"], item["name"]) for _, item in changed]
    for (_, item), template in zip(changed, templates):
        if template is None:
            raise NeedsBuild("The part %s is gone from the building's Blueprint." % item["name"])
    try:
        return move_parts(templates, changed, copies, record, paints)
    finally:
        # Also after a failure, so the next send does not take what was written for the user's own values.
        text = component_state.dump(record)
        if ue.get_tag(blueprint, component_state.TAG_VALUES) != text:
            ue.set_tag(blueprint, component_state.TAG_VALUES, text)


# The writing of move, part by part. record is what Plynth noted of each part, and gets the new notes.
def move_parts(templates, changed, copies, record, paints):
    kept = {}
    for (was, item), template in zip(changed, templates):
        last = record.get(item["name"].lower()) or {}
        mine = [name for name in component_state.TRANSFORM if name in last and
                component_state.fingerprint(ue.try_get(template, name)) != last[name]]
        if mine and was["values"]["transform"] != item["values"]["transform"]:
            kept[item["name"]] = mine
        else:
            for copy in copies:
                write_places(copy.get(item["name"]), was, item, True)
            write_places(template, was, item, False)
            for name in component_state.TRANSFORM:
                if name in mine:
                    continue  # the user's own place, which the next send must still know as theirs
                last[name] = component_state.fingerprint(ue.try_get(template, name))
            record[item["name"].lower()] = last
        if (item["values"].get("materials") or []) != (was["values"].get("materials") or []):
            try:
                if live_paint.write(template, [copy.get(item["name"]) for copy in copies], item, last, paints):
                    kept.setdefault(item["name"], []).append(live_paint.OVERRIDES)
            except Exception:
                # Without its fingerprint the next send writes the part again, whatever the plan is by then.
                set_tags(template, [tag for tag in bp.spec_tags(item) if not tag.startswith(bp.HASH_PREFIX)])
                raise
            record[item["name"].lower()] = last
        set_tags(template, bp.spec_tags(item))
    return kept


# Puts Plynth's notes on the Blueprint's own part.
def set_tags(template, tags):
    with ue.changing_template(quiet=True):
        ue.try_set(template, "component_tags", [unreal.Name(tag) for tag in tags])


# True while a placed part stands where the Blueprint had it. One the user moved in the level keeps its place.
def follows(component, values, instanced):
    if not component.get_relative_transform().is_near_equal(components.engine_transform(values["transform"]), 0.05, 0.001, 0.001):
        return False
    return not instanced or component.get_instance_count() == len(values["instances"])


# Puts one component, a placed one or the Blueprint's own, where the spec says.
def write_places(component, was, item, is_placed):
    if component is None:
        return
    values, old = item["values"], was["values"]
    if is_placed and not follows(component, old, item["kind"] == "instanced"):
        return
    if values["transform"] != old["transform"]:
        if is_placed:
            component.set_relative_transform(components.engine_transform(values["transform"]), False, True)
        else:
            with ue.changing_template(quiet=True):
                components.place(component, values["transform"])
    if item["kind"] != "instanced":
        return
    before, after = old["instances"], values["instances"]
    for index in range(len(before) - 1, len(after) - 1, -1):
        component.remove_instance(index)
    for index, place in enumerate(after):
        if index >= len(before):
            component.add_instance(components.engine_transform(place), False)
        elif place != before[index]:
            component.update_instance_transform(index, components.engine_transform(place), False, is_placed, True)
    new, known = values.get("instance_data") or [], old.get("instance_data") or []
    for index, numbers in enumerate(new):
        if index < len(known) and known[index] == numbers:
            continue
        for slot, number in enumerate(numbers):
            component.set_custom_data_value(index, slot, float(number), slot == len(numbers) - 1)


# Adds, removes and changes whole components the way a full send does, then compiles the Blueprint once, which updates
# every placed copy.
def rebuild(blueprint, base, now, added, changed, removed, paints):
    from .steps import blueprint as full

    for item in added + [item for _, item in changed]:
        if not ready(item):
            raise NeedsBuild("A new part needs something that was not sent yet.")
    names = set(item["name"] for item in now)
    actor_root, found = components.read(blueprint)
    gone = list(removed) + [item["name"] for item in added if item["name"] in names]
    plan = {"add": added, "change": [item for _, item in changed], "remove": gone}
    if any(name not in found for name in gone):
        raise NeedsBuild("A part is gone from the building's Blueprint.")
    return full.write_live(blueprint, actor_root, found, plan, base["static"], paints)


# True when everything a component points to is in the project.
def ready(item):
    mesh = item["values"].get("mesh")
    return not mesh or ue.load(mesh) is not None


# Returns the Blueprint's own copy of a component by name, or None.
def template_of(blueprint, name):
    short = blueprint.rsplit("/", 1)[-1]
    return unreal.load_object(None, "%s.%s_C:%s_GEN_VARIABLE" % (blueprint, short, name))


# Returns the parts of every placed copy of the building in the open level, each copy as name to component.
def placed(blueprint):
    return components.placed(blueprint)


# Reads the message file, applies it and prints the answer as one line. Returns 0 when the change shows.
def run_file(path):
    with open(path, encoding="utf-8") as handle:
        message = json.load(handle)
    answer = run(message)
    print("plynth_live: " + json.dumps(answer))
    return 0 if answer["ok"] else 1
