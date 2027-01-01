from .. import ue

# The tag of the lod_reduction step on a mesh whose distance versions the engine made.
REDUCED_TAG = "PlynthLods"
# The tag the Plynth Link plugin puts on a mesh it built, with the number of distance versions it made from the bundle.
LINK_LODS_TAG = "PlynthLinkLods"


# Returns True when the Plynth Link plugin built the mesh with its own distance versions from the link bundle.
def link_levels(mesh):
    return ue.get_tag(mesh, LINK_LODS_TAG) not in ("", "0")


# Returns True when the mesh has Nanite turned on.
def nanite_on(mesh):
    settings = ue.try_get(mesh, "nanite_settings", None)
    return bool(settings is not None and ue.try_get(settings, "enabled", False))
