import os
from collections import namedtuple

from ..registry import EXPORTERS

# What each exporter module registers, under the export format id core uses (core ExportFormat.h): the file
# extension, a function export(objects, filepath, path_mode, embed=False) and a function inspect(filepath).
# objects is a list of objects to write, or None for everything in the scene; embed puts the textures inside the
# file where the format can hold them. inspect reads a written file and returns one dict per mesh object,
# {"name", "kind", "id", "min", "max", "triangles"} (kind and id from plynth_kind and plynth_id), or None when it
# cannot, so the caller reads the file back the old way. inspect may be left out (None). values names the
# material channels the format carries as plain numbers (issue 182): a one colour picture of such a channel becomes
# the number on the shader instead of a picture in the file. read_back(filepath) imports a written file into the
# scene with the format's own importer, so the written files check can compare it; None when it cannot.
ExporterEntry = namedtuple("ExporterEntry", "extension export inspect values read_back", defaults=(None, (), None))
# Set on the images the export points at an ORM file: True when the red channel holds the material's occlusion map,
# so an exporter that writes occlusion (GLB) can read it from there.
ORM_OCCLUSION = "plynth_orm_occlusion"


# Writes a file with one exporter under a temporary name and renames it when done, so a failed export leaves
# nothing behind. Raises whatever the exporter raises, or RuntimeError when no file appeared.
def write_file(exporter_id, objects, target, path_mode, embed=False):
    entry = EXPORTERS.get(exporter_id)
    if entry is None:
        raise RuntimeError("The exporter '%s' is not installed." % exporter_id)
    base, extension = os.path.splitext(target)
    temporary = base + ".part" + extension
    if os.path.exists(temporary):
        os.remove(temporary)
    try:
        if embed:
            entry.export(objects, temporary, path_mode, embed=True)
        else:
            entry.export(objects, temporary, path_mode)
        if not os.path.isfile(temporary):
            raise RuntimeError("The exporter wrote no file.")
        os.replace(temporary, target)
    finally:
        if os.path.exists(temporary):
            os.remove(temporary)
