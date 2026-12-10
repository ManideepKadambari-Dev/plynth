import json
import os
import re

from .errors import LinkError

JOB_FORMAT = "plynth-unreal-job"
JOB_VERSION = 3

ASSET_NAME = re.compile(r"^[A-Za-z0-9_-]+$")
JOB_ID = re.compile(r"^link-[0-9a-f]{8}$")
CONTENT_PATH = re.compile(r"^/Game/Plynth/[A-Za-z0-9_-]+$")
GROUP = re.compile(r"^[a-z][a-z0-9_]*$")
MESH_FILE = re.compile(r"^[A-Za-z0-9_-]+\.fbx$")
INSTANCES_FILE = re.compile(r"^[A-Za-z0-9_-]+_Instances\.fbx$")
PLACEMENTS_FILE = re.compile(r"^[A-Za-z0-9_.-]+_instances\.json$")
KIT_FILE = re.compile(r"^[A-Za-z0-9_-]+_Kit\.fbx$")
MATERIALS_FILE = re.compile(r"^[A-Za-z0-9_.-]+_materials\.json$")
SLOT_NAME = re.compile(r"^[A-Za-z0-9_]+$")
DATA_FILE = re.compile(r"^[A-Za-z0-9_.-]+$")
LEVEL_TAG = re.compile(r"^Plynth:[A-Za-z0-9_-]+$")
LIBRARY_PATH = "/Game/Plynth/Library"
LIBRARY_FILE = re.compile(r"^[A-Za-z0-9_.-]+_library\.json$")
PARTS_FILE = re.compile(r"^[A-Za-z0-9_.-]+_parts\.json$")
PARTS_MESH_FILE = re.compile(r"^[A-Za-z0-9_-]+_Parts\.fbx$")
SEND_VALUES = ("all", "shell", "parts")

TOP_KEYS = ("format", "version", "job_id", "plynth_version", "building", "project_folder", "content_path",
            "source_folder", "pack_materials", "grouped", "send", "meshes", "instances", "library", "parts", "kit",
            "materials_file", "data_files", "level", "checks", "result_file")
FAR_FILE = re.compile(r"^[A-Za-z0-9_-]+_Far\.fbx$")
FAR_TEXTURE = re.compile(r"^[A-Za-z0-9_-]+_Far_BaseColor\.png$")
TEXTURE_FILE = re.compile(r"^[A-Za-z0-9_.-]+$")
QUALITY_KEYS = ("target", "nanite", "lod_count", "collision", "extras")
TARGET = re.compile(r"^[a-z][a-z0-9_]*$")
MAX_LOD_COUNT = 7


# Reads the job file and checks it has the form of schema/unreal-job.schema.json. Raises bad_job when not.
def read(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            job = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The job file %s could not be read: %s" % (path, error))
    validate(job)
    return job


# Returns the result file and job id named by a job that may be broken, so even a bad job gets an answer.
def answer_address(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            raw = json.load(handle)
    except (OSError, ValueError):
        return None, ""
    if not isinstance(raw, dict):
        return None, ""
    result_file = raw.get("result_file")
    job_id = raw.get("job_id")
    return (result_file if isinstance(result_file, str) and result_file else None,
            job_id if isinstance(job_id, str) else "")


# Raises bad_job naming the first field that breaks the schema.
def fail(where, what):
    raise LinkError("bad_job", "The job file is not valid: %s %s." % (where, what))


# Checks an object has exactly the keys given.
def keys(value, where, names):
    if not isinstance(value, dict):
        fail(where, "is not an object")
    for name in names:
        if name not in value:
            fail(where, "has no field %s" % name)
    for name in value:
        if name not in names:
            fail(where, "has an unknown field %s" % name)


# Checks a value is text matching the pattern.
def text(value, where, pattern=None, min_length=0, max_length=None):
    if not isinstance(value, str):
        fail(where, "is not text")
    if len(value) < min_length:
        fail(where, "is empty")
    if max_length is not None and len(value) > max_length:
        fail(where, "is too long")
    if pattern is not None and not pattern.match(value):
        fail(where, "has the wrong form")


# Checks a value is an asset name.
def asset_name(value, where):
    text(value, where, ASSET_NAME, 1, 128)


# Checks a value is an asset name or null.
def optional_asset(value, where):
    if value is not None:
        asset_name(value, where)


# Checks a value is true or false.
def boolean(value, where):
    if not isinstance(value, bool):
        fail(where, "is not true or false")


# Checks a value is a number from 0 to 1.
def unit_number(value, where):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not 0.0 <= value <= 1.0:
        fail(where, "is not a number from 0 to 1")


# Checks a value is a list of three numbers.
def xyz(value, where):
    if not isinstance(value, list) or len(value) != 3:
        fail(where, "is not three numbers")
    for number in value:
        if isinstance(number, bool) or not isinstance(number, (int, float)):
            fail(where, "is not three numbers")


# Checks a file name is not only dots, so it always names a file inside its folder.
def plain_file(name, where):
    if name.replace(".", "") == "" or name.split("/")[-1].replace(".", "") == "":
        fail(where, "is not a file name")


# Checks the whole job.
def validate(job):
    optional = tuple(name for name in ("quality", "reuse", "export_choices") if isinstance(job, dict) and name in job)
    keys(job, "the job", TOP_KEYS + optional)
    if job["format"] != JOB_FORMAT:
        fail("format", "is not %s" % JOB_FORMAT)
    if isinstance(job["version"], bool) or job["version"] != JOB_VERSION:
        fail("version", "is not %d" % JOB_VERSION)
    text(job["job_id"], "job_id", JOB_ID)
    text(job["plynth_version"], "plynth_version")
    asset_name(job["building"], "building")
    text(job["project_folder"], "project_folder", min_length=1)
    text(job["content_path"], "content_path", CONTENT_PATH)
    if job["content_path"] != "/Game/Plynth/" + job["building"]:
        fail("content_path", "is not /Game/Plynth/<building>")
    text(job["source_folder"], "source_folder", min_length=1)
    boolean(job["pack_materials"], "pack_materials")
    boolean(job["grouped"], "grouped")
    if job["send"] not in SEND_VALUES:
        fail("send", "is not all, shell or parts")
    validate_meshes(job["meshes"])
    validate_instances(job["instances"])
    validate_library(job["library"])
    validate_parts(job["parts"])
    validate_kit(job["kit"])
    validate_materials_file(job["materials_file"], job["pack_materials"])
    if not isinstance(job["data_files"], list):
        fail("data_files", "is not a list")
    for index, name in enumerate(job["data_files"]):
        text(name, "data_files[%d]" % index, DATA_FILE)
        plain_file(name, "data_files[%d]" % index)
    validate_level(job["level"])
    if "quality" in optional:
        validate_quality(job["quality"])
    if "reuse" in optional:
        boolean(job["reuse"], "reuse")
    if "export_choices" in optional:
        validate_export_choices(job["export_choices"])
    validate_checks(job["checks"])
    text(job["result_file"], "result_file", min_length=1)
    if not os.path.isdir(job["source_folder"]):
        fail("source_folder", "is not a folder on this computer")


# Checks the optional export_choices object (issues 249 and 124): the texture files to import with mipmaps and
# streaming, and the far version of the building. Both parts are optional.
def validate_export_choices(choices):
    if not isinstance(choices, dict):
        fail("export_choices", "is not an object")
    for name in choices:
        if name not in ("streaming_textures", "far_proxy"):
            fail("export_choices", "has an unknown field %s" % name)
    if "streaming_textures" in choices:
        files = choices["streaming_textures"]
        if not isinstance(files, list):
            fail("export_choices.streaming_textures", "is not a list")
        for index, name in enumerate(files):
            where = "export_choices.streaming_textures[%d]" % index
            text(name, where, TEXTURE_FILE, 1)
            plain_file(name, where)
    if "far_proxy" in choices:
        far = choices["far_proxy"]
        keys(far, "export_choices.far_proxy", ("file", "texture", "triangles", "distance"))
        text(far["file"], "export_choices.far_proxy.file", FAR_FILE)
        text(far["texture"], "export_choices.far_proxy.texture", FAR_TEXTURE)
        count = far["triangles"]
        if isinstance(count, bool) or not isinstance(count, int) or count < 0:
            fail("export_choices.far_proxy.triangles", "is not a whole number of at least 0")
        distance = far["distance"]
        if isinstance(distance, bool) or not isinstance(distance, (int, float)) or distance < 0:
            fail("export_choices.far_proxy.distance", "is not a number of at least 0")


# Returns the far version part of the job's export_choices, or None when the job has none.
def far_proxy(job):
    choices = job.get("export_choices") if isinstance(job, dict) else None
    return choices.get("far_proxy") if isinstance(choices, dict) else None


# Checks the quality object of a project with a quality target other than full: its id and engine switches.
def validate_quality(quality):
    keys(quality, "quality", QUALITY_KEYS)
    text(quality["target"], "quality.target", TARGET, 1, 64)
    boolean(quality["nanite"], "quality.nanite")
    count = quality["lod_count"]
    if isinstance(count, bool) or not isinstance(count, int) or not 0 <= count <= MAX_LOD_COUNT:
        fail("quality.lod_count", "is not a whole number from 0 to %d" % MAX_LOD_COUNT)
    if quality["collision"] not in ("simple", "detailed"):
        fail("quality.collision", "is not simple or detailed")
    if not isinstance(quality["extras"], list):
        fail("quality.extras", "is not a list")
    for index, extra in enumerate(quality["extras"]):
        text(extra, "quality.extras[%d]" % index, TARGET, 1, 64)


# Checks the level object: the actors switch and the tag, and the optional starter level switch.
def validate_level(level):
    required = ("place_actors", "tag")
    if isinstance(level, dict) and "starter_level" in level:
        required = required + ("starter_level",)
        boolean(level["starter_level"], "level.starter_level")
    keys(level, "level", required)
    boolean(level["place_actors"], "level.place_actors")
    text(level["tag"], "level.tag", LEVEL_TAG)


# Checks the meshes list: each file lists the meshes it holds, in file order, and no mesh name is used twice.
def validate_meshes(meshes):
    if not isinstance(meshes, list) or not meshes:
        fail("meshes", "is not a list with at least one mesh")
    names = set()
    for index, mesh in enumerate(meshes):
        where = "meshes[%d]" % index
        keys(mesh, where, ("group", "file", "actor", "assets"))
        text(mesh["group"], where + ".group", GROUP)
        text(mesh["file"], where + ".file", MESH_FILE)
        asset_name(mesh["actor"], where + ".actor")
        assets = mesh["assets"]
        if not isinstance(assets, list) or not assets:
            fail(where + ".assets", "is not a list with at least one mesh")
        for number, asset in enumerate(assets):
            inner = "%s.assets[%d]" % (where, number)
            keys(asset, inner, ("asset", "translucent"))
            asset_name(asset["asset"], inner + ".asset")
            boolean(asset["translucent"], inner + ".translucent")
            if asset["asset"].lower() in names:
                fail(inner + ".asset", "is listed twice")
            names.add(asset["asset"].lower())


# Checks the instances entry, which is null or the file of the repeated meshes and the file of their placements.
def validate_instances(instances):
    if instances is None:
        return
    keys(instances, "instances", ("file", "placements_file"))
    text(instances["file"], "instances.file", INSTANCES_FILE)
    text(instances["placements_file"], "instances.placements_file", PLACEMENTS_FILE, 1, 200)
    plain_file(instances["placements_file"], "instances.placements_file")


# Checks the library entry, which is null or the shared library's content path and its manifest file.
def validate_library(library):
    if library is None:
        return
    keys(library, "library", ("content_path", "manifest_file"))
    if library["content_path"] != LIBRARY_PATH:
        fail("library.content_path", "is not %s" % LIBRARY_PATH)
    text(library["manifest_file"], "library.manifest_file", LIBRARY_FILE, 1, 200)
    plain_file(library["manifest_file"], "library.manifest_file")


# Checks the parts entry, which is null or the placements file and the group files of Plynth-made parts.
def validate_parts(parts):
    if parts is None:
        return
    keys(parts, "parts", ("placements_file", "meshes"))
    text(parts["placements_file"], "parts.placements_file", PARTS_FILE, 1, 200)
    plain_file(parts["placements_file"], "parts.placements_file")
    if not isinstance(parts["meshes"], list):
        fail("parts.meshes", "is not a list")
    for index, mesh in enumerate(parts["meshes"]):
        where = "parts.meshes[%d]" % index
        keys(mesh, where, ("group", "file", "actor", "assets"))
        text(mesh["group"], where + ".group", GROUP)
        text(mesh["file"], where + ".file", PARTS_MESH_FILE)
        asset_name(mesh["actor"], where + ".actor")
        if not isinstance(mesh["assets"], list) or not mesh["assets"]:
            fail(where + ".assets", "is not a list with at least one mesh")
        for number, asset in enumerate(mesh["assets"]):
            inner = "%s.assets[%d]" % (where, number)
            keys(asset, inner, ("asset", "translucent"))
            asset_name(asset["asset"], inner + ".asset")
            boolean(asset["translucent"], inner + ".translucent")


# Checks the kit, which is null or a file with its pieces.
def validate_kit(kit):
    if kit is None:
        return
    keys(kit, "kit", ("file", "pieces"))
    text(kit["file"], "kit.file", KIT_FILE)
    if not isinstance(kit["pieces"], list):
        fail("kit.pieces", "is not a list")
    for index, piece in enumerate(kit["pieces"]):
        asset_name(piece, "kit.pieces[%d]" % index)


# Checks the materials file name: a file name when Pack with materials is on, null when it is off.
def validate_materials_file(name, pack):
    if name is None:
        if pack:
            fail("materials_file", "is null while pack_materials is true")
        return
    if not pack:
        fail("materials_file", "is not null while pack_materials is false")
    text(name, "materials_file", MATERIALS_FILE, 1, 200)
    plain_file(name, "materials_file")


# Checks the checks object, which is null outside the headless test.
def validate_checks(checks):
    if checks is None:
        return
    keys(checks, "checks", ("expected_bounds", "screenshot", "swap_probe"))
    bounds = checks["expected_bounds"]
    if bounds is not None:
        keys(bounds, "checks.expected_bounds", ("min", "max"))
        xyz(bounds["min"], "checks.expected_bounds.min")
        xyz(bounds["max"], "checks.expected_bounds.max")
    if checks["screenshot"] is not None:
        text(checks["screenshot"], "checks.screenshot", min_length=1)
    if checks["swap_probe"] is not None:
        text(checks["swap_probe"], "checks.swap_probe", SLOT_NAME, 1, 128)
