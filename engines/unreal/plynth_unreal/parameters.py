CHANNELS = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")

# For each channel: the static switch that turns its map on, the texture parameter and the texture output read.
MAP_PARAMETERS = {
    "base_color": ("UseBaseColorMap", "BaseColorMap", "RGB"),
    "normal": ("UseNormalMap", "NormalMap", "RGB"),
    "roughness": ("UseRoughnessMap", "RoughnessMap", "R"),
    "metallic": ("UseMetallicMap", "MetallicMap", "R"),
    "opacity": ("UseOpacityMap", "OpacityMap", "R"),
    "occlusion": ("UseOcclusionMap", "OcclusionMap", "R"),
}

# The parameter used for a channel that has no map.
VALUE_PARAMETERS = {"base_color": "BaseColor", "roughness": "Roughness", "metallic": "Metallic",
                    "opacity": "Opacity"}

# The one master material every Plynth material is an instance of (made once per project, in Library/Master).
MASTER_NAME = "M_Plynth_Master"

# The old per blend parents and the class instances of 0.4.3 and earlier, which the next send removes.
OLD_PARENTS = ("M_Plynth_Opaque", "M_Plynth_Masked", "M_Plynth_Translucent")
OLD_CLASS_PREFIX = "MI_Class_"
OLD_DEFAULT_PREFIX = "T_Plynth_Default_"

# The channels an instance sets for each blend; an opaque material has no opacity map.
PARENT_CHANNELS = {
    "opaque": ("base_color", "normal", "roughness", "metallic", "occlusion"),
    "masked": CHANNELS,
    "translucent": CHANNELS,
}

# The textures the master's samplers show until an instance sets its own: name, color, channel, sRGB. The channel
# gives each one the settings of the sampler that reads it. The engine checks a sampler against its default texture
# when it compiles, and a mismatch fails the whole material, which then shows the engine's grey checker (issue 212).
DEFAULT_TEXTURES = {
    "color": ("T_Plynth_Default_Color", (255, 255, 255), "base_color", True),
    "normal": ("T_Plynth_Default_Normal", (128, 128, 255), "normal", False),
    "mask": ("T_Plynth_Default_Mask", (255, 255, 255), "roughness", False),
    "height": ("T_Plynth_Default_Height", (128, 128, 128), "roughness", False),
    "emissive": ("T_Plynth_Default_Emissive", (0, 0, 0), "base_color", True),
    "orm": ("T_Plynth_Default_ORM", (255, 128, 0), "roughness", False),
    "color_linear": ("T_Plynth_Default_ColorLinear", (255, 255, 255), "subsurface_radius", False),
}

# The one default texture that is not a flat color: a small grey noise for macro variation. The size is the
# side in pixels and the seed keeps the picture the same on every machine.
DEFAULT_NOISE = {"role": "noise", "name": "T_Plynth_Default_Noise", "size": 64, "seed": 7,
                 "channel": "roughness", "srgb": False}

# The detail normal tiling breakup (#119) puts on large tiled surfaces: a fine bumpy normal map made from noise the
# same way as the macro noise. strength sets how steep its bumps are.
DEFAULT_DETAIL_NORMAL = {"role": "detail_normal", "name": "T_Plynth_Default_DetailNormal", "size": 128, "seed": 11,
                         "strength": 2.0, "channel": "normal", "srgb": False}

# Every default texture by role: name, channel and sRGB, for the noise as well as the flat colors.
ALL_DEFAULT_ROLES = dict((role, (entry[0], entry[2], entry[3])) for role, entry in DEFAULT_TEXTURES.items())
ALL_DEFAULT_ROLES[DEFAULT_NOISE["role"]] = (DEFAULT_NOISE["name"], DEFAULT_NOISE["channel"], DEFAULT_NOISE["srgb"])
ALL_DEFAULT_ROLES[DEFAULT_DETAIL_NORMAL["role"]] = (DEFAULT_DETAIL_NORMAL["name"], DEFAULT_DETAIL_NORMAL["channel"],
                                                   DEFAULT_DETAIL_NORMAL["srgb"])


# Returns which default texture a channel's sampler starts with.
def default_for(channel):
    if channel == "base_color":
        return "color"
    if channel == "normal":
        return "normal"
    return "mask"


# One parameter of a parent: its name, its kind (switch, texture, scalar or vector), its default value and,
# for a texture, the default texture role and the channel it is read as.
class Param:
    # Makes a parameter description.
    def __init__(self, name, kind, default=None, role=None, channel=None):
        self.name = name
        self.kind = kind
        self.default = default
        self.role = role
        self.channel = channel


# One group of parameters behind a static switch. A feature with no switch name is always on (the settings).
class Feature:
    # Makes a feature: its switch, the blends that have it and its parameters (the switch is not repeated).
    def __init__(self, switch, params, blends=("opaque", "masked", "translucent")):
        self.switch = switch
        self.params = params
        self.blends = blends


# The settings every instance has (#71). Tiling and offset are U and V in the red and green of a vector. The
# world tile size is in centimetres inside Unreal Engine; the module turns the file's metres into it.
SETTINGS = Feature(None, [
    Param("UseWorldMapping", "switch", False),
    Param("WorldTileSize", "scalar", 100.0),
    Param("Tiling", "vector", (1.0, 1.0, 0.0, 0.0)),
    Param("Offset", "vector", (0.0, 0.0, 0.0, 0.0)),
    Param("Rotation", "scalar", 0.0),
    Param("Tint", "vector", (1.0, 1.0, 1.0, 1.0)),
    Param("RoughnessScale", "scalar", 1.0),
    Param("MetallicScale", "scalar", 1.0),
    Param("NormalStrength", "scalar", 1.0),
    Param("OcclusionStrength", "scalar", 1.0),
])

# Where each variation parameter starts in a component's custom primitive data, and how many floats the variation
# takes in all: tint red, green, blue, wear, dirt, random. After them come the lanes of the copy values (issue 268):
# COPY_LANES groups of four floats, colour red, green, blue and roughness.
CUSTOM_DATA_FLOATS = 6
CUSTOM_DATA_DEFAULT = (1.0, 1.0, 1.0, 0.0, 0.0, 0.0)
COPY_LANES = 4
COPY_LANE_FLOATS = 4
COPY_VALUE_NAMES = tuple("PlynthCopyValues%d" % lane for lane in range(COPY_LANES))

# Issue 245: the variation every placed copy can have without a material of its own, read from the custom primitive
# data of each component (and, for instanced components, from the per instance custom data when an instance has its
# own). PlynthVariation holds the tint in red, green and blue and the wear in alpha, PlynthDirt the dirt and
# PlynthRandom how much each placed copy varies by its own place in the world. Issue 268: building materials that
# differ only in colour and roughness share one instance whose CopyLane names the lane of the component's custom data
# that holds each one's own colour and roughness (PlynthCopyValues0 to 3). At these defaults nothing changes: CopyLane
# below 0 reads no lane, and a lane of all zero, which a component without that data reads, counts as none.
VARIATION = Feature(None, [
    Param("PlynthVariation", "vector", (1.0, 1.0, 1.0, 0.0)),
    Param("PlynthDirt", "scalar", 0.0),
    Param("PlynthRandom", "scalar", 0.0),
    Param("CopyLane", "scalar", -1.0),
] + [Param(name, "vector", (0.0, 0.0, 0.0, 0.0)) for name in COPY_VALUE_NAMES] + [
    Param("PlynthLeafGlass", "scalar", 0.0),
    Param("PlynthRoomKnown", "scalar", 0.0),
    Param("PlynthRoomBits", "vector", (0.0, 0.0, 0.0, 0.0)),
])
CUSTOM_DATA_INDEX = {"PlynthVariation": 0, "PlynthDirt": 4, "PlynthRandom": 5}
CUSTOM_DATA_INDEX.update((name, CUSTOM_DATA_FLOATS + lane * COPY_LANE_FLOATS)
                         for lane, name in enumerate(COPY_VALUE_NAMES))
# 0.6.0: 1 in the building glass component's custom primitive data while its real doors and windows stand in for the
# still leaves, which hides the leaves' panes in the glass mesh (those marked with 1 in UV channel LEAF_GLASS_UV).
LEAF_GLASS_INDEX = CUSTOM_DATA_FLOATS + COPY_LANES * COPY_LANE_FLOATS
CUSTOM_DATA_INDEX["PlynthLeafGlass"] = LEAF_GLASS_INDEX
LEAF_GLASS_UV = 1
# The room switch: 1 in PlynthRoomKnown when the building's glass components carry which rooms are lit, as bits of the
# four whole numbers of PlynthRoomBits (room index n from 1 is bit (n - 1) % 24 of number (n - 1) // 24). Each pane of
# the building's glass carries its room index in U of UV channel ROOM_UV (0 for none). With PlynthRoomKnown at 0, or a
# pane without a room, the window is lit by MPC_Plynth's LitShare as before. PlynthRoomKnown also says that the mesh has
# the pane marks at all: Unreal reads the last UV map a mesh has in place of a missing one, so the material trusts
# LEAF_GLASS_UV and ROOM_UV only on a component with it.
ROOM_KNOWN_INDEX = LEAF_GLASS_INDEX + 1
ROOM_BITS_INDEX = ROOM_KNOWN_INDEX + 1
# The number of rooms with lights at the send, after the room words: the far version dims by the share of them lit.
ROOM_LAMPS_INDEX = ROOM_BITS_INDEX + 4
CUSTOM_DATA_INDEX["PlynthRoomKnown"] = ROOM_KNOWN_INDEX
CUSTOM_DATA_INDEX["PlynthRoomBits"] = ROOM_BITS_INDEX
ROOM_UV = 2
ROOM_WORDS = 4
ROOM_BITS_PER_WORD = 24

# The features, each behind one static switch that is off by default. Texture parameters name the default texture
# role they start with and the channel they are read as.
FEATURES = {
    "height": Feature("UseHeight", [
        Param("HeightMap", "texture", None, "height", "height"),
        Param("HeightScale", "scalar", 0.05),
        Param("ParallaxSteps", "scalar", 16.0),
        Param("HeightMidlevel", "scalar", 0.5),
    ]),
    "displacement": Feature("UseDisplacement", [
        Param("DisplacementMagnitude", "scalar", 5.0),
        Param("DisplacementCenter", "scalar", 0.5),
    ]),
    "emissive": Feature("UseEmissive", [
        Param("UseEmissiveMap", "switch", False),
        Param("EmissiveMap", "texture", None, "emissive", "emission"),
        Param("EmissiveColor", "vector", (1.0, 1.0, 1.0, 1.0)),
        Param("EmissiveStrength", "scalar", 1.0),
    ]),
    "detail_normal": Feature("UseDetailNormal", [
        Param("DetailNormalMap", "texture", None, "normal", "normal"),
        Param("DetailTiling", "scalar", 8.0),
        Param("DetailNormalStrength", "scalar", 1.0),
    ]),
    "macro_variation": Feature("UseMacroVariation", [
        Param("MacroVariationMap", "texture", None, "noise", "roughness"),
        Param("MacroScale", "scalar", 0.1),
        Param("MacroStrength", "scalar", 0.5),
        Param("MacroInWorld", "switch", False),
        Param("MacroWorldSize", "scalar", 400.0),
    ]),
    "packed_orm": Feature("UsePackedORM", [
        Param("ORMMap", "texture", None, "orm", "orm"),
    ]),
    "transmission": Feature("UseTransmission", [
        Param("UseTransmissionMap", "switch", False),
        Param("TransmissionMap", "texture", None, "mask", "transmission"),
        Param("Transmission", "scalar", 1.0),
    ]),
    "subsurface": Feature("UseSubsurface", [
        Param("SubsurfaceColor", "vector", (1.0, 0.4, 0.3, 1.0)),
        Param("SubsurfaceOpacity", "scalar", 0.5),
        Param("UseSubsurfaceMap", "switch", False),
        Param("SubsurfaceMap", "texture", None, "mask", "subsurface"),
        Param("SubsurfaceRadiusMap", "texture", None, "color_linear", "subsurface_radius"),
        Param("SubsurfaceScale", "scalar", 1.0),
    ]),
    "sheen": Feature("UseSheen", [
        Param("UseSheenMap", "switch", False),
        Param("SheenMap", "texture", None, "mask", "sheen"),
        Param("SheenTintMap", "texture", None, "color", "sheen_tint"),
        Param("SheenRoughnessMap", "texture", None, "mask", "sheen_roughness"),
        Param("Sheen", "scalar", 1.0),
        Param("SheenTint", "vector", (1.0, 1.0, 1.0, 1.0)),
        Param("SheenRoughness", "scalar", 0.5),
    ]),
    "clear_coat": Feature("UseClearCoat", [
        Param("ClearCoat", "scalar", 1.0),
        Param("ClearCoatRoughness", "scalar", 0.1),
        Param("UseClearCoatMap", "switch", False),
        Param("ClearCoatMap", "texture", None, "mask", "coat"),
        Param("ClearCoatRoughnessMap", "texture", None, "mask", "coat_roughness"),
        Param("UseClearCoatNormal", "switch", False),
        Param("ClearCoatNormalMap", "texture", None, "normal", "coat_normal"),
    ]),
    "specular": Feature("UseSpecular", [
        Param("UseSpecularMap", "switch", False),
        Param("SpecularMap", "texture", None, "mask", "specular"),
        Param("Specular", "scalar", 0.5),
    ]),
    # #116: the build's Plynth_Weathering vertex colours, red dirt, green streaks, blue worn edges.
    "weathering": Feature("UseWeathering", [
        Param("DirtColor", "vector", (0.16, 0.12, 0.08, 1.0)),
        Param("DirtStrength", "scalar", 0.85),
        Param("StreakColor", "vector", (0.35, 0.34, 0.32, 1.0)),
        Param("StreakStrength", "scalar", 0.7),
        Param("WearColor", "vector", (0.78, 0.76, 0.72, 1.0)),
        Param("WearStrength", "scalar", 0.6),
    ]),
    # Issue 245: the vertex colours hold the baked Plynth_Shape layer (red occlusion, green edge, blue thickness), so
    # the variation's dirt goes into real corners and its wear onto real edges.
    "shape_wear": Feature("UseShapeWear", []),
    # Issue 257: a window that shows a room picture from the interiors atlas by the angle it is seen from.
    # InteriorGrid holds the atlas columns, rows, the number of rooms in it and the fraction of the picture the back
    # wall takes; InteriorRoomSize the width, height and depth of one room in centimetres.
    "interior": Feature("UseInteriorMapping", [
        Param("InteriorAtlas", "texture", None, "color", "base_color"),
        Param("InteriorGrid", "vector", (4.0, 2.0, 8.0, 0.5)),
        Param("InteriorRoomSize", "vector", (400.0, 300.0, 400.0, 0.0)),
        Param("InteriorLight", "scalar", 1.0),
        Param("InteriorReflection", "vector", (0.03, 0.035, 0.04, 1.0)),
    ]),
    # Issue 270: interior windows and far glass light up at night. Each window cell is lit or dark by the copy's seed,
    # its place and the collection's LitShare; with the collection's NightAmount at 0 nothing changes. A lit room glows
    # 0.7 to 1.3 times NightLitGlow times its picture in NightWindowColor and a dark one NightDarkGlow times; lit far
    # glass glows NightWindowColor times NightWindowStrength. The colour is a warm lamp of about 2800 K (Unreal's own
    # light temperature colour). A game's night exposure is about 2 times its day exposure (the test level's, 1 stop),
    # where a room picture at its own brightness is already near white, so a lit room glows at most about 0.4 of it to
    # stay under white and keep its colour (bright colours wash out to white in the tone curve), and a dark room 0.03
    # so it reads dark. Far glass matches a lit room. The 0.6.0 run measured the lit rooms warm and under white at 0.1
    # with an exposure 5.7 times the day's, the same brightness as 0.3 at 2 times.
    "night_windows": Feature("UseNightWindows", [
        Param("NightLitGlow", "scalar", 0.3),
        Param("NightDarkGlow", "scalar", 0.03),
        Param("NightWindowColor", "vector", (1.0, 0.47, 0.16, 1.0)),
        Param("NightWindowStrength", "scalar", 0.3),
    ]),
}

# The blends that take the building's weathering.
WEATHERING_BLENDS = ("opaque", "masked")

# The extra channel names of the materials file (core MapChannel), the switch that turns each one's map on (None when
# the map is always read and its default texture is neutral) and the texture parameter it sets. specular_tint has
# no parameter: the master has no tint for specular, so it is reported as not exact.
EXTRA_MAPS = {
    "emission": ("UseEmissiveMap", "EmissiveMap"),
    "height": (None, "HeightMap"),
    "specular": ("UseSpecularMap", "SpecularMap"),
    "transmission": ("UseTransmissionMap", "TransmissionMap"),
    "subsurface": ("UseSubsurfaceMap", "SubsurfaceMap"),
    "subsurface_radius": (None, "SubsurfaceRadiusMap"),
    "sheen": ("UseSheenMap", "SheenMap"),
    "sheen_tint": (None, "SheenTintMap"),
    "sheen_roughness": (None, "SheenRoughnessMap"),
    "coat": ("UseClearCoatMap", "ClearCoatMap"),
    "coat_roughness": (None, "ClearCoatRoughnessMap"),
    "coat_normal": ("UseClearCoatNormal", "ClearCoatNormalMap"),
}
UNMAPPED_CHANNELS = ("specular_tint",)
EXTRA_CHANNELS = tuple(EXTRA_MAPS) + UNMAPPED_CHANNELS

# Colour channels whose texture is sRGB; every other extra channel is linear data.
SRGB_CHANNELS = ("base_color", "emission", "specular_tint", "sheen_tint")

# The sampler type each extra channel is read with, by name of the engine's MaterialSamplerType value.
EXTRA_SAMPLERS = {
    "emission": "SAMPLERTYPE_COLOR", "specular_tint": "SAMPLERTYPE_COLOR", "sheen_tint": "SAMPLERTYPE_COLOR",
    "coat_normal": "SAMPLERTYPE_NORMAL", "height": "SAMPLERTYPE_LINEAR_GRAYSCALE",
    "subsurface_radius": "SAMPLERTYPE_LINEAR_COLOR",
}

# The engine's shading model for each neutral model name.
SHADING_MODELS = {"standard": "MSM_DEFAULT_LIT", "subsurface": "MSM_SUBSURFACE", "clear_coat": "MSM_CLEAR_COAT",
                  "sheen": "MSM_CLOTH"}
BLEND_MODES = {"opaque": "BLEND_OPAQUE", "masked": "BLEND_MASKED", "translucent": "BLEND_TRANSLUCENT"}

# Returns every parameter the master must have, as a dict of name to kind. Each name must be made by exactly
# one node in the graph.
def expected_parameters():
    found = {}
    for channel in CHANNELS:
        switch_name, map_name, _ = MAP_PARAMETERS[channel]
        found[switch_name] = "switch"
        found[map_name] = "texture"
        if channel in VALUE_PARAMETERS:
            found[VALUE_PARAMETERS[channel]] = "vector" if channel == "base_color" else "scalar"
    for param in SETTINGS.params + VARIATION.params:
        found[param.name] = param.kind
    for feature in FEATURES.values():
        found[feature.switch] = "switch"
        for param in feature.params:
            found[param.name] = param.kind
    return found


# Returns the switches of the features, by feature name.
def feature_switches():
    return dict((name, feature.switch) for name, feature in FEATURES.items())


# Returns the default value of a parameter by name, searching the settings and the features.
def default_of(name):
    for feature in [SETTINGS, VARIATION] + list(FEATURES.values()):
        if feature.switch == name:
            return False
        for param in feature.params:
            if param.name == name:
                return param.default
    return None


# Returns the default texture roles the master needs, so every role has a default texture.
def roles_used():
    roles = set(default_for(channel) for channel in CHANNELS)
    for feature in FEATURES.values():
        for param in feature.params:
            if param.kind == "texture":
                roles.add(param.role)
    return roles


# Returns size by size normal map colours (red, green, blue from 0 to 255, row by row) of bumps made from the
# noise of the seed, read as heights. The picture repeats at its edges like the noise.
def detail_normal_values(size, seed, strength):
    heights = noise_values(size, seed, cell=4)
    values = []
    for y in range(size):
        for x in range(size):
            left = heights[y * size + (x - 1) % size]
            right = heights[y * size + (x + 1) % size]
            up = heights[((y - 1) % size) * size + x]
            down = heights[((y + 1) % size) * size + x]
            dx = (right - left) / 255.0 * strength
            dy = (down - up) / 255.0 * strength
            length = (dx * dx + dy * dy + 1.0) ** 0.5
            normal = (-dx / length, -dy / length, 1.0 / length)
            values.append(tuple(int(round((part * 0.5 + 0.5) * 255.0)) for part in normal))
    return values


# The material function that does parallax occlusion, its input names and the output that holds the new
# coordinates. Nothing outside Unreal Engine can check these names.
POM_FUNCTION = {
    "path": "/Engine/Functions/Engine_MaterialFunctions01/Texturing/ParallaxOcclusionMapping.ParallaxOcclusionMapping",
    "uvs": "UVs",
    "reference": "Reference Plane",
    "height_map": "Heightmap Texture",
    "channel": "Heightmap Channel",
    "ratio": "Height Ratio",
    "steps": "Max Steps",
    "output": "Parallax UVs",
}


# Returns size by size grey values (0 to 255, row by row) of a smooth noise that repeats at its edges. The
# same seed always gives the same values.
def noise_values(size, seed, cell=8):
    cells = max(2, size // cell)
    state = seed & 0x7FFFFFFF
    lattice = []
    for _ in range(cells * cells):
        state = (state * 1103515245 + 12345) & 0x7FFFFFFF
        lattice.append((state >> 8) % 256)
    values = []
    for y in range(size):
        fy = y * cells / size
        y0 = int(fy)
        ty = fy - y0
        ty = ty * ty * (3 - 2 * ty)
        for x in range(size):
            fx = x * cells / size
            x0 = int(fx)
            tx = fx - x0
            tx = tx * tx * (3 - 2 * tx)
            x1 = (x0 + 1) % cells
            y1 = (y0 + 1) % cells
            top = lattice[y0 * cells + x0] * (1 - tx) + lattice[y0 * cells + x1] * tx
            bottom = lattice[y1 * cells + x0] * (1 - tx) + lattice[y1 * cells + x1] * tx
            values.append(int(round(top * (1 - ty) + bottom * ty)))
    return values
