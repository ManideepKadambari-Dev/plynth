import contextlib
import json
import math
import os
import struct
from array import array

from . import assembly, blueprint_plan, facts, library_manifest, link_bundle, ue

# The first send of a building shows it before the furniture is made: each library mesh that is not in the project yet is
# a plain box of the real one's size, at the real one's path, and the job right after this one builds the real mesh in its
# place. The source tag of a box never equals the hash of a mesh, so every later send of any building builds the real one.
MARK = "stand-in-1:"
# The engine's own plain material, so a box leaves nothing behind in the project.
MATERIAL = "/Engine/BasicShapes/BasicShapeMaterial"
# The steps a send with boxes leaves to the job after it.
LATER_STEPS = ("slot_audit", "shader_budget", "packed_level", "cleanup")
# What the waiting work costs, measured on first sends of a house and a tower, and the least that is worth a second job.
PICTURE_SECONDS = 0.06
MILLION_TRIANGLES_SECONDS = 1.1
WORTH_SECONDS = 10.0
# No side of a box is thinner than this, in metres, or its faces would fall together.
THINNEST = 0.001
# The memory a mesh shown in the open level keeps while it is built, for each triangle.
HELD_BYTES = 256


# Returns the package paths of the library meshes that are boxes in this send.
def paths(ctx):
    return getattr(ctx, "stand_ins", None) or {}


# True when every mesh of a library asset is a box in this send, so its materials and pictures wait too.
def item_waits(ctx, item):
    waiting = paths(ctx)
    folder = ctx.library_assets_folder + "/" + library_manifest.pascal(item["id"]) + "/"
    return bool(waiting) and all(folder + mesh["name"] in waiting for mesh in item["meshes"])


# True for a step that the job after this one does.
def step_waits(ctx, name):
    return bool(paths(ctx)) and name in LATER_STEPS


# True when the asset at a path is a box and not the real mesh.
def is_stand_in(path):
    return (facts.book().tag(path, ue.TAG_SOURCE) or "").startswith(MARK)


# Returns the library meshes that can be boxes for now, as package path to the bundle's entry, and the seconds the real
# ones would take. Only furniture counts: a library asset used as a door, a window or any other part of the building is
# built for real, since a box would close its opening.
def plan(ctx):
    if not ctx.send_parts() or ue.exists(ctx.content_path + "/" + blueprint_plan.blueprint_name(ctx.building)):
        return {}, 0.0
    bundle_file = link_bundle.bundle_path(ctx)
    assembly_file = assembly.assembly_path(ctx)
    if bundle_file is None or assembly_file is None or ctx.job["library"] is None:
        return {}, 0.0
    library = library_manifest.read(ctx.source(ctx.job["library"]["manifest_file"]))
    bundle = link_bundle.read_bundle(ctx, bundle_file)
    if bundle is None:
        return {}, 0.0
    fixed = building_parts(ctx, assembly.read(assembly_file))
    kinds = assembly.library_kinds(ctx)
    found, folders = {}, []
    for item in library["assets"]:
        if kinds.get(item["id"]) not in assembly.PROP_KINDS:
            continue
        mine = {}
        for _, _, mesh in link_bundle.library_meshes(ctx, bundle, [item]):
            path = link_bundle.library_path(ctx, mesh)
            if path not in fixed and filled(mesh) and (not ue.exists(path) or is_stand_in(path)):
                mine[path] = mesh
        found.update(mine)
        if len(mine) == len(item["meshes"]):
            folders.append(library_manifest.norm(item["folder"]) + os.sep)
    pictures = sum(1 for texture in library["textures"] if library_manifest.norm(texture["file"]).startswith(tuple(folders)))
    triangles = sum(int(mesh.get("triangles") or 0) for mesh in found.values())
    return found, pictures * PICTURE_SECONDS + triangles / 1e6 * MILLION_TRIANGLES_SECONDS


# Returns the package paths of the library meshes that the building uses as something else than furniture.
def building_parts(ctx, doc):
    meshes = dict((mesh["id"], mesh) for mesh in doc["meshes"] if mesh["role"] == "library")
    found = set()
    for component in doc["components"]:
        if component["kind"] in ("mesh", "instanced") and component.get("group") == "props":
            continue
        for key in ("mesh", "leaf_mesh"):
            mesh = meshes.get(component.get(key))
            if mesh is not None:
                found.add(assembly.native_library_path(ctx, mesh, component.get("tags") or []))
    return found


# True when a mesh has a slot with triangles.
def filled(mesh):
    return any(count > 0 for _, count in mesh.get("submeshes") or [])


# Returns the lowest and highest corner of a mesh in its file's metres: from the header of the GLB, which gives them for
# every list of points, else from the points themselves. None when neither can be read.
def bounds(filename, stream):
    with open(filename, "rb") as handle:
        box = header_bounds(handle, stream["offset"])
        if box is None:
            handle.seek(stream["offset"])
            points = array("f")
            points.frombytes(handle.read(stream["length"]))
            if len(points) < 3:
                return None
            box = [min(points[axis::3]) for axis in range(3)], [max(points[axis::3]) for axis in range(3)]
    low, high = ([float(value) for value in corner] for corner in box)
    if not all(math.isfinite(value) for value in low + high) or any(a > b for a, b in zip(low, high)):
        return None
    return low, high


# Returns the corners a GLB's header gives the list of points at a place in the file, or None.
def header_bounds(handle, offset):
    head = handle.read(20)
    if len(head) < 20 or head[:4] != b"glTF" or head[16:20] != b"JSON":
        return None
    length = struct.unpack("<I", head[12:16])[0]
    try:
        doc = json.loads(handle.read(length).decode("utf-8"))
        views = doc["bufferViews"]
        for accessor in doc["accessors"]:
            place = 28 + length + views[accessor["bufferView"]].get("byteOffset", 0) + accessor.get("byteOffset", 0)
            if place == offset and accessor.get("type") == "VEC3" and len(accessor.get("min") or []) == 3 \
                    and len(accessor.get("max") or []) == 3:
                return accessor["min"], accessor["max"]
    except (KeyError, IndexError, TypeError, ValueError):
        pass
    return None


# Returns a box as its points, normals, texture coordinates and triangles, each triangle facing out.
def box_mesh(low, high):
    low, high = list(low), list(high)
    for axis in range(3):
        short = THINNEST - (high[axis] - low[axis])
        if short > 0.0:
            low[axis] -= short / 2.0
            high[axis] += short / 2.0
    points, normals, uvs, triangles = [], [], [], []
    for axis in range(3):
        for side, corner in ((1.0, high), (-1.0, low)):
            one, two = ((axis + 1) % 3, (axis + 2) % 3) if side > 0 else ((axis + 2) % 3, (axis + 1) % 3)
            first = len(points) // 3
            for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
                point = [0.0, 0.0, 0.0]
                point[axis] = corner[axis]
                point[one] = high[one] if u else low[one]
                point[two] = high[two] if v else low[two]
                normal = [0.0, 0.0, 0.0]
                normal[axis] = side
                points += point
                normals += normal
                uvs += [float(u), float(v)]
            triangles += [(first, first + 1, first + 2), (first, first + 2, first + 3)]
    return points, normals, uvs, triangles


# Shares the triangles of a box among the slots the real mesh fills, so a box has the same slots and the same parts in the
# same order as the real mesh, and nothing about them changes when that takes its place. Returns (indices, submeshes).
def share_out(triangles, submeshes):
    used = [index for index, (_, count) in enumerate(submeshes) if count > 0]
    lists = dict((index, []) for index in used)
    for number in range(max(len(triangles), len(used))):
        lists[used[number % len(used)]] += triangles[number % len(triangles)]
    indices, ranges = [], []
    for index in range(len(submeshes)):
        mine = lists.get(index, [])
        ranges.append([len(indices), len(mine)])
        indices += mine
    return indices, ranges


# Returns the bundle entry of a box for a mesh of the real bundle, and adds its numbers to the data of the box file.
# None when the size of the real mesh cannot be read.
def box_entry(bundle_file, mesh, file, data):
    points = next((stream for stream in mesh["streams"] if stream["name"] == "position"), None)
    if points is None:
        return None
    try:
        box = bounds(os.path.join(os.path.dirname(bundle_file), mesh["file"]), points)
    except OSError:
        return None
    if box is None:
        return None
    place, normals, uvs, triangles = box_mesh(*box)
    indices, submeshes = share_out(triangles, mesh["submeshes"])
    streams = []
    for name, kind, parts, code, values in (("position", "f32x3", 3, "f", place), ("normal", "f32x3", 3, "f", normals),
                                            ("uv0", "f32x2", 2, "f", uvs), ("index", "u32", 1, "I", indices)):
        packed = struct.pack("<%d%s" % (len(values), code), *values)
        streams.append({"name": name, "offset": len(data), "length": len(packed), "count": len(values) // parts, "type": kind})
        data += packed
    return {"id": mesh["id"], "hash": MARK + str(mesh["hash"]), "asset": mesh["asset"], "folder": mesh["folder"], "file": file,
            "streams": streams, "slots": list(mesh["slots"]), "submeshes": submeshes, "vertices": len(place) // 3,
            "triangles": len(indices) // 3, "translucent": False, "lods": 0, "library": mesh["library"],
            "collision": "none" if mesh["collision"] == "none" else "box"}


# Has the plugin build the boxes of some library meshes, given as package path to bundle entry, and returns those that are
# there. A mesh without a box is built for real in this job.
def build(ctx, wanted):
    library = link_bundle.plugin_library()
    plain = ue.load(MATERIAL)
    if library is None or plain is None or not hasattr(library, "set_next_materials"):
        return {}
    source = link_bundle.bundle_path(ctx)
    bundle = link_bundle.read_bundle(ctx, source)
    stem = source[:-len("_link.json")] + "_standin"
    data = bytearray()
    entries = {}
    for path, mesh in wanted.items():
        entry = box_entry(source, mesh, os.path.basename(stem) + ".bin", data)
        if entry is not None:
            entries[path] = entry
    if not entries:
        return {}
    small = dict(bundle, meshes=list(entries.values()), textures=[],
                 settings=dict(bundle["settings"], nanite=False, distance_fields=False))
    link = stem + "_link.json"
    try:
        with open(stem + ".bin", "wb") as handle:
            handle.write(data)
        with open(link, "w", encoding="utf-8") as handle:
            json.dump(small, handle)
        slots = [(path, slot) for path, entry in entries.items() for slot in entry["slots"]]
        library.set_next_materials([path for path, _ in slots], [slot for _, slot in slots], [plain] * len(slots))
        result = link_bundle.run_plugin(link, [entry["id"] for entry in entries.values()], False) or {}
    finally:
        for name in (stem + ".bin", link, link_bundle.result_file(link)):
            try:
                os.remove(name)
            except OSError:
                pass
    made = set(mesh.get("id") for mesh in result.get("meshes", []) if mesh.get("state") in ("built", "cached"))
    return dict((path, wanted[path]) for path, entry in entries.items() if entry["id"] in made)


# Takes the plain material off the boxes among some library meshes that are about to be built for real, so the real mesh
# gets the materials a new one gets. A material the user put on a box stays.
def clear(found):
    for path in found:
        if not is_stand_in(path):
            continue
        mesh = ue.load(path)
        slots = ue.try_get(mesh, "static_materials", []) or []
        plain = [(index, None) for index, slot in enumerate(slots) if is_plain(ue.try_get(slot, "material_interface"))]
        facts.book().change(path)
        if plain and not link_bundle.set_materials(mesh, plain):
            for index, _ in plain:
                mesh.set_material(index, None)


# True for the plain material of the boxes.
def is_plain(material):
    return material is not None and ue.package_path(material.get_path_name()) == MATERIAL


# Closes the open level while real meshes take the place of boxes, when this PC lacks the memory to hold them all at once:
# a mesh the level shows cannot be let go after it is built. A level with unsaved changes stays open. It opens again after.
@contextlib.contextmanager
def room(ctx):
    from .steps import starter_level

    left = None
    bundle_file = link_bundle.bundle_path(ctx)
    library = link_bundle.plugin_library()
    if bundle_file is not None and library is not None and ctx.library is not None:
        bundle = link_bundle.read_bundle(ctx, bundle_file) or {}
        boxes = [mesh for _, _, mesh in link_bundle.library_meshes(ctx, bundle, ctx.library["assets"])
                 if link_bundle.library_path(ctx, mesh) not in paths(ctx) and is_stand_in(link_bundle.library_path(ctx, mesh))]
        triangles = sum(int(mesh.get("triangles") or 0) for mesh in boxes)
        if boxes and not library.wait_for_memory(triangles * HELD_BYTES):
            left = starter_level.close_level()
            if left:
                ue.log("closed %s while the furniture is built, as the memory is short" % left)
                link_bundle.release_memory("/Game/Plynth")
    try:
        yield
    finally:
        if left:
            starter_level.open_level(left)
