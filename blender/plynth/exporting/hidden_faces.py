from . import sanitize


# Says whether a material shows through: its slot is named in the job's list of translucent slots, or it is in a
# blended mode. Newer Blender keeps the mode in surface_render_method (dithered is the plain opaque one), and its
# old blend_method then reads "HASHED" for every opaque material, so the old property is used only without it.
def is_translucent(material, names):
    if material is None:
        return False
    if material.name in names or sanitize(material.name) in names:
        return True
    if hasattr(material, "surface_render_method"):
        return material.surface_render_method == "BLENDED"
    return getattr(material, "blend_method", None) in ("BLEND", "HASHED")
