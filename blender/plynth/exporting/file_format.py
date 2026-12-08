import os

from .. import exporters, registry
from ..registry import EXPORTERS

DEFAULT_FORMAT = "fbx"


# Loads every exporter module, so each one registers its format.
def load_exporters():
    registry.discover(exporters)


# Returns the job's file format id (issues 183 and 184): "fbx" when the job names none.
def format_of(params):
    return params.get("format") or DEFAULT_FORMAT


# Returns the registry entry of the job's file format. Raises RuntimeError when no exporter has it.
def entry_of(params):
    load_exporters()
    entry = EXPORTERS.get(format_of(params))
    if entry is None:
        raise RuntimeError("The exporter '%s' is not installed." % format_of(params))
    return entry


# Says whether the job puts the textures inside the files. Core asks for it for a format that always holds its
# pictures too, so the Textures folder goes either way.
def embeds(params):
    return bool(params.get("embed_textures"))


# Returns a file name with the extension of the job's format in place of its own.
def in_format(name, params):
    return os.path.splitext(name)[0] + entry_of(params).extension


# Returns the material channels the job's format keeps as plain numbers (ExporterEntry.values).
def value_channels(params):
    return tuple(entry_of(params).values or ())


# Writes objects into a file of the job's format, with the textures beside it or inside it as the job asks.
def write(params, objects, target):
    exporters.write_file(format_of(params), objects, target, "RELATIVE", embed=embeds(params))
