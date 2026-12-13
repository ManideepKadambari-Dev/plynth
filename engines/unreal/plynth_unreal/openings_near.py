import json
import math
import re

from . import blueprint_plan as bp
from . import game_classes as gc
from . import jobfile
from .parameters import LEAF_GLASS_INDEX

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
# The tag of the building's glass components, whose mesh holds the panes of the still leaves (0.6.0): the near openings
# component sets their custom primitive data PlynthLeafGlass to 1 while the real doors are there, which hides those
# panes, and back to 0 when the still leaves show again.
LEAF_GLASS_TAG = "Plynth.LeafGlass"
# The asset name of a building glass mesh: SM_<Building>_Glass, with _Inside and a part number where they apply.
GLASS_MESH = re.compile(r"_Glass(_Inside)?(_[0-9]+)?$")
# The tag the meshes step gives a building glass mesh imported from an export that marks the leaves' panes in its
# second UV map (Plynth 0.6.0 on). An older glass mesh has its lightmap map there, which would fade its glass near the
# doors, so only a mesh with this tag is hidden or shown by the leaf glass switch.
LEAF_MARKS_TAG = "PlynthLeafMarks"
LEAF_MARKS_VERSION = (0, 6, 0)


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


# Returns the distance in centimetres from the building's origin to its farthest leaf, so a building counts as near
# when the player is within the radius of any of its doors and windows.
def reach_cm(leaves):
    found = 0.0
    for item in leaves:
        x, y, z = item["values"]["transform"]["location"]
        found = max(found, math.sqrt(x * x + y * y + z * z))
    return round(found, 2)


# Returns the still leaf that stands in for a door leaf or window sash: a mesh component of the building's Blueprint of
# the same kind, materials, place, draw distance and HLOD choice as the leaf of the real door, closed, named after the
# leaf and tagged with its own name. Its mesh is the leaf's still copy without its glass when still_of (leaf mesh path
# to still copy path) has one, since the building's glass mesh then shows the leaf's panes; else the leaf's own. A leaf
# of glass alone (still_of maps it to None) has its panes in the building's glass, so its still leaf is the leaf's own
# mesh hidden for good (hidden), without shadow, distance field or HLOD, kept only for its collision: a shut window far
# from the player still stops shots, traces and bodies.
def still_leaf(item, still_of=None):
    values = item["values"]
    name = bp.component_name(STATIC_PREFIX + item["name"])
    tags = [STATIC_TAG, name]
    if bp.INSIDE_TAG in (values.get("tags") or []):
        tags.append(bp.INSIDE_TAG)
    mesh = values["data"]["LeafMesh"]
    found = {"tags": tags, "materials": [], "mesh": (still_of or {}).get(mesh) or mesh, "transform": values["transform"],
             "mobility": "movable"}
    if values.get("leaf_max_draw_cm"):
        found["max_draw_cm"] = values["leaf_max_draw_cm"]
    if "hlod" in values:
        found["hlod"] = values["hlod"]
    if glass_only(item, still_of):
        found.update(hidden=True, cast_shadow=False, distance_field=False, hlod=False)
    return bp.spec(name, "mesh", item["group"], **found)


# True for a door leaf or window sash of glass alone: still_of maps its leaf mesh to None, so its still leaf shows no
# mesh and the building's glass mesh shows its panes away from the player.
def glass_only(item, still_of=None):
    mesh = (item["values"].get("data") or {}).get("LeafMesh")
    return bool(still_of) and mesh in still_of and still_of[mesh] is None


# Splits the planned components of one Blueprint for near openings. Each door leaf and window sash that can_swap allows
# leaves the Blueprint for the holder Blueprint at holder_path, unchanged but for a tag of its own name; in its place
# the Blueprint shows it closed as a still leaf, and gets a child actor component that makes the holder near the player
# and the Openings component that decides when. Returns (components, holder components); with nothing to swap the
# components come back as they were and the holder list is empty.
def split(specs, radius_m, holder_path, can_swap=None, still_of=None, marked=None):
    leaves = [item for item in specs if is_swappable(item) and (can_swap is None or can_swap(item))]
    if not leaves:
        return list(specs), []
    names = set(item["name"] for item in leaves)
    holders = []
    statics = []
    for item in leaves:
        held = json.loads(json.dumps(item))
        held["values"]["tags"] = list(held["values"].get("tags") or []) + [item["name"]]
        holders.append(held)
        statics.append(still_leaf(item, still_of))
    near = round(float(radius_m) * CM + reach_cm(leaves), 2)
    data = {"NearDistance": near, "FarDistance": round(near + MARGIN_CM, 2), "Interval": INTERVAL_S,
            "HolderClass": holder_path, "Holders": [item["name"] for item in leaves],
            "Leaves": [item["name"] for item in statics],
            "Openings": [str(item["values"]["data"].get("Opening") or "") for item in leaves]}
    out = tag_leaf_glass([item for item in specs if item["name"] not in names], marked)
    out += statics
    out.append(bp.spec(HOLDER, "holder", "openings", tags=[HOLDER_TAG]))
    out.append(bp.spec(COMPONENT, "openings", "openings", component_class=gc.class_path("openings"), data=data))
    bp.check_unique(out)
    return out, holders


# True when a job's Plynth version writes the leaf marks in the building glass mesh.
def job_marks(job):
    parts = re.findall(r"[0-9]+", str((job or {}).get("plynth_version") or ""))[:3]
    if len(parts) < 3:
        return False
    return tuple(int(part) for part in parts) >= LEAF_MARKS_VERSION


# True for a component that shows a building glass mesh, whose panes of the still leaves the near openings hide.
# marked(mesh path), when given, says whether the mesh carries the leaf marks; a glass mesh without them is left alone.
def is_leaf_glass(item, marked=None):
    mesh = str(item["values"].get("mesh") or "")
    if item["kind"] != "mesh" or not GLASS_MESH.search(mesh.rsplit("/", 1)[-1].split(".")[0]):
        return False
    return marked is None or bool(marked(mesh))


# Returns the components with the building's glass components tagged LEAF_GLASS_TAG, which the near openings component
# finds them by.
def tag_leaf_glass(specs, marked=None):
    out = []
    for item in specs:
        if is_leaf_glass(item, marked) and LEAF_GLASS_TAG not in (item["values"].get("tags") or []):
            item = json.loads(json.dumps(item))
            item["values"]["tags"] = list(item["values"].get("tags") or []) + [LEAF_GLASS_TAG]
        out.append(item)
    return out


# Returns the components with the panes of the leaves hidden for good in the building's glass components: for doors and
# windows that are real actors everywhere (openings always, or no near openings class), whose leaves carry their own
# glass. Their custom primitive data gets 1 at LEAF_GLASS_INDEX, zeros before it where it had nothing, which the
# material reads as no change.
def hide_leaf_glass(specs, marked=None):
    out = []
    for item in specs:
        if is_leaf_glass(item, marked):
            item = json.loads(json.dumps(item))
            data = [float(value) for value in item["values"].get("custom_data") or []]
            data += [0.0] * (LEAF_GLASS_INDEX + 1 - len(data))
            data[LEAF_GLASS_INDEX] = 1.0
            item["values"]["custom_data"] = data
        out.append(item)
    return out


# Returns the near openings component of a list of planned components, or None.
def component_of(specs):
    for item in specs or []:
        if item["kind"] == "openings":
            return item
    return None
