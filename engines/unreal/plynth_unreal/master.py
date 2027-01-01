import unreal

from . import night, texture_settings, ue, virtual_textures
from .errors import LinkError
from .parameters import (COPY_VALUE_NAMES, CUSTOM_DATA_INDEX, EXTRA_SAMPLERS, FEATURES, LEAF_GLASS_UV, MAP_PARAMETERS,
                         POM_FUNCTION, ROOM_UV, SHADING_MODELS, VALUE_PARAMETERS, default_for, default_of)

# Changes when the master graph changes, so an existing master is rebuilt once. 2: glass reflects the room (issue 185).
# 3: each switch use is its own node, so a shared switch no longer takes the inputs of another place. 4: per copy
# variation, the baked shape layer and the interior windows (issues 245 and 257). 5: a tint of zero, which is what a
# component without custom data reads, counts as no tint instead of black. 6: the master is saved with the uses the sends
# need (USAGES). 7: glass draws without the refraction pass (issue 273) and interior windows and far glass light up at
# night from MPC_Plynth (issue 270). 8: an instance whose CopyLane names a lane reads its colour and roughness from
# that lane of the component's custom primitive data, so building materials that differ only in those share one
# instance (issue 268). 9: glass and masked interior windows hide the panes of the still door leaves and window sashes
# while the real doors are there (leaf_panes_kept). 12: a window's lit choice is shifted by the copy's seed the way the
# far version's glow is, and the cell's side and value are worked out so a pane gets one value and the far version's
# bake the same, so the glass twin and the far version light the same windows without speckle. 13: a window whose pane
# carries its room is lit when its room's lights are on (the room switch, room_lights), not by LitShare. 14: the night
# code gets all four room words (13 gave it three and did not compile). 15: a pane's lit value is read only on a
# component with PlynthRoomKnown, since a mesh without the pane marks gives its material UVs in their place, which lit far
# windows in bands. 16: painted wear is blended by the vertex alpha, so a mesh without colours stays clean.
# 17: that alpha is read from the vertex colour's own alpha output, since its first output has only the colour (16 did not
# compile).
GRAPH_VERSION = "master-graph-17"

# The uses every Plynth master is saved with, by the name of the engine's usage: static meshes, Nanite meshes, the
# instanced components joined parts and kit pieces use, and baked lighting for parts a user makes static in a project
# with baked lighting. The editor adds a missing use by itself, but a packaged game cannot and shows the engine's
# default material instead. A use this engine version does not have is left out.
USAGES = ("MATUSAGE_StaticMesh", "MATUSAGE_Nanite", "MATUSAGE_InstancedStaticMeshes", "MATUSAGE_StaticLighting")

# The tag that lists the features the master could not build, so the check can name them later.
TAG_MASTER_PROBLEMS = "PlynthMasterProblems"

# The tag that says how the master chooses the shading model: "override" (each instance's property override) or
# "expression" (the master's own switches).
TAG_SHADING_MODE = "PlynthShadingMode"
MODE_OVERRIDE = "override"
MODE_EXPRESSION = "expression"

# The material output each channel goes to.
OUTPUTS = {
    "base_color": "MP_BASE_COLOR",
    "normal": "MP_NORMAL",
    "roughness": "MP_ROUGHNESS",
    "metallic": "MP_METALLIC",
    "occlusion": "MP_AMBIENT_OCCLUSION",
}

# The values of the kept value parameters when a channel has no map.
KEPT_DEFAULTS = {"BaseColor": (0.8, 0.8, 0.8, 1.0), "Roughness": 0.5, "Metallic": 0.0, "Opacity": 1.0}

# The lowest opacity glass gets from transmission, so the glass tint and reflections stay visible.
GLASS_MIN_OPACITY = 0.04


# Turns on every use of USAGES on a master material, saved with it. Gives the names of the uses it could not set.
def set_usages(material):
    library = unreal.MaterialEditingLibrary
    failed = []
    for name in USAGES:
        usage = ue.enum_value("MaterialUsage", name)
        if usage is None:
            continue
        try:
            setter = getattr(library, "set_base_material_usage", None)
            if setter is not None:
                setter(material, usage, True)
            else:
                library.set_material_usage(material, usage)
        except Exception as error:
            ue.warn("the material %s could not be marked for %s: %s" % (material.get_name(), name, error))
            failed.append(name)
    return failed


# Gives the names of the uses of USAGES a master material lacks, empty when the engine cannot tell.
def missing_usages(material):
    checker = getattr(unreal.MaterialEditingLibrary, "has_material_usage", None)
    if checker is None:
        return []
    missing = []
    for name in USAGES:
        usage = ue.enum_value("MaterialUsage", name)
        if usage is None:
            continue
        try:
            if not checker(material, usage):
                missing.append(name)
        except Exception:
            continue
    return missing


# Returns the sampler type for a texture parameter: the engine's own for the six base channels, the table's for the
# extra ones, the virtual form when the project has virtual textures on.
def sampler_type(channel):
    if channel in EXTRA_SAMPLERS:
        return ue.enum_value("MaterialSamplerType", EXTRA_SAMPLERS[channel])
    try:
        return texture_settings.sampler(channel)
    except Exception:
        return ue.enum_value("MaterialSamplerType", "SAMPLERTYPE_MASKS")


# Returns the key of the master: it changes when the graph, a parameter's default, the virtual texture setting or
# whether the night collection could be made does.
def master_key(value_hash, mode, with_night=True):
    return value_hash("master", GRAPH_VERSION, virtual_textures.key(), mode, parameter_defaults(), bool(with_night))


# Returns every parameter of the master with its default value, so a changed default makes the master again.
def parameter_defaults():
    from .parameters import FEATURES, SETTINGS, VARIATION
    found = {}
    for feature in [SETTINGS, VARIATION] + list(FEATURES.values()):
        for param in feature.params:
            if param.kind != "texture":
                found[param.name] = param.default
    return found


# Connects one expression's output to another's input, or fails the job.
def connect(source, output, target, target_input):
    if not unreal.MaterialEditingLibrary.connect_material_expressions(source, output, target, target_input):
        raise LinkError("material_failed", "Unreal Engine could not connect the Plynth material graph.")


# Holds one material while its graph is built: makes expressions, and makes each named parameter only once.
class Graph:
    # Starts a graph for a material with the default textures its samplers start with.
    def __init__(self, material, defaults):
        self.material = material
        self.defaults = defaults
        self.named = {}
        self.count = 0

    # Adds one expression to the material, at a spot the layout call tidies later.
    def node(self, expression_class, **properties):
        self.count += 1
        x, y = -1400 + (self.count % 6) * 220, (self.count // 6) * 120
        made = unreal.MaterialEditingLibrary.create_material_expression(self.material, expression_class, x, y)
        if made is None:
            raise LinkError("material_failed", "Unreal Engine could not add a %s to a Plynth material."
                            % expression_class.__name__)
        for name, value in properties.items():
            made.set_editor_property(name, value)
        return made

    # Returns the one expression of a named parameter, making it with the maker the first time.
    def parameter(self, name, make):
        if name not in self.named:
            self.named[name] = make()
        return self.named[name]

    # Returns a scalar parameter.
    def scalar(self, name, default=None):
        value = default_of(name) if default is None else default
        return self.parameter(name, lambda: self.node(unreal.MaterialExpressionScalarParameter,
                                                      parameter_name=name, default_value=float(value)))

    # Returns a vector parameter. Its default is four numbers.
    def vector(self, name, default=None):
        red, green, blue, alpha = default_of(name) if default is None else default
        return self.parameter(name, lambda: self.node(unreal.MaterialExpressionVectorParameter,
                                                      parameter_name=name,
                                                      default_value=unreal.LinearColor(red, green, blue, alpha)))

    # Returns a texture sampler parameter that starts with the default texture of a role.
    def sampler(self, name, role, channel):
        def make():
            made = self.node(unreal.MaterialExpressionTextureSampleParameter2D, parameter_name=name,
                             texture=self.defaults[role])
            kind = sampler_type(channel)
            if kind is not None:
                made.set_editor_property("sampler_type", kind)
            return made
        return self.parameter(name, make)

    # Returns a new static switch parameter node that picks one of two expressions. Each place a switch picks gets its
    # own node with the same name, because the engine keeps only the last link into an input: one shared node would
    # hand every place the inputs of the last one.
    def switch(self, name, when_on, when_off, on_output="", off_output=""):
        made = self.node(unreal.MaterialExpressionStaticSwitchParameter, parameter_name=name, default_value=False)
        self.named.setdefault(name, made)
        connect(when_on, on_output, made, "True")
        connect(when_off, off_output, made, "False")
        return made

    # Returns a constant number.
    def number(self, value):
        return self.node(unreal.MaterialExpressionConstant, r=float(value))

    # Returns a constant of three numbers.
    def triple(self, red, green, blue):
        return self.node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(red, green, blue, 1.0))

    # Returns a constant of two numbers.
    def pair(self, first, second):
        return self.node(unreal.MaterialExpressionConstant2Vector, r=float(first), g=float(second))

    # Returns an expression of a class with its inputs connected by name, each as (source, output).
    def op(self, expression_class, inputs, **properties):
        made = self.node(expression_class, **properties)
        for name, (source, source_output) in inputs.items():
            connect(source, source_output, made, name)
        return made

    # Returns a mask that keeps the named components of an expression.
    def mask(self, source, components, output=""):
        flags = dict((letter, letter in components) for letter in "rgba")
        made = self.node(unreal.MaterialExpressionComponentMask, **flags)
        connect(source, output, made, "")
        return made

    # Returns a two input math expression.
    def math(self, expression_class, first, second, first_output="", second_output=""):
        return self.op(expression_class, {"A": (first, first_output), "B": (second, second_output)})

    # Returns an expression with one input.
    def single(self, expression_class, source, **properties):
        return self.op(expression_class, {"": (source, "")}, **properties)

    # Returns a blend of two expressions by an amount.
    def lerp(self, first, second, amount, second_output=""):
        return self.op(unreal.MaterialExpressionLinearInterpolate,
                       {"A": (first, ""), "B": (second, second_output), "Alpha": (amount, "")})


# Returns the world aligned coordinates: the world position in tiles, read on the plane the surface faces
# most (sides use their height, floors and ceilings use the two ground axes).
def world_coordinates(g):
    mul, add = unreal.MaterialExpressionMultiply, unreal.MaterialExpressionAppendVector
    position = g.math(unreal.MaterialExpressionDivide, g.node(unreal.MaterialExpressionWorldPosition),
                      g.scalar("WorldTileSize"))
    px, py, pz = g.mask(position, "r"), g.mask(position, "g"), g.mask(position, "b")
    up = g.math(mul, pz, g.number(-1.0))
    from_x = g.math(add, py, up)
    from_y = g.math(add, px, up)
    from_z = g.math(add, px, py)
    facing = g.single(unreal.MaterialExpressionAbs, g.node(unreal.MaterialExpressionVertexNormalWS))
    nx, ny, nz = g.mask(facing, "r"), g.mask(facing, "g"), g.mask(facing, "b")
    side = g.op(unreal.MaterialExpressionIf, {"A": (nx, ""), "B": (ny, ""), "A > B": (from_x, ""),
                                              "A == B": (from_x, ""), "A < B": (from_y, "")})
    larger = g.math(unreal.MaterialExpressionMax, nx, ny)
    return g.op(unreal.MaterialExpressionIf, {"A": (larger, ""), "B": (nz, ""), "A > B": (side, ""),
                                              "A == B": (side, ""), "A < B": (from_z, "")})


# Returns the surface coordinates every map reads: the mesh's or the world's, turned by Rotation, then scaled
# by Tiling and moved by Offset.
def surface_coordinates(g):
    mesh_uv = g.node(unreal.MaterialExpressionTextureCoordinate)
    start = g.switch("UseWorldMapping", world_coordinates(g), mesh_uv)
    centre = g.pair(0.5, 0.5)
    turns = g.math(unreal.MaterialExpressionDivide, g.scalar("Rotation"), g.number(360.0))
    sine = g.single(unreal.MaterialExpressionSine, turns, period=1.0)
    cosine = g.single(unreal.MaterialExpressionCosine, turns, period=1.0)
    from_centre = g.math(unreal.MaterialExpressionSubtract, start, centre)
    across, down = g.mask(from_centre, "r"), g.mask(from_centre, "g")
    mul, add, sub = (unreal.MaterialExpressionMultiply, unreal.MaterialExpressionAdd,
                     unreal.MaterialExpressionSubtract)
    new_across = g.math(sub, g.math(mul, across, cosine), g.math(mul, down, sine))
    new_down = g.math(add, g.math(mul, across, sine), g.math(mul, down, cosine))
    turned = g.math(add, g.math(unreal.MaterialExpressionAppendVector, new_across, new_down), centre)
    scaled = g.math(mul, turned, g.mask(g.vector("Tiling"), "rg"))
    return g.math(add, scaled, g.mask(g.vector("Offset"), "rg"))


# The default texture role and channel of every feature texture parameter, by parameter name.
FEATURE_TEXTURES = dict((param.name, (param.role, param.channel)) for feature in FEATURES.values()
                        for param in feature.params if param.kind == "texture")


# Returns a feature's sampler read at the coordinates.
def read(g, name, coordinates):
    role, channel = FEATURE_TEXTURES[name]
    sampler = g.sampler(name, role, channel)
    connect(coordinates, "", sampler, "")
    return sampler


# Returns the coordinates after parallax occlusion and whether the engine's function could be used. The height
# parameters are always made, so the master has every parameter even when the function is missing.
def parallax_coordinates(g, coordinates):
    role, channel = FEATURE_TEXTURES["HeightMap"]
    heights = g.parameter("HeightMap", lambda: g.node(unreal.MaterialExpressionTextureObjectParameter,
                                                      parameter_name="HeightMap", texture=g.defaults[role]))
    kind = sampler_type(channel)
    if kind is not None:
        ue.try_set(heights, "sampler_type", kind)
    scale = g.scalar("HeightScale")
    steps = g.scalar("ParallaxSteps")
    midlevel = g.scalar("HeightMidlevel")
    function = unreal.load_object(None, POM_FUNCTION["path"])
    if function is None:
        return None
    call = g.node(unreal.MaterialExpressionMaterialFunctionCall)
    try:
        call.set_material_function(function)
    except Exception:
        call.set_editor_property("material_function", function)
    pick = g.node(unreal.MaterialExpressionConstant4Vector, constant=unreal.LinearColor(1.0, 0.0, 0.0, 0.0))
    try:
        connect(coordinates, "", call, POM_FUNCTION["uvs"])
        connect(heights, "", call, POM_FUNCTION["height_map"])
        connect(pick, "", call, POM_FUNCTION["channel"])
        connect(scale, "", call, POM_FUNCTION["ratio"])
        connect(steps, "", call, POM_FUNCTION["steps"])
    except LinkError:
        return None
    try:
        connect(g.math(unreal.MaterialExpressionSubtract, g.number(1.0), midlevel), "", call, POM_FUNCTION["reference"])
    except LinkError:
        pass
    return call


# Makes the Nanite displacement output: the height map minus its midlevel, times the magnitude, behind UseDisplacement.
# Returns False when this engine has no displacement output or the sample could not be connected.
def displacement(g, coordinates, material):
    center = g.scalar("DisplacementCenter")
    magnitude = g.scalar("DisplacementMagnitude")
    why = ""
    try:
        sample = g.node(unreal.MaterialExpressionTextureSample)
        connect_first(coordinates, sample, ("", "Coordinates", "UVs"))
        connect_first(g.named["HeightMap"], sample, ("TextureObject", "Tex"))
        centred = g.math(unreal.MaterialExpressionSubtract, sample, center, "R")
    except (LinkError, KeyError) as error:
        why = "the height sample could not be connected: %s" % error
        centred = center
    # The switch and both values exist whatever this engine does with the output, so instances can always set them.
    switch = g.switch("UseDisplacement", g.math(unreal.MaterialExpressionMultiply, centred, magnitude), g.number(0.0))
    prop = ue.enum_value("MaterialProperty", "MP_DISPLACEMENT")
    if prop is None:
        why = why or "this engine has no displacement material property"
    elif not why:
        try:
            to_output(switch, "MP_DISPLACEMENT", material)
        except LinkError as error:
            why = str(error)
    if why:
        ue.warn("displacement is not connected: %s" % why)
        return False
    return True


# Returns the expression a channel uses when it has no map: a parameter, or a fixed value.
def fallback(g, channel):
    if channel == "base_color":
        return g.vector("BaseColor", KEPT_DEFAULTS["BaseColor"])
    if channel in VALUE_PARAMETERS:
        name = VALUE_PARAMETERS[channel]
        return g.scalar(name, KEPT_DEFAULTS[name])
    if channel == "normal":
        return g.triple(0.0, 0.0, 1.0)
    return g.number(1.0)


# Returns the expression of a channel: its static switch picks the map or the value.
def channel_source(g, channel, coordinates):
    switch_name, map_name, output = MAP_PARAMETERS[channel]
    sampler = g.sampler(map_name, default_for(channel), channel)
    connect(coordinates, "", sampler, "")
    return g.switch(switch_name, sampler, fallback(g, channel), on_output=output)


# Connects an expression to a material output, or fails the job.
def to_output(source, target, material):
    prop = ue.enum_value("MaterialProperty", target)
    if prop is None or not unreal.MaterialEditingLibrary.connect_material_property(source, "", prop):
        raise LinkError("material_failed", "Unreal Engine could not connect %s of the Plynth master material." % target)


# Connects an optional output and adds its name to the problems when this engine will not take it.
def soft_output(source, target, material, problems, name):
    try:
        to_output(source, target, material)
    except LinkError:
        if name not in problems:
            problems.append(name)


# Returns the packed map's sampler.
def packed_sampler(g, coordinates):
    sampler = g.sampler("ORMMap", "orm", "orm")
    connect(coordinates, "", sampler, "")
    return sampler


# Picks one packed component over a channel's own when UsePackedORM is on.
def with_packed(g, packed, output, own):
    return g.switch("UsePackedORM", packed, own, on_output=output)


# Returns coordinates read from the world position for macro variation, MacroWorldSize centimetres per repeat.
# The two axes mix the ground axes with the height, so walls facing any way and floors all vary.
def macro_world_coordinates(g):
    position = g.math(unreal.MaterialExpressionDivide, g.node(unreal.MaterialExpressionWorldPosition),
                      g.scalar("MacroWorldSize"))
    px, py, pz = g.mask(position, "r"), g.mask(position, "g"), g.mask(position, "b")
    across = g.math(unreal.MaterialExpressionAdd, px, py)
    up = g.math(unreal.MaterialExpressionAdd, pz, g.math(unreal.MaterialExpressionMultiply, px, g.number(0.37)))
    return g.math(unreal.MaterialExpressionAppendVector, across, up)


# Returns the base color: map or value, then tint, then the colour of the copy values (1 unless the instance names a
# lane), then macro variation read from the surface or the world, then the weathering vertex colours.
def base_color(g, coordinates, values):
    color = g.math(unreal.MaterialExpressionMultiply, channel_source(g, "base_color", coordinates),
                   g.vector("Tint"))
    color = code(g, COPY_COLOR_CODE, [("Color", color, ""), ("Values", values, "")], "CMOT_FLOAT3",
                 "Plynth copy colour")
    noise = g.sampler("MacroVariationMap", "noise", "roughness")
    on_surface = g.math(unreal.MaterialExpressionMultiply, coordinates, g.scalar("MacroScale"))
    connect(g.switch("MacroInWorld", macro_world_coordinates(g), on_surface), "", noise, "")
    factor = g.lerp(g.number(1.0), noise, g.scalar("MacroStrength"), second_output="R")
    varied = g.switch("UseMacroVariation", g.math(unreal.MaterialExpressionMultiply, color, factor), color)
    return copy_variation(g, g.switch("UseWeathering", weathered(g, varied), varied))


# Returns the color with the weathering vertex colours blended in: red mixes towards the dirt color, green
# darkens towards the streak color, blue mixes towards the worn color, each by its strength. Plynth writes alpha 0 on the
# points it paints. A mesh without vertex colours reads white with alpha 1, which counts as no weathering.
def weathered(g, color):
    mul, lerp_class = unreal.MaterialExpressionMultiply, unreal.MaterialExpressionLinearInterpolate
    colours = g.node(unreal.MaterialExpressionVertexColor)
    painted = g.lerp(g.mask(colours, "rgb"), g.triple(0.0, 0.0, 0.0), g.mask(colours, "r", "A"))
    dirt = g.math(mul, g.mask(painted, "r"), g.scalar("DirtStrength"))
    streak = g.math(mul, g.mask(painted, "g"), g.scalar("StreakStrength"))
    wear = g.math(mul, g.mask(painted, "b"), g.scalar("WearStrength"))
    dirty = g.op(lerp_class, {"A": (color, ""), "B": (g.vector("DirtColor"), "RGB"), "Alpha": (dirt, "")})
    darker = g.op(lerp_class, {"A": (g.triple(1.0, 1.0, 1.0), ""), "B": (g.vector("StreakColor"), "RGB"),
                               "Alpha": (streak, "")})
    streaked = g.math(mul, dirty, darker)
    return g.op(lerp_class, {"A": (streaked, ""), "B": (g.vector("WearColor"), "RGB"), "Alpha": (wear, "")})


# Returns a scalar or vector parameter read from the component's custom primitive data at its index (issue 245). A
# component without that data reads 0, not the parameter's default, so the variation code treats a zero tint as none.
def custom_primitive(g, name):
    default = default_of(name)
    index = CUSTOM_DATA_INDEX[name]
    if isinstance(default, tuple):
        red, green, blue, alpha = default
        return g.parameter(name, lambda: g.node(unreal.MaterialExpressionVectorParameter, parameter_name=name,
                                                default_value=unreal.LinearColor(red, green, blue, alpha),
                                                use_custom_primitive_data=True, primitive_data_index=index))
    return g.parameter(name, lambda: g.node(unreal.MaterialExpressionScalarParameter, parameter_name=name,
                                            default_value=float(default), use_custom_primitive_data=True,
                                            primitive_data_index=index))


# Returns one float of the per instance custom data of an instanced component, or the fallback when the instance has
# none, which is always so for a component that is not instanced.
def per_instance(g, index, fallback, output=""):
    made = g.node(unreal.MaterialExpressionPerInstanceCustomData, data_index=index)
    connect(fallback, output, made, "DefaultValue")
    return made


# The variation of issue 245, as material code: tint, then dirt where the shape says corners are and wear where it
# says edges are, each raised at random by the copy's own place in the world when PlynthRandom is above 0. With the
# defaults the colour comes out as it went in.
VARIATION_CODE = """
float3 h = frac(sin(float3(dot(Seed, float3(12.9898, 78.233, 37.719)), dot(Seed, float3(39.346, 11.135, 83.155)),
                           dot(Seed, float3(73.156, 52.235, 9.151)))) * 43758.5453);
float3 baseTint = (Var.r + Var.g + Var.b) > 0.0 ? Var.rgb : float3(1.0, 1.0, 1.0);
float3 tint = baseTint * (1.0 + Random * (0.5 * (h.x - 0.5) + 0.25 * (h - 0.5)));
float wear = saturate(Var.a + Random * 0.5 * h.y * h.z);
float dirt = saturate(Dirt + Random * 0.8 * h.y);
float dirtMask = saturate((1.0 - Shape.r) * 1.6 + 0.2);
float wearMask = saturate(saturate((Shape.g - 0.5) * 3.0) + (1.0 - Shape.b) * 0.3);
float3 c = Color * tint;
c = lerp(c, DirtColor, saturate(dirt * dirtMask) * 0.85);
c = lerp(c, WearColor, saturate(wear * wearMask));
return c;
"""


# Returns one named input of a material code expression.
def custom_input(name):
    made = unreal.CustomInput()
    made.set_editor_property("input_name", unreal.Name(name))
    return made


# Returns an expression of material code with named inputs, each as (name, source, output), and a type for its one
# output ("CMOT_FLOAT1" to "CMOT_FLOAT4").
def code(g, text, inputs, output_type, description):
    made = g.node(unreal.MaterialExpressionCustom, code=text, description=description,
                  output_type=ue.enum_value("CustomMaterialOutputType", output_type))
    made.set_editor_property("inputs", [custom_input(name) for name, _, _ in inputs])
    for name, source, output in inputs:
        connect(source, output, made, name)
    return made


# Returns three numbers from 0 to 1 that are the same everywhere on one placed copy and differ from copy to copy: the
# fractions of the copy's place in the world, which the variation code turns into its random values.
def copy_seed(g):
    place = g.math(unreal.MaterialExpressionMultiply, g.node(unreal.MaterialExpressionActorPositionWS),
                   g.number(0.00731))
    return g.single(unreal.MaterialExpressionFrac, place)


# Returns the colour with the copy's variation: tint, wear and dirt from the custom data, placed by the baked shape
# layer when UseShapeWear is on and evenly otherwise. A mesh without vertex colours, alpha 1, gets the even values too.
def copy_variation(g, color):
    variation = custom_primitive(g, "PlynthVariation")
    parts = [per_instance(g, index, variation, output) for index, output in enumerate(("R", "G", "B", "A"))]
    append = unreal.MaterialExpressionAppendVector
    tint_wear = g.math(append, g.math(append, g.math(append, parts[0], parts[1]), parts[2]), parts[3])
    dirt = per_instance(g, CUSTOM_DATA_INDEX["PlynthDirt"], custom_primitive(g, "PlynthDirt"))
    random = per_instance(g, CUSTOM_DATA_INDEX["PlynthRandom"], custom_primitive(g, "PlynthRandom"))
    flat = g.node(unreal.MaterialExpressionConstant4Vector, constant=unreal.LinearColor(1.0, 0.5, 1.0, 1.0))
    colours = g.node(unreal.MaterialExpressionVertexColor)
    baked = g.lerp(g.mask(colours, "rgb"), g.triple(1.0, 0.5, 1.0), g.mask(colours, "r", "A"))
    shape = g.switch("UseShapeWear", baked, flat)
    return code(g, VARIATION_CODE, [("Color", color, ""), ("Var", tint_wear, ""), ("Dirt", dirt, ""),
                                    ("Random", random, ""), ("Seed", copy_seed(g), ""), ("Shape", shape, ""),
                                    ("DirtColor", g.vector("DirtColor"), "RGB"),
                                    ("WearColor", g.vector("WearColor"), "RGB")],
                "CMOT_FLOAT3", "Plynth variation")


# Issue 268: the colour and roughness of a shared instance, from the lane of the component's custom primitive data
# that CopyLane names. CopyLane below 0, which every other instance keeps, and a lane of all zero, which a component
# without that data reads, give 1 for each, so nothing changes; Plynth never shares a colour of all zero this way.
# There is no switch: like the variation, the reads are cheap and a switch would double the shaders.
COPY_VALUES_CODE = """
float4 v = Lane < 0.5 ? L0 : (Lane < 1.5 ? L1 : (Lane < 2.5 ? L2 : L3));
return (Lane > -0.5 && (v.r + v.g + v.b) > 0.0) ? v : float4(1.0, 1.0, 1.0, 1.0);
"""

# The colour times the copy's own colour.
COPY_COLOR_CODE = """
return Color.rgb * Values.rgb;
"""


# Returns one lane of the copy values as four numbers read from the custom primitive data.
def copy_lane(g, name):
    lane = custom_primitive(g, name)
    append = unreal.MaterialExpressionAppendVector
    red_green = g.math(append, lane, lane, "R", "G")
    return g.math(append, g.math(append, red_green, lane, "", "B"), lane, "", "A")


# Returns the copy values of the lane CopyLane names: colour red, green, blue and roughness, each 1 when the
# instance names no lane or the component holds none.
def copy_values(g):
    inputs = [("L%d" % lane, copy_lane(g, name), "") for lane, name in enumerate(COPY_VALUE_NAMES)]
    inputs.append(("Lane", g.scalar("CopyLane"), ""))
    return code(g, COPY_VALUES_CODE, inputs, "CMOT_FLOAT4", "Plynth copy values")


# The interior mapping of issue 257 as material code. The window is cut into rooms of InteriorRoomSize along the wall
# it faces; each room picks a picture of the atlas from its place and the copy's seed, and the view ray is followed
# into a box room so the picture's walls, floor and ceiling move with the angle it is seen from. The pictures are one
# point views of a room with the back wall taking Grid.w of the picture.
INTERIOR_CODE = """
float3 n = float3(Nrm.x, Nrm.y, 0.0);
float len = length(n);
if (len < 0.3) return float3(0.0, 0.0, 0.0);
n /= len;
float3 up = float3(0.0, 0.0, 1.0);
float3 side = cross(n, up);
float2 p = float2(dot(Pos, side) / Room.x, Pos.z / Room.y);
float2 cell = floor(p);
float2 f = frac(p);
float3 v = -Cam;
float3 d = float3(dot(v, side) / Room.x, dot(v, up) / Room.y, -dot(v, n) / Room.z);
float farFrac = clamp(Grid.w, 0.05, 0.95);
float depthScale = 1.0 / (1.0 - farFrac) - 1.0;
d.z = max(d.z, 1e-4) * depthScale;
float3 pos = float3(f * 2.0 - 1.0, -1.0);
float3 id = 1.0 / d;
float3 k = abs(id) - pos * id;
float kMin = min(min(k.x, k.y), k.z);
pos += kMin * d;
float depth = pos.z * 0.5 + 0.5;
float realZ = saturate(depth) / depthScale + 1.0;
depth = (1.0 - 1.0 / realZ) * (depthScale + 1.0);
float2 inside = pos.xy * lerp(1.0, farFrac, depth) * 0.5 + 0.5;
float r = frac(sin(dot(cell + Seed.xy * 97.0, float2(12.9898, 78.233))) * 43758.5453);
float index = min(floor(r * max(Grid.z, 1.0)), max(Grid.z, 1.0) - 1.0);
float column = fmod(index, Grid.x);
float row = floor(index / Grid.x);
if (frac(r * 7.0) > 0.5) inside.x = 1.0 - inside.x;
inside = clamp(inside, 0.002, 0.998);
float2 atlas = (float2(column, row) + float2(inside.x, 1.0 - inside.y)) / Grid.xy;
float2 slope = p / Grid.xy;
return Texture2DSampleGrad(Atlas, AtlasSampler, atlas, ddx(slope), ddy(slope)).rgb;
"""


# Returns a world vector turned into the component's own space.
def to_local(g, source):
    return g.single(unreal.MaterialExpressionTransform, source,
                    transform_source_type=ue.enum_value("MaterialVectorCoordTransformSource", "TRANSFORMSOURCE_WORLD"),
                    transform_type=ue.enum_value("MaterialVectorCoordTransform", "TRANSFORM_LOCAL"))


# Returns the room colour an interior window shows (issue 257), from the atlas, in the component's own space so it
# stays put on a placed copy that is moved or turned.
def interior_color(g):
    atlas = g.parameter("InteriorAtlas", lambda: g.node(unreal.MaterialExpressionTextureObjectParameter,
                                                        parameter_name="InteriorAtlas", texture=g.defaults["color"]))
    kind = sampler_type("base_color")
    if kind is not None:
        ue.try_set(atlas, "sampler_type", kind)
    position = g.single(unreal.MaterialExpressionTransformPosition, g.node(unreal.MaterialExpressionWorldPosition),
                        transform_source_type=ue.enum_value("MaterialPositionTransformSource", "TRANSFORMPOSSOURCE_WORLD"),
                        transform_type=ue.enum_value("MaterialPositionTransformSource", "TRANSFORMPOSSOURCE_LOCAL"))
    normal = to_local(g, g.node(unreal.MaterialExpressionVertexNormalWS))
    camera = to_local(g, g.node(unreal.MaterialExpressionCameraVectorWS))
    grid = g.math(unreal.MaterialExpressionAppendVector, g.vector("InteriorGrid"), g.vector("InteriorGrid"), "RGB", "A")
    return code(g, INTERIOR_CODE, [("Atlas", atlas, ""), ("Pos", position, ""), ("Nrm", normal, ""),
                                   ("Cam", camera, ""), ("Room", g.vector("InteriorRoomSize"), "RGB"),
                                   ("Grid", grid, ""), ("Seed", copy_seed(g), "")],
                "CMOT_FLOAT3", "Plynth interior")


# The night of issue 270 as material code. The window is cut into the same cells as the interior rooms; each cell is
# lit or dark by its place, the side it faces (so a room seen from the front and from the side need not match) and
# the copy's seed, which shifts the cell's value as the far version's glow shifts its baked one (far_proxy GLOW_CODE),
# with LitShare of them lit, and a lit room glows between 0.7 and 1.3 times NightLitGlow by the same hash, so windows
# differ. A pane of the building's glass mesh carries its window's value in V of the leaf marks map (1 plus the value,
# Blender part_glass.mark_window_values), the one the far version's glow bakes, so a window is lit or dark as a whole and
# the same as far away. Other glass, a component without PlynthRoomKnown, works the value out by the pixel: the side is the pane's own flat face turned to the
# camera, one of 64 directions, and the value an integer hash, as far_rules.window_value does; a smoothed vertex normal
# or a sine of a large number gave neighbouring pixels of one pane different values, which showed as speckle. When the
# component carries the room switch (PlynthRoomKnown 1) and the pane its room (U of ROOM_UV), the window is lit when its
# room's bit in PlynthRoomBits is on instead: rooms with lights follow their lights and rooms without stay dark. Gives the factor the room glow is multiplied by and the share of
# the far glass glow shown (also the share of the warm tint). At a NightAmount of 0 it gives exactly 1 and 0, so the day
# look is the one of 0.5.4.
NIGHT_CODE = """
if (Night <= 0.0) return float2(1.0, 0.0);
float lit = 0.0;
float h = 0.0;
bool known = Win >= 0.5;
float value = Win - 1.0;
if (!known) {
    float3 face = cross(ddy(Pos), ddx(Pos));
    if (dot(face, Cam) < 0.0) face = -face;
    float len = length(face);
    if (len > 0.0 && length(face.xy) >= 0.3 * len) {
        int k = ((int)floor(atan2(face.y, face.x) * 10.18591636 + 0.5) + 64) % 64;
        float a = (float)k * 0.09817477;
        float2 cell = floor(float2((Pos.x * sin(a) - Pos.y * cos(a)) / Room.x, Pos.z / Room.y));
        uint v = ((uint)((int)cell.x + 65536) * 73856093u) ^ ((uint)((int)cell.y + 65536) * 19349663u);
        v ^= (uint)k * 83492791u;
        v ^= v >> 13;
        v *= 1540483477u;
        v ^= v >> 15;
        value = (float)(v & 16777215u) / 16777216.0;
        known = true;
    }
}
if (known) {
    h = frac(value + frac(dot(Seed.yz, float2(7.31, 3.77))));
    lit = h < Share ? 1.0 : 0.0;
}
if (Known > 0.5 && RoomOf >= 0.5) {
    int r = (int)floor(RoomOf + 0.5) - 1;
    int w = r / 24;
    float word = w == 0 ? Bits.x : (w == 1 ? Bits.y : (w == 2 ? Bits.z : Bits.w));
    lit = fmod(floor(word / exp2((float)(r % 24))), 2.0) >= 1.0 ? 1.0 : 0.0;
}
float amount = saturate(Night);
float glow = Glow * (0.7 + 0.6 * frac(h * 7.31));
return float2(lerp(1.0, lit > 0.5 ? glow : Dark, amount), amount * lit);
"""


# Returns the night amount and the lit share: the collection's parameters, or fixed day values without it.
def night_inputs(g, collection):
    if collection is None:
        return g.number(night.SCALARS[night.NIGHT_AMOUNT]), g.number(night.SCALARS[night.LIT_SHARE])
    return tuple(g.node(unreal.MaterialExpressionCollectionParameter, collection=collection, parameter_name=name)
                 for name in (night.NIGHT_AMOUNT, night.LIT_SHARE))


# Returns how much of the outside light the room picture of an interior window takes as a surface: all of it by day,
# none at night when UseNightWindows is on. The picture sits on the window, where the moon falls on it as fully as on
# the facade, but a real room gets only a little of it; at night a room shows by its own lamps (the night glow), so an
# unlit room reads dim and a lit one keeps its warm colour. At a NightAmount of 0 nothing changes.
def room_daylight(g, collection):
    amount, _ = night_inputs(g, collection)
    return g.switch("UseNightWindows", g.single(unreal.MaterialExpressionOneMinus, amount), g.number(1.0))


# Returns the emissive colour: the room glow of an interior window or the material's own glow, each lit at night by
# the night code when UseNightWindows is on, a lit room in the warm window colour (far glass adds a warm window glow). With the switch off both are as before.
def night_emissive(g, lit_room, own, collection):
    amount, share = night_inputs(g, collection)
    room_size = g.vector("InteriorRoomSize")
    position = g.single(unreal.MaterialExpressionTransformPosition, g.node(unreal.MaterialExpressionWorldPosition),
                        transform_source_type=ue.enum_value("MaterialPositionTransformSource", "TRANSFORMPOSSOURCE_WORLD"),
                        transform_type=ue.enum_value("MaterialPositionTransformSource", "TRANSFORMPOSSOURCE_LOCAL"))
    camera = to_local(g, g.node(unreal.MaterialExpressionCameraVectorWS))
    known = custom_primitive(g, "PlynthRoomKnown")
    baked = g.math(unreal.MaterialExpressionMultiply, known,
                   g.mask(g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=LEAF_GLASS_UV), "g"))
    room = g.mask(g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=ROOM_UV), "r")
    state = code(g, NIGHT_CODE, [("Pos", position, ""), ("Cam", camera, ""), ("Win", baked, ""), ("RoomOf", room, ""),
                                 ("Known", known, ""),
                                 ("Bits", custom_primitive(g, "PlynthRoomBits"), "RGBA"),
                                 ("Room", room_size, "RGB"), ("Seed", copy_seed(g), ""), ("Night", amount, ""),
                                 ("Share", share, ""),
                                 ("Glow", g.scalar("NightLitGlow"), ""), ("Dark", g.scalar("NightDarkGlow"), "")],
                 "CMOT_FLOAT2", "Plynth night")
    mul = unreal.MaterialExpressionMultiply
    # A lit room takes the warm colour of the far glass glow, so near and far windows match; by day it stays white.
    tint = g.lerp(g.triple(1.0, 1.0, 1.0), g.vector("NightWindowColor"), g.mask(state, "g"))
    room = g.switch("UseNightWindows", g.math(mul, g.math(mul, lit_room, g.mask(state, "r")), tint), lit_room)
    window = g.math(mul, g.math(mul, g.vector("NightWindowColor"), g.scalar("NightWindowStrength"), "RGB"),
                    g.mask(state, "g"))
    glass = g.switch("UseNightWindows", g.math(unreal.MaterialExpressionAdd, own, window), own)
    return g.switch("UseInteriorMapping", room, glass)


# Returns the normal: the map or flat, the detail map when on, then the strength.
def normal(g, coordinates):
    own = channel_source(g, "normal", coordinates)
    detail = g.sampler("DetailNormalMap", "normal", "normal")
    connect(g.math(unreal.MaterialExpressionMultiply, coordinates, g.scalar("DetailTiling")), "", detail, "")
    softened = g.lerp(g.triple(0.0, 0.0, 1.0), detail, g.scalar("DetailNormalStrength"), second_output="RGB")
    sideways = g.math(unreal.MaterialExpressionAppendVector,
                      g.math(unreal.MaterialExpressionAdd, g.mask(own, "rg"), g.mask(softened, "rg")),
                      g.math(unreal.MaterialExpressionMultiply, g.mask(own, "b"), g.mask(softened, "b")))
    mixed = g.switch("UseDetailNormal", g.single(unreal.MaterialExpressionNormalize, sideways), own)
    full = g.lerp(g.triple(0.0, 0.0, 1.0), mixed, g.scalar("NormalStrength"))
    return g.single(unreal.MaterialExpressionNormalize, full)


# Makes the normal output. With a clear coat normal map the coat takes that map and the base normal goes to the
# second (bottom) normal of the coat; otherwise the one normal is used. Returns the feature names it could not build.
def normal_output(g, coordinates, material):
    own = normal(g, coordinates)
    coat = read(g, "ClearCoatNormalMap", coordinates)
    to_output(g.switch("UseClearCoatNormal", coat, own, on_output="RGB"), OUTPUTS["normal"], material)
    output_class = getattr(unreal, "MaterialExpressionClearCoatNormalCustomOutput", None)
    if output_class is None:
        return ["coat_normal"]
    try:
        bottom = g.node(output_class)
        connect(own, "", bottom, "")
    except LinkError:
        return ["coat_normal"]
    return []


# Returns the emissive color: color times strength, taken from the map when UseEmissiveMap is on.
def emissive(g, coordinates):
    sampler = read(g, "EmissiveMap", coordinates)
    color = g.vector("EmissiveColor")
    shown = g.switch("UseEmissiveMap", g.math(unreal.MaterialExpressionMultiply, sampler, color, "RGB"), color)
    glow = g.math(unreal.MaterialExpressionMultiply, shown, g.scalar("EmissiveStrength"))
    return g.switch("UseEmissive", glow, g.triple(0.0, 0.0, 0.0))


# Returns the transmission amount: its map when UseTransmissionMap is on, else the number.
def transmission_amount(g, coordinates):
    return g.switch("UseTransmissionMap", read(g, "TransmissionMap", coordinates), g.scalar("Transmission"),
                    on_output="R")


# Returns the opacity glass shows: the channel's own opacity, lowered by the transmission and never below the floor.
def glass_opacity(g, own, coordinates):
    clear = g.single(unreal.MaterialExpressionOneMinus, transmission_amount(g, coordinates))
    lowest = g.math(unreal.MaterialExpressionMax, g.math(unreal.MaterialExpressionMin, own, clear),
                    g.number(GLASS_MIN_OPACITY))
    return g.switch("UseTransmission", lowest, own)


# Returns what keeps a pane: 0 on the panes of the still door leaves and window sashes while the building's real doors
# are there (0.6.0), 1 everywhere else. The building's glass mesh marks those panes with 1 in UV channel LEAF_GLASS_UV,
# and the near openings component sets PlynthLeafGlass in the glass component's custom primitive data to 1 while the
# real doors, which carry their own glass, stand in the leaves' place. Any other mesh or component reads 0 and keeps
# everything. It multiplies the glass opacity and the opacity mask, so an interior window, which is masked, hides the
# panes too.
def leaf_panes_kept(g):
    marks = g.mask(g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=LEAF_GLASS_UV), "r")
    hidden = g.math(unreal.MaterialExpressionMultiply, marks, custom_primitive(g, "PlynthLeafGlass"))
    return g.single(unreal.MaterialExpressionOneMinus, hidden)


# Makes the outputs of the surface models and the extra channels: subsurface, sheen (cloth), clear coat, specular,
# transmission. The model itself is chosen by each instance's shading model override, or by this material's own
# switches in the expression mode. kept (leaf_panes_kept) takes the still leaves' panes out of the glass opacity.
# Returns the names of the features this engine would not take.
def surface_outputs(g, material, coordinates, mode, opacity, problems, kept):
    mul = unreal.MaterialExpressionMultiply
    black = g.triple(0.0, 0.0, 0.0)
    strength = g.single(unreal.MaterialExpressionSaturate, g.math(
        mul, g.switch("UseSubsurfaceMap", read(g, "SubsurfaceMap", coordinates), g.scalar("SubsurfaceOpacity"),
                      on_output="R"), g.scalar("SubsurfaceScale")))
    skin = g.math(mul, g.vector("SubsurfaceColor"), read(g, "SubsurfaceRadiusMap", coordinates), "", "RGB")
    amount = g.switch("UseSheenMap", read(g, "SheenMap", coordinates), g.scalar("Sheen"), on_output="R")
    fuzz = g.math(mul, g.vector("SheenTint"), read(g, "SheenTintMap", coordinates), "", "RGB")
    coat = g.switch("UseClearCoatMap", read(g, "ClearCoatMap", coordinates), g.scalar("ClearCoat"), on_output="R")
    coat_rough = g.math(mul, g.scalar("ClearCoatRoughness"), read(g, "ClearCoatRoughnessMap", coordinates), "", "R")
    soft_output(g.switch("UseSheen", fuzz, g.switch("UseSubsurface", skin, black)), "MP_SUBSURFACE_COLOR", material,
                problems, "subsurface_color")
    soft_output(g.switch("UseSheen", amount, g.switch("UseClearCoat", coat, g.number(0.0))), "MP_CUSTOM_DATA_0",
                material, problems, "custom_data")
    soft_output(g.switch("UseClearCoat", coat_rough, g.number(0.0)), "MP_CUSTOM_DATA_1", material, problems,
                "custom_data")
    shown = g.math(mul, glass_opacity(g, opacity, coordinates), kept)
    soft_output(g.switch("UseSubsurface", strength, shown), "MP_OPACITY", material, problems, "opacity")
    plain = g.number(0.5)
    shown = g.switch("UseSpecularMap", read(g, "SpecularMap", coordinates), g.scalar("Specular"), on_output="R")
    soft_output(g.switch("UseSpecular", shown, plain), "MP_SPECULAR", material, problems, "specular")
    if mode == MODE_EXPRESSION:
        models = ue.enum_value
        nodes = dict((name, g.node(unreal.MaterialExpressionShadingModel,
                                   shading_model=models("MaterialShadingModel", engine_name)))
                     for name, engine_name in SHADING_MODELS.items())
        chosen = g.switch("UseSheen", nodes["sheen"], g.switch("UseSubsurface", nodes["subsurface"],
                                                              g.switch("UseClearCoat", nodes["clear_coat"],
                                                                       nodes["standard"])))
        soft_output(chosen, "MP_SHADING_MODEL", material, problems, "shading_model")


# Returns True when a material instance of this engine can override the shading model: the base property overrides
# have both the switch and the value, and the value reads back after it is set.
def override_available():
    try:
        scratch = unreal.new_object(unreal.MaterialInstanceConstant)
        overrides = scratch.get_editor_property("base_property_overrides")
        wanted = ue.enum_value("MaterialShadingModel", SHADING_MODELS["clear_coat"])
        overrides.set_editor_property("override_shading_model", True)
        overrides.set_editor_property("shading_model", wanted)
        scratch.set_editor_property("base_property_overrides", overrides)
        back = scratch.get_editor_property("base_property_overrides")
        return bool(back.get_editor_property("override_shading_model")) and \
            back.get_editor_property("shading_model") == wanted
    except Exception as error:
        ue.warn("shading model overrides are not available here (%s), so the master picks the model itself" % error)
        return False


# Connects an expression to the first of the input names the engine accepts, or fails the job.
def connect_first(source, target, names):
    for name in names:
        if unreal.MaterialEditingLibrary.connect_material_expressions(source, "", target, name):
            return
    raise LinkError("material_failed", "Unreal Engine could not connect the Plynth material graph.")


# Builds the master graph and returns the names of the features it could not build (normally none). collection is
# MPC_Plynth, or None when it could not be made: the windows then keep the day look and "night" is a problem.
def build_graph(material, defaults, mode, collection=None):
    problems = []
    g = Graph(material, defaults)
    ue.try_set(material, "blend_mode", ue.enum_value("BlendMode", "BLEND_OPAQUE"))
    ue.try_set(material, "two_sided", False)
    lighting = ue.enum_value("TranslucencyLightingMode", "TLM_SURFACE_PER_PIXEL_LIGHTING")
    if lighting is not None:
        ue.try_set(material, "translucency_lighting_mode", lighting)
    # Issue 185: translucent glass shows the reflections of the room and the sky as Blender's glass does, instead of
    # only the light the lighting volume gives it, which made it darker. Left alone where the engine has no such
    # property.
    if ue.try_get(material, "screen_space_reflections", None) is not None:
        ue.try_set(material, "screen_space_reflections", True)
    # Issue 273: Plynth's glass is flat and bends no light, so the refraction output stays unconnected and the method
    # is none. The engine decides the refraction pass for the whole master, not per instance, so this is the only way
    # to keep glass out of that pass.
    method = ue.enum_value("RefractionMode", "RM_NONE")
    if method is not None:
        ue.try_set(material, "refraction_method", method)
    if mode == MODE_EXPRESSION:
        ue.try_set(material, "shading_model", ue.enum_value("MaterialShadingModel", "MSM_FROM_MATERIAL_EXPRESSIONS"))
    else:
        ue.try_set(material, "shading_model", ue.enum_value("MaterialShadingModel", SHADING_MODELS["standard"]))
    flat = surface_coordinates(g)
    shifted = parallax_coordinates(g, flat)
    if shifted is None:
        problems.append("height")
        coordinates = g.switch("UseHeight", flat, flat)
    else:
        coordinates = g.switch("UseHeight", shifted, flat, on_output=POM_FUNCTION["output"])
    if not displacement(g, coordinates, material):
        problems.append("displacement")
    packed = packed_sampler(g, coordinates)
    saturate = unreal.MaterialExpressionSaturate
    scaled = unreal.MaterialExpressionMultiply
    room = interior_color(g)
    shown = g.math(unreal.MaterialExpressionAdd, g.vector("InteriorReflection"), g.math(
        unreal.MaterialExpressionMultiply, g.math(unreal.MaterialExpressionMultiply, room, g.number(0.08)),
        room_daylight(g, collection)), "RGB")
    values = copy_values(g)
    to_output(g.switch("UseInteriorMapping", shown, base_color(g, coordinates, values)), OUTPUTS["base_color"],
              material)
    problems.extend(normal_output(g, coordinates, material))
    rough = with_packed(g, packed, "G", channel_source(g, "roughness", coordinates))
    cloth = g.lerp(rough, g.math(scaled, g.scalar("SheenRoughness"), read(g, "SheenRoughnessMap", coordinates), "", "R"),
                   g.switch("UseSheenMap", read(g, "SheenMap", coordinates), g.scalar("Sheen"), on_output="R"))
    rough = g.switch("UseSheen", cloth, rough)
    rough = g.math(scaled, g.math(scaled, rough, g.scalar("RoughnessScale")), g.mask(values, "a"))
    to_output(g.single(saturate, rough), OUTPUTS["roughness"], material)
    metal = with_packed(g, packed, "B", channel_source(g, "metallic", coordinates))
    to_output(g.single(saturate, g.math(scaled, metal, g.scalar("MetallicScale"))), OUTPUTS["metallic"], material)
    occlusion = with_packed(g, packed, "R", channel_source(g, "occlusion", coordinates))
    to_output(g.lerp(g.number(1.0), occlusion, g.scalar("OcclusionStrength")), OUTPUTS["occlusion"], material)
    opacity = channel_source(g, "opacity", coordinates)
    kept = leaf_panes_kept(g)
    to_output(g.math(unreal.MaterialExpressionMultiply, opacity, kept), "MP_OPACITY_MASK", material)
    lit_room = g.math(unreal.MaterialExpressionMultiply, room, g.scalar("InteriorLight"))
    if collection is None:
        problems.append("night")
    to_output(night_emissive(g, lit_room, emissive(g, coordinates), collection), "MP_EMISSIVE_COLOR", material)
    surface_outputs(g, material, coordinates, mode, opacity, problems, kept)
    unreal.MaterialEditingLibrary.layout_material_expressions(material)
    unreal.MaterialEditingLibrary.recompile_material(material)
    return problems
