import json
import math
import os
import re
import tempfile
import time

import unreal

from . import ue, user_slots
from .steps.library_instances import slot_key
from .steps.starter_level import recapture_sky

WIDTH = 1280
HEIGHT = 720
FIELD_OF_VIEW = 50.0
CAPTURES = 16
STREET_FIELD_OF_VIEW = 75.0
EYE_HEIGHT_CM = 170.0
# How far in front of the front walls the street picture is taken: past the front garden and across the road.
STREET_DISTANCE_CM = 1600.0
# A level whose sun is dimmer than this is a night scene, where the picture is the close street view so thin light
# strips under the overhangs are seen big enough to glow.
NIGHT_SUN_LUX = 3.0
NIGHT_DISTANCE_CM = 900.0
# The strip reading: a camera aimed at one light strip with nothing else drawn, several sides tried, the pixels
# read on a grid. A pixel at or above STRIP_BRIGHT counts as glowing.
STRIP_SAMPLES_X = 32
STRIP_SAMPLES_Y = 18
STRIP_BRIGHT = 200
STRIP_FILL = 1.3
STRIP_MIN_DISTANCE_CM = 60.0
STRIP_NAME = re.compile(r"light_?strip", re.IGNORECASE)
# The number the engine or Blender adds to a repeated slot name, such as "_001", in the form slot_key gives.
COPY_NUMBER = re.compile(r"_\d{3}$")
# Close to a strip piece the camera stands far enough that the strip's width fills this share of the picture
# height, which puts it across a few rows of the sample grid, but never nearer than the engine's near clip plane.
STRIP_SHARE = 0.15
STRIP_NEAR_CM = 12.0
STRIP_FAR_CM = 300.0
# Triangles within this of the middle of the chosen piece belong to that piece, and up to this many face
# directions of it are tried, each from both sides.
STRIP_TOUCH_CM = 5.0
STRIP_SIDES = 3
STRIP_PIECES = 8
# A view with this many glowing samples is good enough, so the remaining spots are not tried.
STRIP_ENOUGH = 16


# Saves a picture of the building in the open level to the path with a scene capture placed to see all of
# its actors, and returns the path, or None when no picture could be made. When the job gives the walls'
# bounds it also saves a street picture beside it, named with -street. The capture actors are removed.
def take(ctx, path):
    tag = ctx.job["level"]["tag"]
    ours = [actor for actor in ue.actors().get_all_level_actors() if ue.has_tag(actor, tag)]
    if not ours:
        ue.warn("no actor of the building is in the level, so there is no picture")
        return None
    bounds = (ctx.job.get("checks") or {}).get("expected_bounds")
    if bounds is not None and is_night():
        eye, target = street_view(bounds, NIGHT_DISTANCE_CM)
        capture(path, eye, target, STREET_FIELD_OF_VIEW)
        wait_for_rendering()
        made = capture(path, eye, target, STREET_FIELD_OF_VIEW)
        stem, extension = os.path.splitext(path)
        far_eye, far_target = street_view(bounds)
        capture(stem + "-street" + extension, far_eye, far_target, STREET_FIELD_OF_VIEW)
        read_strip(ours, stem)
        return made
    center, radius = view_of(ours)
    direction = view_direction()
    distance = radius / math.sin(math.radians(FIELD_OF_VIEW) / 2.0) * 1.05
    location = [center[axis] + direction[axis] * distance for axis in range(3)]
    # The engine only asks for the shaders of a new material the first time it is drawn, so one picture is drawn
    # and thrown away before waiting for the shaders, or the waiting has nothing to wait for.
    recapture_sky()
    capture(path, location, center, FIELD_OF_VIEW)
    wait_for_rendering()
    recapture_sky()
    made = capture(path, location, center, FIELD_OF_VIEW)
    if made and bounds is not None:
        stem, extension = os.path.splitext(path)
        eye, target = street_view(bounds)
        capture(stem + "-street" + extension, eye, target, STREET_FIELD_OF_VIEW)
    return made


# Aims a camera at the first light strip of the building and writes what it reads to <stem>-strip.json, with
# the picture beside it as <stem>-strip.png. The strip is the only thing drawn, so the reading is its own glow
# and not the light of the night around it. The file says found false when the building has no strip.
def read_strip(ours, stem):
    reading = {"found": False, "samples": STRIP_SAMPLES_X * STRIP_SAMPLES_Y, "bright": 0, "peak": 0.0, "mean": 0.0}
    try:
        strips = strip_actors(ours)
        if strips:
            reading["found"] = True
            reading["actor"] = strips[0].get_actor_label()
            views = strip_piece_views(strips[0])
            reading["aim"] = "strip piece" if views else "actor bounds"
            reading.update(best_strip_view(strips[0], views or actor_views(strips[0]), stem + "-strip.png"))
        else:
            ue.warn("no light strip on any of %d actors: %s" % (len(ours), "; ".join(describe(actor) for actor in ours)))
    except Exception as error:
        ue.warn("the light strip could not be read: %s" % error)
        reading["error"] = str(error)
    with open(stem + "-strip.json", "w", encoding="utf-8") as handle:
        json.dump(reading, handle, indent=2)
    ue.log("light strip reading: %s" % json.dumps(reading))


# Returns an actor's label with the distinct material and slot names of its meshes, for the message when no strip is found.
def describe(actor):
    names = set()
    for component in actor.get_components_by_class(unreal.StaticMeshComponent):
        names.update(material.get_name() if material is not None else "none" for material in component.get_materials())
        mesh = component.get_editor_property("static_mesh")
        if mesh is not None:
            names.update("slot " + str(slot.get_editor_property("material_slot_name"))
                         for slot in mesh.get_editor_property("static_materials") if STRIP_NAME.search(
                             str(slot.get_editor_property("material_slot_name"))))
    return "%s [%s]" % (actor.get_actor_label(), ", ".join(sorted(names)))


# Returns the actors of the building that show a light strip material, sorted by label so the choice is stable.
def strip_actors(ours):
    found = []
    for actor in ours:
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            names = [material.get_name() for material in component.get_materials() if material is not None]
            mesh = component.get_editor_property("static_mesh")
            if mesh is not None:
                names += [str(slot.get_editor_property("material_slot_name"))
                          for slot in mesh.get_editor_property("static_materials")]
            if any(STRIP_NAME.search(name) for name in names):
                found.append(actor)
                break
    return sorted(found, key=lambda actor: actor.get_actor_label())


# Tries each camera spot, keeps the one with the most glowing samples, writes its picture to the path and returns
# its numbers. A spot is an eye position and a camera rotation.
def best_strip_view(actor, views, path):
    best = None
    for eye, rotation in views:
        numbers = strip_view(actor, eye, rotation, None)
        if best is None or numbers["bright"] > best[0]["bright"]:
            best = (numbers, eye, rotation)
        if best[0]["bright"] >= STRIP_ENOUGH:
            break
    strip_view(actor, best[1], best[2], path)
    return best[0]


# Returns camera spots looking at the middle of the whole actor from six sides. Used only when the strip's own
# triangles cannot be read.
def actor_views(actor):
    origin, extent = actor.get_actor_bounds(False)
    centre = [origin.x, origin.y, origin.z]
    size = 2.0 * max(extent.x, extent.y, extent.z, 1.0)
    distance = max(STRIP_MIN_DISTANCE_CM, size * STRIP_FILL / (2.0 * math.tan(math.radians(STREET_FIELD_OF_VIEW) / 2.0)))
    views = []
    for direction in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0.2, 1), (0, 0.2, -1)):
        eye = [centre[axis] + direction[axis] * distance for axis in range(3)]
        views.append((eye, unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*eye), unreal.Vector(*centre))))
    return views


# Returns camera spots close in front of one piece of the actor's light strip, one for each way its faces look.
# The strips are merged into the building mesh, so the piece is found from the triangles that use the strip's
# material slot. The biggest triangles pick up to STRIP_PIECES pieces; the camera stands a short way out along
# each face direction from the middle of each piece and turns so the strip runs across the picture. Empty when
# the triangles cannot be read.
def strip_piece_views(actor):
    try:
        triangles = [t for t in strip_triangles(actor) if area(t) > 1e-4]
    except Exception as error:
        ue.warn("the light strip triangles could not be read, so the camera aims at the whole actor: %s" % error)
        return []
    if not triangles:
        ue.warn("no triangle uses the light strip slot, so the camera aims at the whole actor")
        return []
    views = []
    for centre, along, piece in strip_pieces(triangles):
        views.extend(piece_views(centre, along, piece))
    return views


# Returns up to STRIP_PIECES pieces of the strip, biggest first, as (middle, direction along it, triangles). A
# piece is the triangles that touch the middle of a big face. Several are returned because a piece can sit in a
# cove or against a cornice of the same mesh, where one side is blocked and the other faces into the wall.
def strip_pieces(triangles):
    remaining = sorted(triangles, key=area, reverse=True)
    found = []
    while remaining and len(found) < STRIP_PIECES:
        seed = remaining[0]
        edges = sorted(((length(sub(seed[(i + 1) % 3], seed[i])), seed[i], seed[(i + 1) % 3]) for i in range(3)),
                       key=lambda edge: edge[0])
        # On a rectangle face split in two, the longest edge is the diagonal, so its middle is the face's middle.
        centre = scaled(add(edges[2][1], edges[2][2]), 0.5)
        along = sub(edges[1][2], edges[1][1])
        piece = [t for t in remaining if touches(t, centre, STRIP_TOUCH_CM)]
        found.append((centre, along, piece))
        remaining = [t for t in remaining if not any(t is other for other in piece)]
    return found


# Returns camera spots close in front of one piece, one for each way its faces look and each side of them.
def piece_views(centre, along, piece):
    height_per_cm = 2.0 * math.tan(math.radians(STREET_FIELD_OF_VIEW) / 2.0) * HEIGHT / WIDTH
    views = []
    for normal in face_directions(piece):
        facing = [t for t in piece if abs(dot(unit_normal(t), normal)) > 0.99]
        width = edge_lengths(max(facing, key=area))[0]
        distance = min(STRIP_FAR_CM, max(STRIP_NEAR_CM, width / (STRIP_SHARE * height_per_cm)))
        for side in (1.0, -1.0):
            out = scaled(normal, side)
            # The face of the piece furthest out on this side is the one the camera sees.
            front = max(dot(corner, out) for t in facing for corner in t)
            point = add(centre, scaled(out, front - dot(centre, out)))
            eye = add(point, scaled(out, distance))
            views.append((eye, camera_rotation(out, along, eye, point)))
    return views


# Returns the triangles of the actor's meshes that use a light strip material slot, as three world points each in
# centimetres. The mesh's source triangles are read first, since a Nanite mesh's drawn copy may be simplified;
# the drawn sections are read when the source cannot be.
def strip_triangles(actor):
    found = []
    for component in actor.get_components_by_class(unreal.StaticMeshComponent):
        mesh = component.get_editor_property("static_mesh")
        if mesh is None:
            continue
        slots = strip_slots(component, mesh)
        if not slots:
            continue
        try:
            local = source_triangles(mesh, slots)
        except Exception as error:
            ue.warn("the source triangles of %s could not be read: %s" % (mesh.get_name(), error))
            local = []
        if not local:
            local = section_triangles(mesh, slots)
        transform = component.get_world_transform()
        for triangle in local:
            found.append([to_world(transform, corner) for corner in triangle])
    return found


# Returns the indices of the mesh's material slots whose slot name or material is a light strip.
def strip_slots(component, mesh):
    names = [str(slot.get_editor_property("material_slot_name")) for slot in mesh.get_editor_property("static_materials")]
    materials = component.get_materials()
    found = []
    for index in range(max(len(names), len(materials))):
        texts = [names[index] if index < len(names) else ""]
        if index < len(materials) and materials[index] is not None:
            texts.append(materials[index].get_name())
        if any(STRIP_NAME.search(text) for text in texts):
            found.append(index)
    return found


# Returns the material slot each section of the mesh's first level of detail draws with.
def section_slots(mesh):
    tools = ue.mesh_tools()
    slots = []
    for section in range(mesh.get_num_sections(0)):
        try:
            slots.append(tools.get_lod_material_slot(mesh, 0, section))
        except Exception:
            slots.append(section)
    return slots


# Returns the triangles of the given slots from the mesh's source geometry, in the mesh's own space. The sections
# are made from the polygon groups in order, so polygon group i draws with section i's slot. When the counts
# differ, or a group's own slot name names another slot than its section draws with, that cannot be relied on and
# nothing is returned, so the caller reads the drawn sections instead.
def source_triangles(mesh, slots):
    sections = section_slots(mesh)
    description = mesh.get_static_mesh_description(0)
    if description is None or description.get_polygon_group_count() != len(sections):
        return []
    names = slot_name_keys(mesh)
    groups = [unreal.PolygonGroupID(id_value=group) for group in range(len(sections))]
    for group_id, slot in zip(groups, sections):
        named = group_slot(description, group_id, names)
        if named is not None and named != slot:
            return []
    positions = {}
    found = []
    for group_id, slot in zip(groups, sections):
        if slot not in slots or not description.is_polygon_group_valid(group_id):
            continue
        for polygon in description.get_polygon_group_polygons(group_id):
            for triangle in description.get_polygon_triangles(polygon):
                corners = []
                for vertex in description.get_triangle_vertices(triangle):
                    if vertex.id_value not in positions:
                        p = description.get_vertex_position(vertex)
                        positions[vertex.id_value] = (p.x, p.y, p.z)
                    corners.append(positions[vertex.id_value])
                if len(corners) == 3:
                    found.append(corners)
    return found


# Returns the names each material slot of the mesh is known by, in the form slot_key gives, one list for each slot.
def slot_name_keys(mesh):
    return [[slot_key(name) for name in user_slots.slot_names(slot) if name != "None"]
            for slot in mesh.get_editor_property("static_materials")]


# Returns the index of the one slot whose name is the slot name a polygon group of the source carries, or None when
# the group has no name, the name cannot be read or it names no slot or more than one.
def group_slot(description, group_id, names):
    try:
        name = str(description.get_polygon_group_material_slot_name(group_id))
    except Exception:
        return None
    if not name or name == "None":
        return None
    matches = [index for index, known in enumerate(names) if slot_key(name) in known]
    return matches[0] if len(matches) == 1 else None


# Returns the indices of the mesh's material slots named one of the wanted slot names. A slot is known by its own
# name and its imported name, compared the way the engine keeps them, with a copy's number such as "_001" left
# off. The material on a slot does not count: its name holds the asset's name, which may hold the wanted word too,
# as a lamp named three_bulb does on its metal.
def named_slots(mesh, wanted):
    keys = set(slot_key(name) for name in wanted)
    # A library mesh SM_<Asset> names its slots <Asset>_<material>, so the mesh's own name is taken off the front.
    own = str(mesh.get_name()) if hasattr(mesh, "get_name") else ""
    own = slot_key((own[3:] if own.startswith("SM_") else own) + "_") if own else None
    found = []
    for index, known in enumerate(slot_name_keys(mesh)):
        names = known + [name[len(own):] for name in known if own and name.startswith(own)]
        if any(name in keys or COPY_NUMBER.sub("", name) in keys for name in names):
            found.append(index)
    return found


# Returns the triangles of the given slots from the mesh's drawn sections, in the mesh's own space.
def section_triangles(mesh, slots):
    found = []
    for section, slot in enumerate(section_slots(mesh)):
        if slot not in slots:
            continue
        geometry = unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh, 0, section)
        vertices, indices = geometry[0], geometry[1]
        for i in range(0, len(indices) - 2, 3):
            found.append([(v.x, v.y, v.z) for v in (vertices[indices[i]], vertices[indices[i + 1]], vertices[indices[i + 2]])])
    return found


# Returns a point in a component's space moved into the world.
def to_world(transform, point):
    p = unreal.MathLibrary.transform_location(transform, unreal.Vector(*point))
    return (p.x, p.y, p.z)


# Returns the directions the faces of a strip piece look, without their sign, biggest faces first, at most
# STRIP_SIDES of them.
def face_directions(triangles):
    groups = []
    for triangle in sorted(triangles, key=area, reverse=True):
        normal = unit_normal(triangle)
        for group in groups:
            if abs(dot(group[0], normal)) > 0.99:
                group[1] += area(triangle)
                break
        else:
            groups.append([normal, area(triangle)])
    groups.sort(key=lambda group: group[1], reverse=True)
    return [group[0] for group in groups[:STRIP_SIDES]]


# Returns the rotation of a camera looking back along out, turned so the along direction runs across the
# picture. When along points at the camera, it simply looks at the point.
def camera_rotation(out, along, eye, point):
    across = sub(along, scaled(out, dot(along, out)))
    if length(across) < 1e-3:
        return unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*eye), unreal.Vector(*point))
    return unreal.MathLibrary.make_rot_from_xy(unreal.Vector(*scaled(out, -1.0)), unreal.Vector(*across))


# Returns True when the point lies within the margin of the triangle's box.
def touches(triangle, point, margin):
    return all(min(c[axis] for c in triangle) - margin <= point[axis] <= max(c[axis] for c in triangle) + margin
               for axis in range(3))


# Returns the lengths of a triangle's three edges, shortest first.
def edge_lengths(triangle):
    return sorted(length(sub(triangle[(i + 1) % 3], triangle[i])) for i in range(3))


# Returns the area of a triangle.
def area(triangle):
    return 0.5 * length(cross(sub(triangle[1], triangle[0]), sub(triangle[2], triangle[0])))


# Returns the direction a triangle faces, of length one.
def unit_normal(triangle):
    return normalized(cross(sub(triangle[1], triangle[0]), sub(triangle[2], triangle[0])))


# Returns the sum of two vectors.
def add(a, b):
    return tuple(a[i] + b[i] for i in range(3))


# Returns the first vector less the second.
def sub(a, b):
    return tuple(a[i] - b[i] for i in range(3))


# Returns a vector made k times as long.
def scaled(a, k):
    return tuple(a[i] * k for i in range(3))


# Returns the dot product of two vectors.
def dot(a, b):
    return sum(a[i] * b[i] for i in range(3))


# Returns the cross product of two vectors.
def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


# Returns the length of a vector.
def length(a):
    return math.sqrt(dot(a, a))


# Captures the actor alone from the eye with the rotation, reads a grid of pixels and returns how many are glowing,
# the brightest and the mean, as 0 to 255 brightness. With a path the picture is also saved there.
def strip_view(actor, eye, rotation, path):
    world = ue.editor_world()
    capture_actor = None
    try:
        texture = unreal.RenderingLibrary.create_render_target2d(
            world, WIDTH, HEIGHT, unreal.TextureRenderTargetFormat.RTF_RGBA8)
        capture_actor = ue.actors().spawn_actor_from_class(unreal.SceneCapture2D, unreal.Vector(*eye), rotation)
        component = capture_actor.get_editor_property("capture_component2d")
        component.set_editor_property("texture_target", texture)
        component.set_editor_property("fov_angle", STREET_FIELD_OF_VIEW)
        component.set_editor_property("capture_every_frame", False)
        component.set_editor_property("capture_on_movement", False)
        component.set_editor_property("capture_source", capture_source())
        mode = ue.enum_value("SceneCapturePrimitiveRenderMode", "PRM_USE_SHOW_ONLY_LIST")
        if mode is not None and show_only(component, actor):
            ue.try_set(component, "primitive_render_mode", mode)
        ue.try_set(component, "always_persist_rendering_state", True)
        for _ in range(CAPTURES):
            component.capture_scene()
        values = []
        for row in range(STRIP_SAMPLES_Y):
            for column in range(STRIP_SAMPLES_X):
                x = int((column + 0.5) * WIDTH / STRIP_SAMPLES_X)
                y = int((row + 0.5) * HEIGHT / STRIP_SAMPLES_Y)
                pixel = unreal.RenderingLibrary.read_render_target_pixel(world, texture, x, y)
                values.append(0.2126 * pixel.r + 0.7152 * pixel.g + 0.0722 * pixel.b)
        if path:
            folder, name = os.path.split(os.path.abspath(path))
            os.makedirs(folder, exist_ok=True)
            unreal.RenderingLibrary.export_render_target(world, texture, folder, name)
    finally:
        if capture_actor is not None:
            ue.actors().destroy_actor(capture_actor)
    return {"bright": sum(1 for value in values if value >= STRIP_BRIGHT), "peak": max(values),
            "mean": sum(values) / len(values)}


# Puts the actor's parts on the capture's show only list and returns True, or False when the engine refuses.
# The list cannot be set as a property on a spawned capture, so the engine's own call is used; with an empty
# list the show only mode draws nothing and the picture is black.
def show_only(component, actor):
    try:
        component.show_only_actor_components(actor)
        return True
    except Exception as error:
        ue.warn("could not draw only the light strip actor, so the whole scene is drawn: %s" % error)
        return False


# Returns True when the level's sun is dim, which is how a night scene is lit.
def is_night():
    for actor in ue.actors().get_all_level_actors():
        if isinstance(actor, unreal.DirectionalLight):
            lux = ue.try_get(actor.get_editor_property("directional_light_component"), "intensity")
            return lux is not None and float(lux) < NIGHT_SUN_LUX
    return False


# Returns where a person standing across the road stands and the point they look at, in centimetres. The
# front is the side at the top of the plan drawing, which is the smallest Y in Unreal.
def street_view(bounds, distance=STREET_DISTANCE_CM):
    low = [value * 100.0 for value in bounds["min"]]
    high = [value * 100.0 for value in bounds["max"]]
    front = -high[1]
    middle_x = (low[0] + high[0]) / 2.0
    target = [middle_x, front, min(high[2], low[2] + 400.0)]
    eye = [middle_x, front - distance, low[2] + EYE_HEIGHT_CM]
    return eye, target


# Saves what a camera at the location sees looking at the target to the path, and returns the path, or None.
def capture(path, location, target, field_of_view, captures=CAPTURES):
    world = ue.editor_world()
    folder, name = os.path.split(os.path.abspath(path))
    os.makedirs(folder, exist_ok=True)
    if os.path.isfile(path):
        os.remove(path)
    rotation = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*location), unreal.Vector(*target))
    actor = None
    try:
        texture = unreal.RenderingLibrary.create_render_target2d(
            world, WIDTH, HEIGHT, unreal.TextureRenderTargetFormat.RTF_RGBA8)
        actor = ue.actors().spawn_actor_from_class(unreal.SceneCapture2D, unreal.Vector(*location), rotation)
        component = actor.get_editor_property("capture_component2d")
        component.set_editor_property("texture_target", texture)
        component.set_editor_property("fov_angle", field_of_view)
        component.set_editor_property("capture_every_frame", False)
        component.set_editor_property("capture_on_movement", False)
        component.set_editor_property("capture_source", capture_source())
        # Lumen lighting and the exposure need a rendering state kept between captures, and Lumen builds up its
        # light over several frames, so the scene is captured a few times and the last one is kept.
        ue.try_set(component, "always_persist_rendering_state", True)
        for _ in range(captures):
            component.capture_scene()
        unreal.RenderingLibrary.export_render_target(world, texture, folder, name)
    except Exception as error:
        ue.warn("the picture of the level could not be made: %s" % error)
    finally:
        if actor is not None:
            ue.actors().destroy_actor(actor)
    return path if os.path.isfile(path) else None


# Waits until the engine has compiled every shader and asset and streamed every texture, so the picture shows
# the real materials instead of the grey placeholder. The engine call blocks until all of it is done; the send's
# own time limit bounds it. The time it took goes to the output log.
def wait_for_rendering():
    started = time.monotonic()
    try:
        unreal.AutomationLibrary.finish_loading_before_screenshot()
    except Exception as error:
        ue.warn("could not wait for shaders and textures before the picture: %s" % error)
        return
    ue.log("shaders and textures were ready for the picture after %.1f s" % (time.monotonic() - started))


# Has Unreal prepare everything the building shows and draw it, so it is on screen in its own materials as soon as the send
# lets the editor go. Unreal asks for a material's shaders only when it is first drawn, so one picture is drawn and thrown away.
def show(ctx):
    ours = [actor for actor in ue.actors().get_all_level_actors() if ue.has_tag(actor, ctx.job["level"]["tag"])]
    if ours:
        center, radius = view_of(ours)
        direction = view_direction()
        distance = radius / math.sin(math.radians(FIELD_OF_VIEW) / 2.0) * 1.05
        with tempfile.TemporaryDirectory() as folder:
            capture(os.path.join(folder, "first.png"), [center[axis] + direction[axis] * distance for axis in range(3)],
                    center, FIELD_OF_VIEW, 1)
        recapture_sky()
    wait_for_rendering()
    ue.try_call(unreal.get_editor_subsystem(unreal.LevelEditorSubsystem), "editor_invalidate_viewports")


# Returns the direction from the building to the camera: from the side the sun shines on, turned toward the
# second lit side so two walls show, and from above. Without a sun it keeps a fixed corner view.
def view_direction():
    sun = next((actor for actor in ue.actors().get_all_level_actors() if isinstance(actor, unreal.DirectionalLight)),
               None)
    if sun is None:
        return normalized((-1.0, -1.3, 0.8))
    forward = sun.get_actor_forward_vector()
    x, y = -float(forward.x), -float(forward.y)
    if abs(x) < 1e-3 and abs(y) < 1e-3:
        return normalized((-1.0, -1.3, 0.8))
    x, y = normalized((x, y))
    if abs(x) >= abs(y):
        y += math.copysign(0.6, y)
    else:
        x += math.copysign(0.6, x)
    x, y = normalized((x, y))
    return normalized((x, y, 0.5))


# Returns the middle of the actors' bounds and the radius of a ball around them, in centimetres.
def view_of(actors):
    low = [float("inf")] * 3
    high = [float("-inf")] * 3
    for actor in actors:
        origin, extent = actor.get_actor_bounds(False)
        for axis, (o, e) in enumerate(((origin.x, extent.x), (origin.y, extent.y), (origin.z, extent.z))):
            low[axis] = min(low[axis], o - e)
            high[axis] = max(high[axis], o + e)
    center = [(low[axis] + high[axis]) / 2.0 for axis in range(3)]
    radius = max(100.0, 0.5 * math.sqrt(sum((high[axis] - low[axis]) ** 2 for axis in range(3))))
    return center, radius


# Returns a vector scaled to length one.
def normalized(vector):
    length = math.sqrt(sum(value * value for value in vector))
    return tuple(value / length for value in vector)


# Returns the lit final image when the level has a light, else the plain surface colors, so a level without
# lights still gives a picture that shows the building.
def capture_source():
    has_light = any(isinstance(actor, unreal.Light) for actor in ue.actors().get_all_level_actors())
    name = "SCS_FINAL_COLOR_LDR" if has_light else "SCS_BASE_COLOR"
    return getattr(unreal.SceneCaptureSource, name)
