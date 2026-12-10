import math

from . import ShellSolid
from ._frame import TAU, mean_radius, offset_curve, radius_at, stations

COLUMN_STEP = math.radians(3.75)
MIN_COLUMNS = 32


# Builds the closed solid of a shell that is a curve turned round its centre to the outline: the outer surface, the
# inner surface thickness metres inside it and the flat rim at the foot. The curve is cut at rings + 1 stations and the
# turn at as many columns as keep each step under COLUMN_STEP, more for a long outline.
def revolved_solid(recipe, profile, rings):
    cx, cy = recipe["centre"]
    base, rise, thickness = recipe["base"], recipe["rise"], recipe["thickness"]
    columns = max(MIN_COLUMNS, int(math.ceil(TAU / COLUMN_STEP)), 2 * len(recipe["outline"]))
    columns = min(columns, 192)
    mean = mean_radius(recipe)
    ts = stations(profile, mean, rise, rings)
    verts = []
    outer = [[None] * (rings + 1) for _ in range(columns)]
    inner = [[None] * (rings + 1) for _ in range(columns)]
    apex_levels = []
    apex_out = len(verts)
    verts.append((cx, cy, base + rise))
    for k in range(columns):
        theta = TAU * k / columns
        rho = radius_at(recipe, theta)
        ux, uy = math.cos(theta), math.sin(theta)
        curve = [(t * rho, rise * profile(t)) for t in ts]
        curve[-1] = (0.0, rise)
        deep = offset_curve(curve, thickness)
        apex_levels.append(deep[-1][1])
        for i in range(rings):
            outer[k][i] = len(verts)
            verts.append((cx + ux * curve[i][0], cy + uy * curve[i][0], base + curve[i][1]))
        outer[k][rings] = apex_out
        for i in range(rings):
            inner[k][i] = len(verts)
            verts.append((cx + ux * deep[i][0], cy + uy * deep[i][0], base + deep[i][1]))
    apex_in = len(verts)
    verts.append((cx, cy, base + sum(apex_levels) / len(apex_levels)))
    for k in range(columns):
        inner[k][rings] = apex_in
    faces = []
    for k in range(columns):
        n = (k + 1) % columns
        for i in range(rings):
            if i == rings - 1:
                faces.append(((outer[k][i], outer[n][i], apex_out), "outer"))
                faces.append(((inner[n][i], inner[k][i], apex_in), "inner"))
            else:
                faces.append(((outer[k][i], outer[n][i], outer[n][i + 1], outer[k][i + 1]), "outer"))
                faces.append(((inner[n][i], inner[k][i], inner[k][i + 1], inner[n][i + 1]), "inner"))
        faces.append(((outer[k][0], inner[k][0], inner[n][0], outer[n][0]), "rim"))
    return ShellSolid(verts, faces)
