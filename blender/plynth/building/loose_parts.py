import numpy as np


# Tells whether the viewer cleanup (meshes.make_viewer_safe) would change a mesh, from its plain counts: an edge or
# a corner point that no face uses, or a face with more than four corners. When it says no, the cleanup would only
# read the mesh and write nothing back, so it can be left out with the same result.
def needs_viewer_fix(vertex_count, edge_count, loop_totals, corner_verts, corner_edges):
    if len(loop_totals) and int(np.max(loop_totals)) > 4:
        return True
    if len(np.unique(corner_edges)) < edge_count:
        return True
    return len(np.unique(corner_verts)) < vertex_count


# Reads the counts needs_viewer_fix wants from a Blender mesh in a few bulk reads and returns its answer.
def mesh_needs_viewer_fix(mesh):
    loop_totals = np.empty(len(mesh.polygons), dtype=np.int32)
    mesh.polygons.foreach_get("loop_total", loop_totals)
    corner_verts = np.empty(len(mesh.loops), dtype=np.int32)
    mesh.loops.foreach_get("vertex_index", corner_verts)
    corner_edges = np.empty(len(mesh.loops), dtype=np.int32)
    mesh.loops.foreach_get("edge_index", corner_edges)
    return needs_viewer_fix(len(mesh.vertices), len(mesh.edges), loop_totals, corner_verts, corner_edges)
