import hashlib
import json
import os
import re

from .errors import LinkError

FORMAT = "plynth-library-manifest"
VERSION = 1
HASH = re.compile(r"^[0-9a-f]{16}$")
TAG_LIBRARY = "PlynthLibrary"


# Raises bad_job naming the part of the manifest that is wrong.
def fail(where, what):
    raise LinkError("bad_job", "The library manifest is not valid: %s %s." % (where, what))


# Reads and checks the manifest named by the job. Raises bad_job when it cannot be read or is wrong.
def read(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            doc = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The library manifest %s could not be read: %s" % (path, error))
    validate(doc)
    return doc


# Checks the parts of the manifest the steps read.
def validate(doc):
    if not isinstance(doc, dict) or doc.get("format") != FORMAT:
        fail("format", "is not %s" % FORMAT)
    if isinstance(doc.get("version"), bool) or doc.get("version") != VERSION:
        fail("version", "is not %d" % VERSION)
    for name in ("assets", "materials", "textures"):
        if not isinstance(doc.get(name), list):
            fail(name, "is not a list")
    for index, item in enumerate(doc["assets"] + doc["materials"]):
        for name in ("id", "key", "folder", "materials_file"):
            if not isinstance(item.get(name), str) or not item[name]:
                fail("item %d %s" % (index, name), "is missing")
    for index, asset in enumerate(doc["assets"]):
        if not isinstance(asset.get("mesh_file"), str) or not isinstance(asset.get("meshes"), list) or not asset["meshes"]:
            fail("assets[%d]" % index, "has no mesh file or meshes")
    for index, texture in enumerate(doc["textures"]):
        if not isinstance(texture.get("hash"), str) or not HASH.match(texture["hash"]):
            fail("textures[%d].hash" % index, "is not 16 hex digits")
        if not isinstance(texture.get("file"), str) or not isinstance(texture.get("role"), str):
            fail("textures[%d]" % index, "has no file or role")


# Returns a file path in a form that compares equal for the same file.
def norm(path):
    return os.path.normcase(os.path.normpath(str(path).replace("\\", "/")))


# Returns the manifest's textures by normalised file path.
def texture_index(doc):
    return dict((norm(texture["file"]), texture) for texture in doc["textures"])


# Returns the hash of a texture: the manifest's when it lists the file, else the first 16 hex digits of the file's
# SHA-256, the same number core makes.
def texture_hash(index, path):
    found = index.get(norm(path))
    if found is not None:
        return found["hash"]
    from . import facts
    return facts.book().file_hash(path, hash_of_file)


# Returns the first 16 hex digits of a file's SHA-256.
def hash_of_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()[:16]


# Returns the asset name of a shared texture: T_<first name>_<6 hex of its hash>, the first name being the file's name
# without a leading T_.
def texture_name(path, content_hash):
    stem = os.path.splitext(os.path.basename(path))[0]
    if stem.startswith("T_"):
        stem = stem[2:]
    stem = re.sub(r"[^A-Za-z0-9_-]", "_", stem)[:100]
    return "T_%s_%s" % (stem, content_hash[:6])


# Returns the Pascal case name of a library id, for folder and asset names.
def pascal(text):
    return "".join(part[:1].upper() + part[1:] for part in re.split(r"[^A-Za-z0-9]+", str(text)) if part)
