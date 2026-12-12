from . import ue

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



# Returns the package path of an asset in a shared folder that holds the content of a hash under any name, or None:
# one whose name ends with the start of the hash and whose source tag is the whole hash. So two buildings whose
# equal material or picture has another name, such as the trim sheets of buildings whose first trim differs in name,
# still use one asset (issue 268). The folder is listed once per send.
def find_by_content(ctx, folder, source_hash):
    for path in listing(ctx, folder).get(source_hash[:HASH_LENGTH], []):
        asset = ue.load(path)
        if asset is not None and ue.get_tag(asset, ue.TAG_SOURCE) == source_hash:
            return path
    return None


# Notes an asset a send made in a shared folder, so a later lookup of this send finds it.
def remember(ctx, folder, path):
    found = listing(ctx, folder).setdefault(path.rsplit("_", 1)[-1], [])
    if path not in found:
        found.append(path)


# Returns the paths of a shared folder by the hash start their names end with, listed once per send.
def listing(ctx, folder):
    cache = getattr(ctx, "shared_listing", None)
    if cache is None:
        cache = {}
        ctx.shared_listing = cache
    if folder not in cache:
        found = {}
        for path in ue.list_folder(folder, False):
            found.setdefault(path.rsplit("_", 1)[-1], []).append(path)
        cache[folder] = found
    return cache[folder]
