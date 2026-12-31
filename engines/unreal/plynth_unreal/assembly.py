import json
import math
import os
import re

import unreal

from . import blueprint_plan as bp
from . import game_classes as gc
from . import components, ies_profiles, jobfile, kit_shared, link_bundle, looks, mesh_settings, openings_near, placements_file, project_settings, ue, user_slots
from .errors import LinkError
from .materials_file import description_of
from .parameters import CUSTOM_DATA_DEFAULT

ASSEMBLY_FORMAT = "plynth-export-assembly"
ASSEMBLY_VERSION = 1
CM = 100.0
KIT_PREFIX = "kit:"
ASSET_NAME = re.compile(r"^[A-Za-z0-9_-]+$")
FOLDER = re.compile(r"^[A-Za-z0-9_/-]*$")
# The light reach of a light without its own radius, in metres.
DEFAULT_RADIUS_M = 6.0
# The name of the component that holds the far version of the building.
FAR_NAME = "FarVersion"
# The HLOD layer Plynth makes when the send has a far version and the job names no layer: it places each far
# version as an instance, so streamed out buildings show their far version. It lives with Plynth's shared classes.
FAR_HLOD_LAYER = "/Game/Plynth/Classes/HLOD_Plynth_Far"
# The parent of Plynth's far layer (issue 269): beyond the far layer's loading range, one simplified mesh per cell
# with baked textures stands for all the far versions in it.
FAR_HLOD_PARENT_LAYER = "/Game/Plynth/Classes/HLOD_Plynth_Far1"
# The size classes of props without a cull distance of their own when the project's budget gives none: largest side
# and distance in metres (core BudgetChoices.h, kCullDefaults). Bigger props are never culled.
DEFAULT_CULL_CLASSES = ({"name": "tiny", "max_side": 0.15, "distance": 10.0},
                        {"name": "small", "max_side": 0.5, "distance": 25.0},
                        {"name": "medium", "max_side": 1.5, "distance": 60.0})
# The kinds of part and library asset that are props (blender cull_rules.PROP_KINDS).
PROP_KINDS = ("item", "dressing")
# Glowing pieces up to this largest side, in metres, such as bulbs and lamp shades, light their room in Lumen as an
# emissive light source.
SMALL_EMISSIVE_SIDE_M = 0.5
# Props inside the rooms up to this largest side, in metres, cast no shadow: the light they block is too small to see
# beside the room's own shadows, and each one costs a shadow draw for every light that reaches it.
SMALL_SHADOW_SIDE_M = 0.5
# Props up to this largest side, in metres, stay out of Lumen's distance fields, and props up to the tiny cull class's
# side have no collision (issue 274).
DISTANCE_FIELD_SIDE_M = 0.5
NO_COLLISION_SIDE_M = 0.15
# How far a light shines before it fades out, in metres, when the job gives no light distance (core ExportGroups.h,
# kDefaultLightDistance). Lights outside the rooms reach twice as far. The last quarter of the distance fades.
DEFAULT_LIGHT_DISTANCE_M = 40.0
OUTSIDE_LIGHT_FACTOR = 2.0
LIGHT_FADE_SHARE = 0.25
# The keys a mesh component's values may differ in and still join another component of the same mesh as instances.
PLACE_KEYS = ("transform", "instances", "instance_data")


# Returns the send groups a job carries: every group unless the job sends only some.
def groups_of(job):
    send = job.get("send", "all")
    if isinstance(send, dict):
        return set(name for name in bp.SEND_GROUPS if send.get(name, True))
    if send == "shell":
        return {"shell"}
    if send == "parts":
        return {"openings", "props"}
    return set(bp.SEND_GROUPS)


# Returns the route the job asks for, "blueprint" when it names none.
def route_of(job):
    found = job.get("blueprint")
    if isinstance(found, dict) and isinstance(found.get("route"), str):
        return found["route"]
    return "blueprint"


# Returns the user's class path for doors, windows or lights from the job, or None for Plynth's own.
def user_class(job, kind):
    found = job.get("blueprint")
    classes = found.get("classes") if isinstance(found, dict) else None
    value = classes.get(kind) if isinstance(classes, dict) else None
    return value if isinstance(value, str) and value.startswith("/") else None


# Reads the assembly file (schema/export-assembly.schema.json) and checks the parts this script uses. Raises
# bad_job when it is not one.
def read(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            doc = json.load(handle)
    except (OSError, ValueError) as error:
        raise LinkError("bad_job", "The assembly file %s could not be read: %s" % (path, error))
    validate(doc)
    return doc


# Raises the error a broken assembly file gets.
def fail(where, what):
    raise LinkError("bad_job", "The assembly file is not valid: %s %s." % (where, what))


# Checks the assembly document.
def validate(doc):
    if not isinstance(doc, dict):
        fail("the file", "is not an object")
    if doc.get("format") != ASSEMBLY_FORMAT:
        fail("format", "is not %s" % ASSEMBLY_FORMAT)
    if isinstance(doc.get("version"), bool) or doc.get("version") != ASSEMBLY_VERSION:
        fail("version", "is not %d" % ASSEMBLY_VERSION)
    for key in ("meshes", "components"):
        if not isinstance(doc.get(key), list):
            fail(key, "is not a list")
    ids = set()
    for index, mesh in enumerate(doc["meshes"]):
        where = "meshes[%d]" % index
        if not isinstance(mesh, dict):
            fail(where, "is not an object")
        for key in ("id", "asset", "folder", "role"):
            if not isinstance(mesh.get(key), str):
                fail(where, "has no %s" % key)
        if not ASSET_NAME.match(mesh["asset"]) or not FOLDER.match(mesh["folder"]) or ".." in mesh["folder"]:
            fail(where, "names an asset or folder that is not allowed")
        ids.add(mesh["id"])
    for index, component in enumerate(doc["components"]):
        where = "components[%d]" % index
        if not isinstance(component, dict) or not isinstance(component.get("name"), str):
            fail(where, "has no name")
        if not isinstance(component.get("kind"), str):
            fail(where, "has no kind")
        mesh = component.get("mesh") or component.get("leaf_mesh")
        if isinstance(mesh, str) and mesh not in ids and strip_kit(mesh) not in ids:
            fail(where, "names the mesh %s that the meshes list does not have" % mesh)


# Returns a mesh id without the kit prefix, for a list that names kit pieces without it.
def strip_kit(mesh_id):
    return mesh_id[len(KIT_PREFIX):] if mesh_id.startswith(KIT_PREFIX) else mesh_id


# Returns the package path of an assembly mesh: kit pieces under the shared kit folder, the rest under the
# building's folder. places, when given, maps a mesh role to the folder this send imports that role into, or to a
# function of the mesh entry and its component's tags for library meshes, which live in the shared library.
def mesh_path(job, meshes, mesh_id, places=None, tags=()):
    mesh = meshes[mesh_id] if mesh_id in meshes else meshes[strip_kit(mesh_id)]
    place = (places or {}).get(mesh["role"])
    if callable(place):
        return place(mesh, tags)
    if place is not None:
        return place + "/" + mesh["asset"]
    kit = job.get("kit")
    if mesh["role"] == "kit" and isinstance(kit, dict) and isinstance(kit.get("content_path"), str):
        base = kit["content_path"]
    else:
        base = job["content_path"]
    folder = mesh["folder"].strip("/")
    if mesh["role"] == "kit" and folder.startswith("Kit/"):
        folder = folder[len("Kit/"):]
    asset = kit_shared.asset_name(mesh["asset"]) if mesh["role"] == "kit" else mesh["asset"]
    return "/".join(part for part in (base, folder, asset) if part)


# Returns the 4x4 matrix, row by row, of an assembly transform: location in metres, a turn about Z in degrees or
# turns about X, Y and Z in degrees applied in that order, and a scale.
def matrix_of(t):
    t = t or {}
    location = list(t.get("location") or [0.0, 0.0, 0.0])
    scale = list(t.get("scale") or [1.0, 1.0, 1.0])
    turns = t.get("rotation")
    if not isinstance(turns, list) or len(turns) != 3:
        turns = [0.0, 0.0, float(t.get("rotation_z_degrees") or 0.0)]
    rx, ry, rz = [math.radians(float(value)) for value in turns]
    cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
    rows = [[cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx],
            [sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx],
            [-sy, cy * sx, cy * cx]]
    out = []
    for r in range(3):
        out += [rows[r][c] * float(scale[c]) for c in range(3)] + [float(location[r])]
    return out + [0.0, 0.0, 0.0, 1.0]


# Returns an assembly transform in Unreal's units, in the form blueprint_plan.transform gives.
def unreal_transform(t):
    location, rotation, scale = placements_file.to_unreal(matrix_of(t))
    return bp.transform(location, rotation, scale)


# Returns the planned components of an assembly document, and the moving pieces that need a Blueprint of their
# own: (specs, pieces). Doors and windows are child actors of Plynth's door and window classes, or of the user's
# own classes, with the leaf mesh and the rooms set on each copy, so no piece needs a Blueprint of its own and the
# list of pieces is empty. Lights are light components that the building's light switch drives, or child actors
# of the user's own light class.
def from_assembly(job, doc, building, places=None):
    meshes = dict((mesh["id"], mesh) for mesh in doc["meshes"])

    # Returns the package path of a component's mesh.
    def path_of(component, key="mesh"):
        return mesh_path(job, meshes, component[key], places, component.get("tags") or [])

    # Returns the slot names of a component's mesh, which its materials follow.
    def slots_of(component):
        mesh = meshes.get(component["mesh"]) or meshes.get(strip_kit(component["mesh"])) or {}
        return [str(name) for name in mesh.get("slots") or []]

    specs = []
    pieces = []
    for component in doc["components"]:
        kind = component["kind"]
        group = component.get("group") or "shell"
        tags = [str(tag) for tag in component.get("tags") or []]
        where = unreal_transform(component.get("transform"))
        materials = [str(key) for key in component.get("materials") or []]
        if kind == "mesh":
            specs.append(with_custom_data(bp.spec(component["name"], "mesh", group, transform=where, tags=tags,
                                                  materials=materials, slots=slots_of(component),
                                                  mesh=path_of(component)), component))
        elif kind == "instanced":
            listed = component.get("instances") or []
            instances = [unreal_transform(item.get("transform")) for item in listed]
            made = with_custom_data(bp.spec(component["name"], "instanced", group, tags=tags, materials=materials,
                                            slots=slots_of(component), mesh=path_of(component), instances=instances),
                                    component)
            if any(item.get("custom_data") for item in listed):
                made["values"]["instance_data"] = [instance_data(item.get("custom_data")) for item in listed]
            specs.append(made)
        elif kind in ("door", "window"):
            chosen = user_class(job, kind)
            leaf = path_of(component, "leaf_mesh") if component.get("leaf_mesh") else None
            if chosen is None and leaf is None:
                continue
            hinge = component.get("hinge")
            if isinstance(hinge, list) and len(hinge) == 3:
                where = bp.transform(placements_file_vector(hinge), where["rotation"], where["scale"])
            specs.append(bp.spec(component["name"], "child", group, transform=where, tags=tags,
                                 actor_class=chosen or gc.class_path(kind),
                                 data=gc.opening_data(leaf, component.get("open_angle") or 90.0,
                                                      component.get("opening"), tags)))
        elif kind == "light":
            chosen = user_class(job, "light")
            light = light_spec(component, group, where, tags)
            specs.append(gc.user_light_spec(light, chosen) if chosen else light)
        elif kind == "spline":
            points = [placements_file_vector(point) for point in component.get("points") or []]
            specs.append(bp.spec(component["name"], "spline", group, transform=where, tags=tags,
                                 points=[bp.rounded(point) for point in points],
                                 closed=bool(component.get("closed", True))))
        elif kind == "marker":
            specs.append(bp.spec(component["name"], "marker", group, transform=where, tags=tags))
        else:
            raise LinkError("bad_job", "The assembly file has a component %s of the kind %s, which this version "
                            "does not know. Update the Plynth script in Unreal." % (component["name"], kind))
    if any(item["kind"] == "light" for item in specs):
        specs.append(gc.switch_spec())
    return specs, pieces


# Returns a spec with the component's own custom data (issue 245) when the assembly gives it one. It wins over the
# Blueprint's variation of the job.
def with_custom_data(item, component):
    data = component.get("custom_data")
    if isinstance(data, list) and data:
        item["values"]["custom_data"] = bp.rounded(data)
    return item


# Returns the per instance custom data of one instance (issue 245), filled up to the variation's six numbers with the
# defaults, so every instance of a component has the same count.
def instance_data(data):
    found = list(data or [])[:len(CUSTOM_DATA_DEFAULT)]
    return bp.rounded(found + list(CUSTOM_DATA_DEFAULT[len(found):]))


# Returns a point of the building's frame (metres, Z up) in Unreal's centimetres with Y mirrored.
def placements_file_vector(point):
    return [float(point[0]) * CM, -float(point[1]) * CM, float(point[2]) * CM]


# Returns the spec of a light component of the assembly. Lights shine along their own X axis in Unreal.
def light_spec(component, group, where, tags):
    light = component.get("light")
    color = component.get("color") or [1.0, 1.0, 1.0]
    radius = component.get("radius")
    values = {"light": light, "transform": where, "tags": tags, "lumens": float(component.get("intensity_lm") or 0.0),
              "color": bp.rounded(color),
              "radius": round(float(radius if radius is not None else DEFAULT_RADIUS_M) * CM, 2),
              "shadows": bool(component.get("cast_shadows", True))}
    if light == "spot":
        cone = component.get("cone_angles")
        if isinstance(cone, list) and len(cone) == 2:
            values["inner"] = float(cone[0])
            values["outer"] = float(cone[1])
        else:
            outer = float(component.get("outer_angle") or 40.0)
            values["outer"] = outer
            values["inner"] = float(component.get("inner_angle") or outer * 0.7)
    if light == "rect":
        size = component.get("rect_size") or component.get("size") or [0.5, 0.5]
        values["width"] = round(float(size[0]) * CM, 2)
        values["height"] = round(float(size[1]) * CM, 2)
    else:
        # Issue 294: the size of a lamp's bulb, left out for a light from a point so its fingerprint stays the same.
        for key in ("source_radius", "soft_source_radius", "source_length"):
            size = component.get(key)
            if isinstance(size, (int, float)) and not isinstance(size, bool) and size > 0.0:
                values[key] = round(float(size) * CM, 2)
    # Issue 299: a light with an IES profile names it and its texture; one without has neither key, so older sends
    # keep their specs.
    if component.get("ies"):
        values["ies"] = str(component["ies"])
        values["ies_path"] = ies_profiles.asset_path(values["ies"])
        values["ies_brightness"] = bool(component.get("ies_brightness", False))
    return bp.spec(component["name"], "light", group, **values)


# Returns the package path of a library mesh of a native export, where the Plynth Link plugin builds it:
# Library/Assets/<AssetPascal>/<mesh name>. The asset id is in the component's Library.Asset tag, else in the mesh id
# "library:<asset>[:<variant>]"; the mesh name is the assembly's own, which is the name the library manifest lists.
def native_library_path(ctx, mesh, tags):
    from . import library_manifest

    asset = ""
    for tag in tags:
        if str(tag).startswith("Library.Asset:"):
            asset = str(tag)[len("Library.Asset:"):]
    if not asset:
        parts = str(mesh["id"]).split(":")
        asset = parts[1] if len(parts) > 1 else parts[0]
    return "%s/%s/%s" % (ctx.library_assets_folder, library_manifest.pascal(asset), mesh["asset"])


# Returns where this send's import steps put each mesh role: the building's meshes and parts in Meshes, the moving
# pieces in Openings and library meshes in the shared library, named by their Library.Asset and Library.Variant
# tags. Kit pieces keep the shared kit folder the assembly names.
def import_places(ctx):
    from .steps.part_slots import library_mesh_path

    # Returns the shared library path of a library mesh.
    def library(mesh, tags):
        if link_bundle.bundle_job(ctx.job):
            return native_library_path(ctx, mesh, tags)
        variant = ""
        for tag in tags:
            if str(tag).startswith("Library.Variant:"):
                variant = str(tag)[len("Library.Variant:"):]
        return library_mesh_path(ctx, mesh["asset"], {"variant": variant})
    return {"shell": ctx.meshes_folder, "part": ctx.meshes_folder, "far": ctx.meshes_folder,
            "exterior": ctx.meshes_folder,
            "opening": ctx.meshes_folder if link_bundle.bundle_job(ctx.job) else ctx.openings_folder, "library": library}


# Returns the cull distance in metres of each mesh of the placements file that has one, by its package path and by its
# asset name, so a component finds it whichever way the assembly names the mesh.
def cull_distances(ctx):
    found = {}
    doc = ctx.instance_doc
    if not doc:
        return found
    for mesh in doc["meshes"]:
        distance = mesh.get("cull_distance")
        if isinstance(distance, (int, float)) and not isinstance(distance, bool) and distance > 0.0:
            found[ctx.mesh_path(mesh["mesh"])] = float(distance)
            found[mesh["mesh"]] = float(distance)
    return found


# Returns the HLOD layer path the building's copies use: the job's own, or Plynth's far layer when the send has a far
# version and the copies stream with the grid but the job names no layer, else None.
def hlod_layer(ctx):
    world = (getattr(ctx, "job", None) or {}).get("world")
    world = world if isinstance(world, dict) else {}
    if world.get("hlod_layer"):
        return world["hlod_layer"]
    if getattr(ctx, "far_proxy", None) is not None and world.get("spatially_loaded", True):
        return FAR_HLOD_LAYER
    return None


# Returns True when the job has both a far version and an HLOD layer, so the far version is the one thing merged into
# the HLOD mesh.
def far_is_hlod(ctx):
    return getattr(ctx, "far_proxy", None) is not None and bool(hlod_layer(ctx))


# Returns True for the child actor of a door or window leaf: a moving piece in the openings group.
def is_leaf_child(item):
    return item["kind"] == "child" and item["group"] == "openings" and "OpenAngle" in (item["values"].get("data") or {})


# Gives the mesh components a farthest draw distance, in centimetres: the cull distance of their mesh (issue 258) or,
# for a prop without one, the distance of its size class, and, when the send made a far version of the building, that
# version's swap distance, whichever is nearer. The far version itself is added as one more component that draws only
# beyond that distance (issue 124). A door or window leaf, which is a child actor with its own class, gets the same far
# distance on the leaf of its own copy. With an HLOD layer the far version is marked as the only part that goes into
# the HLOD mesh; with an HLOD layer but no far version, the inside of the building and the props stay out of it.
def add_draw_distances(ctx, specs):
    culls = cull_distances(ctx)
    far = getattr(ctx, "far_proxy", None)
    far_cm = float(far["distance_cm"]) if far else None
    hlod = far_is_hlod(ctx)
    layer = bool(hlod_layer(ctx)) and not hlod
    for item in specs:
        if is_leaf_child(item) and far_cm:
            item["values"]["leaf_max_draw_cm"] = round(far_cm, 2)
        if hlod and item["kind"] in ("mesh", "instanced", "child"):
            item["values"]["hlod"] = False
        elif layer and item["kind"] in ("mesh", "instanced") and (bp.is_inside(item) or is_prop(ctx, item)):
            item["values"]["hlod"] = False
        if item["kind"] not in ("mesh", "instanced"):
            continue
        mesh = item["values"].get("mesh") or ""
        metres = culls.get(mesh) or culls.get(mesh.rsplit("/", 1)[-1])
        if metres is None and is_prop(ctx, item):
            metres = class_distance(ctx, largest_side(item))
        limit = metres * CM if metres else None
        if far_cm:
            limit = far_cm if limit is None else min(limit, far_cm)
        if limit:
            item["values"]["max_draw_cm"] = round(limit, 2)
    if far:
        extra = {"hlod": True} if hlod else {}
        if getattr(ctx, "static_mobility", False):
            extra["mobility"] = "static"
        # One instance, since Nanite keeps to an instance's draw distances but draws a plain mesh component at every
        # distance, which showed the far version through the doors and windows of the building up close.
        specs.append(bp.spec(FAR_NAME, "instanced", "shell", tags=["Plynth.Far"], materials=[], slots=[],
                             mesh=far["mesh"], instances=[bp.transform()], min_draw_cm=round(far_cm, 2), far=True,
                             **extra))


# Returns the cull classes of the send: the project budget's from the job, else Plynth's defaults.
def cull_classes(ctx):
    found = jobfile.cull_classes(getattr(ctx, "job", None) or {})
    return found if found is not None else DEFAULT_CULL_CLASSES


# Returns the cull distance in metres of a prop by its largest side, or None when no class holds it, its class is
# never culled or its size is not known.
def class_distance(ctx, side):
    if side is None:
        return None
    for found in cull_classes(ctx):
        if side <= float(found["max_side"]):
            distance = float(found["distance"])
            return distance if distance > 0.0 else None
    return None


# Returns the kinds of the library assets of the parts file, by asset id, read once per send.
def library_kinds(ctx):
    found = getattr(ctx, "library_kind_of", None)
    if found is not None:
        return found
    found = {}
    doc = getattr(ctx, "parts_doc", None)
    parts = (getattr(ctx, "job", None) or {}).get("parts")
    if doc is None and isinstance(parts, dict) and parts.get("placements_file"):
        filename = ctx.source(parts["placements_file"])
        if os.path.isfile(filename):
            try:
                doc = placements_file.read(filename)
            except LinkError:
                doc = None
    for mesh in (doc or {}).get("meshes") or []:
        library = mesh.get("library")
        if isinstance(library, dict) and library.get("asset"):
            found[str(library["asset"])] = mesh.get("kind")
    ctx.library_kind_of = found
    return found


# True for a mesh component that is a prop: a Plynth part of a prop kind, or a library asset of a prop kind.
def is_prop(ctx, item):
    tags = item["values"].get("tags") or []
    for tag in tags:
        if tag.startswith("Part.Kind:") and bp.PART_TAG in tags:
            return tag[len("Part.Kind:"):] in PROP_KINDS
        if tag.startswith("Library.Asset:"):
            return library_kinds(ctx).get(tag[len("Library.Asset:"):], "item") in PROP_KINDS
    return False


# Returns the largest side in metres of what a mesh component shows, its mesh's size times its largest scale, or None
# when the mesh or its size is not known.
def largest_side(item):
    values = item["values"]
    side = mesh_settings.largest_side_m(ue.load(values.get("mesh"))) if values.get("mesh") else None
    if side is None:
        return None
    places = values.get("instances") or [values.get("transform") or bp.transform()]
    scale = max([max(abs(float(n)) for n in place.get("scale") or [1.0]) for place in places] or [1.0])
    return side * scale


# Joins the mesh components that show the same mesh in the same way, with the same materials, group, tags, looks and
# distances, into one instanced component named after the first, whose instances are their places. One component
# for many copies of a piece means one draw and one culling test for all of them instead of one each, and the
# picture is the same. The far version and components with their own per instance data in only some are left alone.
def join_repeats(specs):
    groups = {}
    order = []
    for item in specs:
        key = repeat_key(item)
        if key is None:
            order.append([item])
            continue
        if key not in groups:
            groups[key] = []
            order.append(groups[key])
        groups[key].append(item)
    return [members[0] if len(members) == 1 else joined(members) for members in order]


# Returns what decides whether two mesh components can be joined, or None for one that is never joined.
def repeat_key(item):
    values = item["values"]
    if item["kind"] not in ("mesh", "instanced") or values.get("far") or not values.get("mesh"):
        return None
    if item["kind"] == "instanced" and values.get("transform") != bp.transform():
        return None
    rest = dict((name, value) for name, value in values.items() if name not in PLACE_KEYS)
    return json.dumps([item["group"], rest, "instance_data" in values], sort_keys=True)


# Returns one instanced component holding the places of every member, in order.
def joined(members):
    first = members[0]
    values = dict((name, value) for name, value in first["values"].items() if name not in PLACE_KEYS)
    instances = []
    data = []
    for item in members:
        if item["kind"] == "instanced":
            instances += list(item["values"].get("instances") or [])
            data += list(item["values"].get("instance_data") or [])
        else:
            instances.append(item["values"]["transform"])
    values["instances"] = instances
    if "instance_data" in first["values"]:
        values["instance_data"] = data
    return bp.spec(first["name"], "instanced", first["group"], **values)


# Returns True when the project draws without baked lighting, so building parts that never move can be static.
# Projects that allow baked lighting keep everything movable, so nothing ever needs a lighting build; Unreal 5.8 caches
# the shadows of movable parts that stand still too (r.Shadow.Virtual.Cache.FramesStaticThreshold), and 5.9
# does the same.
def static_lighting_off():
    return not project_settings.static_lighting_allowed()


# Gives the planned components how they draw (issue 243, the 500 building test): mesh components that never move are
# static when the project has no baked lighting; small props inside the rooms cast no shadow; small glowing pieces
# light their room in Lumen; small props skip what costs more than it shows (issue 274); every Plynth light fades out at the job's light distance, twice that for lights outside
# the rooms, 0 for no limit. A room light stays fully on at least until the windows glow on their own (the far glass
# twin or the far version), so the windows never go dark between the two at night. Door and window leaves keep their
# own classes, which move.
def add_draw_settings(ctx, specs):
    distance = (getattr(ctx, "job", None) or {}).get("light_distance", DEFAULT_LIGHT_DISTANCE_M)
    glow_from = window_glow_from_cm(ctx, specs)
    for item in specs:
        values = item["values"]
        if item["kind"] in ("mesh", "instanced"):
            if ctx.static_mobility:
                values["mobility"] = "static"
            tags = values.get("tags") or []
            if is_prop(ctx, item) and bp.OUTSIDE_TAG not in tags:
                side = largest_side(item)
                if side is not None and side <= SMALL_SHADOW_SIDE_M:
                    values["cast_shadow"] = False
            add_piece_settings(ctx, item)
            if is_emissive(ctx, item):
                side = largest_side(item)
                if side is not None and side <= SMALL_EMISSIVE_SIDE_M:
                    values["emissive_light_source"] = True
        elif item["kind"] == "light" and distance:
            outside = "Room:Outside" in (values.get("tags") or [])
            reach = float(distance) * (OUTSIDE_LIGHT_FACTOR if outside else 1.0) * CM
            fade = reach * LIGHT_FADE_SHARE
            if not outside and glow_from is not None:
                reach = max(reach, glow_from + light_offset_cm(values) + fade)
            values["max_draw_cm"] = round(reach, 2)
            values["fade_cm"] = round(fade, 2)


# Returns where, in centimetres from the building, its windows start to glow on their own at night: the far glass
# twin's distance, or the far version's when it comes first or there is no twin, or None when neither is sent. Up to
# there the windows show the real rooms, so the room lights must still be fully on.
def window_glow_from_cm(ctx, specs=()):
    found = []
    far_glass = looks.read((getattr(ctx, "job", None) or {}))["far_glass"]
    if far_glass:
        reach = max([glass_reach_m(item) for item in specs if openings_near.is_leaf_glass(item, None)] or [0.0])
        found.append((float(far_glass) + reach) * CM)
    far = getattr(ctx, "far_proxy", None)
    if far and float(far.get("distance_cm") or 0.0) > 0.0:
        found.append(float(far["distance_cm"]))
    return min(found) if found else None


# Returns how far a single mesh component goes from its own middle in metres, 0 when that is not known. Unreal measures
# draw distances from there, so the glass of a whole tower needs this much more for the same distance from its front.
def glass_reach_m(item):
    values = item["values"]
    mesh = ue.load(values.get("mesh")) if item["kind"] == "mesh" and values.get("mesh") else None
    try:
        radius = float(mesh.get_bounds().sphere_radius)
    except Exception:
        return 0.0
    scale = (values.get("transform") or {}).get("scale") or [1.0]
    return round(radius * max(abs(float(n)) for n in scale) / CM, 2)


# Returns how far a light stands from the building's origin, in centimetres.
def light_offset_cm(values):
    location = (values.get("transform") or {}).get("location") or (0.0, 0.0, 0.0)
    return math.sqrt(sum(float(part) * float(part) for part in location))


# Marks what a mesh component may skip to cost less (issue 274), with no change to the picture: small props stay out of
# Lumen's distance fields and tiny ones have no collision, unless the job turns that off. Walls, floors, ceilings,
# roofs, stairs, railings, doors and windows keep everything.
def add_piece_settings(ctx, item):
    values = item["values"]
    if values.get("far") or not values.get("mesh"):
        return
    if not is_prop(ctx, item) or not cheap_small_props(ctx):
        return
    side = largest_side(item)
    if side is not None and side <= DISTANCE_FIELD_SIDE_M:
        values["distance_field"] = False
    if side is not None and side <= NO_COLLISION_SIDE_M:
        values["collision"] = False


# True unless the job turns off the lighter settings of small props (plynth link unreal set --cheap-small-props off).
def cheap_small_props(ctx):
    return (getattr(ctx, "job", None) or {}).get("cheap_small_props", True) is not False


# The most mesh components without Nanite a building has before the send notes the project's occlusion setting. Since
# 0.6.0 the glass of every part that never moves and the panes of the still door leaves and window sashes are in the
# building's glass mesh, so what draws without Nanite is that glass (one mesh, two with the inside apart) and its far
# glass twins: at most 4. Their hardware queries cost less than the switch is worth, so only a building with more, such
# as one exported before 0.6.0, gets the note.
OCCLUSION_NOTE_MIN = 8


# True when the mesh draws with Nanite: as an earlier step of this send chose, else as the mesh is set.
def is_nanite(ctx, path):
    for found in (getattr(ctx, "nanite_wanted", None), getattr(ctx, "library_nanite", None)):
        if isinstance(found, dict) and path in found:
            return bool(found[path])
    return mesh_settings.nanite_enabled(ue.load(path)) is True


# Returns the materials file entries a mesh component shows: those of the keys it names, else those of its mesh's slots.
# Empty when the send carries no materials file.
def material_entries(ctx, item):
    doc = getattr(ctx, "doc", None)
    if not doc:
        return []
    keys = [str(key) for key in item["values"].get("materials") or [] if key]
    path = item["values"].get("mesh")
    mesh = ue.load(path) if path and not keys else None
    for slot in (ue.try_get(mesh, "static_materials", []) or []) if mesh is not None else []:
        for name in user_slots.slot_names(slot):
            key = ctx.slot_key(name)
            if key:
                keys.append(key)
                break
    return [entry for entry in doc["materials"] if entry["key"] in keys]


# Returns the library materials file entries a library mesh component shows, by the slot names of its mesh, so a lamp
# asset's glowing bulb counts as glowing (issue 290). Empty when the send carries no library.
def library_entries(ctx, item):
    docs = getattr(ctx, "library_docs", None) or []
    path = item["values"].get("mesh")
    if not docs or not path:
        return []
    mesh = ue.load(path)
    names = set()
    for slot in (ue.try_get(mesh, "static_materials", []) or []) if mesh is not None else []:
        for name in user_slots.slot_names(slot):
            names.add(str(name).lower())
    found = []
    for entry in docs:
        doc = entry.get("doc") or {}
        keys = set(slot["material"] for slot in doc.get("slots") or [] if str(slot.get("slot", "")).lower() in names)
        found += [material for material in doc.get("materials") or [] if material.get("key") in keys]
    return found


# True when a mesh component shows a material that glows: one of the building's or of a library asset.
def is_emissive(ctx, item):
    for entry in material_entries(ctx, item) + library_entries(ctx, item):
        glow = (entry.get("settings") or {}).get("emissive")
        if (isinstance(glow, dict) and float(glow.get("strength") or 0.0) > 0.0) or \
                "emission" in description_of(entry)["features"]:
            return True
    return False


# Returns the materials file keys the components of the assembly put on each mesh, by the mesh's asset name and then by
# the slot of the mesh each key goes on (None for a key past the slots the assembly lists), for the steps that set up a
# mesh before the Blueprint is planned. Empty when the job has no assembly file.
def keys_by_asset(ctx):
    path = assembly_path(ctx)
    if path is None:
        return {}
    doc = read(path)
    meshes = dict((mesh["id"], mesh) for mesh in doc["meshes"])
    found = {}
    for component in doc["components"]:
        name = component.get("mesh")
        mesh = (meshes.get(name) or meshes.get(strip_kit(name))) if isinstance(name, str) else None
        if not mesh or not mesh.get("asset"):
            continue
        slots = [str(slot) for slot in mesh.get("slots") or []]
        by_slot = found.setdefault(mesh["asset"], {})
        for index, key in enumerate(component.get("materials") or []):
            if key:
                by_slot.setdefault(slots[index] if index < len(slots) else None, set()).add(str(key))
    return found


# Returns the keys keys_by_asset gives one mesh that go on a slot the mesh has. A component puts its materials on the
# mesh's slots by name, so a key for a slot the mesh lacks, such as the glass slot of a kit piece whose glass is in the
# building's glass mesh, shows nowhere.
def keys_on_slots(by_slot, slots):
    have = set(str(slot) for slot in slots or ())
    return set(key for slot, keys in (by_slot or {}).items() if slot is None or slot in have for key in keys)


# Returns the assembly file the job names, or None for a job of the older form without one.
def assembly_path(ctx):
    name = ctx.job.get("assembly_file")
    if not isinstance(name, str) or not name:
        return None
    path = ctx.source(name)
    if not os.path.isfile(path):
        raise LinkError("bad_job", "The assembly file %s is missing." % path)
    return path


# Notes in the result how the project draws the building: static or movable parts, and when the project's shaders
# lack shader model 6, that Unreal shows the full detail fallback of every Nanite mesh instead of Nanite.
def note_drawing(ctx):
    if getattr(ctx, "result", None) is None:
        return
    ctx.result.note("Building parts that never move are %s." % (
        "static, as the project draws without baked lighting" if ctx.static_mobility else
        "movable, as the project allows baked lighting, so no lighting build is needed"))
    if mesh_settings.quality(ctx)["nanite"] and project_settings.draws_nanite() is False:
        ctx.result.note("The project's Windows shaders are shader model 5 only, so Unreal draws the fallback mesh of "
                        "every Nanite mesh, at full detail but without Nanite's speed. Add SM6 under Project Settings, "
                        "Platforms, Windows, D3D12 Targeted Shader Formats, as Unreal Engine's own templates do.")


# Notes in the result, when the project tests hidden pieces with one hardware occlusion query each (r.HZBOcclusion 0,
# Unreal's default on Windows) and the building has more than OCCLUSION_NOTE_MIN mesh components that draw without
# Nanite, how many there are, as each costs a query every frame it is in view, and the project setting that tests them
# all in one pass (issue 278). Nanite pieces never take a query. Plynth never changes the project's settings files, so
# it only says so.
def note_occlusion(ctx, specs):
    if getattr(ctx, "result", None) is None or project_settings.hzb_occlusion() != 0:
        return
    meshes = [item for item in specs if item["kind"] in ("mesh", "instanced") and item["values"].get("mesh")
              and not item["values"].get("hidden")]
    without = [item for item in meshes if not is_nanite(ctx, item["values"]["mesh"])]
    if len(without) <= OCCLUSION_NOTE_MIN:
        return
    ctx.result.note("%d of the building's %d mesh components draw without Nanite, such as glass, and the project tests "
                    "each one with its own hardware occlusion query every frame it is in view (r.HZBOcclusion 0). "
                    "r.HZBOcclusion=1 under [SystemSettings] in Config/DefaultEngine.ini tests them all in one pass "
                    "instead, with the same picture." % (len(without), len(meshes)))


# Drops from each mesh component the materials of the slots its mesh lacks, keeping the rest with their slot names. A
# component puts its materials on its mesh's slots by name, so no look changes; but the glass the placements of a kit
# piece still name, while its glass is in the building's glass mesh, no longer counts as glass the piece shows, which
# would give it a far glass twin and keep it out of the HLOD. A mesh that is missing or has no slots is left alone.
def drop_missing_slots(specs):
    for item in specs:
        values = item["values"]
        names = values.get("slots") or []
        if item["kind"] not in ("mesh", "instanced") or not names or not values.get("mesh"):
            continue
        mesh = ue.load(values["mesh"])
        have = set(components.mesh_slot_names(mesh)) if mesh is not None else set()
        if not have or all(name in have for name in names):
            continue
        keys = list(values.get("materials") or [])
        kept = [index for index, name in enumerate(names) if name in have]
        values["slots"] = [names[index] for index in kept]
        values["materials"] = [keys[index] for index in kept if index < len(keys)]


# Returns what the Blueprint should hold for this send, and the moving pieces each needing a Blueprint: (specs,
# pieces). The assembly file is read when the job names one; an older job is turned into the same form from its
# meshes, placements, openings and light files.
def plan(ctx):
    path = assembly_path(ctx)
    ctx.static_mobility = static_lighting_off()
    note_drawing(ctx)
    if path is not None:
        doc = read(path)
        ctx.building_tags = [str(tag) for tag in doc.get("tags") or []]
        ctx.budgets = doc.get("budgets")
        ctx.shadow_overlap = int(doc.get("shadow_overlap") or 0)
        ctx.glow = [entry for entry in doc.get("glow") or [] if isinstance(entry, dict)]
        specs, pieces = from_assembly(ctx.job, doc, ctx.building, import_places(ctx))
        drop_missing_slots(specs)
        specs = join_repeats(specs)
        add_draw_settings(ctx, specs)
        note_occlusion(ctx, specs)
        ctx.strip_lights = [item for item in specs if item["kind"] == "light" and item["values"]["light"] == "rect"]
        ctx.spot_lights = [item for item in specs if item["kind"] == "light" and item["values"]["light"] == "spot"]
        add_draw_distances(ctx, specs)
        far = getattr(ctx, "far_proxy", None)
        for piece in pieces:
            if far:
                piece["max_draw_cm"] = round(float(far["distance_cm"]), 2)
        return specs, pieces
    from . import older_job
    return older_job.plan(ctx)
