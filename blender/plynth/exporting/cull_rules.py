# The size class rules of the cull distances (issue 258), plain Python with no Blender.

# The kinds of object that are props and so may get a cull distance.
PROP_KINDS = ("item", "dressing")
PROPERTY = "plynth_cull_distance"


# Returns the distance in metres for a prop whose largest side is largest_side metres: the first class that holds it
# (classes are smallest first, each with name, max_side and distance), or None when no class holds it or its class is
# never culled (distance 0).
def distance_for(classes, largest_side):
    for found in classes or ():
        if largest_side <= float(found["max_side"]):
            distance = float(found["distance"])
            return distance if distance > 0.0 else None
    return None


# Says whether a plynth_kind is a prop.
def is_prop(kind):
    return kind in PROP_KINDS
