import json
import os

RESULT_FORMAT = "plynth-unreal-result"
RESULT_VERSION = 2


class Result:
    # Makes an empty result for a job id.
    def __init__(self, job_id=""):
        self.job_id = job_id
        self.error = None
        self.engine_version = ""
        self.project_name = ""
        self.content_path = ""
        self.assets = []
        self.asset_places = {}          # package path to its entry in assets
        self.actors = []
        self.user_slots = []
        self.slot_places = {}           # (mesh, slot) to the index of its entry in user_slots
        self.checks = []
        self.material_not_exact = []
        self.notes = []
        self.screenshot = None
        self.instances = 0
        self.shader_permutations = None
        self.ms = 0
        self.steps = []                 # [step name, milliseconds] for each delivery step, in the order they ran
        self.blueprint = None
        self.components = {"added": 0, "changed": 0, "removed": 0}
        self.old_actors_elsewhere = []  # levels that are not open and still use assets of an older send
        self.used_elsewhere = []        # what still uses the building after a remove: levels and other assets
        self.removed = False            # a remove job took the building out
        self.interior = None            # {"blueprint", "data_layer"} when the inside was set apart
        self.packed = None              # {"blueprint", "level"} when the send made the packed level
        self.stand_ins = 0              # the library meshes that are plain boxes until the next job builds them

    # Records a level that is not open and still holds actors of an older send, once.
    def old_actors_in(self, level):
        if level and level not in self.old_actors_elsewhere:
            self.old_actors_elsewhere.append(level)

    # Records a level or asset that still uses the building after a remove, once.
    def used_in(self, package):
        if package and package not in self.used_elsewhere:
            self.used_elsewhere.append(package)

    # Records what happened to one asset. A later record of the same path replaces the earlier one.
    def asset(self, path, kind, action):
        entry = self.asset_places.get(path)
        if entry is not None:
            entry["kind"] = kind
            entry["action"] = action
            return
        self.asset_places[path] = {"path": path, "kind": kind, "action": action}
        self.assets.append(self.asset_places[path])

    # Returns the action recorded for an asset path, or None.
    def asset_action(self, path):
        entry = self.asset_places.get(path)
        return entry["action"] if entry is not None else None

    # Records a slot that holds the user's own material, kept or gone. A later record of the same mesh and slot
    # replaces the earlier one.
    def user_slot(self, mesh, slot, material, state):
        entry = {"mesh": mesh, "slot": slot, "material": material, "state": state}
        place = self.slot_places.get((mesh, slot))
        if place is not None:
            self.user_slots[place] = entry
            return
        self.slot_places[(mesh, slot)] = len(self.user_slots)
        self.user_slots.append(entry)

    # Records what happened to one actor.
    def actor(self, label, asset, action):
        self.actors.append({"label": label, "asset": asset, "action": action})

    # Records one self check.
    def check(self, check_id, status, message):
        self.checks.append({"id": check_id, "status": status, "message": message})

    # Records the neutral feature names a material instance could not show. A later record of the same material
    # replaces the earlier one.
    def not_exact(self, material, features):
        entry = {"material": material, "features": list(features)}
        for index, old in enumerate(self.material_not_exact):
            if old["material"] == material:
                self.material_not_exact[index] = entry
                return
        self.material_not_exact.append(entry)

    # Records a note for the link report, such as an engine limit, once however often it is said.
    def note(self, text):
        if text and text not in self.notes:
            self.notes.append(text)

    # Records the time one step took, adding to an earlier record of the same step.
    def step(self, name, ms):
        ms = max(0, int(ms))
        for entry in self.steps:
            if entry["step"] == name:
                entry["ms"] += ms
                return
        self.steps.append({"step": name, "ms": ms})

    # Records the error that ended the job.
    def fail(self, code, message):
        self.error = {"code": code, "message": message}

    # Returns the result in the form of schema/unreal-result.schema.json.
    def to_json(self):
        data = {
            "format": RESULT_FORMAT,
            "version": RESULT_VERSION,
            "job_id": self.job_id,
            "ok": self.error is None,
            "error": self.error,
            "engine_version": self.engine_version,
            "project_name": self.project_name,
            "content_path": self.content_path,
            "assets": self.assets,
            "actors": self.actors,
            "user_slots": self.user_slots,
            "checks": self.checks,
            "screenshot": self.screenshot,
            "instances": self.instances,
            "ms": max(0, int(self.ms)),
        }
        if self.material_not_exact:
            data["material_not_exact"] = self.material_not_exact
        if self.notes:
            data["notes"] = self.notes
        if self.steps:
            data["steps"] = self.steps
        if self.shader_permutations is not None:
            data["shader_permutations"] = int(self.shader_permutations)
        if self.old_actors_elsewhere:
            data["old_actors_elsewhere"] = sorted(self.old_actors_elsewhere)
        if self.used_elsewhere:
            data["used_elsewhere"] = sorted(self.used_elsewhere)
        if self.removed:
            data["removed"] = True
        if self.interior:
            data["interior"] = {"blueprint": self.interior["blueprint"], "data_layer": self.interior.get("data_layer")}
        if self.packed:
            data["packed"] = {"blueprint": self.packed["blueprint"], "level": self.packed["level"]}
        if self.stand_ins:
            data["stand_ins"] = int(self.stand_ins)
        if self.blueprint:
            data["blueprint"] = self.blueprint
            for key, count in self.components.items():
                data["components_" + key] = count
        return data

    # Writes the result file through a temporary file, so a reader never sees half of it.
    def write(self, path):
        folder = os.path.dirname(path)
        if folder:
            os.makedirs(folder, exist_ok=True)
        temporary = path + ".tmp"
        with open(temporary, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(self.to_json(), handle, indent=2, ensure_ascii=False)
            handle.write("\n")
        os.replace(temporary, path)
