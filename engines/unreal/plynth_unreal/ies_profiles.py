import os

from . import importing, ue

# The folder of a send, beside the assembly, that holds the IES light profiles its lights name: one <name>.ies each
# (core IesProfiles.h, kExportIesFolder).
SEND_FOLDER = "IES"
EXTENSION = ".ies"
# Where the profiles go in the project. Every building shares them, so a profile is imported once and a newer send of
# the same name replaces it.
CONTENT_FOLDER = "/Game/Plynth/IES"
PREFIX = "IES_"


# Returns the asset name of a profile.
def asset_name(name):
    return PREFIX + name


# Returns the package path of a profile's light profile texture.
def asset_path(name):
    return CONTENT_FOLDER + "/" + asset_name(name)


# Returns the profile names of the .ies files in a folder, sorted, or none when there is no folder.
def names_in(folder):
    try:
        files = os.listdir(folder)
    except OSError:
        return []
    return sorted(f[:-len(EXTENSION)] for f in files if f.lower().endswith(EXTENSION) and len(f) > len(EXTENSION))


# Imports every profile of the send into CONTENT_FOLDER as a light profile texture and returns the package path of each
# by name. A profile that does not import is left out with a warning; its lights keep their plain beam.
def import_all(ctx):
    folder = ctx.source(SEND_FOLDER)
    names = names_in(folder)
    if not names:
        return {}
    ue.make_folder(CONTENT_FOLDER)
    made = {}
    for name in names:
        try:
            paths = importing.run_task(folder + "/" + name + EXTENSION, CONTENT_FOLDER, asset_name(name))
        except Exception as error:
            ue.warn("the IES profile %s could not be imported, so its lights keep a plain beam: %s" % (name, error))
            continue
        path = asset_path(name)
        if path in paths or ue.exists(path):
            made[name] = path
        else:
            ue.warn("the IES profile %s did not become a light profile, so its lights keep a plain beam" % name)
    return made


# Gives a light template its IES profile, or takes an old one away. With ies_brightness the profile's own candelas
# give the brightness; otherwise the light's lumens do and the profile only shapes the beam.
def write(template, values):
    name = values.get("ies")
    if not name:
        if ue.try_get(template, "ies_texture", None) is not None:
            ue.try_set(template, "ies_texture", None)
            ue.try_set(template, "use_ies_brightness", False)
        return
    texture = ue.load(values.get("ies_path") or asset_path(name))
    if texture is None:
        ue.warn("the IES profile %s is not in the project, so a light keeps its plain beam" % name)
        return
    ue.try_set(template, "ies_texture", texture)
    ue.try_set(template, "use_ies_brightness", bool(values.get("ies_brightness")))
    ue.try_set(template, "ies_brightness_scale", 1.0)
