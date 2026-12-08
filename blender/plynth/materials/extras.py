import re

from .missing import trees_below
from .sources import blend

MAX_STRENGTH = 1000.0
MAX_SCALE = 100.0
WHITE = (1.0, 1.0, 1.0)
# The channel each number of the surface goes with.
SURFACE_MAP = {"emission_strength": "emission", "height_scale": "height", "height_midlevel": "height",
               "displacement": "height", "ior": "transmission", "subsurface_scale": "subsurface_radius",
               "coat_ior": "coat"}
# Numbers that also go with another channel: the IOR a specular map's level is read for, as core keeps it.
ALSO_WITH = {"ior": ("specular",)}


# Says whether a surface number is kept for the maps that were made: its own channel or one of ALSO_WITH has a map.
def keeps_number(key, maps):
    return SURFACE_MAP[key] in maps or any(channel in maps for channel in ALSO_WITH.get(key, ()))


# What Blender calls the way a material's displacement is made, as core writes it.
METHODS = {"BUMP": "bump", "DISPLACEMENT": "displacement", "BOTH": "both"}
# Shaders the maps read or leave out on purpose, which are not reported as lost.
READ_SHADERS = {"ShaderNodeBsdfPrincipled", "ShaderNodeBsdfDiffuse", "ShaderNodeBsdfGlossy", "ShaderNodeBsdfGlass",
                "ShaderNodeBsdfRefraction", "ShaderNodeBsdfTransparent", "ShaderNodeEmission",
                "ShaderNodeBsdfMetallic", "ShaderNodeBsdfTranslucent", "ShaderNodeSubsurfaceScattering",
                "ShaderNodeBsdfSheen"}
# Principled inputs that are on when they differ from these, with the sockets that go with each extra channel.
GREY_CHANNELS = (
    ("specular", "Specular IOR Level", 0.5),
    ("transmission", "Transmission Weight", 0.0),
    ("subsurface", "Subsurface Weight", 0.0),
    ("sheen", "Sheen Weight", 0.0),
    ("coat", "Coat Weight", 0.0),
)
# Channels that only matter when a main channel is on: channel, input, default, the main channel.
FOLLOWERS = (
    ("sheen_roughness", "Sheen Roughness", 0.5, "sheen"),
    ("sheen_tint", "Sheen Tint", WHITE, "sheen"),
    ("coat_roughness", "Coat Roughness", 0.03, "coat"),
)


# Says whether an input is fed by something.
def is_linked(socket):
    return socket is not None and blend.resolve_link(socket) is not None


# Says whether an input is fed by something or holds a value other than the default.
def is_set(socket, default):
    if socket is None:
        return False
    if is_linked(socket):
        return True
    value = socket.default_value
    values = list(value)[:3] if hasattr(value, "__len__") else [value]
    wanted = list(default) if hasattr(default, "__len__") else [default]
    return any(abs(a - b) > 1e-4 for a, b in zip(values, wanted))


# Returns the number an input holds as a float, or the default when it is missing.
def number(socket, default):
    return float(socket.default_value) if socket is not None else default


# Returns a readable name for a shader node the maps cannot carry.
def shader_name(node):
    kind = node.bl_idname
    for prefix in ("ShaderNodeBsdf", "ShaderNode"):
        if kind.startswith(prefix):
            kind = kind[len(prefix):]
            break
    words = re.sub(r"(?<!^)(?=[A-Z])", " ", kind).lower()
    return "anisotropy" if kind == "Anisotropic" else "%s shader" % words


# Returns what the maps cannot carry: shaders that feed the output and are not read, anisotropy, thin film,
# volume, a mix of shaders and the inputs a texture sets that the maps keep as one number.
def not_exact_of(material, principled):
    tree = material.node_tree
    notes = []
    output = blend.output_node(tree)
    if output is not None and is_linked(output.inputs.get("Volume")):
        notes.append("volume")
    mixes = 0
    for inner in trees_below(tree, set()):
        for node in inner.nodes:
            kind = node.bl_idname
            if kind == "ShaderNodeMixShader" and any(o.is_linked for o in node.outputs):
                mixes += 1
            elif (kind.startswith("ShaderNodeBsdf") or kind in ("ShaderNodeSubsurfaceScattering",
                                                                 "ShaderNodeEeveeSpecular")
                  or "Volume" in kind) and kind not in READ_SHADERS and any(o.is_linked for o in node.outputs):
                notes.append(shader_name(node))
    if mixes and sum(1 for n in tree.nodes if n.label == blend.MADE_LABEL and n.bl_idname == "ShaderNodeBsdfPrincipled") > 1:
        notes.append("a mix of shaders")
    if principled is not None:
        if is_set(principled.inputs.get("Anisotropic"), 0.0):
            notes.append("anisotropy")
        if is_set(principled.inputs.get("Thin Film Thickness"), 0.0):
            notes.append("thin film")
        if is_set(principled.inputs.get("Coat Tint"), WHITE) and is_set(principled.inputs.get("Coat Weight"), 0.0):
            notes.append("coat tint")
        if is_linked(principled.inputs.get("IOR")):
            notes.append("a texture on the IOR")
    return list(dict.fromkeys(notes))


# Reads the height of the material: from the output's Displacement input, a Displacement or Bump node with a height
# fed by something. Adds the plan, its socket and the numbers.
def read_height(ctx, material, folder, plans, sockets, surface, notes):
    output = blend.output_node(material.node_tree)
    found = blend.resolve_link(output.inputs["Displacement"]) if output is not None else None
    if found is None:
        return
    node = found[0]
    if node.bl_idname == "ShaderNodeDisplacement":
        scale, midlevel = node.inputs["Scale"], node.inputs["Midlevel"]
        method = METHODS.get(getattr(material, "displacement_method", "BUMP"), "bump")
    elif node.bl_idname == "ShaderNodeBump":
        scale, midlevel = node.inputs["Distance"], None
        method = "bump"
        if node.invert:
            notes.append("an inverted bump")
    else:
        notes.append("a displacement from other nodes")
        return
    socket = node.inputs["Height"]
    if not is_linked(socket):
        return
    plans["height"] = blend.plan_for(ctx, "height", socket, material.name, folder)
    sockets["height"] = socket
    surface["height_scale"] = max(0.0, min(MAX_SCALE, number(scale, 0.0)))
    surface["height_midlevel"] = max(0.0, min(1.0, number(midlevel, 0.5)))
    surface["displacement"] = method
    if is_linked(scale):
        notes.append("a texture on the displacement scale")


# Reads the subsurface of the material: the weight, and the radius with the scale that turns its 0 to 1 map into
# metres.
def read_subsurface(ctx, material, folder, principled, plans, sockets, surface):
    radius = principled.inputs.get("Subsurface Radius")
    scale = number(principled.inputs.get("Subsurface Scale"), 0.05)
    if radius is None:
        return
    if is_linked(radius):
        plans["subsurface_radius"] = blend.plan_for(ctx, "subsurface_radius", radius, material.name, folder)
        sockets["subsurface_radius"] = radius
        surface["subsurface_scale"] = min(MAX_SCALE, scale)
        return
    values = [float(c) for c in radius.default_value[:3]]
    largest = max(values) if max(values) > 0 else 1.0
    plans["subsurface_radius"] = blend.ChannelPlan("subsurface_radius", "color", None, [v / largest for v in values],
                                                   None)
    surface["subsurface_scale"] = min(MAX_SCALE, scale * largest)


# Reads every extra channel of issue 167 from a Principled BSDF. Returns (plans, sockets, surface, not_exact):
# the plan of each channel that is set, the input socket that feeds it, the numbers that go with the maps and what
# could not be kept exactly. A channel left at the Principled default gets no plan.
def capture(ctx, material, principled, folder):
    plans, sockets, surface = {}, {}, {}
    inputs = principled.inputs

    def add(channel, socket):
        plans[channel] = blend.plan_for(ctx, channel, socket, material.name, folder)
        sockets[channel] = socket

    notes = not_exact_of(material, principled)
    strength, colour = inputs.get("Emission Strength"), inputs.get("Emission Color")
    if strength is not None and colour is not None:
        glow = number(strength, 0.0)
        lit = is_linked(strength) or glow > 0.0
        if lit and (is_linked(colour) or max(float(c) for c in colour.default_value[:3]) > 0.0):
            add("emission", colour)
            surface["emission_strength"] = min(MAX_STRENGTH, glow if glow > 0.0 else 1.0)
            if is_linked(strength):
                notes.append("a texture on the emission strength")
    for channel, name, default in GREY_CHANNELS:
        socket = inputs.get(name)
        if is_set(socket, default):
            add(channel, socket)
    for channel, name, default, main in FOLLOWERS:
        socket = inputs.get(name)
        if main in plans and is_set(socket, default):
            add(channel, socket)
    tint = inputs.get("Specular Tint")
    if is_set(tint, WHITE):
        add("specular_tint", tint)
    if "subsurface" in plans:
        read_subsurface(ctx, material, folder, principled, plans, sockets, surface)
    if "coat" in plans:
        normal = inputs.get("Coat Normal")
        if is_linked(normal):
            add("coat_normal", normal)
        surface["coat_ior"] = max(1.0, min(100.0, number(inputs.get("Coat IOR"), 1.5)))
    if "transmission" in plans or "specular" in plans:
        surface["ior"] = max(1.0, min(100.0, number(inputs.get("IOR"), 1.5)))
    read_height(ctx, material, folder, plans, sockets, surface, notes)
    return plans, sockets, surface, list(dict.fromkeys(notes))
