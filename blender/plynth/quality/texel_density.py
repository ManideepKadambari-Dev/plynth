import math
import statistics

from . import QualityCheck, finding, result
from ._common import CONSTANT_SIZE, base_color_source, polygon_areas, polygon_materials
from ..registry import QUALITY_CHECKS

ORDER = 70


# Adds the UV area and the real area of the faces of one mesh to the totals of each material. key_of gives the
# key a material counts under: the copy a part slot shows counts as its shared slot.
def collect(mesh, totals, key_of=None):
    areas = polygon_areas(mesh)
    if areas is None:
        return
    uv_area, area = areas
    indices = polygon_materials(mesh)
    for slot, material in enumerate(mesh.materials):
        if material is None:
            continue
        chosen = (indices == slot) & (uv_area > 0.0) & (area > 0.0)
        if not chosen.any():
            continue
        key = key_of(material.name) if key_of else material.name
        total = totals.setdefault(key, [0.0, 0.0])
        total[0] += float(uv_area[chosen].sum())
        total[1] += float(area[chosen].sum())


# Says which library asset a material comes from, as words to add to a finding, or nothing for a building material.
def asset_words(ctx, name):
    for final, info in ctx.state["materials"].items():
        if (info.get("base") or final) == name and info.get("entry") and info["entry"].get("asset"):
            return " It comes from the asset %s." % info["entry"]["asset"]
    return ""


# Measures the pixels per metre of the base color of each material on the faces that use it. Images of
# kConstantMapSize pixels or less are flat colors and are skipped. Only ever a warning: a blurry texture still
# exports fine, and one sharp item raises the median for all the others.
def run(ctx):
    limits = ctx.params["limits"]
    totals = {}
    keys = {name: info.get("base") or name for name, info in ctx.state["materials"].items()}
    for obj in ctx.state["meshes"]:
        collect(obj.data, totals, lambda name: keys.get(name, name))
    densities = {}
    for final, info in sorted(ctx.state["materials"].items()):
        name = keys[final]
        kind, image = base_color_source(info["material"])
        if kind != "image" or max(image.size[0], image.size[1]) <= CONSTANT_SIZE or name not in totals:
            continue
        uv_area, area = totals[name]
        densities[name] = math.sqrt(uv_area * image.size[0] * image.size[1] / area)
    if not densities:
        return result("pass", "No material has an image large enough to measure.")
    median = statistics.median(densities.values())
    findings = []
    far = False
    for name, density in sorted(densities.items()):
        text = "%s shows %.0f pixels per metre, the median is %.0f." % (name, density, median)
        if density < median * limits["texel_fail_ratio"]:
            far = True
            findings.append(finding("%s It is far blurrier than the rest.%s Give it a larger texture or scale its "
                                    "UVs up." % (text, asset_words(ctx, name)), name))
        elif density < median * limits["texel_warning_ratio"]:
            findings.append(finding("%s It is blurrier than the rest." % text, name))
        elif density < limits["low_texel_density"]:
            findings.append(finding("%s That is below %d pixels per metre." % (text, limits["low_texel_density"]),
                                    name))
    if far:
        return result("warning", "Some textures are much blurrier than the others.", findings)
    if findings:
        return result("warning", "Some textures are blurry.", findings)
    return result("pass", "The textures are about equally sharp (median %.0f pixels per metre)." % median)


QUALITY_CHECKS.register("texel_density", QualityCheck(ORDER, "scene", "Texture sharpness", run))
