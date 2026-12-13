import json
import os
import re
import struct

# What a model's own files say about where it is from: its title, author, license and address. Everything here is
# plain Python, so it runs without Blender. The texts are kept as they were written; core decides what they mean.
KEYS = ("title", "author", "license_text", "license_url", "source_url", "copyright", "file")
LIMITS = {"title": 200, "author": 200, "license_text": 2000, "license_url": 500, "source_url": 500, "copyright": 500,
          "file": 260}
MULTI_LINE = ("license_text",)
GLB_MAGIC = 0x46546C67
JSON_CHUNK = 0x4E4F534A
MAX_TEXT_BYTES = 256 * 1024
MAX_GLTF_JSON_BYTES = 64 * 1024 * 1024
# File names that may hold a license, best first, then the ones that may hold a readme.
LICENSE_NAMES = ("license.txt", "licence.txt", "license", "licence", "license.md", "licence.md", "copying",
                 "copying.txt")
README_NAMES = ("readme.txt", "readme", "readme.md")
MAX_DEPTH = 2
URL_PATTERN = re.compile(r"https?://[^\s()<>\"']+")
LINE_PATTERN = re.compile(r"^\s*[*\-\u2022]?\s*([A-Za-z][A-Za-z ]{1,30}?)\s*:\s*(.+?)\s*$")
# The words a "key: value" line may start with, and the field each one fills.
LINE_KEYS = {"title": "title", "name": "title",
             "author": "author", "creator": "author", "artist": "author", "made by": "author",
             "source": "source_url", "url": "source_url", "source url": "source_url",
             "license": "license_text", "licence": "license_text", "license type": "license_text",
             "licence type": "license_text",
             "copyright": "copyright"}
REQUIREMENT_KEYS = ("requirements", "requirement")


# Returns text as one clean value of a field: no control characters, single line unless the field keeps lines, cut
# to the field's limit. Anything that is not text gives "".
def clean(key, value):
    if not isinstance(value, str):
        return ""
    if key in MULTI_LINE:
        lines = [re.sub(r"[\x00-\x1f\x7f]+", " ", line).strip() for line in value.replace("\r", "\n").split("\n")]
        text = "\n".join(line for line in lines if line)
    else:
        text = re.sub(r"[\x00-\x1f\x7f\s]+", " ", value).strip()
    return text[:LIMITS[key]].rstrip()


# Returns the first web address in a text, without a closing dot or comma, or "".
def first_url(text):
    found = URL_PATTERN.search(text) if isinstance(text, str) else None
    return found.group(0).rstrip(".,;") if found else ""


# Returns the info with only its filled fields, cleaned, or None when it says nothing besides its file.
def tidy(info):
    result = {}
    for key in KEYS:
        value = clean(key, info.get(key))
        if value:
            result[key] = value
    return result if any(key != "file" for key in result) else None


# Reads the asset block of a glTF document: its copyright, and the title, author, license and source that
# Sketchfab writes into asset.extras ("CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)").
def from_gltf(document):
    asset = document.get("asset") if isinstance(document, dict) else None
    if not isinstance(asset, dict):
        return None
    extras = asset.get("extras") if isinstance(asset.get("extras"), dict) else {}
    license_text = extras.get("license")
    source = extras.get("source")
    return tidy({
        "title": extras.get("title"),
        "author": extras.get("author"),
        "license_text": license_text,
        "license_url": first_url(license_text),
        "source_url": first_url(source) or source,
        "copyright": asset.get("copyright"),
    })


# Returns the fields the "key: value" lines of a text give, and the requirements line when there is one.
def keyed_lines(text):
    found = {}
    requirements = ""
    for line in text.splitlines():
        match = LINE_PATTERN.match(line)
        if not match:
            continue
        word = re.sub(r"\s+", " ", match.group(1)).strip().lower()
        value = match.group(2).strip()
        if word in REQUIREMENT_KEYS and not requirements:
            requirements = value
        key = LINE_KEYS.get(word)
        if key and key not in found:
            found[key] = value
    return found, requirements


# Reads a license file. One with "key: value" lines, as Sketchfab's license.txt has under "Model Information:" and
# "Model License:", gives its title, source, author and license type with the requirements under it. Any other
# license file is kept as it is, up to the limit, with the first address in it.
def from_license_text(text):
    if not isinstance(text, str) or not text.strip():
        return None
    found, requirements = keyed_lines(text)
    if "license_text" in found:
        license_text = found["license_text"]
        if requirements:
            license_text += "\n" + requirements
        found["license_url"] = first_url(found["license_text"])
        found["license_text"] = license_text
    else:
        found = {key: value for key, value in found.items() if key == "copyright"}
        found["license_text"] = text
        found["license_url"] = first_url(text)
    if "source_url" in found:
        found["source_url"] = first_url(found["source_url"]) or found["source_url"]
    return tidy(found)


# Reads a readme: only its "key: value" lines count, and only when one of them names a license, an author or a
# source. The rest of a readme is not kept.
def from_readme(text):
    if not isinstance(text, str):
        return None
    found, requirements = keyed_lines(text)
    if not any(key in found for key in ("license_text", "author", "source_url", "copyright")):
        return None
    found.pop("title", None)
    if "license_text" in found:
        found["license_url"] = first_url(found["license_text"])
        if requirements:
            found["license_text"] += "\n" + requirements
    if "source_url" in found:
        found["source_url"] = first_url(found["source_url"]) or found["source_url"]
    return tidy(found)


# Reads what a USD layer says about itself: a copyright, author or license in its custom layer data, and its
# documentation or comment when that speaks of a copyright or a license.
def from_usd(documentation, comment, custom_data):
    data = {str(key).lower(): value for key, value in (custom_data or {}).items() if isinstance(value, str)}
    found = {
        "title": data.get("title"),
        "author": data.get("author") or data.get("creator"),
        "license_text": data.get("license") or data.get("licence"),
        "source_url": first_url(data.get("source") or data.get("url") or ""),
        "copyright": data.get("copyright"),
    }
    for text in (documentation, comment):
        if isinstance(text, str) and re.search(r"copyright|\u00a9|\(c\)|licen[sc]e", text, re.IGNORECASE):
            if not found["copyright"]:
                found["copyright"] = text
    if found["license_text"]:
        found["license_url"] = first_url(found["license_text"])
    return tidy(found)


# Puts several finds together, the first one that fills a field wins it. file names the find that gave the
# license, or else the first find. None when there is nothing.
def merge(finds):
    finds = [find for find in finds if find]
    if not finds:
        return None
    result = {}
    for find in finds:
        for key in KEYS:
            if key != "file" and key not in result and find.get(key):
                result[key] = find[key]
    owner = next((find for find in finds if find.get("license_text") and find.get("file")), None)
    owner = owner or next((find for find in finds if find.get("file")), None)
    if owner:
        result["file"] = owner["file"]
    return tidy(result)


# Picks the license and readme files among relative file names (forward slashes): by name, any letter case, at most
# MAX_DEPTH folders down, the ones nearest the top first. Returns (license files, readme files).
def pick_files(names):
    def chosen(wanted):
        found = []
        for name in names:
            parts = name.replace("\\", "/").split("/")
            base = parts[-1].lower()
            if base in wanted and len(parts) - 1 <= MAX_DEPTH and not parts[0].startswith("__MACOSX"):
                found.append((len(parts), wanted.index(base), name.lower(), name))
        return [entry[3] for entry in sorted(found)]
    return chosen(LICENSE_NAMES), chosen(README_NAMES)


# Reads a small text file as UTF-8, or Latin-1 when it is not. None when it cannot be read or is too large.
def read_text(path):
    try:
        if os.path.getsize(path) > MAX_TEXT_BYTES:
            return None
        with open(path, "rb") as handle:
            data = handle.read()
    except OSError:
        return None
    encodings = ("utf-16",) if data[:2] in (b"\xff\xfe", b"\xfe\xff") else ("utf-8-sig",)
    for encoding in encodings:
        try:
            return data.decode(encoding)
        except UnicodeDecodeError:
            continue
    return data.decode("latin-1")


# Reads the JSON part of a .gltf or .glb file, or None when it cannot be read.
def read_gltf(path):
    try:
        with open(path, "rb") as handle:
            head = handle.read(20)
            if len(head) >= 20 and struct.unpack("<I", head[:4])[0] == GLB_MAGIC:
                length, kind = struct.unpack("<II", head[12:20])
                if kind != JSON_CHUNK or length > MAX_GLTF_JSON_BYTES:
                    return None
                return json.loads(handle.read(length).decode("utf-8"))
            if os.path.getsize(path) > MAX_GLTF_JSON_BYTES:
                return None
            return json.loads((head + handle.read()).decode("utf-8-sig"))
    except (OSError, ValueError, struct.error):
        return None


# Lists the files of a folder as relative names with forward slashes, at most MAX_DEPTH folders down.
def list_folder(folder):
    names = []
    base_depth = os.path.abspath(folder).rstrip("\\/").count(os.sep)
    for root, folders, files in os.walk(folder):
        depth = os.path.abspath(root).rstrip("\\/").count(os.sep) - base_depth
        if depth >= MAX_DEPTH:
            folders[:] = []
        for name in files:
            names.append(os.path.relpath(os.path.join(root, name), folder).replace("\\", "/"))
    return names


# Returns what the license and readme files of a folder say, best first: a list of finds.
def from_folder(folder):
    if not folder or not os.path.isdir(folder):
        return []
    licenses, readmes = pick_files(list_folder(folder))
    finds = []
    for names, reader in ((licenses, from_license_text), (readmes, from_readme)):
        for name in names:
            text = read_text(os.path.join(folder, *name.split("/")))
            find = reader(text) if text is not None else None
            if find:
                find["file"] = name
                finds.append(find)
                break
    return finds


# Returns what a model file and the folders it came with say about its source, or None. The model's own words come
# first (a glTF's asset block), then the license file, then the readme. folders are the zip's unpacked folder or
# the folder the user picked; a lone model file is given none, so a stranger's license beside it is never read.
def collect(model_path, model_format, folders, usd_reader=None):
    finds = []
    name = os.path.basename(model_path)
    if model_format == "gltf":
        find = from_gltf(read_gltf(model_path))
        if find:
            find["file"] = name
            finds.append(find)
    elif model_format == "usd" and usd_reader is not None:
        try:
            find = from_usd(*usd_reader(model_path))
        except Exception:
            find = None
        if find:
            find["file"] = name
            finds.append(find)
    for folder in folders:
        finds.extend(from_folder(folder))
    return merge(finds)
