import hashlib
import os
import re

# The first bytes of each picture format and the file ending it gets.
MAGIC = ((b"\x89PNG\r\n\x1a\n", ".png"), (b"\xff\xd8\xff", ".jpg"), (b"II*\x00", ".tif"), (b"MM\x00*", ".tif"),
         (b"\x76\x2f\x31\x01", ".exr"), (b"#?RADIANCE", ".hdr"), (b"#?RGBE", ".hdr"), (b"BM", ".bmp"))
# Blender's name of each picture format and the file ending it gets.
FORMAT_SUFFIX = {"PNG": ".png", "JPEG": ".jpg", "TARGA": ".tga", "TARGA_RAW": ".tga", "TIFF": ".tif",
                 "OPEN_EXR": ".exr", "OPEN_EXR_MULTILAYER": ".exr", "WEBP": ".webp", "BMP": ".bmp", "HDR": ".hdr"}
KNOWN_SUFFIXES = {".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff", ".exr", ".webp", ".bmp", ".hdr", ".dds"}
HASH_LENGTH = 16


# Returns the file ending of a packed picture: from its first bytes, else its own file name, else Blender's
# format, else .png.
def image_suffix(data, file_format, filepath):
    head = bytes(data[:16])
    for magic, suffix in MAGIC:
        if head.startswith(magic):
            return suffix
    if head[:4] == b"RIFF" and head[8:12] == b"WEBP":
        return ".webp"
    ending = os.path.splitext(filepath or "")[1].lower()
    if ending in KNOWN_SUFFIXES:
        return ending
    return FORMAT_SUFFIX.get(file_format, ".png")


# Returns a plain file name stem from an image name: its picture ending dropped and odd characters turned into _.
def safe_stem(name):
    base = os.path.basename((name or "").replace("\\", "/"))
    stem, ending = os.path.splitext(base)
    if ending.lower() not in KNOWN_SUFFIXES:
        stem = base
    stem = re.sub(r"[^A-Za-z0-9_-]+", "_", stem).strip("_")
    return stem or "image"


# Returns the file name a packed picture is written to: its name, the start of a hash of its bytes and the
# ending of its own format, so two pictures with the same name never share a file.
def packed_image_name(image_name, data, file_format, filepath):
    digest = hashlib.sha1(bytes(data)).hexdigest()[:HASH_LENGTH]
    return "%s_%s%s" % (safe_stem(image_name), digest, image_suffix(data, file_format, filepath))


# Says which collections of a view layer render. The tree is {"key", "exclude", "hidden", "children"}. Returns
# {key: "shown" or "hidden"}; an excluded collection and everything inside it is left out. A collection that sits
# in several places counts as shown when it shows in any of them.
def collection_states(root):
    states = {}

    def walk(node, hidden):
        if node.get("exclude"):
            return
        hidden = hidden or bool(node.get("hidden"))
        if states.get(node["key"]) != "shown":
            states[node["key"]] = "hidden" if hidden else "shown"
        for child in node.get("children", ()):
            walk(child, hidden)

    walk(root, False)
    return states


# Says which objects to bring in and which of them are hidden from render, from the collections each object is in
# and the states of collection_states. Returns {object key: hidden}; an object in no kept collection is left out.
def object_states(memberships, states):
    kept = {}
    for obj, collections in memberships.items():
        found = [states[c] for c in collections if c in states]
        if found:
            kept[obj] = "shown" not in found
    return kept


# Returns the place of the scene to read in a list of how many objects each scene brings in: the one with the
# most, the first of equal ones. None when no scene brings in anything.
def pick_scene(counts):
    best = None
    for index, count in enumerate(counts):
        if count > 0 and (best is None or count > counts[best]):
            best = index
    return best


# Returns the warning text that names the parts that could not become meshes.
def not_kept_message(names):
    return "Left out what cannot become a mesh: %s." % ", ".join(sorted(set(names)))
