import json

from . import openings_near

# The inside of a tall building sent floor by floor (plynth link unreal set --interior-floors on). The export tags
# everything inside that stays on one floor Plynth.Floor:<part> (core/src/native/steps/InteriorFloors.h); a part is a
# floor, or a few floors of a very tall building. Each part gets an inside Blueprint of its own, and what runs through
# several floors, such as the stairs, stays in BP_<Building>_Interior.
FLOOR_TAG = "Plynth.Floor:"
# The part that holds what belongs to no single floor.
SHARED = ""
CM = 100.0
# The distance in metres the windows count as see-through up to when fake interiors close them at any distance.
CLOSED_WINDOWS_M = 60.0
# Kept between the distance a floor's windows close at and the one its rooms stop drawing at, in metres.
MARGIN_M = 5.0


# Returns the part of the building a planned component belongs to, SHARED when it is tagged with none.
def part_of(item):
    for tag in item["values"].get("tags") or []:
        if str(tag).startswith(FLOOR_TAG):
            return str(tag)[len(FLOOR_TAG):]
    return SHARED


# Splits the planned components of an inside into a list of (part, components), the shared part first and the floors in
# the order they are planned. An inside that was not sent by floor is one shared part, an empty inside has none.
def split(specs):
    found = {}
    for item in specs:
        found.setdefault(part_of(item), []).append(item)
    shared = [(SHARED, found.pop(SHARED))] if SHARED in found else []
    return shared + list(found.items())


# Returns the parts of a send's inside as the Blueprint step split them, or its whole inside as one shared part.
def parts(ctx):
    found = getattr(ctx, "interior_parts", None)
    if found is not None:
        return found
    inside = getattr(ctx, "interior_components", None)
    return [(SHARED, inside)] if inside else []


# Says whether a send's inside is in parts by floor.
def apart(ctx):
    return any(key != SHARED for key, _ in parts(ctx))


# Returns how far away in metres each floor of the inside stops drawing, by part. By then every window the floor can be
# seen through shows its opaque far glass: a window closes at the far glass distance from its glass mesh, measured to the
# middle of the mesh plus its reach, and no part of the floor is farther from that middle than the floor is wide. A
# window mesh that spans several floors counts for each of them, with its own reach on top. A floor has no limit when
# the windows stay clear at any distance or the size of a mesh is not known. reach_of(item) says how far in metres a
# component goes from its own middle, 0 when that is not known.
def limits(specs, looks, reach_of):
    closed = looks["far_glass"] or (CLOSED_WINDOWS_M if looks["fake_interiors"] else None)
    if closed is None:
        return {}
    rooms, panes = {}, {}
    for item in specs:
        if item["kind"] != "mesh":
            continue
        key = part_of(item)
        if openings_near.is_leaf_glass(item):
            panes.setdefault(key, []).append(reach_of(item))
        elif item["group"] == "shell_inside" and key != SHARED:
            rooms.setdefault(key, []).append(reach_of(item))
    wide = panes.get(SHARED, [])
    found = {}
    for key, sizes in rooms.items():
        glass = panes.get(key, [])
        if min(sizes + glass + wide) <= 0.0:
            continue
        room = max(sizes)
        reach = max([max(glass or [0.0])] + [2.0 * size for size in wide])
        found[key] = round(closed + reach + 2.0 * room + MARGIN_M, 2)
    return found


# Returns the components with those of each floor of the inside stopped at the floor's limit, and the limits by part. A
# component that already stops sooner keeps its distance, and everything without a floor is left as it is. Unreal
# measures the distance to the near edge of a component (to_edge) or to its middle.
def limited(specs, looks, reach_of, is_inside, to_edge=False):
    if not any(part_of(item) != SHARED for item in specs):
        return specs, {}
    found = limits(specs, looks, reach_of)
    out = []
    for item in specs:
        limit = found.get(part_of(item))
        name = {"mesh": "max_draw_cm", "instanced": "max_draw_cm", "child": "leaf_max_draw_cm"}.get(item["kind"])
        if limit is None or name is None or not is_inside(item):
            out.append(item)
            continue
        item = json.loads(json.dumps(item))
        metres = limit - reach_of(item) if to_edge else limit
        old = float(item["values"].get(name) or 0.0)
        item["values"][name] = round(min(old, metres * CM) if old > 0.0 else metres * CM, 2)
        out.append(item)
    return out, found
