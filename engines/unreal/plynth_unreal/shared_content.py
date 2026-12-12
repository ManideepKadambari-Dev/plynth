# Where the material instances and textures that buildings can share are made once (issue 268): an instance whose
# content equals another building's is the same asset, and so is a texture of the same picture and settings. Like the
# library, nothing here is ever deleted by a send or a remove.
SHARED_PATH = "/Game/Plynth/Shared"
MATERIALS_FOLDER = SHARED_PATH + "/Materials"
TEXTURES_FOLDER = SHARED_PATH + "/Textures"

# The library tag a shared asset carries, so it counts as Plynth's and not as one building's or the user's.
TAG = "shared"

# How many hex characters of the content hash an asset name ends with.
HASH_LENGTH = 8


# Returns the asset name of a shared texture: the building's texture name with the start of its content hash.
def texture_name(asset, source_hash):
    return "%s_%s" % (asset, source_hash[:HASH_LENGTH])


# Returns the asset name of a shared material instance: MI_<key>_<start of its content hash>.
def instance_name(key, content):
    return "MI_%s_%s" % (key, content[:HASH_LENGTH])


# Returns True when a package path is in the shared folder.
def is_shared(path):
    return path.startswith(SHARED_PATH + "/")


# Returns True when a plan can be shared: every texture it binds is outside the building's own folder, so no
# shared instance ever holds on to an asset that leaves with the building.
def can_share(content_path, texture_paths):
    inside = content_path.rstrip("/") + "/"
    return not any(path.startswith(inside) for path in texture_paths)

