from . import blueprint_plan as bp
from . import game_classes as gc
from . import kit_shared, ue
from .assembly import unreal_transform, user_class

CM = 100.0


# Returns what the Blueprint should hold for a job of the form without an assembly file, and the moving pieces
# that need a Blueprint of their own: (specs, pieces). The groups follow the send: the meshes and repeated meshes
# are the shell, the doors and windows the openings, the library parts, Plynth-made parts and lights the props.
def plan(ctx):
    from .steps import part_slots, spot_lights, strip_lights
    specs = shell_specs(ctx) + kit_specs(ctx)
    if ctx.send_parts() and ctx.job.get("parts") is not None:
        specs += part_specs(ctx, part_slots.plan(ctx, part_slots.read_doc(ctx)), part_slots.plain_parts(ctx))
    specs += [piece_spec(ctx, piece) for piece in piece_list(ctx)]
    name = strip_lights.gameplay_name(ctx)
    if name is not None:
        ctx.strip_lights = strip_lights.plan(ctx, strip_lights.read_strips(ctx.source(name)))
        ctx.spot_lights = spot_lights.plan(ctx, spot_lights.read_spots(ctx.source(name)))
    else:
        ctx.strip_lights, ctx.spot_lights = [], []
    lights = [rect_spec(light) for light in ctx.strip_lights] + [spot_spec(light) for light in ctx.spot_lights]
    chosen = user_class(ctx.job, "light")
    specs += [gc.user_light_spec(light, chosen) for light in lights] if chosen else lights
    if lights and not chosen:
        specs.append(gc.switch_spec())
    return specs, []


# Returns the mesh components of the job's group meshes, at the building's origin, and one instanced component
# for each repeated mesh of each group.
def shell_specs(ctx):
    from .steps import level, placements
    specs = []
    for item in level.actor_plan(ctx):
        specs.append(bp.spec("Shell_" + item["label"], "mesh", "shell", mesh=item["path"], materials=[]))
    layout = ctx.read_kit_layout() if ctx.job.get("kit") is not None else None
    for item in placements.plan(ctx):
        if layout is not None and item["mesh"].startswith("SM_Kit_"):
            continue
        specs.append(bp.spec("Inst_" + item["label"], "instanced", "shell", mesh=item["path"], materials=[],
                             instances=[bp.transform(*transform) for transform in item["transforms"]]))
    return specs


# Returns one instanced component for each kit piece and set of materials on it, from the kit layout: the shared
# piece from the kit folder, every placement with that set as an instance, and the materials by the piece's slot
# names, since a shared piece's slots are S0, S1 and so on.
def kit_specs(ctx):
    if ctx.job.get("kit") is None or not ctx.send_shell():
        return []
    layout = ctx.read_kit_layout(placements=True)
    if layout is None:
        return []
    pieces = dict((piece["id"], piece) for piece in layout["pieces"])
    sets = {}
    order = []
    for placement in layout["placements"]:
        piece = pieces.get(placement["piece"])
        if piece is None:
            ue.warn("a kit placement names the piece %s, which the layout does not list" % placement["piece"])
            continue
        key = (piece["id"], tuple(placement["materials"]))
        if key not in sets:
            number = sum(1 for other in order if other[0] == piece["id"])
            sets[key] = {"name": "Kit_%s_%d" % (piece["id"], number), "piece": piece, "instances": []}
            order.append(key)
        sets[key]["instances"].append(unreal_transform({"location": placement["location"],
                                                       "rotation_z_degrees": placement["rotation_z_degrees"]}))
    specs = []
    for key in order:
        found = sets[key]
        specs.append(bp.spec(found["name"], "instanced", "shell", mesh=kit_shared.piece_path(ctx.kit_folder, found["piece"]),
                             materials=list(key[1]), slots=list(found["piece"]["slots"]), instances=found["instances"],
                             tags=["Plynth.Kit"]))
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
                       "open_angle": float(piece["open_angle"]), "opening": piece.get("opening", "")})
    return pieces


# Returns the child actor component of a moving piece, at its hinge: Plynth's door or window class, or the user's
# own, with the leaf mesh and open angle set on its copy.
def piece_spec(ctx, piece):
    hinge = piece["hinge"]
    where = bp.transform([hinge[0] * CM, -hinge[1] * CM, hinge[2] * CM])
    kind = piece["kind"] if piece["kind"] in ("door", "window") else "door"
    tags = ["Plynth." + kind.capitalize()]
    return bp.spec(piece["label"], "child", "openings", transform=where, tags=tags,
                   actor_class=user_class(ctx.job, kind) or gc.class_path(kind),
                   data=gc.opening_data(piece["path"], piece["open_angle"], piece.get("opening", ""), tags))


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
