from contextlib import contextmanager

import bpy

from . import Step
from .. import scene
from ..importers import blend_rules
from ..registry import CLEANUP_STEPS

ORDER = 15
GEOMETRY_TYPES = {"MESH", "CURVE", "SURFACE", "FONT", "META"}
# Object kinds an instance may have that hold no surface and are left out without a word, as the cleanup does.
SILENT_TYPES = {"EMPTY", "LIGHT", "CAMERA", "SPEAKER", "LIGHT_PROBE", "LIGHTPROBE", "ARMATURE", "LATTICE"}
INSTANCED_PARTICLES = {"OBJECT", "COLLECTION"}
STRAND_PARTICLES = {"PATH"}


# Says whether an object makes copies of other geometry: an empty that shows a collection, an object that copies
# its children onto its points or faces, particles that show objects, collections or strands, or geometry nodes.
def shows_instances(obj):
    if obj.type == "EMPTY":
        return obj.instance_type == "COLLECTION" and obj.instance_collection is not None
    if obj.instance_type in ("VERTS", "FACES"):
        return True
    for system in getattr(obj, "particle_systems", ()):
        if system.settings.render_type in INSTANCED_PARTICLES | STRAND_PARTICLES:
            return True
    return any(m.type == "NODES" and m.show_render for m in getattr(obj, "modifiers", ()))


# Makes every copy the model shows real: collection instances, objects copied by particles, onto points or faces,
# and the instances of geometry nodes become mesh objects at their place, evaluated as a render shows them. Hair
# strands and copies that cannot become a mesh are named in a geometry_not_kept warning. The objects that made
# the copies stop making them, so the cleanup removes empties with nothing left to show.
def run(ctx):
    objects = scene.scene_objects()
    makers = [obj for obj in objects if shows_instances(obj)]
    curves = [obj for obj in objects if obj.type == "CURVES"]
    if not makers and not curves:
        return
    for obj in objects:
        obj.hide_viewport = False
    not_kept = []
    with shown_as_rendered(objects):
        bpy.context.view_layer.update()
        found = instance_meshes(bpy.context.evaluated_depsgraph_get(), set(objects), not_kept)
    made = place_instances(found)
    for obj in makers:
        not_kept.extend(strands_of(obj))
        stop_instancing(obj)
    for obj in curves:
        not_kept.append("hair curves %s" % obj.name)
        bpy.data.objects.remove(obj, do_unlink=True)
    bpy.context.view_layer.update()
    if made:
        print("Made %d instance%s real." % (len(made), "" if len(made) == 1 else "s"))
    if not_kept:
        ctx.warn("geometry_not_kept", blend_rules.not_kept_message(not_kept))


# Makes every object of the file, and the collections that are instanced, evaluate as a render shows them while
# the block runs: render settings, and the render visibility of the objects and collections the scene copies.
# The objects of the scene stay shown, so the cleanup can remove the hidden ones later.
@contextmanager
def shown_as_rendered(scene_objects):
    shown = set(scene_objects)
    hidden = []
    for collection in bpy.data.collections:
        hidden.append((collection, collection.hide_viewport))
        collection.hide_viewport = collection.hide_render
    for obj in bpy.data.objects:
        if obj not in shown:
            hidden.append((obj, obj.hide_viewport))
            obj.hide_viewport = obj.hide_render
    try:
        with scene.render_settings(list(bpy.data.objects)):
            yield
    finally:
        for owner, value in hidden:
            try:
                owner.hide_viewport = value
            except ReferenceError:
                pass


# Reads every instance of the evaluated scene made by an object that renders and returns (mesh, place, name,
# object materials) for each. Equal geometry shares one mesh. What cannot become a mesh is added to not_kept.
def instance_meshes(depsgraph, scene_objects, not_kept):
    found = []
    meshes = {}
    for instance in depsgraph.object_instances:
        if not instance.is_instance or instance.parent is None:
            continue
        maker = instance.parent.original
        if maker not in scene_objects or maker.hide_render:
            continue
        source = instance.object
        if source.type in SILENT_TYPES:
            continue
        label = "%s in %s" % (source.original.name, maker.name)
        if source.type not in GEOMETRY_TYPES:
            not_kept.append("%s (%s)" % (label, source.type.lower()))
            continue
        key = (source.data.as_pointer() if source.data is not None else id(source), source.original.name)
        mesh = meshes.get(key)
        if key not in meshes:
            try:
                mesh = bpy.data.meshes.new_from_object(source)
            except Exception:
                mesh = None
            meshes[key] = mesh
        if mesh is None:
            not_kept.append(label)
            continue
        if len(mesh.vertices) == 0:
            continue
        found.append((mesh, instance.matrix_world.copy(), "%s_%s" % (maker.name, source.original.name),
                      object_materials(source)))
    return found


# Returns (slot index, material) for each slot of an object that takes its material from the object, not the mesh.
def object_materials(source):
    linked = []
    for index, slot in enumerate(source.material_slots):
        if slot.link == "OBJECT" and slot.material is not None:
            linked.append((index, slot.material.original))
    return linked


# Adds one mesh object to the scene for each instance found, at its place, and returns them.
def place_instances(found):
    made = []
    scene_collection = bpy.context.scene.collection
    for mesh, place, name, materials in found:
        obj = bpy.data.objects.new(name, mesh)
        scene_collection.objects.link(obj)
        obj.matrix_world = place
        for index, material in materials:
            if index < len(obj.material_slots):
                obj.material_slots[index].link = "OBJECT"
                obj.material_slots[index].material = material
        made.append(obj)
    return made


# Returns the names of the hair and other strands an object's particles show, which cannot become a mesh.
def strands_of(obj):
    return ["hair strands of %s (%s)" % (obj.name, system.name) for system in getattr(obj, "particle_systems", ())
            if system.settings.render_type in STRAND_PARTICLES]


# Makes an object stop copying geometry once its copies are real. An object whose file does not render it next
# to its copies is marked hidden from render, so the cleanup removes it.
def stop_instancing(obj):
    if obj.type == "EMPTY":
        obj.instance_type = "NONE"
        obj.instance_collection = None
        return
    copies = obj.instance_type in ("VERTS", "FACES") or len(getattr(obj, "particle_systems", ())) > 0
    if copies and not obj.show_instancer_for_render:
        obj.hide_render = True
    if obj.instance_type in ("VERTS", "FACES"):
        obj.instance_type = "NONE"
    for modifier in [m for m in obj.modifiers if m.type == "PARTICLE_SYSTEM"]:
        obj.modifiers.remove(modifier)


CLEANUP_STEPS.register("realize_instances", Step(ORDER, "Making instances real", run))
