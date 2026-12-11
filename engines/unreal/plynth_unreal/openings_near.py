import json
import math

from . import blueprint_plan as bp
from . import game_classes as gc
from . import jobfile

# How doors and windows reach the game: "near" shows them as still meshes of the building and makes the real door and
# window actors only around the player; "always" makes every one an actor, as before 0.5.4.
MODES = jobfile.OPENINGS_MODES
DEFAULT_MODE = "near"
# The distance in metres from the player within which doors and windows are real actors (core ExportGroups.h,
# kDefaultOpeningsRadius).
DEFAULT_RADIUS_M = 30.0
# How much farther the player must walk before the actors go again, in centimetres, so standing on the edge does not
# swap them back and forth.
MARGIN_CM = 500.0
# How often each building looks for the player, in seconds.
INTERVAL_S = 0.5
CM = 100.0

# The names and tags of what the building's Blueprint holds for this.
COMPONENT = "Openings"
HOLDER = "OpeningsHolder"
HOLDER_TAG = "Plynth.OpeningsHolder"
STATIC_TAG = "Plynth.StaticLeaf"
STATIC_PREFIX = "Static_"
# The ending of the name of the Blueprint that holds a building's real doors and windows.
HOLDER_SUFFIX = "_Openings"


# Returns the openings mode and the radius in metres the job asks for: near and 30 m when it says nothing.
def settings(job):
    mode = (job or {}).get("openings", DEFAULT_MODE)
    radius = (job or {}).get("openings_radius", DEFAULT_RADIUS_M)
    return (mode if mode in MODES else DEFAULT_MODE), float(radius)


# Returns the name of the Blueprint that holds the real doors and windows of a Blueprint.
def holder_name(blueprint_name):
    return blueprint_name + HOLDER_SUFFIX


# True for a door leaf or window sash that can be shown as a still mesh: a moving piece with a leaf mesh of its own.
def is_swappable(item):
    data = item["values"].get("data") or {}
    return (item["kind"] == "child" and item["group"] == "openings" and "OpenAngle" in data
            and bool(data.get("LeafMesh")))


# Returns what decides whether two leaves can share one instanced component: the mesh, or the hash of its shape and
# slots when the assembly gives it, so equal leaves of different openings share one mesh; the group, the draw distance,
# the HLOD choice and whether it stands inside.
def leaf_key(item):
    values = item["values"]
    tags = values.get("tags") or []
    shape = values.get("leaf_hash") or values["data"]["LeafMesh"]
    return json.dumps([item["group"], shape, values.get("leaf_max_draw_cm"), values.get("hlod"), bp.INSIDE_TAG in tags])


# Returns the distance in centimetres from the building's origin to its farthest leaf, so a building counts as near
# when the player is within the radius of any of its doors and windows.
def reach_cm(leaves):
    found = 0.0
    for item in leaves:
        x, y, z = item["values"]["transform"]["location"]
        found = max(found, math.sqrt(x * x + y * y + z * z))
    return round(found, 2)


# Splits the planned components of one Blueprint for near openings. Each door leaf and window sash that can_swap allows
# leaves the Blueprint for the holder Blueprint at holder_path, unchanged but for a tag of its own name; in its place
# the Blueprint shows it closed as an instance of an instanced component of its mesh, gets a child actor component that
# makes the holder near the player and the Openings component that decides when. Returns (components, holder
# components); with nothing to swap the components come back as they were and the holder list is empty.
def split(specs, radius_m, holder_path, can_swap=None):
    leaves = [item for item in specs if is_swappable(item) and (can_swap is None or can_swap(item))]
    if not leaves:
        return list(specs), []
    names = set(item["name"] for item in leaves)
    holders = []
    groups = {}
    order = []
    entries = []
    for item in leaves:
        held = json.loads(json.dumps(item))
        held["values"]["tags"] = list(held["values"].get("tags") or []) + [item["name"]]
        holders.append(held)
        key = leaf_key(item)
        if key not in groups:
            groups[key] = []
            order.append(key)
        groups[key].append(item)
        entries.append((item, key, len(groups[key]) - 1))
    statics = {}
    for key in order:
        members = groups[key]
        first = members[0]
        name = bp.component_name(STATIC_PREFIX + first["name"])
        tags = [STATIC_TAG, name]
        if bp.INSIDE_TAG in (first["values"].get("tags") or []):
            tags.append(bp.INSIDE_TAG)
        values = {"tags": tags, "materials": [], "mesh": first["values"]["data"]["LeafMesh"],
                  "instances": [member["values"]["transform"] for member in members], "mobility": "movable"}
        if first["values"].get("leaf_max_draw_cm"):
            values["max_draw_cm"] = first["values"]["leaf_max_draw_cm"]
        if "hlod" in first["values"]:
            values["hlod"] = first["values"]["hlod"]
        statics[key] = bp.spec(name, "instanced", first["group"], **values)
    near = round(float(radius_m) * CM + reach_cm(leaves), 2)
    data = {"NearDistance": near, "FarDistance": round(near + MARGIN_CM, 2), "Interval": INTERVAL_S,
            "HolderClass": holder_path, "Holders": [item["name"] for item, _, _ in entries],
            "Leaves": [statics[key]["name"] for _, key, _ in entries],
            "Indexes": [index for _, _, index in entries],
            "Openings": [str(item["values"]["data"].get("Opening") or "") for item, _, _ in entries]}
    out = [item for item in specs if item["name"] not in names]
    out += [statics[key] for key in order]
    out.append(bp.spec(HOLDER, "holder", "openings", tags=[HOLDER_TAG]))
    out.append(bp.spec(COMPONENT, "openings", "openings", component_class=gc.class_path("openings"), data=data))
    bp.check_unique(out)
    return out, holders


# Returns the near openings component of a list of planned components, or None.
def component_of(specs):
    for item in specs or []:
        if item["kind"] == "openings":
            return item
    return None
