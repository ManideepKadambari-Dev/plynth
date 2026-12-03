# Plain rules for the distance versions (LODs), with no Blender code so they can be tested alone.

LOD_KIND = "lod"
LOD_SUFFIX = "_LOD"
FURNITURE_KINDS = ("item", "dressing")
MIN_TRIANGLES = 60
STEPS = ((60, (0.5,)), (500, (0.5, 0.2)), (2000, (0.5, 0.25, 0.1)))
MIN_GAIN = 0.85


# Returns the share of triangles each distance version should keep, nearest first. A mesh with fewer than 60
# triangles gets none, up to 500 one, up to 2000 two, and larger ones three; limit, when given, is the most it
# gets (the quality target's lod_count).
def lod_ratios(triangles, limit=None):
    ratios = ()
    for minimum, wanted in STEPS:
        if triangles >= minimum:
            ratios = wanted
    ratios = list(ratios)
    return ratios if limit is None else ratios[:max(int(limit), 0)]


# Says whether a mesh of the class lod_class gives gets distance versions. With Nanite on (the default) only
# see-through meshes get them, as the engine draws the others with Nanite. With Nanite off every mesh gets
# them, except one that holds see-through faces beside solid ones.
def wants_versions(kind, nanite=True):
    if kind == "translucent":
        return True
    return not nanite and kind != "mixed"


# Says whether a version with the new triangle count is simpler enough than the one before it to be worth
# keeping: at most 85 percent of its triangles.
def worth_keeping(before, after):
    return after > 0 and after <= before * MIN_GAIN


# Returns the name of a distance version: the mesh name with _LOD and the level (1 is the nearest).
def lod_name(mesh_name, level):
    return "%s%s%d" % (mesh_name, LOD_SUFFIX, level)


# Decides what a mesh needs. kinds are the kinds of the parts it was joined from, translucent says how many of
# its material slots are see-through and slots how many it has in all (and how many faces use them is
# face_translucent of faces). Returns "furniture" for a mesh made only of furniture, "translucent" for one whose
# every face is see-through, "mixed" for one that holds both see-through and solid faces (never simplified: a
# building mesh with its windows), and None for anything else.
def lod_class(kinds, faces, face_translucent):
    if faces <= 0:
        return None
    if face_translucent >= faces:
        return "translucent"
    if face_translucent > 0:
        return "mixed"
    kinds = [k for k in kinds if k]
    if kinds and all(k in FURNITURE_KINDS for k in kinds):
        return "furniture"
    return None
