from contextlib import contextmanager

import bpy
from mathutils import Matrix, Vector

CONVERTIBLE_TYPES = {"CURVE", "SURFACE", "FONT", "META"}
# Modifiers whose detail has a level of its own for renders.
LEVEL_MODIFIERS = {"SUBSURF", "MULTIRES"}


# Removes every object, collection and unused data block, so a model can be imported into an empty scene.
def clear_scene():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for collection in list(bpy.data.collections):
        bpy.data.collections.remove(collection)
    bpy.data.orphans_purge(do_recursive=True)


# Returns the objects of the scene, including those in nested collections.
def scene_objects():
    return list(bpy.context.scene.collection.all_objects)


# Returns the mesh objects among the given objects.
def mesh_objects(objects):
    return [obj for obj in objects if obj.type == "MESH"]


# Returns the world space minimum and maximum corners of the mesh objects, or None when there are none.
def world_bounds(objects):
    low = [float("inf")] * 3
    high = [float("-inf")] * 3
    found = False
    for obj in mesh_objects(objects):
        matrix = obj.matrix_world
        for corner in obj.bound_box:
            point = matrix @ Vector(corner)
            for axis in range(3):
                low[axis] = min(low[axis], point[axis])
                high[axis] = max(high[axis], point[axis])
            found = True
    if not found:
        return None
    return Vector(low), Vector(high)


# Returns the size of the world bounds as (width, depth, height), or None without geometry.
def world_size(objects):
    bounds = world_bounds(objects)
    if bounds is None:
        return None
    size = bounds[1] - bounds[0]
    return size.x, size.y, size.z


# Counts the triangles the mesh objects would have once every face is triangulated.
def triangle_count(objects):
    total = 0
    for obj in mesh_objects(objects):
        mesh = obj.data
        mesh.calc_loop_triangles()
        total += len(mesh.loop_triangles)
    return total


# Detaches every object from its parent without moving it.
def unparent(objects):
    for obj in objects:
        if obj.parent is not None:
            world = obj.matrix_world.copy()
            obj.parent = None
            obj.matrix_world = world


# Makes the given objects evaluate as a render would show them while the block runs, then puts every value back:
# each modifier is on when it is on for renders, subdivision and multires use their render levels, particles
# show all of themselves and their render children, and curves and metaballs use their render resolution.
# Modifiers and objects removed inside the block are skipped when putting back.
@contextmanager
def render_settings(objects):
    changes = []
    for obj in objects:
        for modifier in getattr(obj, "modifiers", ()):
            set_modifier(changes, obj, modifier, "show_viewport", modifier.show_render)
            if modifier.type in LEVEL_MODIFIERS:
                set_modifier(changes, obj, modifier, "levels", modifier.render_levels)
        for system in getattr(obj, "particle_systems", ()):
            settings = system.settings
            set_value(changes, settings, "display_percentage", 100)
            if hasattr(settings, "child_nbr") and hasattr(settings, "rendered_child_count"):
                set_value(changes, settings, "child_nbr", settings.rendered_child_count)
        data = obj.data
        if obj.type in ("CURVE", "SURFACE", "FONT") and data is not None:
            if data.render_resolution_u > 0:
                set_value(changes, data, "resolution_u", data.render_resolution_u)
            if data.render_resolution_v > 0:
                set_value(changes, data, "resolution_v", data.render_resolution_v)
        elif obj.type == "META" and data is not None and data.render_resolution > 0:
            set_value(changes, data, "resolution", data.render_resolution)
    try:
        yield
    finally:
        for put_back in reversed(changes):
            try:
                put_back()
            except (ReferenceError, KeyError, AttributeError):
                pass


# Sets a value on a data block and remembers how to put the old one back.
def set_value(changes, owner, attribute, value):
    old = getattr(owner, attribute)
    if old == value:
        return
    setattr(owner, attribute, value)
    changes.append(lambda: setattr(owner, attribute, old))


# Sets a value on a modifier and remembers how to put the old one back. The modifier is found again by name,
# since it may be gone by then.
def set_modifier(changes, obj, modifier, attribute, value):
    old = getattr(modifier, attribute)
    if old == value:
        return
    setattr(modifier, attribute, value)
    name = modifier.name

    def put_back():
        found = obj.modifiers.get(name)
        if found is not None:
            setattr(found, attribute, old)
    changes.append(put_back)


# Replaces the mesh of each object that has modifiers by the result of its modifiers, then drops them.
def bake_modifiers(objects):
    depsgraph = bpy.context.evaluated_depsgraph_get()
    for obj in mesh_objects(objects):
        if not obj.modifiers:
            continue
        evaluated = obj.evaluated_get(depsgraph)
        baked = bpy.data.meshes.new_from_object(evaluated)
        old = obj.data
        obj.shape_key_clear()
        obj.modifiers.clear()
        obj.data = baked
        if old.users == 0:
            bpy.data.meshes.remove(old)


# Moves each mesh object's transform into its vertices so every matrix is the identity. Meshes shared
# between objects are copied first. A mirrored object keeps its faces and its custom normals pointing outward.
def apply_object_transforms(objects):
    from .meshes import transform_mesh
    for obj in mesh_objects(objects):
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        transform_mesh(obj.data, obj.matrix_world.copy())
        obj.matrix_world = Matrix.Identity(4)
        obj.data.update()


# Converts curves, text and similar objects to meshes. Returns the objects that could not be converted.
def convert_to_meshes(objects):
    depsgraph = bpy.context.evaluated_depsgraph_get()
    failed = []
    for obj in objects:
        if obj.type not in CONVERTIBLE_TYPES:
            continue
        try:
            mesh = bpy.data.meshes.new_from_object(obj.evaluated_get(depsgraph))
        except Exception:
            mesh = None
        if mesh is None or len(mesh.vertices) == 0:
            failed.append(obj)
            continue
        replacement = bpy.data.objects.new(obj.name, mesh)
        replacement.matrix_world = obj.matrix_world.copy()
        replacement.hide_render = obj.hide_render
        for collection in obj.users_collection:
            collection.objects.link(replacement)
        bpy.data.objects.remove(obj, do_unlink=True)
    return failed


# Returns the names of the materials the given mesh objects use, sorted.
def material_names(objects):
    names = set()
    for obj in objects:
        for slot in obj.material_slots:
            if slot.material is not None:
                names.add(slot.material.name)
    return sorted(names)


# Measures the mesh objects: size, triangles, object count and materials.
def describe(objects):
    width, depth, height = world_size(objects)
    return {
        "size": {"width": round(width, 6), "depth": round(depth, 6), "height": round(height, 6)},
        "triangles": triangle_count(objects),
        "objects": len(objects),
        "materials": material_names(objects),
    }
