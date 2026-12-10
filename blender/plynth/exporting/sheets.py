# The shared work of the texture atlas (issue 122) and the trim sheets (issue 121): finds the materials that may share
# pages, lays the pictures out without scaling any of them, writes the pages, puts the pages on one material of each
# page and moves the UVs of every object that shows the others. The two steps differ only in which objects they take
# and how a picture sits on a page (atlas.py, trim_sheet.py).
import os
import shutil
import tempfile

import bpy
import numpy as np

from . import fix_uvs, lighten, sheet_rules as rules, texture_budget, texture_kinds, textures
from ..registry import EXPORT_STEPS  # noqa: F401

ALLOWED_NODES = ("ShaderNodeTexImage", "ShaderNodeBsdfPrincipled", "ShaderNodeOutputMaterial", "ShaderNodeNormalMap",
                 "ShaderNodeDisplacement", "ShaderNodeUVMap")
SETTINGS = ("blend_method", "surface_render_method", "use_backface_culling", "alpha_threshold", "displacement_method",
            "use_transparency_overlap", "use_screen_refraction")
BASE_PROPERTY = "plynth_base_slot"
SCRATCH_KEY = "sheet_scratch"
REASON_MEMORY = "stays separate because a page would use more memory than its pictures"
NUMBER_DIGITS = 6


# Returns the folder the pages are written to, made on first use. The export removes it when it ends.
def scratch_folder(ctx):
    if SCRATCH_KEY not in ctx.state:
        ctx.state[SCRATCH_KEY] = tempfile.mkdtemp(prefix="plynth_sheets_")
    return ctx.state[SCRATCH_KEY]


# Removes the folder of the pages, once the textures step has copied them.
def clean_up(ctx):
    folder = ctx.state.pop(SCRATCH_KEY, None)
    if folder:
        shutil.rmtree(folder, ignore_errors=True)


# Returns a number or a list of numbers rounded for a print.
def rounded(value):
    if hasattr(value, "__len__") and not isinstance(value, str):
        return [round(float(v), NUMBER_DIGITS) if isinstance(v, float) else v for v in value]
    return round(value, NUMBER_DIGITS) if isinstance(value, float) else value


# Returns what two materials must share to sit on one page set, or None with the reason in the second value. The
# print holds the settings, the nodes with their settings and unlinked inputs, and the links, with each picture
# node known by its label, its colour space, its filtering and the way it repeats. The pictures themselves are not
# in it: they are what goes on the pages.
def material_signature(material):
    tree = material.node_tree if material.use_nodes else None
    if tree is None:
        return None, "has no nodes"
    found = {"settings": [lighten.property_value(material, p) for p in material.bl_rna.properties
                          if p.identifier in SETTINGS], "nodes": [], "links": []}
    keys = {}
    for node in sorted(tree.nodes, key=lambda n: n.name):
        if node.bl_idname not in ALLOWED_NODES:
            return None, "has a %s node" % node.bl_label
        if node.bl_idname == "ShaderNodeTexImage":
            image = node.image
            if image is None:
                return None, "has a picture node without a picture"
            keys[node.name] = "image:" + node.label
            values = [keys[node.name], node.interpolation, node.extension, node.projection,
                      image.colorspace_settings.name, image.alpha_mode]
        else:
            keys[node.name] = node.bl_idname
            values = [node.bl_idname]
            for prop in node.bl_rna.properties:
                if prop.identifier not in lighten.EDITOR_PROPERTIES and prop.type != "COLLECTION":
                    values.append([prop.identifier, lighten.property_value(node, prop)])
        for socket in node.inputs:
            if not socket.is_linked and hasattr(socket, "default_value"):
                values.append([socket.identifier, rounded(socket.default_value)])
        found["nodes"].append(values)
    found["links"] = sorted([keys[link.from_node.name], link.from_socket.identifier, keys[link.to_node.name],
                             link.to_socket.identifier] for link in tree.links if link.is_valid)
    return repr(found), None


# Returns the picture nodes of a material that feed something, by label, or None with the reason.
def picture_nodes(material):
    found = {}
    for node in material.node_tree.nodes:
        if node.bl_idname != "ShaderNodeTexImage" or not any(output.is_linked for output in node.outputs):
            continue
        if not node.label or node.label in found:
            return None, "has picture nodes with no label or the same label twice"
        image = node.image
        if image is None or not image.filepath:
            return None, "has a picture that is not a file"
        path = bpy.path.abspath(image.filepath)
        if not os.path.isfile(path):
            return None, "has a picture whose file is missing"
        found[node.label] = (node, path)
    if not found:
        return None, "has no pictures"
    return found, None


# Returns the (width, height) of every picture of a material, or None with the reason: all pictures must have one
# size, and a picture of only a few pixels is one colour that stays a value.
def picture_size(nodes):
    sizes = {texture_budget.image_size(path) for _node, path in nodes.values()}
    if len(sizes) != 1:
        return None, "has pictures of different sizes"
    width, height = next(iter(sizes))
    if not width or not height:
        return None, "has a picture that cannot be read"
    if width <= rules.TINY_SIDE and height <= rules.TINY_SIDE:
        return None, "is one colour, kept as a value"
    return (width, height), None


# Returns the name of the UV map a material reads, "" for the default one, or None when its UV map nodes name two.
def uv_name_of(material):
    names = {node.uv_map for node in material.node_tree.nodes if node.bl_idname == "ShaderNodeUVMap"}
    if len(names) > 1:
        return None
    return next(iter(names)) if names else ""


# Returns the UV layer of a mesh a material reads: the named one, else the one the pictures are drawn with. None
# when the mesh has none such. Plynth's lightmap layer is never it.
def uv_layer_of(mesh, name):
    if name:
        return mesh.uv_layers.get(name)
    for layer in fix_uvs.shown_layers(mesh):
        return layer
    return None


# Returns the polygon data of a mesh as numpy arrays: the first corner and corner count of each face, its slot, and the
# corners' UVs of a layer. None when the faces are not in corner order, which would break the per face ranges.
def mesh_arrays(mesh, layer):
    count = len(mesh.polygons)
    if not count:
        return None
    starts = np.zeros(count, dtype=np.int64)
    counts = np.zeros(count, dtype=np.int64)
    slots = np.zeros(count, dtype=np.int64)
    mesh.polygons.foreach_get("loop_start", starts)
    mesh.polygons.foreach_get("loop_total", counts)
    mesh.polygons.foreach_get("material_index", slots)
    corners = len(mesh.loops)
    if starts[0] != 0 or np.any(counts < 1) or np.any(starts[1:] != starts[:-1] + counts[:-1]) \
            or starts[-1] + counts[-1] != corners:
        return None
    uv = np.zeros(corners * 2, dtype=np.float64)
    layer.uv.foreach_get("vector", uv)
    return {"starts": starts, "counts": counts, "slots": slots, "uv": uv.reshape(-1, 2)}


# One material that may go on a page, with the pictures it shows and what its faces need.
class Member:
    # Notes the material, its shared name, its picture nodes, size and print.
    def __init__(self, final, info, nodes, size, signature):
        self.final = final
        self.info = info
        self.material = info["material"]
        self.nodes = nodes
        self.size = size
        self.signature = signature
        self.users = []
        self.vmin = 0.0
        self.vmax = 0.0
        self.band = None
        self.place = None
        self.page = None
        self.pad = rules.ATLAS_PAD


# Returns the objects that show each material, from every exported object and every object in a scene, so a material
# any of them shows besides the taken ones is never moved. Library source objects that sit in no scene are not users.
def users_of_materials(ctx):
    universe = {}
    for obj in list(ctx.state["meshes"]) + list(ctx.state.get("collision", [])) + list(ctx.state.get("opening_pieces", [])):
        universe[obj.name] = obj
    for obj in bpy.data.objects:
        if obj.users_scene:
            universe[obj.name] = obj
    users = {}
    for obj in universe.values():
        if obj.type != "MESH" or obj.data is None:
            continue
        for material in obj.data.materials:
            if material is not None and obj not in users.setdefault(material.name, []):
                users[material.name].append(obj)
    return users


# Reads the faces of every user of a member: the UV ranges that decide whether it fits, kept per object. Returns the
# reason it does not fit, or None.
def read_faces(member, mode, cache):
    low = []
    high = []
    shifts = []
    for obj in member.users:
        mesh = obj.data
        if any(slot.link == "OBJECT" for slot in obj.material_slots):
            return "is shown by an object with its own material slots"
        layer_name = uv_name_of(member.material)
        if layer_name is None:
            return "reads two UV maps"
        layer = uv_layer_of(mesh, layer_name)
        if layer is None:
            return "is shown by a mesh without the UV map it reads"
        key = (obj.name, layer.name)
        if key not in cache:
            cache[key] = mesh_arrays(mesh, layer)
        arrays = cache[key]
        if arrays is None:
            return "is shown by a mesh whose faces are out of order"
        mine = [i for i, material in enumerate(mesh.materials) if material is member.material]
        faces = np.isin(arrays["slots"], mine)
        if not faces.any():
            continue
        face_low, face_high, shift = rules.face_ranges(arrays["uv"], arrays["starts"])
        low.append(face_low[faces])
        high.append(face_high[faces])
        shifts.append(shift[faces])
    if not low:
        return "is shown by no face"
    low = np.concatenate(low)
    high = np.concatenate(high)
    shift = np.concatenate(shifts)
    if mode == "atlas":
        if not rules.atlas_fits(low, high, shift):
            return "repeats its picture across a face"
        return None
    member.vmin = float((low[:, 1] - shift[:, 1]).min())
    member.vmax = float((high[:, 1] - shift[:, 1]).max())
    member.band = rules.trim_band(member.vmin, member.vmax, member.size[1])
    if member.band is None:
        return "repeats its picture more than once across its height"
    return None


# Finds the members of one mode: materials whose every user the mode takes, with the reason for every material it
# leaves out. wanted(obj) says whether an object is taken.
def find_members(ctx, mode, wanted, skipped):
    infos = ctx.state["materials"]
    users = users_of_materials(ctx)
    bases = {info.get("base") for info in infos.values() if info.get("base")}
    translucent = set((ctx.params.get("shaping") or {}).get("translucent_slots") or [])
    cache = {}
    members = []
    for final in sorted(infos):
        info = infos[final]
        material = info["material"]
        mine = users.get(material.name, [])
        if not mine or not all(wanted(obj) for obj in mine):
            continue
        reason = None
        if info.get("base") or final in bases or material.get(BASE_PROPERTY):
            reason = "is a part slot"
        elif final in translucent:
            reason = "is see-through"
        if reason is None:
            nodes, reason = picture_nodes(material) if material.node_tree else (None, "has no nodes")
        if reason is None:
            size, reason = picture_size(nodes)
        if reason is None:
            signature, reason = material_signature(material)
        if reason is not None:
            skipped.append({"material": final, "reason": reason})
            continue
        member = Member(final, info, nodes, size, signature)
        member.users = unique_objects(mine)
        reason = read_faces(member, mode, cache)
        if reason is not None:
            skipped.append({"material": final, "reason": reason})
            continue
        members.append(member)
    return members


# Returns the objects once each, in order.
def unique_objects(objects):
    found = []
    for obj in objects:
        if obj not in found:
            found.append(obj)
    return found


# Decodes a picture exactly as its file holds it: an array of (height, width, channels) whole numbers, first row on
# top. Raises OSError when it cannot be decoded that way.
def decode_picture(path):
    info = texture_kinds.png_info(path) if path.lower().endswith(".png") else None
    decoded = textures.decode({"source": path}, info)
    if decoded is None:
        raise OSError("%s could not be read" % os.path.basename(path))
    return decoded[0]


# Writes one page of one channel of a group and returns its file. build(page, picture, member) puts a member's
# picture on the page.
def write_page(folder, name, width, height, members, label, blit):
    pictures = [decode_picture(member.nodes[label][1]) for member in members]
    channels, bits = rules.page_format(pictures)
    normal = [rules.normalise(picture, channels, bits) for picture in pictures]
    page = rules.empty_page(width, height, channels, bits, normal[0])
    for member, picture in zip(members, normal):
        blit(page, picture, member)
    path = os.path.join(folder, name)
    texture_kinds.write_samples(path, page, [])
    return path.replace("\\", "/")


# Loads a written page as an image with the colour space and alpha mode of the picture it replaces.
def load_page(path, like):
    image = bpy.data.images.load(path, check_existing=False)
    image.colorspace_settings.name = like.colorspace_settings.name
    image.alpha_mode = like.alpha_mode
    return image


# Returns the shared name stem each picture of a member wanted, so the materials file finds the page that now holds it.
def wanted_stems(ctx, member):
    prefix = ctx.state["profile"].texture_prefix
    stems = set()
    for _label, (node, path) in member.nodes.items():
        stems.add(textures.stem_for(member.info.get("base") or member.final, member.info, node, path, prefix))
    return stems


# Moves the UVs of every object that shows a member of a placed page and merges the slots of its members into the
# page's carrier material. place_uv(member, uv, starts, counts, shift) returns the new corner UVs of a member's faces.
def move_objects(placed, mode, place_uv):
    carrier_of = {member.material.name: carrier.material for carrier, members in placed for member in members}
    member_of = {member.material.name: member for _carrier, members in placed for member in members}
    objects = []
    for _carrier, members in placed:
        for member in members:
            for obj in member.users:
                if obj not in objects:
                    objects.append(obj)
    for obj in sorted(objects, key=lambda o: o.name):
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        mesh = obj.data
        by_layer = {}
        for index, material in enumerate(mesh.materials):
            if material is None or material.name not in carrier_of:
                continue
            by_layer.setdefault(uv_name_of(material), []).append((index, member_of[material.name]))
        for layer_name, entries in by_layer.items():
            layer = uv_layer_of(mesh, layer_name)
            arrays = mesh_arrays(mesh, layer)
            uv = arrays["uv"].copy()
            low, high, shift = rules.face_ranges(uv, arrays["starts"])
            for index, member in entries:
                faces = np.nonzero(arrays["slots"] == index)[0]
                if not len(faces):
                    continue
                corners = np.concatenate([np.arange(arrays["starts"][f], arrays["starts"][f] + arrays["counts"][f])
                                          for f in faces])
                counts = arrays["counts"][faces]
                local_starts = np.concatenate([[0], np.cumsum(counts)[:-1]])
                uv[corners] = place_uv(member, uv[corners], local_starts, counts, shift[faces])
            layer.uv.foreach_set("vector", uv.reshape(-1))
        merge_slots(mesh, carrier_of)
        mesh.update()


# Points every slot of a mesh that holds a merged material at that material's carrier, and drops a slot whose carrier
# is already in an earlier slot, with its faces going to that one.
def merge_slots(mesh, carrier_of):
    materials = list(mesh.materials)
    wanted = [carrier_of.get(m.name, m) if m is not None else None for m in materials]
    targets = []
    for index, material in enumerate(wanted):
        first = next((i for i in range(index) if wanted[i] is material and material is not None), index)
        targets.append(first)
    count = len(mesh.polygons)
    if count:
        slots = np.zeros(count, dtype=np.int64)
        mesh.polygons.foreach_get("material_index", slots)
        mesh.polygons.foreach_set("material_index", np.asarray(targets, dtype=np.int64)[slots].astype(np.int32))
    for index, material in enumerate(wanted):
        if targets[index] == index and mesh.materials[index] is not material:
            mesh.materials[index] = material
    for index in sorted((i for i, t in enumerate(targets) if t != i), reverse=True):
        mesh.materials.pop(index=index)


# Puts the pages on a carrier: every picture node of it shows the page of its label.
def apply_pages(carrier, files):
    for label, path in files.items():
        node, _source = carrier.nodes[label]
        node.image = load_page(path, node.image)


# Returns the groups of members that may share pages. A group holds materials with the same print; a trim sheet group
# also needs one picture width, since a sheet repeats along U exactly as its pictures did.
def group_members(members, mode):
    groups = {}
    for member in members:
        key = (member.signature, member.size[0]) if mode == "trim" else (member.signature,)
        groups.setdefault(key, []).append(member)
    return [sorted(group, key=lambda m: m.final) for _key, group in sorted(groups.items(), key=lambda i: i[1][0].final)]


# Lays the members of one group out on pages: sets each member's page size and place, and returns the pages as lists
# of members. An atlas packs padded rectangles; a trim sheet stacks bands of the one width.
def lay_out(group, mode, pad=rules.ATLAS_PAD):
    by_name = {member.final: member for member in group}
    pages = []
    if mode == "atlas":
        sizes = [(m.final, m.size[0] + 2 * pad, m.size[1] + 2 * pad) for m in group]
        for page in rules.pack_rects(sizes, rules.MAX_PAGE):
            members = []
            for name, place in sorted(page["places"].items()):
                member = by_name[name]
                member.place = place
                member.pad = pad
                member.page = (page["width"], page["height"])
                members.append(member)
            pages.append(members)
    else:
        rows = [(m.final, m.band[1] + 2 * rules.TRIM_PAD) for m in group]
        for sheet in rules.stack_rows(rows, rules.MAX_PAGE):
            members = []
            for name, place in sorted(sheet["places"].items(), key=lambda item: item[1]):
                member = by_name[name]
                member.place = place
                member.page = (group[0].size[0], sheet["height"])
                members.append(member)
            pages.append(members)
    return pages


# Returns the pixels the pictures of the members take in an engine on their own: each side rounded up to a power of
# two, as an engine keeps a texture with its smaller copies.
def separate_pixels(members):
    return sum(rules.pow2_up(member.size[0]) * rules.pow2_up(member.size[1]) for member in members)


# Returns the pages of a group that do not cost memory, as lists of members, and says why the others were left out. An
# atlas is tried with the full edge padding first, then with a thin one; a page or sheet that still holds more pixels
# than the separate pictures it replaces is not made, and its pictures stay separate.
def lay_out_saving(group, mode, skipped):
    tries = (rules.ATLAS_PAD, rules.THIN_PAD) if mode == "atlas" else (None,)
    kept = []
    for pad in tries:
        pages = lay_out(group, mode, pad) if pad is not None else lay_out(group, mode)
        kept = [members for members in pages if len(members) >= 2 and members[0].page[0] * members[0].page[1]
                <= separate_pixels(members)]
        if len(kept) == sum(1 for members in pages if len(members) >= 2):
            break
    placed = {m.final for members in kept for m in members}
    alone = {members[0].final for members in pages if len(members) == 1}
    for member in group:
        if member.final in alone:
            skipped.append({"material": member.final, "reason": "is alone on its page"})
        elif member.final not in placed:
            skipped.append({"material": member.final, "reason": REASON_MEMORY})
    return kept


# Puts one member's picture on a page of its mode.
def blit_member(mode):
    if mode == "atlas":
        return lambda page, picture, member: rules.blit_atlas(page, picture, member.place, member.pad)
    return lambda page, picture, member: rules.blit_band(page, picture, member.place, member.band[0], member.band[1])


# Returns the new corner UVs of a member's faces on its page.
def place_uv(mode):
    if mode == "atlas":
        return lambda member, uv, starts, counts, shift: rules.atlas_uv(
            uv, starts, counts, shift, member.size, member.place, member.page, member.pad)
    return lambda member, uv, starts, counts, shift: rules.trim_uv(
        uv, counts, shift, member.size[1], member.band[0], member.band[1], member.place, member.page[1])


# Runs one mode on the objects wanted(obj) takes: finds the materials that may share pages, writes the pages into a
# scratch folder, puts each page on the first material of its members, moves the UVs and slots of every object that
# shows the others, and takes the merged materials out of the export's list. The textures step then copies the pages
# like any other picture, and the stems the merged materials wanted are kept for the materials file. Returns the
# report of the mode, also kept in ctx.state["sheet_reports"].
def process(ctx, mode, wanted):
    skipped = []
    infos = ctx.state["materials"]
    report = {"mode": mode, "pages": [], "skipped": skipped, "materials_before": len(infos),
              "materials_after": len(infos), "pictures_before": 0, "pictures_after": 0, "pixels_before": 0,
              "pixels_after": 0}
    ctx.state.setdefault("sheet_reports", {})[mode] = report
    members = find_members(ctx, mode, wanted, skipped)
    folder = scratch_folder(ctx)
    placed = []
    files_of = {}
    blit = blit_member(mode)
    number = 0
    for group in group_members(members, mode):
        if len(group) < 2:
            skipped.append({"material": group[0].final, "reason": "is the only one of its kind"})
            continue
        for page_members in lay_out_saving(group, mode, skipped):
            number += 1
            carrier = page_members[0]
            width, height = carrier.page
            files = {}
            for label in sorted(carrier.nodes):
                name = "%s%d_%s.png" % (mode, number, label_part(label))
                files[label] = write_page(folder, name, width, height, page_members, label, blit)
            placed.append((carrier, page_members))
            files_of[id(carrier)] = files
    if not placed:
        return report
    wanted_stems_by_path = ctx.state.setdefault("sheet_wanted", {})
    for carrier, page_members in placed:
        stems = set()
        for member in page_members:
            stems |= wanted_stems(ctx, member)
            report["pictures_before"] += len(member.nodes)
            report["pixels_before"] += member.size[0] * member.size[1] * len(member.nodes)
        for path in files_of[id(carrier)].values():
            wanted_stems_by_path[textures.normal_path(path)] = stems
    move_objects(placed, mode, place_uv(mode))
    for carrier, page_members in placed:
        apply_pages(carrier, files_of[id(carrier)])
        for member in page_members[1:]:
            infos.pop(member.final, None)
        first = next(iter(files_of[id(carrier)].values()))
        width, height = texture_budget.image_size(first)
        report["pages"].append({"carrier": carrier.final, "members": [m.final for m in page_members],
                                "width": width, "height": height,
                                "files": sorted(os.path.basename(p) for p in files_of[id(carrier)].values())})
        report["pictures_after"] += len(files_of[id(carrier)])
        report["pixels_after"] += width * height * len(files_of[id(carrier)])
    report["materials_after"] = len(infos)
    return report


# Returns a label as a file name part.
def label_part(label):
    return "".join(ch if ch.isalnum() else "_" for ch in label)
