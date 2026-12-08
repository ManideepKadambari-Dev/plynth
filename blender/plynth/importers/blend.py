import bpy

from . import ImporterEntry, blend_rules
from ..registry import IMPORTERS


# Copies the objects of another .blend file that its scene renders into the current scene. Only the objects of
# the file's scene come in: those of collections the view layer excludes, of other scenes and of no scene stay
# out. An object of a collection hidden from render is marked hidden from render so the cleanup can remove it.
# Collections, objects and data that kept objects instance stay in the file until the cleanup makes them real.
def load(ctx, path):
    with bpy.data.libraries.load(path, link=False) as (source, target):
        target.scenes = list(source.scenes)
    scenes = [s for s in target.scenes if s is not None]
    picked = picked_objects(scenes)
    scene_collection = bpy.context.scene.collection
    for obj, hidden in picked.items():
        if hidden:
            obj.hide_render = True
        if obj.name not in scene_collection.objects:
            scene_collection.objects.link(obj)
    keep_parents(picked)
    keep_instanced(picked)
    for scene in scenes:
        bpy.data.scenes.remove(scene)
    bpy.data.orphans_purge(do_recursive=True)
    if not picked:
        load_all(path)


# Keeps the parents of the objects brought in that stay out themselves, so the objects keep their place until the
# cleanup has fixed it. The cleanup removes them later as objects outside the scene.
def keep_parents(picked):
    for obj in picked:
        parent = obj.parent
        while parent is not None:
            if parent not in picked:
                parent.use_fake_user = True
            parent = parent.parent


# Keeps the objects that the objects brought in copy but that stay out themselves, such as a leaf in an excluded
# collection that particles scatter, or the children an object copies onto its points or faces. Blender does not
# count these links as uses, so the clean up of unused data would remove them before their copies are made real.
# The cleanup removes them later as objects outside the scene.
def keep_instanced(picked):
    for obj in picked:
        shown = []
        for system in getattr(obj, "particle_systems", ()):
            shown.append(system.settings.instance_object)
        if obj.instance_type in ("VERTS", "FACES"):
            shown.extend(obj.children)
        for source in shown:
            if source is not None and source not in picked:
                source.use_fake_user = True


# Returns {object: hidden from render} for the scene that brings in the most objects, or an empty dict.
def picked_objects(scenes):
    choices = [scene_objects_of(scene) for scene in scenes]
    best = blend_rules.pick_scene([len(choice) for choice in choices])
    return choices[best] if best is not None else {}


# Returns {object: hidden from render} for the objects a scene's rendering view layer brings in.
def scene_objects_of(scene):
    layers = [layer for layer in scene.view_layers if layer.use] or list(scene.view_layers)
    if not layers:
        return {}
    collections = {}
    root = layer_tree(layers[0].layer_collection, collections)
    states = blend_rules.collection_states(root)
    memberships = {}
    for key, collection in collections.items():
        for obj in collection.objects:
            memberships.setdefault(obj, []).append(key)
    return blend_rules.object_states(memberships, states)


# Returns the layer collection tree as plain data for blend_rules, and fills collections with key: collection.
def layer_tree(layer_collection, collections):
    collection = layer_collection.collection
    key = collection.as_pointer()
    collections[key] = collection
    return {
        "key": key,
        "exclude": bool(layer_collection.exclude),
        "hidden": bool(collection.hide_render or getattr(layer_collection, "holdout", False)),
        "children": [layer_tree(child, collections) for child in layer_collection.children],
    }


# Copies every object of the file, for a file whose scenes bring in nothing. An object that its file leaves out of
# renders, by itself or by its collections, is marked hidden from render so the cleanup can remove it. The
# collections stay until the cleanup has made the instances of the objects real.
def load_all(path):
    with bpy.data.libraries.load(path, link=False) as (source, target):
        target.objects = list(source.objects)
        target.collections = list(source.collections)
    collections = [c for c in target.collections if c is not None]
    shown = shown_collections(collections)
    scene_collection = bpy.context.scene.collection
    for obj in target.objects:
        if obj is None:
            continue
        inside = [c for c in obj.users_collection if c in collections]
        if inside and not any(c in shown for c in inside):
            obj.hide_render = True
        scene_collection.objects.link(obj)


# Returns the collections that render: not hidden from render, and either at the top or inside one that renders.
def shown_collections(collections):
    parents = {c: [p for p in collections if c in p.children.values()] for c in collections}
    shown = set()
    changed = True
    while changed:
        changed = False
        for collection in collections:
            if collection in shown or collection.hide_render:
                continue
            if not parents[collection] or any(p in shown for p in parents[collection]):
                shown.add(collection)
                changed = True
    return shown


IMPORTERS.register("blend", ImporterEntry((".blend",), load))
