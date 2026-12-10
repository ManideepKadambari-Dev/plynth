# The rules of the light budget (issue 252), plain Python with no Blender.

RANGE_PROPERTY = "plynth_range"


# Returns (shadow, range) for the light with this plan id from the job's light_budget, or None when the budget gives
# the light nothing (the budget is off, or the id is not in it). range is None when the budget leaves the engine's own.
def values_for(budget, plynth_id):
    if not budget or not plynth_id:
        return None
    found = (budget.get("lights") or {}).get(plynth_id)
    if found is None:
        return None
    distance = found.get("range")
    return bool(found.get("shadow")), (float(distance) if distance else None)
