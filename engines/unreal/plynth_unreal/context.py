import hashlib
import json
import os

from . import facts, kept, kit_shared, library_manifest, ue
from .errors import LinkError

# Changes when the way assets are made changes, so every asset is made again once after an update.
MAKER_VERSION = "plynth-unreal-1"


# The shared library of the project, one for every building (core EngineLibrary.h, issue 168).
LIBRARY_PATH = "/Game/Plynth/Library"


# The engine switches of the full quality target, which a job without "quality" keeps.
FULL_QUALITY = {"target": "full", "nanite": True, "lod_count": 3, "collision": "simple", "extras": []}


# Returns the quality switches of a job: its "quality" object, or the full target's when it has none. The link's own
# Nanite switch (job "nanite", on when missing) turns Nanite off whatever the target says.
def quality_of(job):
    found = job.get("quality")
    quality = dict(found) if isinstance(found, dict) else dict(FULL_QUALITY)
    if job.get("nanite") is False:
        quality["nanite"] = False
    return quality


class Context:
    # Holds the job, the result being filled and what the steps learn along the way.
    def __init__(self, job, result):
        self.job = job
        self.result = result
        self.building = job["building"]
        self.content_path = job["content_path"]
        self.source_folder = job["source_folder"].replace("\\", "/").rstrip("/")
        self.meshes_folder = self.content_path + "/Meshes"
        kit = job.get("kit")
        self.kit_folder = (kit or {}).get("content_path", kit_shared.KIT_PATH)  # shared by every building of the project
        self.old_kit_folder = self.content_path + "/Kit"  # where the versions before the shared kit put the pieces
        self.textures_folder = self.content_path + "/Textures"
        self.texture_folder = self.textures_folder  # where material instances find their textures; the library step moves it
        self.materials_folder = self.content_path + "/Materials"
        self.data_folder = self.content_path + "/Data"
        self.openings_folder = self.content_path + "/Openings"
        self.blueprints_folder = self.content_path + "/Blueprints"
        self.levels_folder = self.content_path + "/Levels"
        self.library_path = LIBRARY_PATH
        self.library_assets_folder = self.library_path + "/Assets"
        self.library_textures_folder = self.library_path + "/Textures"
        self.master_folder = self.library_path + "/Master"
        self.library_materials_folder = self.library_path + "/Materials"
        self.pack = job["pack_materials"]
        self.quality = quality_of(job)  # the quality target's engine switches, the full target's when missing
        self.expected = set()      # package paths of every asset this job keeps
        self.nanite_wanted = {}    # package path of each mesh a step set up to whether it wants Nanite
        self.static_mobility = False  # True when the project has no baked lighting, so parts that never move are static
        self.mesh_assets = {}      # mesh asset name to its package path, for the job's meshes and kit pieces
        self.parents = {}          # blend to the parent material
        self.class_instances = {}  # class instance asset name to the class instance
        self.instances = kept.Assets()  # materials file key to its material instance, loaded when asked for
        self.made_instances = {}   # package path of every Plynth instance this send keeps to (instance, plan); an unchanged instance is a kept.Kept
        self.doc = None            # the materials file, read when Pack with materials is on
        self.texture_list = []     # the textures to import, from the materials file
        self.texture_assets = {}   # texture file in the materials file to its asset name
        self.library = None        # the library manifest, read when the job has a library
        self.library_made = None  # the material instances, slots and materials of each library asset, by id and variant
        self.library_docs = []     # the library items with their materials file and texture assets
        self.library_meshes = {}   # (asset id, variant, mesh name) to the package path of its library mesh
        self.slot_keys = {}        # slot name, lower case, to the materials file key it shows
        self.remembered = []       # the user's own slot materials noted before a mesh is imported again
        self.force_meshes = set()  # mesh paths imported again whatever their fingerprint says
        self.probe = None          # what the headless swap probe did, or None
        self.not_exact = {}        # what a material shows that the master cannot carry, by instance name
        self.edited = []           # package paths of material instances the user changed, left as they are
        self.instance_doc = None   # the placements file, read when the job lists instances
        self.instance_meshes = {}  # instance mesh name to its kind, from the placements file
        self.ownership_checked = False
        self.pieces = []           # the moving pieces: their openings file entry and the package path of their mesh
        self.still_meshes = {}     # the package path of each leaf's still copy without its glass, by the leaf's path
        self.kit_layout = None     # the kit layout file, read the first time it is asked for
        self.strip_lights = []     # the planned light of every light strip piece, from the gameplay data file
        self.spot_lights = []      # the planned light of every spot light, such as a downlight, from the same file
        self.budgets = None        # the assembly's light budgets as {"lights", "shadowed_lights"}, or None
        self.shadow_overlap = 0    # the most shadowed lights whose reach holds one place, from the assembly
        self.glow = []             # the assembly's glow only strips, {"light", "material", "nits"} each
        self.components = []       # the planned components of the building's Blueprint (blueprint_plan specs)
        self.exterior_components = []  # the planned components of the outside only Blueprint, empty when there is none
        self.interior_parts = None  # the same as (part, components) by floor, None before the split (interior_floors.py)
        self.interior_components = []  # the planned components of the inside Blueprint, empty when the inside is not set apart
        self.piece_specs = []      # the moving pieces that each get a Blueprint of their own
        self.piece_blueprints = {} # a moving piece's label to the package path of its Blueprint
        self.groups = set(("shell", "openings", "props"))  # the send groups this run writes
        self.blueprint_plan = None  # what the blueprint step did to the components
        self.old_actors = []       # the loose actors an older send left in the open level, replaced by the Blueprint
        self.old_place = None      # where the building of that older send stood, or None

    # Returns what the job sends as the older steps know it: "all", "shell" or "parts". The job's send object (shell,
    # openings, props) maps to shell and parts (openings or props). A job without the key sends everything.
    def send(self):
        value = self.job.get("send", "all")
        if isinstance(value, dict):
            shell = bool(value.get("shell", True))
            parts = bool(value.get("openings", True)) or bool(value.get("props", True))
            if shell and parts:
                return "all"
            return "shell" if shell else "parts"
        return value

    # True when the job's send set carries a group (shell, openings or props). A job without the key sends everything.
    def sends(self, group):
        value = self.job.get("send", "all")
        if isinstance(value, dict):
            return bool(value.get(group, True))
        return value == "all" or (value == "shell") == (group == "shell")

    # True when this run does the shell steps: the meshes, the kit, the level and the slot actors.
    def send_shell(self):
        return self.send() in ("all", "shell")

    # True when this run does the parts steps: the library, the Plynth-made parts meshes, the openings pieces and
    # the slot filling.
    def send_parts(self):
        return self.send() in ("all", "parts")

    # Returns False when the job's changed section says an item is the same as at the last good send, True when it
    # changed, is not listed or the job has no such section (issue 241). kind is meshes, materials or textures.
    def changed(self, kind, name):
        found = self.job.get("changed")
        if not isinstance(found, dict) or found.get("everything", True):
            return True
        return bool(found.get(kind, {}).get(name, True))

    # Returns the materials file key a slot name shows. A part slot the file does not list, such as Glass_o3, shows
    # what its shorter base name (Glass) shows.
    def slot_key(self, name):
        name = name.lower()
        while name:
            if name in self.slot_keys:
                return self.slot_keys[name]
            if "_" not in name:
                break
            name = name.rsplit("_", 1)[0]
        return None

    # Returns the absolute path of a file the job names inside source_folder.
    def source(self, relative):
        return self.source_folder + "/" + relative

    # Returns the package path of the asset for a job mesh.
    def mesh_path(self, asset_name):
        return self.meshes_folder + "/" + asset_name

    # Returns every mesh of the job's group files as (file entry, asset entry), in file order.
    def group_assets(self):
        return [(mesh, asset) for mesh in self.job["meshes"] for asset in mesh["assets"]]

    # Returns the package paths of the job's group meshes, then of the instance meshes.
    def job_mesh_paths(self):
        paths = [self.mesh_path(asset["asset"]) for _, asset in self.group_assets()]
        return paths + [self.mesh_path(name) for name in self.instance_meshes]

    # Returns the package paths of the Plynth-made parts meshes (the _Parts files) that are in the project, in file
    # order. A shell send whose parts were never sent has none.
    def part_mesh_paths(self):
        parts = self.job.get("parts")
        if parts is None:
            return []
        names = [asset["asset"] for mesh in parts["meshes"] for asset in mesh["assets"]]
        return [self.mesh_path(name) for name in names if name in self.mesh_assets]

    # Returns the kit layout file of the job read as a dict, or None when the job has no kit pieces. Raises LinkError
    # when the file is missing or is not a layout this version reads. The placements are there only when asked for.
    def read_kit_layout(self, placements=False):
        kit = self.job.get("kit")
        if kit is None or ("file" not in kit and not kit.get("bundle")):
            return None
        if self.kit_layout is None or (placements and "placements" not in self.kit_layout):
            name = kit_shared.layout_name(self.job["data_files"])
            if name is None or not os.path.isfile(self.source(name)):
                raise LinkError("import_failed", "The kit layout file is missing, so the kit pieces cannot be placed in %s."
                                % self.kit_folder)
            try:
                self.kit_layout = kit_shared.read_layout(self.source(name), placements)
            except ValueError as error:
                raise LinkError("import_failed", str(error))
            # The layout lists every piece of the kit. The ones the job does not name joined the building's own meshes.
            if kit.get("bundle"):
                sent = set(kit["pieces"])
                self.kit_layout = dict(self.kit_layout, pieces=[piece for piece in self.kit_layout["pieces"]
                                                                if piece["mesh"] in sent])
        return self.kit_layout

    # Returns the package paths of this building's kit pieces in the shared kit folder, in layout order.
    def kit_piece_paths(self):
        layout = self.read_kit_layout()
        if layout is None:
            return []
        return [kit_shared.piece_path(self.kit_folder, piece) for piece in layout["pieces"]]

    # Returns the package paths of every static mesh of the job: the meshes, the instance meshes, the kit pieces,
    # the moving pieces, then the Plynth-made parts meshes unless with_parts is off. with_kit off leaves the kit
    # pieces out, for the work that is about the building's own meshes and their slots: the shared pieces keep
    # generic slots and get their materials from the components that place them.
    def all_mesh_paths(self, with_parts=True, with_kit=True):
        paths = self.job_mesh_paths()
        if with_kit:
            paths += self.kit_piece_paths()
        paths += [piece["path"] for piece in self.pieces]
        paths += [piece["still_path"] for piece in self.pieces if piece.get("still_path")]
        if with_parts:
            paths += self.part_mesh_paths()
        return paths

    # Returns the tags every asset of this building's own carries.
    def own_tags(self):
        return {ue.TAG_BUILDING: self.building, ue.TAG_PROJECT: self.job["project_folder"], ue.TAG_JOB: self.job["job_id"]}

    # Marks an asset as one this job keeps, tags it as this building's and records what happened to it.
    def claim(self, asset, path, action, source_hash=None):
        self.expected.add(path)
        if action in ("created", "updated"):
            facts.book().change(path)
            tags = self.own_tags()
            if source_hash is not None:
                tags[ue.TAG_SOURCE] = source_hash
            for tag, value in tags.items():
                # Writing a tag that is there already would have the asset saved again.
                if ue.get_tag(asset, tag) != value:
                    ue.set_tag(asset, tag, value)
        self.result.asset(path, ue.kind_of(asset), action)

    # Marks a shared library asset as one this job keeps and tags it as a library asset, not as one building's.
    def claim_shared(self, asset, path, action, tag, source_hash=None):
        self.expected.add(path)
        if action in ("created", "updated"):
            facts.book().change(path)
            ue.set_tag(asset, library_manifest.TAG_LIBRARY, tag)
            ue.set_tag(asset, ue.TAG_JOB, self.job["job_id"])
            if source_hash is not None:
                ue.set_tag(asset, ue.TAG_SOURCE, source_hash)
        self.result.asset(path, ue.kind_of(asset), action)

    # True when the facts of an earlier send say an asset still holds this source fingerprint, without loading it.
    def still_holds(self, path, source_hash):
        book = facts.book()
        return (bool(source_hash) and path not in self.force_meshes and book.knows(path, "kind") and
                book.tag(path, ue.TAG_SOURCE) == source_hash)

    # Marks an asset known to be unchanged as one this job keeps, without loading it.
    def keep(self, path, kind):
        self.expected.add(path)
        self.result.asset(path, kind, "unchanged")

    # Marks an asset that was changed after it was claimed as updated, unless it was just created.
    def touched(self, asset, path):
        facts.book().change(path)
        if self.result.asset_action(path) == "unchanged":
            ue.set_tag(asset, ue.TAG_JOB, self.job["job_id"])
            self.result.asset(path, ue.kind_of(asset), "updated")

    # Returns True when an asset already holds what the source hash describes.
    def unchanged(self, asset, source_hash):
        return asset is not None and ue.get_tag(asset, ue.TAG_SOURCE) == source_hash


FILE_HASHES = {}


# Returns a short fingerprint of a file's bytes and any extra values that change what is made from it. A file seen
# again in this session with the same size and change time is not read again.
def file_hash(path, *extra):
    stat = os.stat(path)
    key = (os.path.abspath(path), stat.st_size, stat.st_mtime_ns, json.dumps(extra, sort_keys=True))
    found = FILE_HASHES.get(key)
    if found is None:
        found = FILE_HASHES[key] = read_file_hash(path, extra)
    return found


# Reads the file and works out its fingerprint.
def read_file_hash(path, extra):
    digest = hashlib.sha1()
    digest.update(MAKER_VERSION.encode("utf-8"))
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    for value in extra:
        digest.update(json.dumps(value, sort_keys=True).encode("utf-8"))
    return digest.hexdigest()


# Returns a short fingerprint of values, for assets that are made from the job alone.
def value_hash(*values):
    digest = hashlib.sha1()
    digest.update(MAKER_VERSION.encode("utf-8"))
    for value in values:
        digest.update(json.dumps(value, sort_keys=True).encode("utf-8"))
    return digest.hexdigest()


# Returns a folder path in a form that compares equal for the same folder, whatever its slashes or case.
def same_folder_key(path):
    return os.path.normcase(os.path.normpath(str(path).replace("\\", "/"))).rstrip("\\/")
