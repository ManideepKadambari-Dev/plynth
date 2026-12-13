import json

from . import looks
from . import openings_near
from .parameters import (CUSTOM_DATA_DEFAULT, CUSTOM_DATA_FLOATS, ROOM_BITS_PER_WORD, ROOM_KNOWN_INDEX, ROOM_WORDS)

# The room switch (0.6.0): the windows of a room glow at night while a light of that room is on, near by on the glass
# twin and far away on the far version, and a room without lights stays dark. The openings file lists the building's
# rooms in the order of the room index the windows carry; a light's room is its Room: tag. The building's glass
# components carry which rooms are lit in their custom primitive data (PlynthRoomKnown, PlynthRoomBits), the far
# version in its instance's custom data (FAR_DATA), and the near lights component keeps both in step with the lights
# while the game runs.
ROOM_TAG = "Room:"
# The tag of the components whose custom data carries the room switch: the building's glass and its far glass twin.
GLASS_TAG = "Plynth.RoomGlass"
# The far version's per instance custom data: the room words, then 1.
FAR_DATA = ROOM_WORDS + 1
MAX_ROOMS = ROOM_WORDS * ROOM_BITS_PER_WORD


# Returns the room ids of a send in index order (the openings file's rooms), empty without them.
def room_ids(ctx):
    from .steps import openings
    name = openings.sidecar_name(ctx)
    if name is None:
        return []
    return list(openings.read_sidecar(ctx.source(name)).get("rooms") or [])[:MAX_ROOMS]


# Returns the room index (from 1) of a planned light, by its Room: tag, or 0 when its room has none.
def room_of(item, ids):
    for tag in item["values"].get("tags") or []:
        tag = str(tag)
        if tag.startswith(ROOM_TAG) and tag[len(ROOM_TAG):] in ids:
            return ids.index(tag[len(ROOM_TAG):]) + 1
    return 0


# Returns the room words for the room indices that are on: bit (n - 1) % 24 of word (n - 1) // 24 for room n. Each word
# is a whole number under 2 ** 24, which a float holds exactly.
def words(indices):
    values = [0.0] * ROOM_WORDS
    for index in sorted(set(int(i) for i in indices if 0 < int(i) <= MAX_ROOMS)):
        values[(index - 1) // ROOM_BITS_PER_WORD] += float(2 ** ((index - 1) % ROOM_BITS_PER_WORD))
    return values


# True when a room index is on in the words, as the material reads it.
def is_on(values, index):
    if not 0 < index <= MAX_ROOMS:
        return False
    word = values[(index - 1) // ROOM_BITS_PER_WORD]
    return int(word // (2 ** ((index - 1) % ROOM_BITS_PER_WORD))) % 2 == 1


# Returns the indices of the rooms that have a light among the planned components.
def lit_rooms(specs, ids):
    return sorted(set(room_of(item, ids) for item in specs if item["kind"] == "light") - {0})


# Returns a component's custom data with the room switch set: its own numbers (or the Blueprint's variation, or the
# defaults) and zeros up to PlynthRoomKnown, then 1 and the room words.
def with_room_data(current, variation, values):
    data = [float(v) for v in (current or variation or CUSTOM_DATA_DEFAULT)]
    data = data[:ROOM_KNOWN_INDEX] + [0.0] * (ROOM_KNOWN_INDEX - len(data))
    if len(data) < CUSTOM_DATA_FLOATS:
        data += list(CUSTOM_DATA_DEFAULT[len(data):])
    return data + [1.0] + [float(v) for v in values]


# Returns the components with the room switch: the building's glass components tagged GLASS_TAG with the lit rooms in
# their custom data, the far version with them in its instance data, and the room data the near lights component
# takes (data(...)). Without rooms, the components stay as they are and their windows keep the lit share.
def apply(specs, ids, variation=None):
    if not ids:
        return specs, None
    on = lit_rooms(specs, ids)
    values = words(on)
    out = []
    for item in specs:
        item = json.loads(json.dumps(item))
        if openings_near.is_leaf_glass(item):
            item["values"]["custom_data"] = with_room_data(item["values"].get("custom_data"), variation, values)
            tags = list(item["values"].get("tags") or [])
            if GLASS_TAG not in tags:
                item["values"]["tags"] = tags + [GLASS_TAG]
        elif item["kind"] == "instanced" and item["values"].get("far"):
            item["values"]["instance_data"] = [values + [1.0] for _ in item["values"].get("instances") or []]
        out.append(item)
    return out, data(ids, on)


# Returns the values the near lights component gets for the room switch: each room's id and Room: tag in index order,
# the word and bit of each, and RoomForced, which SetRoomLights and SetBuildingLights set for a room to glow without
# lights of its own, all off at the start. on, the rooms that start lit, is what the custom data already holds.
def data(ids, on):
    count = len(ids)
    return {"RoomIds": list(ids), "RoomTags": [ROOM_TAG + room for room in ids],
            "RoomWords": [(index - 1) // ROOM_BITS_PER_WORD for index in range(1, count + 1)],
            "RoomBits": [float(2 ** ((index - 1) % ROOM_BITS_PER_WORD)) for index in range(1, count + 1)],
            "RoomForced": [False] * count}


# Applies the room switch to a send's planned components (from the assembly step): ctx.room_data keeps what the near
# lights component takes, None without rooms.
def apply_to(ctx, specs):
    variation = looks.read(getattr(ctx, "job", None) or {})["custom_data"]
    out, found = apply(specs, room_ids(ctx), variation)
    ctx.room_data = found
    return out
