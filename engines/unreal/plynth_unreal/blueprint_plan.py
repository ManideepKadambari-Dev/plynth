import hashlib
import json
import re

# Changes when the way components are written changes, so every Plynth component is written again once.
COMPONENT_MAKER = "plynth-blueprint-1"

# Component tags on the templates Plynth makes. A component without MADE_TAG is the user's and is never touched.
MADE_TAG = "PlynthMade"
HASH_PREFIX = "PlynthHash:"
CLASS_PREFIX = "PlynthClass:"
# The class key of the near openings component since 0.6.0 (class_key).
NEAR_OPENINGS_KEY = "near_openings"
GROUP_PREFIX = "PlynthGroup:"

# The component kinds and the send groups of the assembly file (plan 1.5).
KINDS = ("mesh", "instanced", "child", "light", "spline", "marker", "switch", "holder", "openings",
         "near_lights")
LIGHTS = ("point", "spot", "rect")
# shell_inside and shell_outside (issue 123) are the shell split by the rooms' side; exterior (issue 256) is the mesh of
# the outside only version. All three are sent with the shell.
GROUPS = ("shell", "shell_inside", "shell_outside", "openings", "props", "exterior")
SEND_GROUPS = ("shell", "openings", "props")
EXTERIOR_BLUEPRINT = "Exterior"
INTERIOR_BLUEPRINT = "Interior"
INTERIOR_TAG = "Plynth.Interior"
OUTSIDE_TAG = "Plynth.Outside"
INSIDE_TAG = "Plynth.Inside"
PART_TAG = "Plynth.Part"
LIBRARY_TAG = "Plynth.Library"

# The name of the scene component every Plynth component hangs from.
ROOT = "Root"
NAME_LIMIT = 96
BAD_CHARACTERS = re.compile(r"[^A-Za-z0-9_]")
DIGITS = 4


# Returns the name of the Blueprint of a building.
def blueprint_name(building):
    return "BP_" + building


# Returns the name of the Blueprint of a building's outside only version.
def exterior_blueprint_name(building):
    return "BP_%s_%s" % (building, EXTERIOR_BLUEPRINT)


# Returns the name of the Blueprint of a building's inside, or of one part of an inside sent by floor.
def interior_blueprint_name(building, part=""):
    name = "BP_%s_%s" % (building, INTERIOR_BLUEPRINT)
    return name + "_" + part if part else name


# Returns the send group (shell, openings or props) a component group is sent with.
def send_group(group):
    if group == "exterior" or (group or "").startswith("shell"):
        return "shell"
    return group


# Returns the components of the full building: everything but the outside only mesh.
def full_specs(specs):
    return [item for item in specs if item["group"] != "exterior"]


# Returns the components of the outside only Blueprint: its own mesh, the doors and windows that are not in inside
# walls, the parts made for the outside, and the footprint and front door markers.
def exterior_specs(specs):
    found = []
    for item in specs:
        tags = item["values"].get("tags", [])
        if item["group"] == "exterior" or item["kind"] in ("spline", "marker"):
            found.append(item)
        elif item["group"] == "openings" and INSIDE_TAG not in tags:
            found.append(item)
        elif item["group"] == "props" and OUTSIDE_TAG in tags:
            found.append(item)
    return found if any(item["group"] == "exterior" for item in found) else []


# True for a component that belongs to the inside of the building: the inside half of the shell, anything tagged
# Plynth.Inside (a door or window in an inside wall), and the furniture and set dressing. The export tags a part or a
# library asset Plynth.Part or Plynth.Library and adds Plynth.Outside to every one made for the outside, so one of
# them without that tag is furniture or dressing, which stands in the rooms.
def is_inside(item):
    tags = item["values"].get("tags", [])
    if item["group"] == "shell_inside" or INSIDE_TAG in tags:
        return True
    return (item["group"] == "props" and item["kind"] in ("mesh", "instanced") and OUTSIDE_TAG not in tags
            and (PART_TAG in tags or LIBRARY_TAG in tags))


# Splits the planned components of the full building into (outside, inside). Only a building whose inside was set apart
# (it has a shell_inside component) has an inside; for any other the inside list is empty and nothing moves.
def split_interior(specs):
    if not any(item["group"] == "shell_inside" for item in specs):
        return list(specs), []
    inside = [item for item in specs if is_inside(item) and item["group"] != "exterior"]
    names = set(item["name"] for item in inside)
    return [item for item in specs if item["name"] not in names], inside


# Returns a component name made of letters, digits and underscores. A name too long for the engine keeps its start
# and gets a short fingerprint of the whole name, so two long names never end up the same.
def component_name(text):
    name = BAD_CHARACTERS.sub("_", str(text)).strip("_") or "Part"
    if name[0].isdigit():
        name = "P_" + name
    if len(name) > NAME_LIMIT:
        tail = hashlib.sha1(name.encode("utf-8")).hexdigest()[:8]
        name = name[:NAME_LIMIT - 9] + "_" + tail
    return name


# Returns numbers rounded so the same place always gives the same fingerprint.
def rounded(values):
    return [round(float(value), DIGITS) + 0.0 for value in values]


# Returns a transform in Unreal's units as plain lists: location in centimetres, (pitch, yaw, roll) in degrees and
# scale.
def transform(location=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0)):
    return {"location": rounded(location), "rotation": rounded(rotation), "scale": rounded(scale)}


# Makes the description of one planned component: its name, kind, send group and the values its template gets.
def spec(name, kind, group, **values):
    if kind not in KINDS:
        raise ValueError("unknown component kind %s" % kind)
    if group not in GROUPS:
        raise ValueError("unknown send group %s" % group)
    if kind == "light" and values.get("light") not in LIGHTS:
        raise ValueError("unknown light type %s" % values.get("light"))
    values.setdefault("transform", transform())
    values.setdefault("tags", [])
    return {"name": component_name(name), "kind": kind, "group": group, "values": values}


# Returns what decides the engine class of a component: the kind, for a light its type, and for the near openings
# component the 0.6.0 class that also hides the still leaves' panes, so a building sent before gets the new component.
# Two specs with a different class key cannot share a template.
def class_key(item):
    if item["kind"] == "light":
        return "light_" + item["values"]["light"]
    if item["kind"] == "openings":
        return NEAR_OPENINGS_KEY
    return item["kind"]


# Returns the fingerprint of everything a component holds.
def spec_hash(item):
    digest = hashlib.sha1()
    digest.update(COMPONENT_MAKER.encode("utf-8"))
    digest.update(json.dumps([class_key(item), item["group"], item["values"]], sort_keys=True).encode("utf-8"))
    return digest.hexdigest()


# Returns the component tags a template of the spec carries: the made tag, its class, group and fingerprint,
# then the spec's own tags.
def spec_tags(item):
    return [MADE_TAG, CLASS_PREFIX + class_key(item), GROUP_PREFIX + item["group"],
            HASH_PREFIX + spec_hash(item)] + list(item["values"].get("tags", []))


# Reads what Plynth noted on a template from its component tags: whether Plynth made it, its class key, group and
# fingerprint.
def read_tags(tags):
    found = {"made": False, "class": None, "group": None, "hash": None}
    for tag in tags or []:
        tag = str(tag)
        if tag == MADE_TAG:
            found["made"] = True
        elif tag.startswith(CLASS_PREFIX):
            found["class"] = tag[len(CLASS_PREFIX):]
        elif tag.startswith(GROUP_PREFIX):
            found["group"] = tag[len(GROUP_PREFIX):]
        elif tag.startswith(HASH_PREFIX):
            found["hash"] = tag[len(HASH_PREFIX):]
    return found


# Checks the planned components: every name once. Raises ValueError naming the first name used twice.
def check_unique(planned):
    seen = set()
    for item in planned:
        key = item["name"].lower()
        if key in seen:
            raise ValueError("the component name %s is planned twice" % item["name"])
        seen.add(key)


# Works out what to do to the Blueprint's components. existing maps each component name to what read_tags gave.
# Only the groups this send carries are planned: a planned component of another group is left out, and a Plynth
# component of a group it does not send is kept as it is. Returns lists: add (specs), change (specs), remove (names),
# keep (names) and blocked (specs whose name a component of the user already has; they are not made).
def diff(existing, planned, groups):
    check_unique(planned)
    planned = [item for item in planned if send_group(item["group"]) in groups]
    plan = {"add": [], "change": [], "remove": [], "keep": [], "blocked": []}
    wanted = set()
    lower = dict((name.lower(), name) for name in existing)
    for item in planned:
        wanted.add(item["name"].lower())
        name = lower.get(item["name"].lower())
        if name is None:
            plan["add"].append(item)
            continue
        found = existing[name]
        if not found["made"]:
            plan["blocked"].append(item)
            continue
        if found["class"] != class_key(item):
            plan["remove"].append(name)
            plan["add"].append(item)
        elif found["hash"] != spec_hash(item):
            plan["change"].append(item)
        else:
            plan["keep"].append(name)
    for name, found in sorted(existing.items()):
        if name.lower() in wanted or not found["made"] or name == ROOT:
            continue
        if send_group(found["group"]) in groups or found["group"] is None:
            plan["remove"].append(name)
        else:
            plan["keep"].append(name)
    return plan


# True when the diff changes the Blueprint, its root's mobility included.
def changes_anything(plan):
    return bool(plan["add"] or plan["change"] or plan["remove"] or plan.get("root"))
