from .split_meshes import floor_of


# Describes the lights the export holds for the performance report: each one's name, floor, kind and whether it
# casts shadows. Lights the profile leaves out of its files are not in the list.
def light_report(lights):
    found = []
    for obj in lights:
        data = obj.data
        found.append({"name": obj.name, "floor": floor_of(obj), "kind": str(obj.get("plynth_light") or "point"),
                      "shadow": bool(getattr(data, "use_shadow", True))})
    return sorted(found, key=lambda light: light["name"])
