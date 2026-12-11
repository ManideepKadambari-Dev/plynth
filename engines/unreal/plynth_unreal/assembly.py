import json
import math
import os
import re

from . import blueprint_plan as bp
from . import game_classes as gc
from . import placements_file
from .errors import LinkError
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
    return "/".join(part for part in (base, folder, mesh["asset"]) if part)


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
    return bp.spec(component["name"], "light", group, **values)


# Returns where this send's import steps put each mesh role: the building's meshes and parts in Meshes, the moving
# pieces in Openings and library meshes in the shared library, named by their Library.Asset and Library.Variant
# tags. Kit pieces keep the shared kit folder the assembly names.
def import_places(ctx):
    from .steps.part_slots import library_mesh_path

    # Returns the shared library path of a library mesh.
    def library(mesh, tags):
        variant = ""
        for tag in tags:
            if str(tag).startswith("Library.Variant:"):
                variant = str(tag)[len("Library.Variant:"):]
        return library_mesh_path(ctx, mesh["asset"], {"variant": variant})
    return {"shell": ctx.meshes_folder, "part": ctx.meshes_folder, "far": ctx.meshes_folder,
            "exterior": ctx.meshes_folder,
            "opening": ctx.openings_folder, "library": library}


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


# Returns True when the job has both a far version and an HLOD layer, so the far version is the one thing merged into
# the HLOD mesh.
def far_is_hlod(ctx):
    world = (getattr(ctx, "job", None) or {}).get("world")
    layer = world.get("hlod_layer") if isinstance(world, dict) else None
    return bool(layer) and getattr(ctx, "far_proxy", None) is not None


# Returns True for the child actor of a door or window leaf: a moving piece in the openings group.
def is_leaf_child(item):
    return item["kind"] == "child" and item["group"] == "openings" and "OpenAngle" in (item["values"].get("data") or {})


# Gives the mesh components a farthest draw distance, in centimetres: the cull distance of their mesh (issue 258) and,
# when the send made a far version of the building, that version's swap distance, whichever is nearer. The far version
# itself is added as one more component that draws only beyond that distance (issue 124). A door or window leaf, which
# is a child actor with its own class, gets the same far distance on the leaf of its own copy. With an HLOD layer the
# far version is marked as the only part that goes into the HLOD mesh.
def add_draw_distances(ctx, specs):
    culls = cull_distances(ctx)
    far = getattr(ctx, "far_proxy", None)
    far_cm = float(far["distance_cm"]) if far else None
    hlod = far_is_hlod(ctx)
    for item in specs:
        if is_leaf_child(item) and far_cm:
            item["values"]["leaf_max_draw_cm"] = round(far_cm, 2)
        if hlod and item["kind"] in ("mesh", "instanced", "child"):
            item["values"]["hlod"] = False
        if item["kind"] not in ("mesh", "instanced"):
            continue
        mesh = item["values"].get("mesh") or ""
        metres = culls.get(mesh) or culls.get(mesh.rsplit("/", 1)[-1])
        limit = metres * CM if metres else None
        if far_cm:
            limit = far_cm if limit is None else min(limit, far_cm)
        if limit:
            item["values"]["max_draw_cm"] = round(limit, 2)
    if far:
        extra = {"hlod": True} if hlod else {}
        specs.append(bp.spec(FAR_NAME, "mesh", "shell", tags=["Plynth.Far"], materials=[], slots=[], mesh=far["mesh"],
                             min_draw_cm=round(far_cm, 2), far=True, **extra))


# Returns the assembly file the job names, or None for a job of the older form without one.
def assembly_path(ctx):
    name = ctx.job.get("assembly_file")
    if not isinstance(name, str) or not name:
        return None
    path = ctx.source(name)
    if not os.path.isfile(path):
        raise LinkError("bad_job", "The assembly file %s is missing." % path)
    return path


# Returns what the Blueprint should hold for this send, and the moving pieces each needing a Blueprint: (specs,
# pieces). The assembly file is read when the job names one; an older job is turned into the same form from its
# meshes, placements, openings and light files.
def plan(ctx):
    path = assembly_path(ctx)
    if path is not None:
        doc = read(path)
        ctx.building_tags = [str(tag) for tag in doc.get("tags") or []]
        ctx.budgets = doc.get("budgets")
        specs, pieces = from_assembly(ctx.job, doc, ctx.building, import_places(ctx))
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
