import json
import os
import re

from .errors import LinkError

JOB_FORMAT = "plynth-unreal-job"
JOB_VERSION = 4

ASSET_NAME = re.compile(r"^[A-Za-z0-9_-]+$")
JOB_ID = re.compile(r"^link-[0-9a-f]{8}$")
CONTENT_PATH = re.compile(r"^/Game/Plynth/[A-Za-z0-9_-]+$")
GROUP = re.compile(r"^[a-z][a-z0-9_]*$")
MESH_FILE = re.compile(r"^([A-Za-z0-9_-]+\.fbx|[A-Za-z0-9_-]+_link\.json)$")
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
PARTS_MESH_FILE = re.compile(r"^[A-Za-z0-9_-]+_Parts(_[A-Za-z0-9_-]+)?\.fbx$")
SEND_KEYS = ("shell", "openings", "props")
ACTIONS = ("send", "remove", "clean_shared")
ROUTES = ("blueprint", "level_instance")
BLUEPRINT_NAME = re.compile(r"^BP_[A-Za-z0-9_-]+$")
ASSEMBLY_FILE = re.compile(r"^[A-Za-z0-9_.-]+_assembly\.json$")
CONTENT_REF = re.compile(r"^/[A-Za-z0-9_./-]+$")
BUILDING_TYPE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9 _-]{0,39}$")
KIT_PATH = "/Game/Plynth/Kit"

# The folders of /Game/Plynth that hold what every building shares, which no building may take as its own (any case;
# core UnrealLink.h, kUnrealReservedBuildingNames).
RESERVED_BUILDINGS = ("library", "kit", "shared", "classes", "datalayers")

# The keys every version 4 job has. The meshes, instances and parts sections are transitional: the building's
# meshes are listed in the assembly file, and these stay optional until the steps read the assembly alone.
TOP_KEYS = ("format", "version", "action", "job_id", "plynth_version", "building", "project_folder", "content_path",
            "source_folder", "pack_materials", "send", "blueprint", "assembly_file", "kit", "library",
            "materials_file", "world", "data_files", "level", "checks", "result_file")
OPTIONAL_KEYS = ("quality", "reuse", "export_choices", "changed", "meshes", "instances", "parts", "remove", "clean", "looks",
                 "nanite", "lods", "light_distance", "openings", "openings_radius",
                 "cheap_small_props", "packed_level", "light_scale", "merge_parts")
FAR_FILE = re.compile(r"^[A-Za-z0-9_-]+_link\.json$")
FAR_TEXTURE = re.compile(r"^[A-Za-z0-9_-]+_Far_BaseColor\.png$")
TEXTURE_FILE = re.compile(r"^[A-Za-z0-9_.-]+$")
LOOKS_KEYS = ("variation", "copies", "shape_wear", "far_glass", "fake_interiors")
VARIATION_KEYS = ("tint", "wear", "dirt", "random")
MAX_TINT = 4.0
COPY_LABEL_LIMIT = 255
QUALITY_KEYS = ("target", "nanite", "lod_count", "collision", "extras")
TARGET = re.compile(r"^[a-z][a-z0-9_]*$")
MAX_LOD_COUNT = 7
# The farthest light distance a job may give, in metres (core ExportGroups.h, kMaxLightDistance).
MAX_LIGHT_DISTANCE = 10000.0
CULL_CLASS = re.compile(r"^[a-z][a-z0-9_]*$")
# How doors and windows reach the game and the largest radius around the player, in metres (core ExportGroups.h).
OPENINGS_MODES = ("near", "always")
MAX_OPENINGS_RADIUS = 10000.0
# The largest fixed light scale a job may carry, as core's kMaxLightScale.
MAX_LIGHT_SCALE = 100.0


# Reads the job file and checks it has the form of schema/unreal-job.schema.json. Raises bad_job when not. A job of
# an older version is refused with a sentence that asks for a Plynth update.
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
    if isinstance(job, dict) and job.get("format") == JOB_FORMAT and isinstance(job.get("version"), int) \
            and not isinstance(job.get("version"), bool) and job["version"] != JOB_VERSION:
        if job["version"] < JOB_VERSION:
            raise LinkError("bad_job", "The job file is version %d and this script reads version %d. Update Plynth, "
                            "then send again." % (job["version"], JOB_VERSION))
        raise LinkError("bad_job", "The job file is version %d and this script reads version %d. Update the Plynth "
                        "scripts in the editor." % (job["version"], JOB_VERSION))
    optional = tuple(name for name in OPTIONAL_KEYS if isinstance(job, dict) and name in job)
    keys(job, "the job", TOP_KEYS + optional)
    if job["format"] != JOB_FORMAT:
        fail("format", "is not %s" % JOB_FORMAT)
    if isinstance(job["version"], bool) or job["version"] != JOB_VERSION:
        fail("version", "is not %d" % JOB_VERSION)
    if job["action"] not in ACTIONS:
        fail("action", "is not send, remove or clean_shared")
    text(job["job_id"], "job_id", JOB_ID)
    text(job["plynth_version"], "plynth_version")
    asset_name(job["building"], "building")
    if job["building"].lower() in RESERVED_BUILDINGS:
        fail("building", "is the name of a folder Plynth keeps for what every building shares in /Game/Plynth; Plynth "
             "sends such a building as %s_Building, so update Plynth" % job["building"])
    text(job["project_folder"], "project_folder", min_length=1)
    text(job["content_path"], "content_path", CONTENT_PATH)
    if job["content_path"] != "/Game/Plynth/" + job["building"]:
        fail("content_path", "is not /Game/Plynth/<building>")
    text(job["source_folder"], "source_folder", min_length=1)
    boolean(job["pack_materials"], "pack_materials")
    validate_send(job["send"])
    validate_blueprint(job["blueprint"])
    validate_assembly_file(job["assembly_file"])
    validate_world(job["world"])
    if "meshes" in optional:
        validate_meshes(job["meshes"])
    if "instances" in optional:
        validate_instances(job["instances"])
    validate_library(job["library"])
    if "parts" in optional:
        validate_parts(job["parts"])
    validate_kit(job["kit"])
    removing = job["action"] in ("remove", "clean_shared")
    if not removing:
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
    if "nanite" in optional:
        boolean(job["nanite"], "nanite")
    if "lods" in optional:
        boolean(job["lods"], "lods")
    if "cheap_small_props" in optional:
        boolean(job["cheap_small_props"], "cheap_small_props")
    if "merge_parts" in optional:
        boolean(job["merge_parts"], "merge_parts")
    if "packed_level" in optional:
        boolean(job["packed_level"], "packed_level")
    if "light_distance" in optional:
        distance = job["light_distance"]
        if isinstance(distance, bool) or not isinstance(distance, (int, float)) or \
                not 0.0 <= distance <= MAX_LIGHT_DISTANCE:
            fail("light_distance", "is not a number of metres from 0 to %d" % MAX_LIGHT_DISTANCE)
    if "openings" in optional and job["openings"] not in OPENINGS_MODES:
        fail("openings", "is not near or always")
    if "openings_radius" in optional:
        radius = job["openings_radius"]
        if isinstance(radius, bool) or not isinstance(radius, (int, float)) or not 0.0 < radius <= MAX_OPENINGS_RADIUS:
            fail("openings_radius", "is not a number of metres above 0 and up to %d" % MAX_OPENINGS_RADIUS)
    if "light_scale" in optional:
        scale = job["light_scale"]
        if isinstance(scale, bool) or not isinstance(scale, (int, float)) or not 0.0 < scale <= MAX_LIGHT_SCALE:
            fail("light_scale", "is not a number above 0 and up to %d" % MAX_LIGHT_SCALE)
    if "export_choices" in optional:
        validate_export_choices(job["export_choices"])
    if "changed" in optional:
        validate_changed(job["changed"])
    if "remove" in optional:
        validate_remove(job["remove"])
    if "clean" in optional:
        validate_clean(job["clean"])
    if job["action"] == "clean_shared" and "clean" not in optional:
        fail("clean", "is missing from a clean_shared job")
    if "looks" in optional:
        validate_looks(job["looks"])
    validate_checks(job["checks"])
    text(job["result_file"], "result_file", min_length=1)
    if not removing and not os.path.isdir(job["source_folder"]):
        fail("source_folder", "is not a folder on this computer")


# Checks the optional export_choices object (issues 249, 124 and 258): the texture files to import with mipmaps and
# streaming, the far version of the building and the cull classes of the project's budget. Each part is optional.
def validate_export_choices(choices):
    if not isinstance(choices, dict):
        fail("export_choices", "is not an object")
    for name in choices:
        if name not in ("streaming_textures", "far_proxy", "cull_classes"):
            fail("export_choices", "has an unknown field %s" % name)
    if "cull_classes" in choices:
        validate_cull_classes(choices["cull_classes"])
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
        if isinstance(distance, bool) or not isinstance(distance, (int, float)) or not distance > 0:
            fail("export_choices.far_proxy.distance", "is not a number above 0, so the far version would stand over "
                 "the building")


# Checks the cull classes of the budget: smallest first, each with a name, the largest side it holds and its distance
# in metres, 0 for never.
def validate_cull_classes(classes):
    if not isinstance(classes, list):
        fail("export_choices.cull_classes", "is not a list")
    for index, found in enumerate(classes):
        where = "export_choices.cull_classes[%d]" % index
        keys(found, where, ("name", "max_side", "distance"))
        text(found["name"], where + ".name", CULL_CLASS, 1, 32)
        for name in ("max_side", "distance"):
            value = found[name]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or value < 0:
                fail(where + "." + name, "is not a number of at least 0")


# Returns the cull classes the job's export_choices give, or None when the project's budget has none.
def cull_classes(job):
    choices = job.get("export_choices") if isinstance(job, dict) else None
    found = choices.get("cull_classes") if isinstance(choices, dict) else None
    return found if isinstance(found, list) else None


# Returns the far version part of the job's export_choices, or None when the job has none.
def far_proxy(job):
    choices = job.get("export_choices") if isinstance(job, dict) else None
    return choices.get("far_proxy") if isinstance(choices, dict) else None


# Checks the remove object of a remove job (issue 242): whether the building's content folder goes too.
def validate_remove(remove):
    keys(remove, "remove", ("folder",))
    boolean(remove["folder"], "remove.folder")


# Checks the clean object of a clean_shared job (issue 220): whether it only lists what it would delete.
def validate_clean(clean):
    if not isinstance(clean, dict):
        fail("clean", "is not an object")
    if "only" in clean:
        keys(clean, "clean", ("dry_run", "only"))
        only = clean["only"]
        if clean["dry_run"] is not False:
            fail("clean.only", "goes only with dry_run false")
        if not isinstance(only, list) or not all(isinstance(path, str) and path for path in only):
            fail("clean.only", "is not a list of asset paths")
    else:
        keys(clean, "clean", ("dry_run",))
    boolean(clean["dry_run"], "clean.dry_run")


# Checks the looks (issues 245, 253 and 257): the Blueprint's variation or null, the placed copies with their own, whether
# the shape layer was sent, the far glass distance in metres or null and the fake interiors switch.
def validate_looks(looks):
    keys(looks, "looks", LOOKS_KEYS)
    if looks["variation"] is not None:
        validate_variation(looks["variation"], "looks.variation", VARIATION_KEYS)
    if not isinstance(looks["copies"], list):
        fail("looks.copies", "is not a list")
    labels = set()
    for index, item in enumerate(looks["copies"]):
        where = "looks.copies[%d]" % index
        validate_variation(item, where, ("label",) + VARIATION_KEYS)
        text(item["label"], where + ".label", min_length=1, max_length=COPY_LABEL_LIMIT)
        if item["label"] in labels:
            fail(where + ".label", "is listed twice")
        labels.add(item["label"])
    boolean(looks["shape_wear"], "looks.shape_wear")
    far = looks["far_glass"]
    if far is not None:
        keys(far, "looks.far_glass", ("distance",))
        distance = far["distance"]
        if isinstance(distance, bool) or not isinstance(distance, (int, float)) or distance <= 0:
            fail("looks.far_glass.distance", "is not a distance above 0")
    boolean(looks["fake_interiors"], "looks.fake_interiors")


# Checks one variation: a tint of three numbers from 0 to MAX_TINT and wear, dirt and random from 0 to 1.
def validate_variation(value, where, names):
    keys(value, where, names)
    tint = value["tint"]
    if not isinstance(tint, list) or len(tint) != 3 or any(
            isinstance(part, bool) or not isinstance(part, (int, float)) or not 0.0 <= part <= MAX_TINT for part in tint):
        fail(where + ".tint", "is not three numbers from 0 to %g" % MAX_TINT)
    for name in ("wear", "dirt", "random"):
        unit_number(value[name], where + "." + name)


# Checks the send object: the three parts of a send, each on or off.
def validate_send(send):
    keys(send, "send", SEND_KEYS)
    for name in SEND_KEYS:
        boolean(send[name], "send." + name)


# Checks the content path of a user class or layer: a path that starts with a slash.
def content_ref(value, where):
    text(value, where, CONTENT_REF, 2, 250)


# Checks the blueprint object: its name, route, the upgrade switch, the class paths and the building type, which a
# job of an earlier 0.5.3 build may leave out.
def validate_blueprint(blueprint):
    names = ("name", "route", "upgrade_old", "classes")
    keys(blueprint, "blueprint", names + (("type",) if isinstance(blueprint, dict) and "type" in blueprint else ()))
    if blueprint.get("type") is not None:
        text(blueprint["type"], "blueprint.type", BUILDING_TYPE, 1, 40)
    text(blueprint["name"], "blueprint.name", BLUEPRINT_NAME, 4, 128)
    if blueprint["route"] not in ROUTES:
        fail("blueprint.route", "is not blueprint or level_instance")
    boolean(blueprint["upgrade_old"], "blueprint.upgrade_old")
    classes = blueprint["classes"]
    keys(classes, "blueprint.classes", ("door", "window", "light"))
    for name in ("door", "window", "light"):
        if classes[name] is not None:
            content_ref(classes[name], "blueprint.classes." + name)


# Checks the assembly file name: null until the export wrote one.
def validate_assembly_file(name):
    if name is None:
        return
    text(name, "assembly_file", ASSEMBLY_FILE, 1, 200)
    plain_file(name, "assembly_file")


# Checks the world object: the spatial loading switch and the HLOD layer path or null.
def validate_world(world):
    keys(world, "world", ("spatially_loaded", "hlod_layer"))
    boolean(world["spatially_loaded"], "world.spatially_loaded")
    if world["hlod_layer"] is not None:
        content_ref(world["hlod_layer"], "world.hlod_layer")


# Checks the changed object (issue 241): what changed since the last good send, by asset name, material key and
# texture file. Anything not listed counts as changed.
def validate_changed(changed):
    keys(changed, "changed", ("everything", "meshes", "materials", "textures"))
    boolean(changed["everything"], "changed.everything")
    for name in ("meshes", "materials", "textures"):
        entries = changed[name]
        if not isinstance(entries, dict):
            fail("changed." + name, "is not an object")
        for key, flag in entries.items():
            text(key, "changed.%s key" % name, min_length=1, max_length=250)
            boolean(flag, "changed.%s.%s" % (name, key))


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


# Checks the kit, which is null or the shared kit's content path, with the transitional file and pieces of version 3
# both present or both missing.
def validate_kit(kit):
    if kit is None:
        return
    if not isinstance(kit, dict):
        fail("kit", "is not an object")
    names = ("content_path", "file", "pieces") if "file" in kit or "pieces" in kit else ("content_path",)
    if "bundle" in kit:
        names = ("content_path", "pieces", "bundle")
    keys(kit, "kit", names)
    if "bundle" in kit:
        boolean(kit["bundle"], "kit.bundle")
    if kit["content_path"] != KIT_PATH:
        fail("kit.content_path", "is not %s" % KIT_PATH)
    if "file" in kit or "bundle" in kit:
        if "bundle" not in kit:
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
    keys(checks, "checks", ("expected_bounds", "screenshot", "swap_probe", "perf"))
    bounds = checks["expected_bounds"]
    if bounds is not None:
        keys(bounds, "checks.expected_bounds", ("min", "max"))
        xyz(bounds["min"], "checks.expected_bounds.min")
        xyz(bounds["max"], "checks.expected_bounds.max")
    if checks["screenshot"] is not None:
        text(checks["screenshot"], "checks.screenshot", min_length=1)
    if checks["swap_probe"] is not None:
        text(checks["swap_probe"], "checks.swap_probe", SLOT_NAME, 1, 128)
    perf = checks["perf"]
    if perf is not None:
        keys(perf, "checks.perf", ("seconds",))
        seconds = perf["seconds"]
        if isinstance(seconds, bool) or not isinstance(seconds, int) or not 1 <= seconds <= 600:
            fail("checks.perf.seconds", "is not a whole number from 1 to 600")
