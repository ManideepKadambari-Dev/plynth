import re

import unreal

from .. import ue
from ..check_cache import settings_of
from ..registry import check
from ..steps.lightmaps import TWO_SIDED_FIELD

# A material slot whose name has the word Ceiling or ends a word in Soffit, such as Ceiling_r3aszkjhe,
# Living_Ceiling, RoofSoffit_f1_00 or Soffit_f2_cn1_Canopy: faces seen from below.
CEILING_SLOT = re.compile(r"(^|_)(ceiling|[a-z]*soffit)(_|$)", re.IGNORECASE)
# A kit ceiling piece (Kit.h): a thin closed box, so it faces every way; only its distance field is checked.
KIT_CEILING = re.compile(r"(^|_)Kit_Ceiling_", re.IGNORECASE)
# A ceiling triangle whose normal points up more than this (as the z of a normal of length one) faces away from
# the room below it.
UP_LIMIT = 0.5
# Unreal stores a triangle's corners clockwise seen from its front, so the cross product of its edges points to its
# back. A triangle whose cross product points the same way as its normal is drawn from the other side.
FRONT_SIGN = -1.0


# Checks every room ceiling faces down into its room: its normals point down, its triangles are drawn from below and
# its mesh builds a two sided distance field. A ceiling that faces up is lit only from above, where the slab is, and
# one in a one sided distance field gets no bounced light from Lumen; either renders black from the room (issue 212).
@check("ceilings", 21, inputs=lambda ctx: (ctx.all_mesh_paths(), settings_of(ctx)))
def run(ctx):
    problems = []
    unread = []
    unknown = []
    checked = 0
    for path in ctx.all_mesh_paths():
        mesh = ue.load(path)
        if mesh is None:
            continue
        name = path.rsplit("/", 1)[-1]
        kit = bool(KIT_CEILING.search(name))
        found = [] if kit else ceiling_triangles(mesh, unread)
        if kit:
            checked += 1
        if found or kit:
            field = two_sided_field(mesh)
            if field is False:
                problems.append("%s builds a one sided distance field, so Lumen gives its ceilings no bounced light" %
                                name)
            elif field is None:
                unknown.append(name)
        for slot, triangles in found:
            checked += 1
            up, backwards = faults(triangles)
            name = "%s %s" % (path.rsplit("/", 1)[-1], slot)
            if up:
                problems.append("%s has %d of %d triangles facing up, so it is dark from the room" %
                                (name, up, len(triangles)))
            if backwards:
                problems.append("%s has %d of %d triangles drawn from the side its normals turn away from" %
                                (name, backwards, len(triangles)))
    if problems:
        return "fail", "%d ceiling problems: %s." % (len(problems), "; ".join(problems[:10]))
    if unread:
        return "warning", "The triangles of %s could not be read in this engine." % ", ".join(unread[:5])
    if unknown:
        return "warning", "This engine does not say whether %s build a two sided distance field." % ", ".join(unknown[:5])
    return "pass", "All %d ceiling and soffit slots face down into their rooms." % checked


# Returns True when the mesh's first level builds its distance field as if two sided, False when it does not, and
# None when this engine does not say.
def two_sided_field(mesh):
    try:
        settings = ue.mesh_tools().get_lod_build_settings(mesh, 0)
    except Exception:
        return None
    value = ue.try_get(settings, TWO_SIDED_FIELD, None)
    return None if value is None else bool(value)


# Returns how many triangles face up and how many are drawn from the wrong side, of a list of (edge cross product,
# normal) pairs as three numbers each.
def faults(triangles):
    up = 0
    backwards = 0
    for cross, normal in triangles:
        length = sum(part * part for part in normal) ** 0.5
        if length > 0.0 and normal[2] / length > UP_LIMIT:
            up += 1
        if sum(a * b for a, b in zip(cross, normal)) * FRONT_SIGN < 0.0:
            backwards += 1
    return up, backwards


# Returns the ceiling slots of a mesh with their triangles as (edge cross product, normal) pairs, read from the
# mesh's drawn sections. A mesh whose sections cannot be read is added to unread.
def ceiling_triangles(mesh, unread):
    names = [str(slot.get_editor_property("material_slot_name")) for slot in mesh.get_editor_property("static_materials")]
    found = {}
    try:
        tools = ue.mesh_tools()
        for section in range(mesh.get_num_sections(0)):
            slot = tools.get_lod_material_slot(mesh, 0, section)
            name = names[slot] if 0 <= slot < len(names) else ""
            if not CEILING_SLOT.search(name):
                continue
            geometry = unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh, 0, section)
            found.setdefault(name, []).extend(section_triangles(geometry[0], geometry[1], geometry[2]))
    except Exception as error:
        ue.warn("could not read the ceilings of %s: %s" % (mesh.get_name(), error))
        unread.append(mesh.get_name())
    return sorted(found.items())


# Returns the (edge cross product, normal) pair of each triangle of a section, the normal being the first corner's.
def section_triangles(vertices, indices, normals):
    pairs = []
    for i in range(0, len(indices) - 2, 3):
        a, b, c = (vertices[indices[i + k]] for k in range(3))
        u = (b.x - a.x, b.y - a.y, b.z - a.z)
        v = (c.x - a.x, c.y - a.y, c.z - a.z)
        cross = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        n = normals[indices[i]] if indices[i] < len(normals) else None
        if n is not None:
            pairs.append((cross, (n.x, n.y, n.z)))
    return pairs
