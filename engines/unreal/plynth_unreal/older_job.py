from . import blueprint_plan as bp
from . import placements_file, ue

CM = 100.0


# Returns what the Blueprint should hold for a job of the form without an assembly file, and the moving pieces
# that need a Blueprint of their own: (specs, pieces). The groups follow the send: the meshes and repeated meshes
# are the shell, the doors and windows the openings, the library parts, Plynth-made parts and lights the props.
def plan(ctx):
    from .steps import part_slots, spot_lights, strip_lights
    specs = shell_specs(ctx)
    if ctx.send_parts() and ctx.job.get("parts") is not None:
        specs += part_specs(ctx, part_slots.plan(ctx, part_slots.read_doc(ctx)), part_slots.plain_parts(ctx))
    pieces = piece_list(ctx)
    specs += [piece_spec(ctx, piece) for piece in pieces]
    name = strip_lights.gameplay_name(ctx)
    if name is not None:
        ctx.strip_lights = strip_lights.plan(ctx, strip_lights.read_strips(ctx.source(name)))
        ctx.spot_lights = spot_lights.plan(ctx, spot_lights.read_spots(ctx.source(name)))
    else:
        ctx.strip_lights, ctx.spot_lights = [], []
    specs += [rect_spec(light) for light in ctx.strip_lights]
    specs += [spot_spec(light) for light in ctx.spot_lights]
    return specs, pieces


# Returns the mesh components of the job's group meshes, at the building's origin, and one instanced component
# for each repeated mesh of each group.
def shell_specs(ctx):
    from .steps import level, placements
    specs = []
    for item in level.actor_plan(ctx):
        specs.append(bp.spec("Shell_" + item["label"], "mesh", "shell", mesh=item["path"], materials=[]))
    for item in placements.plan(ctx):
        specs.append(bp.spec("Inst_" + item["label"], "instanced", "shell", mesh=item["path"], materials=[],
                             instances=[bp.transform(*transform) for transform in item["transforms"]]))
    return specs


# Returns the components of the parts file: a library mesh placed once is one mesh component at its place, one
# placed two or more times one instanced component; each Plynth-made parts mesh is a mesh component at the origin.
def part_specs(ctx, planned, plain):
    specs = []
    for item in planned:
        path = item["path"] if ue.exists(item["path"]) else None
        if path is None:
            ue.warn("the library mesh %s is missing, so %s stays an empty slot" % (item["path"], item["label"]))
        if item["single"]:
            specs.append(bp.spec("Slot_" + item["label"], "mesh", "props", mesh=path, materials=[],
                                 transform=bp.transform(*item["placements"][0][1])))
        else:
            specs.append(bp.spec("Slots_" + item["label"], "instanced", "props", mesh=path, materials=[],
                                 instances=[bp.transform(*transform) for _, transform in item["placements"]]))
    for entry in plain:
        if ue.exists(entry["path"]):
            specs.append(bp.spec("Part_" + entry["label"], "mesh", "props", mesh=entry["path"], materials=[]))
    return specs


# Returns the moving pieces of the openings file with the name of the Blueprint each one gets.
def piece_list(ctx):
    from .steps.openings import actor_label
    pieces = []
    for piece in ctx.pieces:
        label = actor_label(piece)
        pieces.append({"name": "BP_%s_%s" % (ctx.building, bp.component_name(label)), "label": label,
                       "kind": piece["kind"], "path": piece["path"], "hinge": piece["hinge"],
                       "open_angle": abs(float(piece["open_angle"]))})
    return pieces


# Returns the child actor component of a moving piece, at its hinge, holding the piece's own Blueprint.
def piece_spec(ctx, piece):
    hinge = piece["hinge"]
    where = bp.transform([hinge[0] * CM, -hinge[1] * CM, hinge[2] * CM])
    return bp.spec(piece["label"], "child", "openings", transform=where, tags=["Plynth." + piece["kind"].capitalize()],
                   actor_class=ctx.blueprints_folder + "/" + piece["name"])


# Returns the rect light component of a light strip piece.
def rect_spec(light):
    return bp.spec(short_label(light["label"]), "light", "props", light="rect",
                   transform=bp.transform(light["location"], light["rotation"]), tags=["Plynth.Light"],
                   lumens=round(light["lumens"], 3), color=bp.rounded(light["colour"]), radius=round(light["radius"], 2),
                   shadows=True, width=round(light["length"], 3), height=round(light["width"], 3))


# Returns the spot light component of a spot light such as a downlight.
def spot_spec(light):
    return bp.spec(short_label(light["label"]), "light", "props", light="spot",
                   transform=bp.transform(light["location"], light["rotation"]), tags=["Plynth.Light"],
                   lumens=round(light["lumens"], 3), color=bp.rounded(light["colour"]), radius=round(light["radius"], 2),
                   shadows=True, outer=round(light["outer"], 3), inner=round(light["inner"], 3))


# Returns a light's label without the building name in front, which the Blueprint already says.
def short_label(label):
    head, _, tail = label.partition("_Light_")
    if tail:
        return "Light_" + tail
    head, _, tail = label.partition("_Spot_")
    return "Spot_" + tail if tail else label
