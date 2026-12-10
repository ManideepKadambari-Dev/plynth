import bpy
from mathutils import Matrix

from . import COLLISION_KIND, Step, performance, share_repeats, unique_name
from .. import scene
from ..building import weathering
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 20
KEPT_PROPERTIES = ("plynth_id", "plynth_kind", "plynth_asset")
OLD_PREFIX = "SM_"
SUN_KIND = "sun"


# Returns the world matrix of an object worked out from its parents, so objects of a collection that is not in
# the scene need no scene update.
def world_matrix(obj):
    if obj.parent is None:
        return obj.matrix_basis.copy()
    return world_matrix(obj.parent) @ obj.matrix_parent_inverse @ obj.matrix_basis


# Makes every layer collection and object of the scene visible and selectable, so the exporter can select them.
def show_everything():
    def walk(layer):
        layer.exclude = False
        layer.hide_viewport = False
        for child in layer.children:
            walk(child)

    walk(bpy.context.view_layer.layer_collection)
    for obj in scene.scene_objects():
        obj.hide_viewport = False
        obj.hide_select = False
        try:
            obj.hide_set(False)
        except RuntimeError:
            pass


# Replaces an item's instance with real objects and joins its parts into one mesh named after the item.
# Returns the new mesh, or None when the asset has no mesh. The mesh keeps the collection it came from and its
# placement as marks, so the share_repeats step can let repeated placements share one mesh (issue 182); that step
# takes the marks off again.
def realize_item(empty):
    collection = empty.instance_collection
    target_collections = list(empty.users_collection) or [bpy.context.scene.collection]
    name = empty.name
    placement = empty.matrix_world @ Matrix.Translation(-collection.instance_offset)
    parts = []
    for source in sorted(collection.all_objects, key=lambda o: o.name):
        if source.type != "MESH":
            continue
        part = bpy.data.objects.new(source.name, source.data.copy())
        matrix = placement @ world_matrix(source)
        part.data.transform(matrix)
        if matrix.determinant() < 0:
            part.data.flip_normals()
        for target in target_collections:
            target.objects.link(part)
        parts.append(part)
    properties = {key: empty[key] for key in KEPT_PROPERTIES if key in empty}
    empty.name = name + "_instance"
    bpy.data.objects.remove(empty, do_unlink=True)
    if not parts:
        return None
    joined = parts[0]
    if len(parts) > 1:
        with bpy.context.temp_override(active_object=joined, object=joined, selected_objects=parts,
                                       selected_editable_objects=parts):
            bpy.ops.object.join()
    joined.name = name
    joined.data.name = name
    for key, value in properties.items():
        joined[key] = value
    joined[share_repeats.SOURCE_PROPERTY] = collection.name
    joined[share_repeats.MATRIX_PROPERTY] = [float(v) for row in placement for v in row]
    return joined


# Takes the "SM_" off the start of every building mesh name, so a building.blend made before plain names exports
# like a new one, and points each collision mesh at its object's new name. A name already taken gets _2, _3
# and so on.
def drop_old_prefix(meshes, collision):
    old = [o for o in meshes if o.name.startswith(OLD_PREFIX)]
    if not old:
        return
    taken = {o.name.lower() for o in bpy.data.objects if o not in old}
    wanted = [(obj, unique_name(obj.name[len(OLD_PREFIX):] or obj.name, taken))
              for obj in sorted(old, key=lambda o: o.name)]
    new_of = {obj.name: new for obj, new in wanted}
    for number, (obj, _) in enumerate(wanted):
        obj.name = "__plynth_old_%d" % number
    for obj, new in wanted:
        obj.name = new
    for obj in collision:
        target = obj.get("plynth_collision_for")
        if target in new_of:
            obj["plynth_collision_for"] = new_of[target]


# Takes the light markers out of the scene and the export when the job's profile leaves them out of its files.
# The plain FBX has none, because Blender's own FBX importer cannot read a light and would refuse the whole file.
def drop_lights(ctx):
    profile = ctx.state.get("profile")
    if profile is None or profile.lights:
        return
    for obj in ctx.state["lights"]:
        bpy.data.objects.remove(obj, do_unlink=True)
    ctx.state["lights"] = []


# Removes the sun lamp the build added to building.blend. No export profile writes it, so the plain FBX has no
# light named Sun and the Unreal Engine one keeps only the light markers.
def drop_sun(ctx):
    for obj in [o for o in scene.scene_objects() if o.get("plynth_kind") == SUN_KIND]:
        bpy.data.objects.remove(obj, do_unlink=True)


# Makes the scene ready: instances become real and one mesh per item, curves become meshes, modifiers are
# applied, empties and parents go, every mesh has its own data and an identity transform. Everything then sits
# at the building origin (DESIGN.md section 7.16). Collision meshes are told apart by their kind, never by name,
# and the old SM_ start of a name is dropped. The weathering blend of the build's preview materials is taken out, so
# the files show the plain materials and engines blend the vertex colours themselves.
def run(ctx):
    drop_sun(ctx)
    weathering.unblend_all()
    show_everything()
    bpy.context.view_layer.update()
    for empty in [o for o in scene.scene_objects() if o.type == "EMPTY" and o.instance_type == "COLLECTION"
                  and o.instance_collection is not None]:
        realize_item(empty)
    scene.convert_to_meshes(scene.scene_objects())
    bpy.context.view_layer.update()
    scene.bake_modifiers(scene.scene_objects())
    scene.unparent(scene.scene_objects())
    for empty in [o for o in scene.scene_objects() if o.type == "EMPTY"]:
        bpy.data.objects.remove(empty, do_unlink=True)
    meshes = scene.mesh_objects(scene.scene_objects())
    scene.apply_object_transforms(meshes)
    bpy.context.view_layer.update()
    ctx.state["meshes"] = [o for o in meshes if o.get("plynth_kind") != COLLISION_KIND]
    ctx.state["collision"] = [o for o in meshes if o.get("plynth_kind") == COLLISION_KIND]
    drop_old_prefix(ctx.state["meshes"], ctx.state["collision"])
    # Lights are the one object that is not a mesh: they keep their place and go into the FBX of their group
    # when the profile takes them.
    ctx.state["lights"] = [o for o in scene.scene_objects() if o.type == "LIGHT" and o.get("plynth_kind") == "light"]
    drop_lights(ctx)
    ctx.state["light_report"] = performance.light_report(ctx.state["lights"])
    if not ctx.state["meshes"]:
        raise WorkerError("no_geometry", "Nothing is left to export.")


EXPORT_STEPS.register("prepare", Step(ORDER, "Preparing objects", run))
