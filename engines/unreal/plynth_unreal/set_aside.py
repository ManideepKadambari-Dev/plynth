import json

from . import component_state

# The values a user changed on components that a shell only send takes out of the Blueprint. They wait in a metadata tag of
# the Blueprint asset, and the next send of the whole building puts them back on the components of the same names.
# Nothing here needs the engine; the caller reads, loads and sets the values.

# Component name in lower case to {"last": the fingerprints Plynth noted, "values": the packed values}.
TAG = "PlynthSetAside"


# Returns a value as plain JSON that unpack turns back into it, or None for a value that cannot be kept.
def pack(value):
    if isinstance(value, (bool, int, float, str)):
        return {"plain": value}
    for names in component_state.FIELDS:
        if all(hasattr(value, name) for name in names):
            return {"fields": dict((name, getattr(value, name)) for name in names)}
    name = getattr(value, "name", None)
    if isinstance(name, str) and isinstance(getattr(value, "value", None), int):
        return {"enum": name}
    if value is None or hasattr(value, "get_path_name"):
        return None
    try:
        return {"assets": [None if item is None else str(item.get_path_name()) for item in value]}
    except (TypeError, AttributeError):
        return None


# Returns the value pack made the JSON from. current is the value the new component has now, which gives the type, and load
# returns the asset of a path or None. Returns None when it cannot be made.
def unpack(packed, current, load):
    try:
        if "plain" in packed:
            return packed["plain"]
        if "fields" in packed:
            made = type(current)()
            for name, value in packed["fields"].items():
                setattr(made, name, value)
            return made
        if "enum" in packed:
            return getattr(type(current), packed["enum"])
        return [load(path) if path else None for path in packed["assets"]]
    except (AttributeError, KeyError, TypeError, ValueError):
        return None


# Returns what to keep of a component that goes: the values that are no longer what Plynth wrote, or None without any.
def entry_of(values, last):
    kept = {}
    for name, value in values.items():
        if not last or name not in last or component_state.fingerprint(value) == last[name]:
            continue
        packed = pack(value)
        if packed is not None:
            kept[name] = packed
    return {"last": dict((name, last[name]) for name in kept), "values": kept} if kept else None


# Returns the values of an entry for a new component, as guarded_write takes them. current returns the component's own
# value of a name.
def values_of(entry, current, load):
    found = dict((name, unpack(packed, current(name), load)) for name, packed in entry["values"].items())
    return dict((name, value) for name, value in found.items() if value is not None)


# Reads the entries from the tag's text. Text that holds none gives an empty dict.
def parse(text):
    found = component_state.parse(text)
    return dict((name, entry) for name, entry in found.items()
                if isinstance(entry.get("last"), dict) and isinstance(entry.get("values"), dict))


# Returns the entries as the tag's text, empty without any.
def dump(entries):
    return json.dumps(entries, sort_keys=True, separators=(",", ":")) if entries else ""
