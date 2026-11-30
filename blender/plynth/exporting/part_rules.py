import re

# The rules that decide which part slot a face of a built object takes. Plain Python with no Blender, so the
# rules are tested on their own (tests/plain/test_part_rules.py). exporting/part_slots.py reads the faces out of
# the meshes and applies them.

LEFT = 0
RIGHT = 1
END = 2
TOP = 3
CUT = 4
SIDE_WORDS = {LEFT: "left", RIGHT: "right"}
FACE_ATTRIBUTES = {"wall": "plynth_wall", "side": "plynth_side", "opening": "plynth_opening",
                   "roof_face": "plynth_roof_face"}


# Returns the name without the number Blender adds to a repeated name, such as ".001".
def strip_suffix(name):
    return re.sub(r"\.\d{3}$", "", name)


# Returns the side word each face of a wall mesh belongs to. A face on the left or right keeps it, a top or
# bottom face is "top", and an end face or a reveal takes the side of the same wall whose faces look into the
# same room, else "left". Faces with no wall get None. walls, sides and rooms hold one value per face: the wall
# id or None, the side code and the room id or None.
def effective_sides(walls, sides, rooms):
    looking = {}
    for wall, side, room in zip(walls, sides, rooms):
        if wall is not None and room is not None and side in SIDE_WORDS:
            looking.setdefault((wall, room), SIDE_WORDS[side])
    found = []
    for wall, side, room in zip(walls, sides, rooms):
        if side == TOP:
            found.append("top")
        elif wall is None:
            found.append(None)
        elif side in SIDE_WORDS:
            found.append(SIDE_WORDS[side])
        else:
            found.append(looking.get((wall, room), "left"))
    return found


# Turns the entries of one object into lookups: wall and side, tops, openings, roof faces, shared slot names
# and the entry that takes the whole object. Each is the first entry in the list that has the match.
def index_entries(entries):
    lookup = {"wall": {}, "top": None, "opening": {}, "roof_face": {}, "slot": {}, "all": None}
    for number, entry in enumerate(entries):
        match = entry.get("match") or {}
        if match.get("top"):
            if lookup["top"] is None:
                lookup["top"] = number
        elif match.get("wall"):
            lookup["wall"].setdefault((match["wall"], match.get("side") or "left"), number)
        elif match.get("opening"):
            lookup["opening"].setdefault(match["opening"], number)
        elif match.get("roof_face") is not None:
            lookup["roof_face"].setdefault(match["roof_face"], number)
        elif match.get("slot"):
            lookup["slot"].setdefault(match["slot"], number)
        elif lookup["all"] is None:
            lookup["all"] = number
    return lookup


# Returns the index of the entry a face takes, or -1 when none does and the face keeps its shared slot. The
# order is the contract's: wall and side (or top), opening, roof face, shared slot, then the entry for the
# whole object. side is the word from effective_sides.
def pick(lookup, wall, side, opening, roof_face, slot):
    if side == "top" and lookup["top"] is not None:
        return lookup["top"]
    if wall is not None and side is not None:
        found = lookup["wall"].get((wall, side))
        if found is not None:
            return found
    if opening is not None and opening in lookup["opening"]:
        return lookup["opening"][opening]
    if roof_face is not None and roof_face in lookup["roof_face"]:
        return lookup["roof_face"][roof_face]
    for name in (slot, strip_suffix(slot)):
        if name in lookup["slot"]:
            return lookup["slot"][name]
    return lookup["all"] if lookup["all"] is not None else -1


# Returns the face attributes the entries of an object need to be told apart that a mesh does not have, as
# words from FACE_ATTRIBUTES (wall, side, opening, roof_face). have is the set of attribute names the mesh has.
def missing_attributes(entries, have):
    needed = set()
    for entry in entries:
        match = entry.get("match") or {}
        if match.get("wall") or match.get("top"):
            needed.update(("wall", "side"))
        if match.get("opening"):
            needed.add("opening")
        if match.get("roof_face") is not None:
            needed.add("roof_face")
    return sorted(word for word in needed if FACE_ATTRIBUTES[word] not in have)


# Returns the shared slot a part slot shows: the one with the most face area among its faces, the first by name
# on a tie. slots and areas hold one value per face of the part slot.
def dominant_slot(slots, areas):
    totals = {}
    for slot, area in zip(slots, areas):
        totals[slot] = totals.get(slot, 0.0) + area
    best = max(totals.values())
    return sorted(slot for slot, total in totals.items() if total >= best - 1e-12)[0]
