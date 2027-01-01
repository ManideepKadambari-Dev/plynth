from .. import assembly, components, interior_floors, mesh_settings, ue
from .. import blueprint_plan as bp
from ..registry import check
from ..steps import interior_blueprint
from . import blueprint

MISSING = object()
# The engine's property and planned value of each piece value of a mesh component.
SWITCHES = dict((key, (prop, wanted)) for key, prop, wanted, _ in components.PIECE_SWITCHES)
KEYS = list(SWITCHES) + ["collision"]


# Returns the components of the building's Blueprint and of its inside Blueprints, by name.
def templates(ctx):
    found = dict(blueprint.built(ctx) or {})
    for part, _ in interior_floors.parts(ctx):
        asset = ue.load(interior_blueprint.interior_path(ctx, part))
        if asset is not None:
            _, inside = components.read(asset)
            found.update((name, template) for name, (_, template) in inside.items())
    return found


# Returns the planned mesh components of this send that skip anything, in the Blueprints that hold them.
def planned(ctx):
    items = list(getattr(ctx, "components", [])) + list(getattr(ctx, "interior_components", []))
    return [item for item in items if item["kind"] in ("mesh", "instanced")
            and bp.send_group(item["group"]) in ctx.groups and any(key in item["values"] for key in KEYS)]


# Returns True when a mesh shows a surface Nanite draws: an opaque slot, or a masked one on an engine that draws those
# with Nanite. Slots the materials file does not know are not counted.
def shows_opaque(ctx, mesh):
    blends = mesh_settings.mesh_blends(ctx, mesh)
    if "opaque" in blends:
        return True
    version = mesh_settings.engine_numbers()
    return "masked" in blends and (version is None or version >= mesh_settings.MASKED_NANITE_VERSION)


# Returns the names of the mesh components of the send whose mesh draws without Nanite while it shows an opaque
# surface: glass left in an opaque piece, which costs the piece Nanite and an occlusion query each frame. The export
# puts the glass of every part that never moves into the building's glass mesh (0.6.0), so this finds none unless
# that went wrong. No mesh component draws without Nanite on purpose while it shows an opaque surface: the real door
# leaves near the player keep their glass, but they are child actors, and away from the player each shows as a still
# copy without its glass. Glass meshes, far glass twins and decals show no opaque slot of their own. Empty when the
# quality target or the link turns Nanite off for everything.
def glass_in_pieces(ctx):
    if not mesh_settings.quality(ctx)["nanite"]:
        return []
    items = [item for name in ("components", "interior_components", "exterior_components")
             for item in getattr(ctx, name, None) or []]
    found = set()
    for item in items:
        path = item["values"].get("mesh")
        if item["kind"] not in ("mesh", "instanced") or not path or bp.send_group(item["group"]) not in ctx.groups:
            continue
        if assembly.is_nanite(ctx, path):
            continue
        mesh = ue.load(path)
        if mesh is not None and shows_opaque(ctx, mesh):
            found.add(item["name"])
    return sorted(found)


# Returns (holds, lacks) for one piece value of a template: whether it holds what the plan set, and whether this engine
# lacks the setting.
def reads(template, key):
    if key == "collision":
        found = components.collision_of(template)
        if found is None:
            return False, True
        return found == ue.enum_value("CollisionEnabled", "NO_COLLISION"), False
    prop, wanted = SWITCHES[key]
    found = ue.try_get(template, prop, MISSING)
    if found is MISSING:
        return False, True
    return bool(found) == wanted, False


# Fails when a mesh component draws without Nanite while its mesh shows an opaque surface (glass_in_pieces). Otherwise counts the props out of Lumen's distance fields and the
# tiny props without collision (issue 274), and warns, in plain words, when this engine lacks a setting or a component
# does not hold what was planned. It changes nothing.
@check("pieces", 62)
def run(ctx):
    mixed = glass_in_pieces(ctx)
    if mixed:
        return "fail", ("%d mesh components draw without Nanite although they show opaque surfaces, so each costs an "
                        "occlusion query every frame: %s. Export the building again so their glass joins the "
                        "building's glass mesh." % (len(mixed), ", ".join(mixed[:5])))
    items = planned(ctx)
    if not items:
        return "pass", "No small prop in this send needs a cheaper setting."
    found = templates(ctx)
    counts = {"distance_field": 0, "collision": 0}
    missing = set()
    wrong = []
    for item in items:
        values = item["values"]
        template = found.get(item["name"])
        if template is None:
            wrong.append(item["name"])
            continue
        held = True
        for key in [key for key in KEYS if key in values]:
            holds, lacks = reads(template, key)
            if lacks:
                missing.add(setting_name(key))
            elif not holds:
                held = False
        if not held:
            wrong.append(item["name"])
            continue
        if values.get("distance_field") is False:
            counts["distance_field"] += 1
        # A far glass twin has no collision because its near component has the same; it is no tiny prop.
        if values.get("collision") is False and "Plynth.FarGlass" not in (values.get("tags") or []):
            counts["collision"] += 1
    summary = "%d props stay out of Lumen's distance fields and %d tiny props have no collision" % (
        counts["distance_field"], counts["collision"])
    problems = []
    if missing:
        problems.append("this Unreal Engine has no %s, so those pieces keep the engine's own" % " or ".join(
            sorted(missing)))
    if wrong:
        problems.append("%s do not hold the planned settings" % ", ".join(sorted(wrong)[:5]))
    if problems:
        return "warning", "%s; %s." % (summary, "; ".join(problems))
    return "pass", summary + "."


# Returns the engine's name of the setting a piece value sets.
def setting_name(key):
    if key == "collision":
        return "set_collision_enabled"
    return SWITCHES[key][0]
