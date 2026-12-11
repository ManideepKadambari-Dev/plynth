import hashlib
import os
import shutil

# Bump this when the way a file or picture is made changes in a way its hashed inputs do not show, so every kept
# file is written again once. The code of the package is hashed too, so an edit to it does the same.
MAKER_VERSION = 1
SECTIONS = ("files", "textures")
_CODE_HASH = []


# Returns the sentence that says what is wrong with a job's reuse record, or None when it is fine or missing.
def problem(reuse):
    if reuse is None:
        return None
    if not isinstance(reuse, dict):
        return "The job has a reuse record that is not an object."
    folder = reuse.get("folder")
    if not isinstance(folder, str) or not folder:
        return "The reuse record has no folder."
    for section in SECTIONS:
        listed = reuse.get(section)
        if not isinstance(listed, dict):
            return "The reuse record has no %s list." % section
        for name, found in listed.items():
            if not isinstance(name, str) or not isinstance(found, str) or len(found) != 40:
                return "The reuse record has a %s entry that is not a name with a hash." % section
    return None


# Returns the path of the file the last export wrote under a name, or None when the record does not list the name
# with this hash. Textures sit inside the textures folder.
def old_path(reuse, textures_folder, section, name, wanted):
    if not isinstance(reuse, dict) or not wanted:
        return None
    listed = reuse.get(section)
    if not isinstance(listed, dict) or listed.get(name) != wanted:
        return None
    if os.path.basename(name) != name or name in ("", ".", ".."):
        return None
    folder = reuse["folder"]
    if section == "textures":
        folder = os.path.join(folder, textures_folder)
    return os.path.join(folder, name)


# Copies the last export's file to the target through a temporary name and returns True, or returns False when the
# record does not hold the name with this hash, the old file is gone or it cannot be copied. A false means the caller
# writes the file as usual.
def copy_old(reuse, textures_folder, section, name, wanted, target):
    source = old_path(reuse, textures_folder, section, name, wanted)
    if source is None or not os.path.isfile(source):
        return False
    if os.path.abspath(source) == os.path.abspath(target):
        return False
    temporary = target + ".reuse.tmp"
    try:
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copyfile(source, temporary)
        os.replace(temporary, target)
    except OSError:
        try:
            os.remove(temporary)
        except OSError:
            pass
        return False
    return True


# Returns the SHA-1 of the contents of every .py file of this package, as hex, worked out once. A kept file made by
# other code is never used.
def code_hash():
    if not _CODE_HASH:
        root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        found = hashlib.sha1()
        for folder, names, files in os.walk(root):
            names.sort()
            for name in sorted(files):
                if not name.endswith(".py"):
                    continue
                path = os.path.join(folder, name)
                found.update(os.path.relpath(path, root).replace("\\", "/").encode("utf-8") + b"|")
                try:
                    with open(path, "rb") as handle:
                        found.update(handle.read())
                except OSError:
                    found.update(b"unreadable")
        _CODE_HASH.append(found.hexdigest())
    return _CODE_HASH[0]


# Returns the SHA-1 of a file's bytes as hex, or None when it cannot be read.
def file_sha1(path):
    found = hashlib.sha1()
    try:
        with open(path, "rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                found.update(chunk)
    except OSError:
        return None
    return found.hexdigest()


# A running SHA-1 that takes text, bytes and arrays, each with a label and its length so two different lists of
# parts never give the same input.
class Digest:
    # Starts the hash with the maker version, the code and whatever is given.
    def __init__(self, *start):
        self.found = hashlib.sha1()
        self.text("plynth-reuse", MAKER_VERSION, code_hash(), *start)

    # Adds values as text.
    def text(self, *values):
        for value in values:
            data = str(value).encode("utf-8")
            self.found.update(b"t%d:" % len(data) + data)

    # Adds bytes.
    def data(self, label, data):
        self.found.update(("b%s:%d:" % (label, len(data))).encode("utf-8") + data)

    # Adds a numpy array with its type and shape.
    def array(self, label, array):
        import numpy as np
        array = np.ascontiguousarray(array)
        self.found.update(("a%s:%s:%s:" % (label, array.dtype.str, array.shape)).encode("utf-8"))
        self.found.update(array.tobytes())

    # Returns the hash as 40 hex digits.
    def hex(self):
        return self.found.hexdigest()
