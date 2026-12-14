import re

# The rules that match an asset's materials to the library's list by name (issue 284), in plain Python with no
# Blender, so they are tested on their own (tests/plain/test_material_names.py). building/assets.py and
# tasks/export_library.py apply them. An asset's material is known by its name in the asset's own blend file, number
# suffix and all: X and X.001 are two materials with maps of their own.

NUMBER = re.compile(r"\.\d{3}$")


# Returns a name without the number Blender adds to a repeated name, such as ".001".
def plain_name(name):
    return NUMBER.sub("", name)


# Returns the name of the list a material of this name stands for: the name itself when the list has it, else the
# name without its number, for a list made before names kept their number. None when the list has neither.
def listed(name, wanted):
    if name in wanted:
        return name
    plain = plain_name(name)
    return plain if plain in wanted else None


# Returns the slot name a variant puts a library material on for an asset material of this name, by the same rule as
# listed and as core (EngineLibrary.cpp overridden). None when the variant does not.
def override_of(overrides, name):
    return listed(name, overrides)
