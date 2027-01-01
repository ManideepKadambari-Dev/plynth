from .. import link_bundle, ue
from ..lod_rules import lightmap_index, lightmap_resolution
from ..registry import step
from .library_meshes import freed_at_times


# The build setting that makes Unreal's distance field treat every face as seen from both sides.
TWO_SIDED_FIELD = "generate_distance_field_as_if_two_sided"


# Points each mesh at the lightmap UV map Plynth wrote after its own and turns off Unreal's own lightmap UV
# generation, which would write over that map. A mesh with only one UV map keeps the generation on. The size of
# the lightmap follows the size of the mesh. Each mesh's distance field is also built as if two sided: floors and
# ceilings are single faces, and a one sided distance field counts the room under a ceiling as solid, so Lumen
# brings no bounced light to the ceiling and it renders black (issue 212). Runs after every mesh import of the send,
# so the kit pieces, door leaves and library meshes it imports get the setting on the same send. Library meshes keep
# their own lightmap settings and only get the distance field.
@step("lightmaps", 53, "import_failed")
def run(ctx):
    tools = ue.mesh_tools()
    bundled = link_bundle.bundle_job(getattr(ctx, "job", None) or {})
    done = []
    for path, own in mesh_paths(ctx):
        # The plugin sets the lightmap UVs and the two sided distance field before its build and keeps them on a mesh it
        # found unchanged, so for a bundle job this only looks over the meshes it built this send, a few at a time.
        if bundled and link_bundle.state_of_path(ctx, path) != "built":
            continue
        mesh = ue.load(path)
        if mesh is None:
            continue
        index = None if bundled else lightmap_index(tools.get_num_uv_channels(mesh, 0))
        changed = apply(mesh, tools, index, False if bundled else own)
        if changed:
            ctx.touched(mesh, path)
        mesh = None
        if bundled:
            done = freed_at_times(done, path)
    if bundled:
        link_bundle.save_and_free(done)


# Returns (package path, made by Plynth) for every mesh of the send once: the building's meshes, kit pieces, moving
# pieces and parts, then the library meshes the building uses.
def mesh_paths(ctx):
    found = []
    seen = set()
    for path, own in [(path, True) for path in ctx.all_mesh_paths()] + [
            (path, False) for path in sorted(set((getattr(ctx, "library_meshes", None) or {}).values()))]:
        if path not in seen:
            seen.add(path)
            found.append((path, own))
    return found


# Sets one mesh's lightmap index, generation switch, resolution and two sided distance field, with one build of
# each level that changes. Without lightmap only the distance field is set. Returns True when something changed.
def apply(mesh, tools, index, lightmap=True):
    changed = False
    generate = index is None
    for lod in range(tools.get_lod_count(mesh)):
        settings = tools.get_lod_build_settings(mesh, lod)
        edited = False
        if lightmap and bool(ue.try_get(settings, "generate_lightmap_u_vs", True)) != generate:
            settings.set_editor_property("generate_lightmap_u_vs", generate)
            edited = True
        # A setting this engine does not read back is still written: assuming it was on left ceilings black.
        if lod == 0 and ue.try_get(settings, TWO_SIDED_FIELD, None) is not True:
            try:
                settings.set_editor_property(TWO_SIDED_FIELD, True)
                edited = True
            except Exception as error:
                ue.warn("could not build %s's distance field as two sided: %s" % (mesh.get_name(), error))
        if edited:
            tools.set_lod_build_settings(mesh, lod, settings)
            changed = True
    if lightmap and index is not None:
        if ue.try_get(mesh, "light_map_coordinate_index", None) != index:
            mesh.set_editor_property("light_map_coordinate_index", index)
            changed = True
        extent = mesh.get_bounds().box_extent
        resolution = lightmap_resolution([extent.x * 2, extent.y * 2, extent.z * 2])
        if ue.try_get(mesh, "light_map_resolution", None) != resolution:
            mesh.set_editor_property("light_map_resolution", resolution)
            changed = True
    return changed
