import copy
import hashlib
import json

from . import looks
from .instance_plan import VALUE_DEFAULTS, close_all
from .parameters import COPY_LANE_FLOATS, COPY_LANES, CUSTOM_DATA_DEFAULT, CUSTOM_DATA_FLOATS, CUSTOM_DATA_INDEX

# Issue 268: with Nanite the engine draws about once per material, so building materials that differ only in colour
# and roughness share one instance of the master whose CopyLane names a lane, and each component that shows one
# carries its own colour and roughness in that lane of its custom primitive data. The material versions (far glass,
# interior windows, kit pieces) keep their own instances.
COPY = "copy"
LANE = "CopyLane"
# The asset name ending of a shared instance that reads the copy values.
SUFFIX = "_Copy"
# Switches of plans that are never shared this way: windows that light up at night or show rooms.
KEEP_SWITCHES = ("UseInteriorMapping", "UseNightWindows")


# Splits a material's plan into the plan of the shared instance and the four numbers the component carries instead:
# colour red, green, blue and roughness. Returns (shared plan, numbers, preferred lane), or None when the plan cannot
# be shared this way. The colour is the tint, times the plain colour when there is no colour map; the roughness is
# the roughness scale, times the plain roughness when nothing else reads it. The shared plan holds 1 for each of
# these, so the master shows the same colour and roughness from the numbers. It names no lane yet; plan_for_lane adds
# the one a component gives it. A colour of all zero is never shared, because a component without custom data reads
# zero too.
def split(wanted):
    switches = wanted["switches"]
    if LANE in wanted["scalars"] or any(switches.get(name) for name in KEEP_SWITCHES):
        return None
    shared = copy.deepcopy(wanted)
    tint = [float(part) for part in shared["vectors"].pop("Tint", [1.0, 1.0, 1.0, 1.0])[:3]]
    colour = tint
    if not switches.get("UseBaseColorMap"):
        own = shared["vectors"].pop("BaseColor", list(VALUE_DEFAULTS["BaseColor"]))
        colour = [float(part) * scale for part, scale in zip(own[:3], tint)]
        shared["vectors"]["BaseColor"] = [1.0, 1.0, 1.0, 1.0]
    if sum(colour) <= 0.0:
        return None
    roughness = float(shared["scalars"].pop("RoughnessScale", 1.0))
    if not (switches.get("UseRoughnessMap") or switches.get("UsePackedORM") or switches.get("UseSheen")):
        roughness *= float(shared["scalars"].pop("Roughness", VALUE_DEFAULTS["Roughness"]))
        shared["scalars"]["Roughness"] = 1.0
    numbers = colour + [roughness]
    return shared, numbers, lane_of(numbers)


# Returns the plan of a shared instance that reads one lane.
def plan_for_lane(shared, lane):
    found = copy.deepcopy(shared)
    found["scalars"][LANE] = float(lane)
    return found


# Returns the version name of the shared instance of a lane, as a material version key's ending.
def kind_of_lane(lane):
    return "%s%d" % (COPY, lane)


# Returns the lane a material's numbers take first, from the numbers themselves, so equal numbers always meet in one
# lane and a shared plan never needs more than COPY_LANES instances, however many colours the buildings give it. A
# component that holds other numbers in that lane takes the next free one.
def lane_of(numbers):
    text = json.dumps([round(float(number), 6) for number in numbers])
    return int(hashlib.sha1(text.encode("utf-8")).hexdigest()[:8], 16) % COPY_LANES


# Returns the custom data of a component: its variation (the defaults when it has none) then the lanes up to the
# last one used, each with its numbers or zero.
def custom_data(variation, lanes):
    found = [float(value) for value in list(variation or [])[:CUSTOM_DATA_FLOATS]]
    found += list(CUSTOM_DATA_DEFAULT[len(found):])
    found += [0.0] * (COPY_LANE_FLOATS * (max(lanes) + 1))
    for lane, numbers in lanes.items():
        start = CUSTOM_DATA_INDEX["PlynthCopyValues%d" % lane]
        found[start:start + COPY_LANE_FLOATS] = [float(number) for number in numbers]
    return found


# Returns the planned components with the slots that can show a shared instance switched to it, and the (key, lane)
# pairs that need one. split_of(key) gives split()'s answer for a key or None; eligible(item) says a component may
# carry copy values (it is not in an HLOD mesh, which may not keep custom data); keys_of(item) gives the keys of the
# slots of the component's mesh that show Plynth's own instance, "" for the others; made(key, lane), when given, says
# the shared instance of a key's plan for a lane is already in the project. Each slot takes a lane of the component
# as choose_lane says; with every lane holding other numbers it keeps its own instance.
def apply(specs, split_of, eligible, keys_of, made=None):
    out = []
    needed = set()
    chosen = set()
    for item in specs:
        if item["kind"] not in looks.MESH_KINDS or not eligible(item):
            out.append(item)
            continue
        values = item["values"]
        named = list(values.get("materials") or [])
        keys = named or list(keys_of(item) or [])
        lanes = {}
        shown = list(keys)
        for index, key in enumerate(keys):
            if not key or looks.split_key(key)[1] is not None:
                continue
            found = split_of(key)
            if found is None:
                continue
            shared, numbers, preferred = found
            plan_id = json.dumps(shared, sort_keys=True)
            lane = choose_lane(lanes, numbers, preferred, lambda lane: (plan_id, lane) in chosen or
                               bool(made and made(key, lane)))
            if lane is None:
                continue
            lanes[lane] = numbers
            chosen.add((plan_id, lane))
            shown[index] = looks.variant_key(key, kind_of_lane(lane))
            needed.add((key, lane))
        if not lanes:
            out.append(item)
            continue
        item = copy.deepcopy(item)
        looks.set_materials(item["values"], shown, named)
        item["values"]["custom_data"] = custom_data(values.get("custom_data"), lanes)
        out.append(item)
    return out, sorted(needed)


# Returns the lane a slot with these numbers uses, or None when every lane of the component holds other numbers. A
# lane that holds the same numbers comes first, then a free lane whose shared instance is already made (exists(lane)),
# so buildings whose numbers met in another lane reuse that instance, then the preferred lane or the next free one.
def choose_lane(lanes, numbers, preferred, exists):
    order = [(preferred + step) % COPY_LANES for step in range(COPY_LANES)]
    for lane in order:
        if lane in lanes and close_all(lanes[lane], numbers):
            return lane
    free = [lane for lane in order if lane not in lanes]
    for lane in free:
        if exists(lane):
            return lane
    return free[0] if free else None


# Returns the colour (red, green, blue) and roughness factor the master gives a surface: for a plan that names no
# lane its own values, for one that does the numbers in the component's lane. Only the parts of the master's
# sums that the copy values change are worked out: base colour times tint (times the copy colour) and roughness
# times roughness scale (times the copy roughness), with 1 for a map or a part another switch reads.
def resolved(wanted, data=None):
    switches = wanted["switches"]
    vectors, scalars = wanted["vectors"], wanted["scalars"]
    tint = vectors.get("Tint", [1.0, 1.0, 1.0, 1.0])[:3]
    own = [1.0, 1.0, 1.0] if switches.get("UseBaseColorMap") else vectors.get("BaseColor",
                                                                              VALUE_DEFAULTS["BaseColor"])[:3]
    colour = [float(a) * float(b) for a, b in zip(own, tint)]
    plain = not (switches.get("UseRoughnessMap") or switches.get("UsePackedORM") or switches.get("UseSheen"))
    roughness = float(scalars.get("RoughnessScale", 1.0))
    if plain:
        roughness *= float(scalars.get("Roughness", VALUE_DEFAULTS["Roughness"]))
    lane = int(round(float(scalars.get(LANE, -1.0))))
    if lane >= 0:
        start = CUSTOM_DATA_INDEX["PlynthCopyValues%d" % lane]
        numbers = list(data or [])[start:start + COPY_LANE_FLOATS]
        numbers += [0.0] * (COPY_LANE_FLOATS - len(numbers))
        if sum(numbers[:3]) <= 0.0:
            numbers = [1.0, 1.0, 1.0, 1.0]
        colour = [a * float(b) for a, b in zip(colour, numbers[:3])]
        roughness *= float(numbers[3])
    return colour + [roughness]
