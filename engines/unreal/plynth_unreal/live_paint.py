import json

from . import accent_glow, component_state, components, instance_plan, kept, looks, ue, user_slots
from .context import Context, value_hash
from .master import GRAPH_VERSION, TAG_SHADING_MODE
from .result import Result
from .steps import instances as instance_step
from .steps import looks as looks_step

# Paint shown live: a material slot shows another library material before the next full send. Nothing of a mesh or of an
# instance a send made is changed. The components that show the slot get the new instance as an override instead, so the
# whole change is in the building's Blueprint and its tags, and the next send writes those components again.

# The material versions a painted component names: on a mesh of the building, and on a shared kit piece.
LIVE = "live"
LIVE_KIT = "livekit"
# The asset name ending of an instance that corrects the tile size of texture coordinates made for another material.
SUFFIX = "_Live"
OVERRIDES = "override_materials"


# Returns what live paint needs to know of a full send, or None without Pack with materials. old is what an earlier send
# kept: pictures it brought over are still there unless someone deleted them.
def remember(ctx, old):
    if not ctx.pack:
        return None
    textures = {}
    for entry in ctx.doc["materials"]:
        for channel, name in picture_names(entry):
            asset = ctx.texture_assets.get(entry["textures"][channel])
            if name and asset:
                textures[name] = instance_step.texture_path(ctx, asset)
    # A picture written over since an earlier send no longer shows what its old name says.
    now = set(textures.values())
    for name, path in ((old or {}).get("textures") or {}).items():
        if path not in now:
            textures.setdefault(name, path)
    shown, meshes = {}, {}
    for item in ctx.components:
        values = item["values"]
        if item["kind"] not in looks.MESH_KINDS or values.get("far"):
            continue
        for key in values.get("materials") or []:
            if key and key not in shown:
                shown[key] = kept.path_of(ctx.instances, key)
        mesh = values.get("mesh") or ""
        if mesh.startswith(ctx.content_path + "/") and mesh not in meshes:
            meshes[mesh] = looks_step.own_slot_keys(ctx, item)
    return {"building": ctx.building, "content_path": ctx.content_path, "project_folder": ctx.job["project_folder"],
            "texture_folder": ctx.texture_folder, "graph": GRAPH_VERSION,
            "master": ue.package_path(ctx.parents["master"].get_path_name()),
            "weathering": ctx.doc.get("weathering") is not None,
            "shape_wear": bool((ctx.job.get("looks") or {}).get("shape_wear")),
            "glowing": sorted(accent_glow.glow_by_material(accent_glow.glow_entries(ctx))),
            "textures": textures, "instances": shown, "meshes": meshes,
            "plain": dict((entry["key"], kept.path_of(ctx.instances, entry["key"])) for entry in ctx.doc["materials"])}


# Returns the pictures of a material as (channel, name), the name saying what the picture shows and as what. The name is
# empty for a picture whose content the entry does not give.
def picture_names(entry):
    hashes = entry.get("texture_hashes") or {}
    return [(channel, "%s:%s" % (hashes[channel], channel) if hashes.get(channel) else "")
            for channel, file in sorted(entry["textures"].items()) if file is not None]


# Returns the version a component names for a paint, which says everything the paint shows.
def version_key(paint, kit):
    content = value_hash("live-paint", paint["entry"], paint["sent_tile"], paint["tile"])[:8]
    return looks.variant_key(paint["slot"], (LIVE_KIT if kit else LIVE) + content)


# Returns the components with the paint of a message on top. It reads nothing from the editor, so the same message always
# gives the same components. Components the paint does not touch stay the same objects.
def painted(specs, message, known):
    paints = dict((paint["slot"], paint) for paint in message.get("paint") or [])
    if not paints:
        return specs
    return [painted_one(item, paints, known, message.get("kept_slots") or {}) for item in specs]


# Returns one component with the paint on top, or the component itself when it shows none of the painted slots.
def painted_one(item, paints, known, kept_slots):
    values = item["values"]
    if item["kind"] not in looks.MESH_KINDS or values.get("far"):
        return item
    named = list(values.get("materials") or [])
    by_name = bool(named and values.get("slots"))
    own = [] if by_name else known["meshes"].get(values.get("mesh")) or []
    keys = named + [""] * (len(own) - len(named))
    stays = [] if by_name else kept_slots.get(values.get("mesh")) or []
    kit = looks.is_kit(item)
    out = list(keys)
    for index, key in enumerate(keys):
        base, version = looks.split_key(key or (own[index] if index < len(own) else ""))
        if base not in paints or index in stays or not (version in (None, looks.KIT) or version.startswith("copy")):
            continue
        out[index] = version_key(paints[base], kit)
    if out == keys:
        return item
    while out and not out[-1] and not by_name:
        out.pop()
    item = json.loads(json.dumps(item))
    looks.set_materials(item["values"], out, named)
    return item


# Returns the sentence for a paint that has to wait for a full send, or an empty text when it can show now.
def problem(paint, known):
    entry = paint["entry"]
    name = paint.get("material") or paint["slot"]
    if known is None or known.get("graph") != GRAPH_VERSION:
        return "The last send was made by another version of Plynth, so paint shows after the next build and sync."
    if entry.get("library") or paint["slot"] in known["glowing"] or instance_plan.description_of(entry)["overrides"][
            "blend"] != "opaque":
        return "The material %s shows after the next build and sync." % name
    for _, picture in picture_names(entry):
        path = known["textures"].get(picture)
        if not path or not ue.exists(path):
            return "The pictures of %s are not in this Unreal project yet, so it shows after the next build and sync." % name
    return ""


class Paints:
    # Makes ready the paint of a message: message is what of it can show now, left says why the rest cannot.
    def __init__(self, message, base):
        self.known = base.get("paint")
        self.left = ""
        self.made = {}
        self.ctx = None
        usable = []
        for paint in message.get("paint") or []:
            why = problem(paint, self.known)
            if why:
                self.left = self.left or why
            else:
                usable.append(paint)
        self.message = dict(message, paint=usable)
        self.base = base
        if not usable:
            return
        self.context()
        if self.ctx.parents["master"] is None:
            self.message["paint"] = []
            self.left = "Plynth's material is not in this Unreal project, so paint shows after the next build and sync."
            return
        # A material instance the user changed stays on its slot, as in a full send.
        usable = [paint for paint in usable if instance_step.kept_own(self.ctx, paint["entry"]) is None]
        self.message["paint"] = usable
        stays = self.own_slots(set(paint["slot"] for paint in usable))
        if stays:
            self.message["kept_slots"] = stays

    # Returns what making an instance asks a send for.
    def context(self):
        if self.ctx is None:
            self.ctx = context_of(self.known, self.base)
        return self.ctx

    # Makes the materials of new slots a message names, as a full send makes them. Returns why one has to wait, or an
    # empty text.
    def make_looks(self, entries, specs, keys):
        named = set(key for item in specs for key in item["values"].get("materials") or [] if key)
        for look in entries:
            why = problem(look, self.known)
            if not why and self.context().parents["master"] is None:
                why = "Plynth's material is not in this Unreal project, so paint shows after the next build and sync."
            if why:
                return why
            kit = looks.variant_key(look["slot"], looks.KIT)
            if look["slot"] in named or look["slot"] in keys:
                self.made[look["slot"]] = self.build(look, False)
            if kit in named:
                self.made[kit] = self.build(look, True)
        return ""

    # Returns the slots of the building's meshes that got the user's own material since the send, as mesh path to slot
    # numbers.
    def own_slots(self, painted_keys):
        found = {}
        for path, keys in self.known["meshes"].items():
            wanted = [index for index, key in enumerate(keys) if key in painted_keys]
            mesh = ue.load(path) if wanted else None
            slots = list(ue.try_get(mesh, "static_materials", []) or []) if mesh is not None else []
            mine = [index for index in wanted if index < len(slots) and
                    user_slots.is_user_material(self.ctx, ue.try_get(slots[index], "material_interface"))]
            if mine:
                found[path] = mine
        return found

    # Makes the instances the components name, before anything in the building changes.
    def make(self, specs):
        named = set(key for item in specs for key in item["values"].get("materials") or [] if key)
        for paint in self.message.get("paint") or []:
            for kit in (False, True):
                key = version_key(paint, kit)
                if key in named:
                    self.made[key] = self.build(paint, kit)

    # Makes or finds the instance of one paint with the code of a full send.
    def build(self, paint, kit):
        ctx, entry = self.ctx, paint["entry"]
        ctx.texture_assets = dict((entry["textures"][channel], self.known["textures"][name])
                                  for channel, name in picture_names(entry))
        wanted = instance_plan.plan(entry, ctx.texture_assets, self.known["weathering"], self.known["shape_wear"])
        parent = ctx.parents["master"]
        owner = None
        if kit:
            version = instance_plan.kit_plan(entry, wanted)
            if version is not None:
                entry, wanted = dict(entry, key=entry["key"] + looks_step.VERSION_SUFFIX[looks.KIT]), version
        else:
            tiling = corrected_tiling(paint, wanted)
            if tiling is not None:
                wanted["vectors"]["Tiling"] = tiling
                # It fits only texture coordinates made for the old material, so it stays with the building, and the next
                # send deletes it as it does every instance the building no longer uses.
                entry, owner = dict(entry, key=entry["key"] + SUFFIX), (ctx.materials_folder, None)
        instance = kept.real(instance_step.build(ctx, entry, wanted, parent, ue.get_tag(parent, TAG_SHADING_MODE), owner))
        if ctx.result.asset_action(ue.package_path(instance.get_path_name())) in ("created", "updated"):
            ue.assets().save_loaded_asset(instance, True)
        return instance

    # Returns the instance a component shows for a key: one made for this paint, or the one of the full send. None for a
    # slot that shows the mesh's own material.
    def get(self, key):
        if not key:
            return None
        if key not in self.made:
            known = self.known or {}
            path = (known.get("instances") or {}).get(key) or (known.get("plain") or {}).get(key)
            self.made[key] = ue.load(path) if path else None
        return self.made[key]


# Returns what making an instance asks a send for, from what the last one kept.
def context_of(known, base):
    job = {"building": known["building"], "content_path": known["content_path"], "source_folder": "",
           "project_folder": known["project_folder"], "job_id": base["job"], "pack_materials": True}
    ctx = Context(job, Result(base["job"]))
    ctx.texture_folder = known["texture_folder"]
    ctx.parents["master"] = ue.load(known["master"])
    return ctx


# Returns the tiling that shows a material at its own size on texture coordinates made for the old one's tile, or None when
# the sizes are the same or the material is not read from the coordinates.
def corrected_tiling(paint, wanted):
    if paint["entry"]["settings"]["mapping"] != "uv" or instance_plan.close_all(paint["sent_tile"], paint["tile"]):
        return None
    now = wanted["vectors"].get("Tiling", [1.0, 1.0, 0.0, 0.0])
    return [round(float(now[axis]) * float(paint["sent_tile"][axis]) / float(paint["tile"][axis]), 6)
            for axis in (0, 1)] + [0.0, 0.0]


# Puts the materials of a component on its placed copies and then on the Blueprint's own part, without compiling. last is
# what Plynth noted of the part, and gets the new note. Returns True when the user changed the part's materials in Unreal,
# which then stay.
def write(template, copies, item, last, paints):
    before = component_state.fingerprint(ue.try_get(template, OVERRIDES))
    if last.get(OVERRIDES) not in (None, before):
        return True
    keys = item["values"].get("materials") or []
    names = item["values"].get("slots")
    mesh = ue.try_get(template, "static_mesh")
    if names and mesh is not None:
        keys = components.keys_by_slot(components.mesh_slot_names(mesh), names, keys)
    wanted = [paints.get(key) for key in keys]
    if any(key and material is None for key, material in zip(keys, wanted)):
        raise RuntimeError("a material instance of the last send is not in this project")
    for component in copies:
        # A placed copy that differs from the Blueprint has materials the user gave that copy.
        if component is not None and component_state.fingerprint(ue.try_get(component, OVERRIDES)) == before:
            show(component, wanted)
    with ue.changing_template(quiet=True):
        ue.try_set(template, OVERRIDES, wanted)
    last[OVERRIDES] = component_state.fingerprint(ue.try_get(template, OVERRIDES))
    return False


# Puts materials on a placed part. Setting them one by one draws the part again; the whole list is set after that, so the
# copy holds exactly what the Blueprint does and goes on following it.
def show(component, wanted):
    held = list(ue.try_get(component, OVERRIDES, []) or [])
    for index in range(max(len(held), len(wanted))):
        material = wanted[index] if index < len(wanted) else None
        if (held[index] if index < len(held) else None) != material:
            component.set_material(index, material)
    with ue.changing_template(quiet=True):
        ue.try_set(component, OVERRIDES, wanted)
