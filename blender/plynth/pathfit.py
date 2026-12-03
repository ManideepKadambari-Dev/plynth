import hashlib
import os

# Windows cannot write a file whose full path is 260 characters or more. Core refuses a folder too deep to fit
# even the shortest name; this module only cuts a name that would be over.
MAX_PATH = 259
# 24 characters kept, "_" and six hex characters. Core uses the same 31 (kShortestGeneratedStem).
SHORTEST_STEM = 31
HASH_LENGTH = 6


# Returns the stem unchanged when folder + stem + extension fits, so a project in a short folder keeps its names.
# Otherwise returns the stem cut to fit, ending in a short hash of the whole stem so two long names stay apart,
# and never shorter than SHORTEST_STEM.
def fit_stem(folder, stem, extension):
    base = len(os.path.abspath(folder)) + 1
    if base + len(stem) + len(extension) <= MAX_PATH:
        return stem
    room = max(SHORTEST_STEM, MAX_PATH - base - len(extension))
    digest = hashlib.sha1(stem.encode("utf-8")).hexdigest()[:HASH_LENGTH]
    keep = room - HASH_LENGTH - 1
    return stem[:keep] + "_" + digest


# Returns the file name unchanged when it fits, otherwise cut as fit_stem does, keeping its extension.
def fit_name(folder, name):
    stem, extension = os.path.splitext(name)
    return fit_stem(folder, stem, extension) + extension
