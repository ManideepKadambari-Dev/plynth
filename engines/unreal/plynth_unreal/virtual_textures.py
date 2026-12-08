import unreal

# Textures this wide or wider stream as virtual textures when the project has them on.
VIRTUAL_MIN_SIZE = 4096


# Returns True when the project has virtual texture support on (r.VirtualTextures).
def enabled():
    try:
        return bool(unreal.SystemLibrary.get_console_variable_bool_value("r.VirtualTextures"))
    except Exception:
        return False


# Returns the part of the master's key that says which texture setting it was made for.
def key():
    return "vt1" if enabled() else "vt0"


# Returns True when a texture of this many pixels on its longest side should be a virtual texture. Always False
# for now: the master reads every texture through normal samplers, so a virtual texture would not match them.
def wants(size):
    return False


# Returns the longest side of a texture in pixels, or None when this engine does not say.
def texture_size(texture):
    sizes = []
    for name in ("blueprint_get_size_x", "blueprint_get_size_y"):
        try:
            sizes.append(int(getattr(texture, name)()))
        except Exception:
            continue
    return max(sizes) if sizes else None


# Returns True when a texture of this channel and size is read through a virtual sampler by the master.
def sampler_is_virtual(size):
    return wants(size)
