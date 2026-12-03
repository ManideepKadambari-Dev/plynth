import os
import shutil
import struct
import tempfile
import zlib

import unreal

from .. import importing, pngs, texture_settings, ue
from ..context import value_hash
from ..errors import LinkError
from ..parameters import (DEFAULT_DETAIL_NORMAL, DEFAULT_NOISE, DEFAULT_TEXTURES, FEATURES, MAP_PARAMETERS,
                          PARENT_CHANNELS, PARENTS, POM_FUNCTION, VALUE_PARAMETERS, default_for, default_of,
                          detail_normal_values, noise_values)
from ..registry import step

# Changes when the parent graphs change, so existing parents are rebuilt once.
GRAPH_VERSION = "parent-graph-3"

# The tag that lists the features a parent could not build, so the check can name them later.
TAG_PARENT_PROBLEMS = "PlynthParentProblems"

BLEND_MODES = {"opaque": "BLEND_OPAQUE", "masked": "BLEND_MASKED", "translucent": "BLEND_TRANSLUCENT"}

# The material output each channel goes to, by blend.
OUTPUTS = {
    "base_color": "MP_BASE_COLOR",
    "normal": "MP_NORMAL",
    "roughness": "MP_ROUGHNESS",
    "metallic": "MP_METALLIC",
    "occlusion": "MP_AMBIENT_OCCLUSION",
}
OPACITY_OUTPUTS = {"masked": "MP_OPACITY_MASK", "translucent": "MP_OPACITY"}

# The values of the kept value parameters when a channel has no map.
KEPT_DEFAULTS = {"BaseColor": (0.8, 0.8, 0.8, 1.0), "Roughness": 0.5, "Metallic": 0.0, "Opacity": 1.0}


# Makes the parents' default textures and the three parent materials in Materials/.
@step("parents", 60, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    ue.make_folder(ctx.materials_folder)
    defaults = default_textures(ctx)
    for blend, name in PARENTS.items():
        ctx.parents[blend] = parent_material(ctx, blend, name, defaults)


# Writes a grey noise picture as an 8 bit RGB PNG file.
def write_noise(path, size, seed):
    values = noise_values(size, seed)
    write_rgb(path, size, [(value, value, value) for value in values])


# Writes the detail normal picture as an 8 bit RGB PNG file.
def write_detail_normal(path, size, seed, strength):
    write_rgb(path, size, detail_normal_values(size, seed, strength))


# Writes size by size colours, row by row, as an 8 bit RGB PNG file.
def write_rgb(path, size, colours):
    rows = []
    for y in range(size):
        row = bytearray(b"\x00")
        for colour in colours[y * size:(y + 1) * size]:
            row += bytes(colour)
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n")
        handle.write(pngs.chunk(b"IHDR", header))
        handle.write(pngs.chunk(b"IDAT", zlib.compress(b"".join(rows), 9)))
        handle.write(pngs.chunk(b"IEND", b""))


# Returns what to make for each default texture: role, name, fingerprint, channel, sRGB and color (None for
# the noise and the detail normal, which are drawn).
def default_plan():
    plan = []
    for role, (name, rgb, channel, srgb) in DEFAULT_TEXTURES.items():
        plan.append((role, name, value_hash("default texture", rgb, channel, srgb), channel, srgb, rgb))
    plan.append((DEFAULT_NOISE["role"], DEFAULT_NOISE["name"], value_hash("default noise", DEFAULT_NOISE),
                 DEFAULT_NOISE["channel"], DEFAULT_NOISE["srgb"], None))
    plan.append((DEFAULT_DETAIL_NORMAL["role"], DEFAULT_DETAIL_NORMAL["name"],
                 value_hash("default detail normal", DEFAULT_DETAIL_NORMAL), DEFAULT_DETAIL_NORMAL["channel"],
                 DEFAULT_DETAIL_NORMAL["srgb"], None))
    return plan


# Makes the small default textures the parents' samplers start with and returns them by role.
def default_textures(ctx):
    made = {}
    scratch = None
    try:
        for role, name, source_hash, channel, srgb, rgb in default_plan():
            path = ctx.materials_folder + "/" + name
            asset = ue.load(path)
            if ctx.unchanged(asset, source_hash):
                ctx.claim(asset, path, "unchanged")
            else:
                if scratch is None:
                    scratch = tempfile.mkdtemp(prefix="plynth_unreal_")
                filename = os.path.join(scratch, name + ".png")
                if role == DEFAULT_DETAIL_NORMAL["role"]:
                    write_detail_normal(filename, DEFAULT_DETAIL_NORMAL["size"], DEFAULT_DETAIL_NORMAL["seed"],
                                        DEFAULT_DETAIL_NORMAL["strength"])
                elif rgb is None:
                    write_noise(filename, DEFAULT_NOISE["size"], DEFAULT_NOISE["seed"])
                else:
                    pngs.write_solid(filename, rgb)
                action = "created" if asset is None else "updated"
                asset = importing.import_texture(filename, ctx.materials_folder, name)
                texture_settings.apply(asset, channel, srgb)
                ctx.claim(asset, path, action, source_hash)
            made[role] = asset
    finally:
        if scratch is not None:
            shutil.rmtree(scratch, ignore_errors=True)
    return made


# Returns the parent material for a blend, made or rebuilt when it is missing or out of date.
def parent_material(ctx, blend, name, defaults):
    path = ctx.materials_folder + "/" + name
    source_hash = value_hash("parent", blend, GRAPH_VERSION)
    material = ue.load(path)
    if ctx.unchanged(material, source_hash) and isinstance(material, unreal.Material):
        ctx.claim(material, path, "unchanged")
        return material
    action = "created" if material is None else "updated"
    if material is None:
        tools = unreal.AssetToolsHelpers.get_asset_tools()
        material = tools.create_asset(name, ctx.materials_folder, unreal.Material, unreal.MaterialFactoryNew())
    if not isinstance(material, unreal.Material):
        raise LinkError("material_failed", "Unreal Engine could not make the material %s." % path)
    unreal.MaterialEditingLibrary.delete_all_material_expressions(material)
    problems = build_graph(material, blend, defaults)
    ctx.claim(material, path, action, source_hash)
    ue.set_tag(material, TAG_PARENT_PROBLEMS, ",".join(problems))
    for problem in problems:
        ue.warn("the %s parent could not build the %s feature; its switch does nothing" % (blend, problem))
    return material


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
            sampler_type = texture_settings.sampler(channel)
            if sampler_type is not None:
                made.set_editor_property("sampler_type", sampler_type)
            return made
        return self.parameter(name, make)

    # Returns a static switch parameter that picks one of two expressions.
    def switch(self, name, when_on, when_off, on_output="", off_output=""):
        made = self.parameter(name, lambda: self.node(unreal.MaterialExpressionStaticSwitchParameter,
                                                      parameter_name=name, default_value=False))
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


# Returns the coordinates after parallax occlusion and whether the engine's function could be used. The height
# parameters are always made, so the parent has every parameter even when the function is missing.
def parallax_coordinates(g, coordinates):
    heights = g.parameter("HeightMap", lambda: g.node(unreal.MaterialExpressionTextureObjectParameter,
                                                      parameter_name="HeightMap", texture=g.defaults["height"]))
    scale = g.scalar("HeightScale")
    steps = g.scalar("ParallaxSteps")
    function = unreal.load_object(None, POM_FUNCTION["path"])
    if function is None:
        return None
    call = g.node(unreal.MaterialExpressionMaterialFunctionCall)
    try:
        call.set_material_function(function)
    except Exception:
        call.set_editor_property("material_function", function)
    channel = g.node(unreal.MaterialExpressionConstant4Vector, constant=unreal.LinearColor(1.0, 0.0, 0.0, 0.0))
    try:
        connect(coordinates, "", call, POM_FUNCTION["uvs"])
        connect(heights, "", call, POM_FUNCTION["height_map"])
        connect(channel, "", call, POM_FUNCTION["channel"])
        connect(scale, "", call, POM_FUNCTION["ratio"])
        connect(steps, "", call, POM_FUNCTION["steps"])
    except LinkError:
        return None
    return call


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
        raise LinkError("material_failed", "Unreal Engine could not connect %s of a Plynth material." % target)


# Returns the packed map's sampler.
def packed_sampler(g, coordinates):
    sampler = g.sampler("ORMMap", "orm", "roughness")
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


# Returns the base color: map or value, then tint, then macro variation read from the surface or the world, then
# the weathering vertex colours for the blends that have them.
def base_color(g, coordinates, blend):
    color = g.math(unreal.MaterialExpressionMultiply, channel_source(g, "base_color", coordinates),
                   g.vector("Tint"))
    noise = g.sampler("MacroVariationMap", "noise", "roughness")
    on_surface = g.math(unreal.MaterialExpressionMultiply, coordinates, g.scalar("MacroScale"))
    connect(g.switch("MacroInWorld", macro_world_coordinates(g), on_surface), "", noise, "")
    factor = g.lerp(g.number(1.0), noise, g.scalar("MacroStrength"), second_output="R")
    varied = g.switch("UseMacroVariation", g.math(unreal.MaterialExpressionMultiply, color, factor), color)
    if blend not in FEATURES["weathering"].blends:
        return varied
    return g.switch("UseWeathering", weathered(g, varied), varied)


# Returns the color with the weathering vertex colours blended in: red mixes towards the dirt color, green
# darkens towards the streak color, blue mixes towards the worn color, each by its strength.
def weathered(g, color):
    mul, lerp_class = unreal.MaterialExpressionMultiply, unreal.MaterialExpressionLinearInterpolate
    painted = g.node(unreal.MaterialExpressionVertexColor)
    dirt = g.math(mul, g.mask(painted, "r"), g.scalar("DirtStrength"))
    streak = g.math(mul, g.mask(painted, "g"), g.scalar("StreakStrength"))
    wear = g.math(mul, g.mask(painted, "b"), g.scalar("WearStrength"))
    dirty = g.op(lerp_class, {"A": (color, ""), "B": (g.vector("DirtColor"), "RGB"), "Alpha": (dirt, "")})
    darker = g.op(lerp_class, {"A": (g.triple(1.0, 1.0, 1.0), ""), "B": (g.vector("StreakColor"), "RGB"),
                               "Alpha": (streak, "")})
    streaked = g.math(mul, dirty, darker)
    return g.op(lerp_class, {"A": (streaked, ""), "B": (g.vector("WearColor"), "RGB"), "Alpha": (wear, "")})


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


# Returns the emissive color: color times strength, taken from the map when UseEmissiveMap is on.
def emissive(g, coordinates):
    sampler = g.sampler("EmissiveMap", "emissive", "base_color")
    connect(coordinates, "", sampler, "")
    color = g.vector("EmissiveColor")
    shown = g.switch("UseEmissiveMap", g.math(unreal.MaterialExpressionMultiply, sampler, color, "RGB"), color)
    glow = g.math(unreal.MaterialExpressionMultiply, shown, g.scalar("EmissiveStrength"))
    return g.switch("UseEmissive", glow, g.triple(0.0, 0.0, 0.0))


# Makes the shading model choice and the subsurface and clear coat outputs, for the blends that have them. This
# engine's Python does not offer the shading model and custom data outputs, so then the parameters are still made
# but not connected, the material stays default lit, and the name of the feature is returned.
def lit_extras(g, material):
    needed = ("MP_SHADING_MODEL", "MP_CUSTOM_DATA_0", "MP_CUSTOM_DATA_1", "MP_SUBSURFACE_COLOR")
    available = all(ue.enum_value("MaterialProperty", name) is not None for name in needed)
    models = ue.enum_value
    from_expressions = models("MaterialShadingModel", "MSM_FROM_MATERIAL_EXPRESSIONS")
    if not available or from_expressions is None:
        g.switch("UseSubsurface", g.vector("SubsurfaceColor"), g.triple(0.0, 0.0, 0.0))
        g.switch("UseSubsurface", g.scalar("SubsurfaceOpacity"), g.number(1.0))
        g.switch("UseClearCoat", g.scalar("ClearCoat"), g.number(0.0))
        g.switch("UseClearCoat", g.scalar("ClearCoatRoughness"), g.number(0.0))
        return ["shading_model"]
    material.set_editor_property("shading_model", from_expressions)
    default_model = g.node(unreal.MaterialExpressionShadingModel,
                           shading_model=models("MaterialShadingModel", "MSM_DEFAULT_LIT"))
    coat_model = g.node(unreal.MaterialExpressionShadingModel,
                        shading_model=models("MaterialShadingModel", "MSM_CLEAR_COAT"))
    skin_model = g.node(unreal.MaterialExpressionShadingModel,
                        shading_model=models("MaterialShadingModel", "MSM_SUBSURFACE"))
    chosen = g.switch("UseSubsurface", skin_model, g.switch("UseClearCoat", coat_model, default_model))
    to_output(chosen, "MP_SHADING_MODEL", material)
    to_output(g.switch("UseSubsurface", g.vector("SubsurfaceColor"), g.triple(0.0, 0.0, 0.0)),
              "MP_SUBSURFACE_COLOR", material)
    to_output(g.switch("UseSubsurface", g.scalar("SubsurfaceOpacity"), g.number(1.0)), "MP_OPACITY", material)
    to_output(g.switch("UseClearCoat", g.scalar("ClearCoat"), g.number(0.0)), "MP_CUSTOM_DATA_0", material)
    to_output(g.switch("UseClearCoat", g.scalar("ClearCoatRoughness"), g.number(0.0)), "MP_CUSTOM_DATA_1",
              material)
    return []


# Builds a parent graph and returns the names of the features it could not build (normally none).
def build_graph(material, blend, defaults):
    problems = []
    g = Graph(material, defaults)
    blend_mode = ue.enum_value("BlendMode", BLEND_MODES[blend])
    if blend_mode is not None:
        material.set_editor_property("blend_mode", blend_mode)
    if blend == "translucent":
        lighting = ue.enum_value("TranslucencyLightingMode", "TLM_SURFACE_PER_PIXEL_LIGHTING")
        if lighting is not None:
            ue.try_set(material, "translucency_lighting_mode", lighting)
        method = ue.enum_value("RefractionMode", "RM_INDEX_OF_REFRACTION")
        if method is not None:
            ue.try_set(material, "refraction_method", method)
    flat = surface_coordinates(g)
    shifted = parallax_coordinates(g, flat)
    if shifted is None:
        problems.append("height")
        coordinates = g.switch("UseHeight", flat, flat)
    else:
        coordinates = g.switch("UseHeight", shifted, flat, on_output=POM_FUNCTION["output"])
    packed = packed_sampler(g, coordinates)
    saturate = unreal.MaterialExpressionSaturate
    scaled = unreal.MaterialExpressionMultiply
    to_output(base_color(g, coordinates, blend), OUTPUTS["base_color"], material)
    to_output(normal(g, coordinates), OUTPUTS["normal"], material)
    rough = with_packed(g, packed, "G", channel_source(g, "roughness", coordinates))
    to_output(g.single(saturate, g.math(scaled, rough, g.scalar("RoughnessScale"))), OUTPUTS["roughness"], material)
    metal = with_packed(g, packed, "B", channel_source(g, "metallic", coordinates))
    to_output(g.single(saturate, g.math(scaled, metal, g.scalar("MetallicScale"))), OUTPUTS["metallic"], material)
    occlusion = with_packed(g, packed, "R", channel_source(g, "occlusion", coordinates))
    to_output(g.lerp(g.number(1.0), occlusion, g.scalar("OcclusionStrength")), OUTPUTS["occlusion"], material)
    if "opacity" in PARENT_CHANNELS[blend]:
        to_output(channel_source(g, "opacity", coordinates), OPACITY_OUTPUTS[blend], material)
    to_output(emissive(g, coordinates), "MP_EMISSIVE_COLOR", material)
    if blend == "translucent":
        to_output(g.switch("UseRefraction", g.scalar("RefractionIOR"), g.number(1.0)), "MP_REFRACTION", material)
    else:
        problems.extend(lit_extras(g, material))
    unreal.MaterialEditingLibrary.layout_material_expressions(material)
    unreal.MaterialEditingLibrary.recompile_material(material)
    return problems
