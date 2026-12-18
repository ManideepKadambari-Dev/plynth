import unreal

from .. import link_bundle, lod_rules, mesh_settings, ue
from ..registry import step
from . import lods

# The tag on a mesh whose distance versions Plynth made with the engine's own reduction, holding the shares kept.
TAG = lods.REDUCED_TAG
# The share of the triangles each distance version keeps, nearest first. The mesh itself is never changed.
LEVELS = (0.5, 0.25)
# A mesh with fewer triangles than this gets no distance versions: it costs almost nothing to draw whole, and halving a
# box or a pane would cut holes in it.
TRIANGLE_FLOOR = 1000


# Returns the switch of the job: distance versions on unless the job says "lods": false.
def lods_on(ctx):
    return ctx.job.get("lods", True) is not False


# Returns every mesh of the send the step looks at: the building's meshes, kit pieces, moving pieces, parts and
# library meshes.
def mesh_paths(ctx):
    paths = list(ctx.all_mesh_paths())
    for path in sorted(ctx.library_meshes.values()):
        if path not in paths:
            paths.append(path)
    return paths


# Gives every mesh that does not use Nanite distance versions made by the engine's own reduction: about half and a
# quarter of its triangles, shown from the screen sizes of lod_rules, the mesh itself kept as it is. Nanite meshes
# need none, they keep a full detail fallback instead. A mesh the export sent its own versions for, a mesh with
# levels Plynth did not make and a mesh under TRIANGLE_FLOOR are left as they are. With the link's switch off the
# versions Plynth made are taken away again.
# Not for a job from the link bundle: the plugin gives each mesh its distance versions in its one build.
@step("lod_reduction", 78, "import_failed", applies=lambda ctx: not link_bundle.bundle_job(ctx.job))
def run(ctx):
    tools = ue.mesh_tools()
    made = 0
    for path in mesh_paths(ctx):
        mesh = ue.load(path)
        if mesh is None or lods.link_levels(mesh) or lods.version_files(ctx, path.rsplit("/", 1)[-1]):
            continue
        if apply(tools, mesh, wanted_levels(ctx, mesh) if lods_on(ctx) else []):
            ctx.touched(mesh, path)
        if ue.get_tag(mesh, TAG):
            made += 1
    if made:
        ctx.result.note("%d meshes without Nanite have distance versions made by Unreal Engine." % made)


# Returns the shares the mesh's distance versions keep: none for a Nanite mesh or a small one, else LEVELS up to the
# quality target's count.
def wanted_levels(ctx, mesh):
    if lods.nanite_on(mesh):
        return []
    triangles = ue.try_call(mesh, "get_num_triangles", 0)
    if not isinstance(triangles, int) or isinstance(triangles, bool) or triangles < TRIANGLE_FLOOR:
        return []
    return list(LEVELS[:max(0, int(mesh_settings.quality(ctx)["lod_count"]))])


# Returns the text a mesh's tag holds for the shares it keeps.
def stamp(levels):
    return ",".join("%g" % share for share in levels)


# Makes the mesh's distance versions match the shares. Returns True when the mesh changed.
def apply(tools, mesh, levels):
    current = ue.get_tag(mesh, TAG)
    if not levels:
        if not current:
            return False
        if tools.get_lod_count(mesh) > 1:
            tools.remove_lods(mesh)
        ue.set_tag(mesh, TAG, "")
        return True
    if current == stamp(levels) and tools.get_lod_count(mesh) == len(levels) + 1:
        return False
    if not current and tools.get_lod_count(mesh) > 1:
        return False
    sizes = lod_rules.lod_screen_sizes(len(levels) + 1)
    options = unreal.StaticMeshReductionOptions()
    options.set_editor_property("auto_compute_lod_screen_size", False)
    options.set_editor_property("reduction_settings", [reduction(1.0, sizes[0])] + [
        reduction(share, size) for share, size in zip(levels, sizes[1:])])
    if tools.set_lods(mesh, options) < 0:
        ue.warn("%s: Unreal Engine could not make its distance versions" % mesh.get_name())
        return False
    ue.set_tag(mesh, TAG, stamp(levels))
    return True


# Returns the reduction of one level: the share of triangles it keeps and the screen size it shows from.
def reduction(share, size):
    found = unreal.StaticMeshReductionSettings()
    found.set_editor_property("percent_triangles", float(share))
    found.set_editor_property("screen_size", float(size))
    return found
