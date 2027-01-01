import unreal

from . import ue, virtual_textures

# The compression each channel gets. Colours stay TC_DEFAULT, normals BC5, masks linear.
COMPRESSION = {
    "base_color": "TC_DEFAULT",
    "normal": "TC_NORMALMAP",
    "roughness": "TC_MASKS",
    "metallic": "TC_MASKS",
    "opacity": "TC_MASKS",
    "occlusion": "TC_MASKS",
    "orm": "TC_MASKS",
    "metallic_roughness": "TC_MASKS",
    "emission": "TC_DEFAULT",
    "height": "TC_GRAYSCALE",
    "specular": "TC_MASKS",
    "specular_tint": "TC_DEFAULT",
    "transmission": "TC_MASKS",
    "subsurface": "TC_MASKS",
    "subsurface_radius": "TC_DEFAULT",
    "sheen": "TC_MASKS",
    "sheen_tint": "TC_DEFAULT",
    "sheen_roughness": "TC_MASKS",
    "coat": "TC_MASKS",
    "coat_roughness": "TC_MASKS",
    "coat_normal": "TC_NORMALMAP",
}

# The channels whose images are colours and so are read as sRGB. Everything else is data and stays linear.
SRGB_CHANNELS = frozenset(("base_color", "emission", "specular_tint", "sheen_tint"))

NORMAL_CHANNELS = frozenset(("normal", "coat_normal"))

# The sampler type a parent material reads each channel's texture with; it must match the compression.
SAMPLER = {channel: {"TC_DEFAULT": "SAMPLERTYPE_COLOR", "TC_NORMALMAP": "SAMPLERTYPE_NORMAL",
                     "TC_MASKS": "SAMPLERTYPE_MASKS", "TC_GRAYSCALE": "SAMPLERTYPE_GRAYSCALE"}[kind]
           for channel, kind in COMPRESSION.items()}
SAMPLER["subsurface_radius"] = "SAMPLERTYPE_LINEAR_COLOR"


# Returns True when a channel's image is read as sRGB.
def is_srgb(channel):
    return channel in SRGB_CHANNELS


# Returns the compression name a texture should have: height maps use the high range kind when the source is 16 bit.
def wanted_compression(texture, channel):
    if channel == "height" and texture is not None and is_16_bit(texture):
        return "TC_HDR"
    return COMPRESSION[channel]


# Returns True when the texture's source pixels are 16 bit.
def is_16_bit(texture):
    source = ue.try_get(texture, "source_format")
    return source is not None and "16" in str(source)


# Sets compression, sRGB and the green channel of a texture for its channel. Plynth's normal maps are OpenGL
# style, so their green channel is flipped for Unreal. A texture of 4096 pixels or more streams as a virtual
# texture when the project has them on, and otherwise as an ordinary texture. Size, mips and LOD bias are never
# touched, so nothing is reduced.
def apply(texture, channel, srgb=None):
    srgb = is_srgb(channel)
    compression = ue.enum_value("TextureCompressionSettings", wanted_compression(texture, channel))
    if compression is not None:
        ue.try_set_if_changed(texture, "compression_settings", compression)
    ue.try_set_if_changed(texture, "srgb", srgb)
    ue.try_set_if_changed(texture, "flip_green_channel", channel in NORMAL_CHANNELS)
    ue.try_set_if_changed(texture, "virtual_texture_streaming", virtual_textures.wants(virtual_textures.texture_size(texture)))
    if channel in NORMAL_CHANNELS:
        group = ue.enum_value("TextureGroup", "TEXTUREGROUP_WORLD_NORMAL_MAP")
        if group is not None:
            ue.try_set_if_changed(texture, "lod_group", group)


# Sets mipmaps from the texture's group and streaming on, for a texture of a capped part kind (issue 249). Size and
# every other setting stay as they are.
def apply_streaming(texture):
    mips = ue.enum_value("TextureMipGenSettings", "TMGS_FROM_TEXTURE_GROUP")
    if mips is not None:
        ue.try_set_if_changed(texture, "mip_gen_settings", mips)
    ue.try_set_if_changed(texture, "never_stream", False)


# The size below which a decal picture looks soft one metre from the wall.
DECAL_MIN_SIZE = 2048


# Sets a decal picture to its full size: the world group, mipmaps from the group, no lower mip kept back, no size limit
# and streaming on. Compression and sRGB stay as the channel's, so the master material still reads it (issue 125).
def apply_decal(texture, channel="base_color"):
    group = ue.enum_value("TextureGroup", "TEXTUREGROUP_WORLD")
    if group is not None and channel not in NORMAL_CHANNELS:
        ue.try_set_if_changed(texture, "lod_group", group)
    apply_streaming(texture)
    ue.try_set_if_changed(texture, "lod_bias", 0)
    ue.try_set_if_changed(texture, "max_texture_size", 0)


# Returns what is wrong with a decal picture, or an empty text: a bias or size limit that shrinks it, or a source
# smaller than DECAL_MIN_SIZE on its longer side.
def decal_problem(texture):
    bias = ue.try_get(texture, "lod_bias")
    if bias:
        return "has LOD bias %s, so it looks soft up close" % bias
    limit = ue.try_get(texture, "max_texture_size")
    if limit:
        return "has a size limit of %s, so it looks soft up close" % limit
    size = virtual_textures.texture_size(texture)
    if size is not None and size < DECAL_MIN_SIZE:
        return "is only %d pixels on its longer side, under %d, so it looks soft up close" % (size, DECAL_MIN_SIZE)
    return ""


# Returns what is wrong with a texture's settings for its channel, or an empty text.
def problem(texture, channel, srgb=None):
    srgb = is_srgb(channel)
    name = wanted_compression(texture, channel)
    wanted = ue.enum_value("TextureCompressionSettings", name)
    actual = ue.try_get(texture, "compression_settings")
    if wanted is not None and actual != wanted:
        return "uses %s compression instead of %s" % (actual, name)
    actual_srgb = ue.try_get(texture, "srgb")
    if actual_srgb is not None and bool(actual_srgb) != bool(srgb):
        return "has sRGB %s instead of %s" % ("on" if actual_srgb else "off", "on" if srgb else "off")
    virtual = ue.try_get(texture, "virtual_texture_streaming")
    wants = virtual_textures.wants(virtual_textures.texture_size(texture))
    if virtual is not None and bool(virtual) != wants:
        return "has virtual texture streaming %s instead of %s" % ("on" if virtual else "off", "on" if wants else "off")
    return ""


# Returns the sampler type for a channel. With virtual set it is the virtual kind, for textures streamed virtually.
def sampler(channel, virtual=False):
    name = SAMPLER[channel]
    if virtual:
        name = name.replace("SAMPLERTYPE_", "SAMPLERTYPE_VIRTUAL_", 1)
    return ue.enum_value("MaterialSamplerType", name)


# Returns True when the object is a texture.
def is_texture(asset):
    return isinstance(asset, unreal.Texture)
