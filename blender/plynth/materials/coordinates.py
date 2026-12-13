# Which material nodes read something the UV square does not have, and which of those a surface bake can feed.

# Nodes whose result depends on the object or the view, so it looks different on the flat UV square.
OBJECT_BOUND = {
    "ShaderNodeNewGeometry", "ShaderNodeObjectInfo", "ShaderNodeCameraData", "ShaderNodeLayerWeight",
    "ShaderNodeFresnel", "ShaderNodeLightPath", "ShaderNodeAmbientOcclusion", "ShaderNodeBevel",
    "ShaderNodeTangent", "ShaderNodeAttribute", "ShaderNodeVertexColor", "ShaderNodeWireframe",
    "ShaderNodeParticleInfo", "ShaderNodeHairInfo", "ShaderNodePointInfo", "ShaderNodeVolumeInfo",
    "ShaderNodeUVAlongStroke", "ShaderNodeTexEnvironment", "ShaderNodeTexSky",
}
# Nodes that read a colour layer (vertex colours) of the model.
COLOUR_NODES = {"ShaderNodeVertexColor", "ShaderNodeAttribute"}
# Procedural textures that use generated (object bound) coordinates when nothing is linked to Vector.
GENERATED_BY_DEFAULT = {
    "ShaderNodeTexNoise", "ShaderNodeTexVoronoi", "ShaderNodeTexMusgrave", "ShaderNodeTexWave",
    "ShaderNodeTexMagic", "ShaderNodeTexGradient", "ShaderNodeTexChecker", "ShaderNodeTexBrick",
}
# The outputs of the Texture Coordinate and Geometry nodes a surface bake can feed from the model's own surface.
SURFACE_TEXTURE_OUTPUTS = ("UV", "Object", "Generated")
SURFACE_GEOMETRY_OUTPUTS = ("Position",)


# Returns the nodes that feed one node, the node included.
def upstream(node):
    seen = {}
    pending = [node]
    while pending:
        current = pending.pop()
        if current.name in seen:
            continue
        seen[current.name] = current
        for socket in current.inputs:
            for link in socket.links:
                pending.append(link.from_node)
    return list(seen.values())


# Says whether a node reads something the UV square does not have: object, view or generated coordinates.
def is_object_bound(node):
    kind = node.bl_idname
    if kind in OBJECT_BOUND:
        return True
    if kind == "ShaderNodeTexCoord":
        return any(output.is_linked and output.name != "UV" for output in node.outputs)
    if kind in GENERATED_BY_DEFAULT:
        return not node.inputs["Vector"].is_linked
    if kind == "ShaderNodeTexImage":
        return node.projection != "FLAT"
    if kind == "ShaderNodeGroup" and node.node_tree is not None:
        return any(is_object_bound(inner) for inner in node.node_tree.nodes)
    return False


# Says whether the object bound part of a node is only object, generated or position coordinates or a colour layer
# of the model, which a surface bake can give from the model's own surface. colours holds the names of the model's
# colour layers that hold something. What depends on the view (Fresnel, Layer Weight, Light Path, Camera Data,
# Ambient Occlusion, Bevel) and what reads data it does not carry over (another Attribute, Object Info, Tangent,
# non flat image projections) cannot be fed, so such a node is still approximated.
def surface_feedable(node, colours=()):
    kind = node.bl_idname
    if kind == "ShaderNodeVertexColor":
        return bool(colours) and (not node.layer_name or node.layer_name in colours)
    if kind == "ShaderNodeAttribute":
        return node.attribute_type == "GEOMETRY" and node.attribute_name in colours
    if kind == "ShaderNodeTexCoord":
        return all(o.name in SURFACE_TEXTURE_OUTPUTS for o in node.outputs if o.is_linked)
    if kind == "ShaderNodeNewGeometry":
        return all(o.name in SURFACE_GEOMETRY_OUTPUTS for o in node.outputs if o.is_linked)
    if kind in GENERATED_BY_DEFAULT:
        return True
    if kind == "ShaderNodeGroup" and node.node_tree is not None:
        return all(surface_feedable(inner, colours) for inner in node.node_tree.nodes if is_object_bound(inner))
    return False


# Returns the nodes feeding a node that stay approximated even with a surface bake.
def blocking_nodes(node, colours=()):
    return [n for n in upstream(node) if is_object_bound(n) and not surface_feedable(n, colours)]


# Returns the nodes feeding a node that a surface bake feeds from the model's surface.
def feedable_nodes(node, colours=()):
    return [n for n in upstream(node) if is_object_bound(n) and surface_feedable(n, colours)]
