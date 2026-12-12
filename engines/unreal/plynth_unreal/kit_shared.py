import json
import os

# The folder every building of the project takes its kit pieces from (core UnrealLink.h, kUnrealKitContentPath).
KIT_PATH = "/Game/Plynth/Kit"

# Where a send puts the pieces it imported before it moves the missing ones to their place.
STAGING_NAME = "_Incoming"

# The tag that marks an asset as a shared kit piece.
TAG_KIT = "PlynthKit"

LAYOUT_FORMAT = "plynth-kit-layout"
LAYOUT_VERSION = 2
LAYOUT_SUFFIX = "_Kit_layout.json"

# The tag that holds the content version of a piece. Version 2 (Plynth 0.5.6): a piece the building places holds no door,
# window or glass, as the building sends those itself and puts the glass in its glass mesh. A piece made before has them.
# Pieces of the two versions never share an asset: every piece of this version is made under a name that ends with
# CONTENT_SUFFIX, so a building sent before keeps the older piece with its doors, windows and glass, and a building
# sent now gets its own. Nothing is ever made again in place. The older pieces are removed by "link unreal clean" once
# no building uses them.
TAG_CONTENT = "PlynthKitContent"
CONTENT_VERSION = "2"
CONTENT_SUFFIX = "_c" + CONTENT_VERSION

# The tag on a shared piece some building showed a translucent material on, which keeps Nanite off it for every
# building, so the setting does not flip with each building sent.
TAG_TRANSLUCENT = "PlynthKitTranslucent"

ACTION_IMPORT = "import"
ACTION_SKIP = "skip"
ACTION_CONFLICT = "conflict"


# Returns the file name of the kit layout among the job's data files, or None.
def layout_name(data_files):
    for name in data_files:
        if name.endswith(LAYOUT_SUFFIX):
            return name
    return None


# Reads a kit layout file and returns it. Raises ValueError with a plain sentence when it is not a version 2 layout.
def read_layout(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            layout = json.load(handle)
    except (OSError, ValueError) as error:
        raise ValueError("The kit layout file %s could not be read: %s." % (path, error))
    if not isinstance(layout, dict) or layout.get("format") != LAYOUT_FORMAT:
        raise ValueError("The file %s is not a Plynth kit layout." % path)
    if layout.get("version") != LAYOUT_VERSION:
        raise ValueError("The kit layout %s has version %s, and this Plynth reads version %d." % (
            path, layout.get("version"), LAYOUT_VERSION))
    return layout


# Returns the content folder name of a piece kind: "wall" is "Wall".
def kind_folder(kind):
    return str(kind)[:1].upper() + str(kind)[1:]


# Returns the asset name a piece has in Unreal: its mesh name and the content suffix.
def asset_name(mesh):
    return mesh + CONTENT_SUFFIX


# Returns the package path of a piece in the shared kit folder: <kit>/<Kind>/<mesh><content suffix>.
def piece_path(kit_path, piece):
    return "%s/%s/%s" % (kit_path.rstrip("/"), kind_folder(piece["kind"]), asset_name(piece["mesh"]))


# Returns the staging folder of a kit folder.
def staging_folder(kit_path):
    return kit_path.rstrip("/") + "/" + STAGING_NAME


# Decides what a send does with each piece of a layout. existing maps a package path to the full hash stored on the
# asset there (an empty text when it has none), and has no entry for a path with no asset. Returns a list of
# (piece, path, action) in layout order. A piece that is not there is imported. One that is there with its hash is
# skipped. One that is there with another hash, or with none, is a conflict: it is never overwritten.
def plan_pieces(layout, kit_path, existing):
    planned = []
    for piece in layout["pieces"]:
        path = piece_path(kit_path, piece)
        if path not in existing:
            action = ACTION_IMPORT
        elif existing[path] and existing[path] == piece["hash"]:
            action = ACTION_SKIP
        else:
            action = ACTION_CONFLICT
        planned.append((piece, path, action))
    return planned


# Returns the sentence that says why a send stopped on a piece that is already in the shared folder with another shape.
def conflict_message(piece, path, stored):
    if stored:
        what = "with the fingerprint %s, and this building's piece has %s" % (stored, piece["hash"])
    else:
        what = "with no Plynth fingerprint, so it is not a piece this send can replace"
    return ("The kit piece %s is already in Unreal at %s %s. A shared piece is never overwritten, because other "
            "buildings use it. Delete that asset in Unreal if you want Plynth to make it again." % (
                piece["mesh"], path, what))


# Returns the mesh names of a layout, in file order.
def mesh_names(layout):
    return [piece["mesh"] for piece in layout["pieces"]]
