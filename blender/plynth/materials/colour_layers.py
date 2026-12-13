# The colour layers (vertex colours) of the models that use a material: which ones hold something, and which are
# plain white, so a node that reads one can be a constant and need no surface bake.
import json

import bpy
import numpy as np

from .. import scene

# How close to 1 every red, green, blue and alpha of a layer must be for it to count as plain white.
NEUTRAL_LEVEL = 0.999
# The layers Plynth makes itself (weathering, wear, bake carriers); every other layer came with the model.
OWN_PREFIXES = ("Plynth_", "plynth_")
# The property of a mesh that lists the colour layers its model came with, so no later step takes them out.
MARK = "plynth_asset_colours"


# Returns the mesh objects of the scene that use a material.
def objects_using(material):
    return [obj for obj in scene.mesh_objects(scene.scene_objects())
            if any(slot.material == material for slot in obj.material_slots)]


# Returns the linear colours of one colour layer of a mesh as an array of (elements, 4), where an element is a point
# or a corner as the layer's domain says.
def layer_values(attribute):
    values = np.zeros(len(attribute.data) * 4, dtype=np.float32)
    attribute.data.foreach_get("color", values)
    return values.reshape(-1, 4)


# Returns the name of the layer a mesh shows by default, or None when it has none.
def render_name(mesh):
    attributes = mesh.color_attributes
    index = attributes.render_color_index
    return attributes[index].name if 0 <= index < len(attributes) else None


# Says whether every colour of an array is plain opaque white.
def is_white(values):
    return bool(len(values) == 0 or float(values.min()) >= NEUTRAL_LEVEL)


# Returns {layer name: True when the layer is plain white on every model of the material that has it}.
def white_layers(material):
    found = {}
    for obj in objects_using(material):
        for attribute in obj.data.color_attributes:
            if attribute.name.startswith(OWN_PREFIXES):
                continue
            found[attribute.name] = found.get(attribute.name, True) and is_white(layer_values(attribute))
    return found


# Returns the names of the colour layers of the models of a material that hold something other than white.
def live_names(material):
    return frozenset(name for name, white in white_layers(material).items() if not white)


# Returns the layer a Color Attribute or Attribute node reads on a mesh: its named layer, or the mesh's default one.
def layer_of(node, mesh):
    if node.bl_idname == "ShaderNodeAttribute":
        return node.attribute_name
    return node.layer_name or render_name(mesh)


# Says whether a node of the top level of a material reads a layer that is plain white on every model that has it,
# and that at least one model has. A layer nobody has, or an attribute that is not a colour, is left alone.
def reads_only_white(node, objects):
    if node.bl_idname == "ShaderNodeAttribute" and node.attribute_type != "GEOMETRY":
        return False
    found = False
    for obj in objects:
        name = layer_of(node, obj.data)
        attribute = obj.data.color_attributes.get(name) if name else None
        if attribute is None:
            continue
        if not is_white(layer_values(attribute)):
            return False
        found = True
    return found


# Replaces the Color Attribute and Attribute nodes of a material that read only plain white layers by white
# constants, so a model whose layers are all white (a glTF whose exporter wrote COLOR_0 as white) keeps its exact
# pictures. Returns how many nodes were replaced.
def fold_white(material):
    tree = material.node_tree if material.use_nodes else None
    if tree is None:
        return 0
    objects = objects_using(material)
    done = 0
    for node in list(tree.nodes):
        if node.bl_idname not in ("ShaderNodeVertexColor", "ShaderNodeAttribute") or not objects:
            continue
        if not reads_only_white(node, objects):
            continue
        colour = tree.nodes.new("ShaderNodeRGB")
        colour.outputs[0].default_value = (1.0, 1.0, 1.0, 1.0)
        number = tree.nodes.new("ShaderNodeValue")
        number.outputs[0].default_value = 1.0
        colour.location = (node.location.x, node.location.y)
        number.location = (node.location.x, node.location.y - 120)
        for output in node.outputs:
            for link in list(output.links):
                target = link.to_socket
                tree.links.remove(link)
                source = number if output.name in ("Alpha", "Fac") else colour
                tree.links.new(source.outputs[0], target)
        tree.nodes.remove(node)
        done += 1
    return done


# Returns the names of the colour layers of a mesh that came with its model.
def model_layers(mesh):
    return [attribute.name for attribute in mesh.color_attributes if not attribute.name.startswith(OWN_PREFIXES)]


# Writes the names of the colour layers a mesh came with into its MARK property, or takes the property away when it
# has none.
def mark_layers(mesh):
    names = model_layers(mesh)
    if names:
        mesh[MARK] = json.dumps(names)
    elif MARK in mesh:
        del mesh[MARK]
    return names


# Returns the names a mesh's MARK property lists, or an empty list.
def marked_names(mesh):
    try:
        names = json.loads(mesh.get(MARK) or "[]")
    except (TypeError, ValueError):
        return []
    return [name for name in names if isinstance(name, str)]


# Returns the stored values of a colour layer exactly as they are kept: the 8 bit colours of a byte layer, the floats
# of a float layer, as an array of (elements, 4).
def stored_values(attribute):
    values = np.zeros(len(attribute.data) * 4, dtype=np.float32)
    attribute.data.foreach_get("color_srgb" if attribute.data_type == "BYTE_COLOR" else "color", values)
    return values.reshape(-1, 4)


# Puts the layers Plynth makes (weathering, wear) before the ones the model came with, so the engines that read only
# the first colour layer of a file read Plynth's. Layers keep their values, types, domains and the active and render
# choices. Returns True when the order changed.
def put_own_first(mesh):
    attributes = mesh.color_attributes
    names = [attribute.name for attribute in attributes]
    wanted = [n for n in names if n.startswith(OWN_PREFIXES)] + [n for n in names if not n.startswith(OWN_PREFIXES)]
    if wanted == names:
        return False
    saved = {a.name: (a.data_type, a.domain, stored_values(a)) for a in attributes}
    active = attributes.active_color_name
    shown = render_name(mesh)
    for name in names:
        attributes.remove(attributes[name])
    for name in wanted:
        kind, domain, values = saved[name]
        layer = attributes.new(name=name, type=kind, domain=domain)
        layer.data.foreach_set("color_srgb" if kind == "BYTE_COLOR" else "color", values.reshape(-1))
    if active in saved:
        attributes.active_color_name = active
    if shown in saved:
        attributes.render_color_index = wanted.index(shown)
    mesh.update()
    return True


# Takes the layers the model came with off a mesh. Returns how many went.
def drop_model_layers(mesh):
    gone = model_layers(mesh)
    for name in gone:
        mesh.color_attributes.remove(mesh.color_attributes[name])
    if MARK in mesh:
        del mesh[MARK]
    return len(gone)
