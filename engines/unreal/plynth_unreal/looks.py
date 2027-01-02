import copy
import re

from . import blueprint_plan as bp
from .parameters import CUSTOM_DATA_DEFAULT, CUSTOM_DATA_FLOATS

# The material versions a component can ask for, as a suffix on the materials file key: the opaque glass of a window
# far away (issue 253), the interior window (issue 257) and a material on a shared kit piece.
FAR = "far"
INTERIOR = "interior"
KIT = "kit"
VARIANTS = (FAR, INTERIOR, KIT)
SEPARATOR = "@"
FAR_SUFFIX = "_Far"
# The generic slot names of a shared kit piece, whose UVs are in metres.
GENERIC_SLOT = re.compile(r"^S[0-9]+$")
KIT_TAG = "Plynth.Kit"
# The kinds of component a material version or the variation applies to.
MESH_KINDS = ("mesh", "instanced")


# Returns the key of a material version.
def variant_key(key, kind):
    return "%s%s%s" % (key, SEPARATOR, kind)


# Returns the materials file key and the version a key names, (key, None) for a plain key.
def split_key(key):
    base, _, kind = str(key).partition(SEPARATOR)
    return base, (kind or None)


# Returns the six custom data numbers of a variation: tint red, green, blue, wear, dirt and random.
def custom_data(variation):
    tint = variation.get("tint") or [1.0, 1.0, 1.0]
    values = [tint[0], tint[1], tint[2], variation.get("wear", 0.0), variation.get("dirt", 0.0),
              variation.get("random", 0.0)]
    return [round(float(value), 4) + 0.0 for value in values]


# Returns the whole custom data a placed copy with its own variation keeps: its six variation numbers, then the
# Blueprint's own numbers from the seventh on (the copy values and the leaf glass switch) as this send planned them for
# the component, then zeros, which the material reads as no change, up to the length the copy holds now, so no number
# of an earlier send is left behind.
def copy_custom_data(own, planned, current=()):
    data = [float(value) for value in list(own)[:CUSTOM_DATA_FLOATS]]
    data += list(CUSTOM_DATA_DEFAULT[len(data):])
    data += [float(value) for value in list(planned or [])[CUSTOM_DATA_FLOATS:]]
    data += [0.0] * (len(current or []) - len(data))
    return data


# True when custom data changes nothing.
def is_default(data):
    return data is None or all(abs(float(a) - float(b)) < 1e-6 for a, b in zip(data, CUSTOM_DATA_DEFAULT))


# Reads the job's "looks" (schema/unreal-job.schema.json) into plain values: the Blueprint's custom data or None, the
# placed copies with their own, whether the shape layer was sent, the far glass distance in metres or None,
# the mean colour of the rooms behind the windows or None, and whether the windows show fake interiors.
def read(job):
    found = job.get("looks") or {}
    variation = found.get("variation")
    data = custom_data(variation) if isinstance(variation, dict) else None
    copies = []
    for item in found.get("copies") or []:
        copies.append({"label": item["label"], "custom_data": custom_data(item)})
    far = found.get("far_glass")
    distance = float(far["distance"]) if isinstance(far, dict) and float(far.get("distance") or 0) > 0 else None
    return {"custom_data": None if is_default(data) else data, "copies": copies,
            "shape_wear": bool(found.get("shape_wear", False)), "far_glass": distance,
            "room_colour": [float(part) for part in far["colour"]] if distance and far.get("colour") else None,
            "fake_interiors": bool(found.get("fake_interiors", False))}


# True when a planned component is a shared kit piece: tagged so, or showing generic slots S0, S1 and so on.
def is_kit(item):
    values = item["values"]
    if KIT_TAG in (values.get("tags") or []):
        return True
    slots = values.get("slots") or []
    return bool(slots) and all(GENERIC_SLOT.match(str(name)) for name in slots)


# Returns the planned components with this send's looks, and the material versions they need as (key, version)
# pairs. looks is what read gave. keys_of(item) returns the materials file key of each slot of the component's mesh
# in slot order, for a component that names no materials; is_glass(key) says a key is see-through; needs_kit(key)
# says a key shows differently on a kit piece. Far glass adds a twin of each component with glass, named
# <name>_Far, shown from the distance on where the component itself stops up to the component's own farthest draw
# distance, and the glass itself stays out of the HLOD mesh, which takes the opaque twin. A component that stops drawing
# before the far glass distance gets no twin. The twin changes only the glass slots (issue 283): every other slot keeps
# what the component shows, its own key when the component names its materials, else the mesh's own material, so a
# library asset keeps the material of each of its slots. The far version of the building gets no twin. Fake interiors
# swap the glass, and the keys is_interior names (the back plane of the exterior-only version), for the interior window
# instead and need no twin. reach_of(item) says how far in metres the component goes from its own middle. Unreal
# measures a farthest distance to the near edge of a component and a nearest distance to its far edge (to_edge), or
# both to its middle, so the twin of a tower's glass starts later by its size, or it stands in the glass up close.
def apply(specs, looks, keys_of, is_glass, needs_kit, is_interior=None, reach_of=None, to_edge=False):
    is_interior = is_interior or is_glass
    out = []
    needed = set()
    for item in specs:
        distance = starts = looks["far_glass"]
        if item["kind"] not in MESH_KINDS or item["values"].get("far"):
            out.append(item)
            continue
        item = copy.deepcopy(item)
        values = item["values"]
        if looks["custom_data"] is not None and "custom_data" not in values:
            values["custom_data"] = list(looks["custom_data"])
        named = list(values.get("materials") or [])
        keys = named or list(keys_of(item) or [])
        changed = False
        if named and is_kit(item):
            kit_keys = [variant_key(key, KIT) if key and needs_kit(key) else key for key in keys]
            changed = kit_keys != keys
            keys = kit_keys
        glass = [key for key in keys if key and is_glass(split_key(key)[0])]
        if glass and distance is not None and reach_of is not None:
            reach = reach_of(item)
            distance, starts = (distance, distance + 2.0 * reach) if to_edge else (distance + reach, distance + reach)
        rooms = [key for key in keys if key and is_interior(split_key(key)[0])]
        if rooms and looks["fake_interiors"]:
            keys = [variant_key(split_key(key)[0], INTERIOR) if key in rooms else key for key in keys]
            changed = True
        elif glass and distance is not None and not beyond_draw(values, distance):
            twin = copy.deepcopy(item)
            twin["name"] = bp.component_name(item["name"] + FAR_SUFFIX)
            twin_keys = [variant_key(split_key(key)[0], FAR) if key in glass else (key if named else "")
                         for key in keys]
            set_materials(twin["values"], twin_keys, named)
            twin["values"]["min_distance"] = round(starts * 100.0, 2)
            # The near component keeps the glass's collision; a second copy would only double it.
            twin["values"]["collision"] = False
            # See-through glass lets the sun in, so the twin does too. Its own shadow also drew stripes on it.
            twin["values"]["cast_shadow"] = False
            if values.get("max_draw_cm"):
                twin["values"]["max_distance"] = round(float(values["max_draw_cm"]), 2)
            twin["values"]["tags"] = list(twin["values"].get("tags") or []) + ["Plynth.FarGlass"]
            values["max_distance"] = round(distance * 100.0, 2)
            values["hlod"] = False
            if changed:
                set_materials(values, keys, named)
            out.append(item)
            out.append(twin)
            needed.update(split_pairs(twin_keys))
            needed.update(split_pairs(keys))
            continue
        if changed:
            set_materials(values, keys, named)
        needed.update(split_pairs(keys))
        out.append(item)
    bp.check_unique(out)
    return out, sorted(needed)


# True when a component stops drawing at or before the far glass distance in metres, so its glass never shows far away.
def beyond_draw(values, distance):
    farthest = values.get("max_draw_cm")
    return bool(farthest) and distance * 100.0 >= float(farthest)


# Puts material keys on a component's values. Keys read from the mesh's slots are in slot order, so the slot names
# are dropped; keys the plan named keep their slot names.
def set_materials(values, keys, named):
    values["materials"] = list(keys)
    if not named:
        values.pop("slots", None)


# Returns the (key, version) pairs of the keys that name a version.
def split_pairs(keys):
    return set(split_key(key) for key in keys if key and split_key(key)[1] is not None)
