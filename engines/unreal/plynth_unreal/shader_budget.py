from .parameters import BLEND_MODES, MASTER_NAME, expected_parameters

# The agreed master materials (issue 254), by asset name, with the file that makes each and why it is a master of its
# own. Every Plynth material is an instance of these. A new master needs an entry here, or the checks fail.
MASTERS = {
    MASTER_NAME: {
        "maker": "steps/master.py",
        "reason": "The one graph every Plynth material is an instance of, so a project compiles and keeps one master "
                  "in step instead of one per look.",
    },
    "M_Far": {
        "maker": "steps/far_proxy.py",
        "reason": "The far version of a building keeps one baked picture on a plain rough surface, so it needs no switch "
                  "and no instance of the master, and it draws only beyond the far distance.",
    },
    "M_Plynth_Hidden_Live": {
        "maker": "live_meshes.py",
        "reason": "A live change of a window hides the old panes in the building's one glass mesh with a material that "
                  "draws nothing. It is masked, which the master is not, and the next full send deletes it.",
    },
    "M_Plynth_HLOD_Far1": {
        "maker": "steps/hlod_material.py",
        "reason": "The simplified far mesh of Plynth's parent HLOD layer is drawn by the engine's own HLOD flatten "
                  "material, copied once per project with its baked glow times the night amount, so lit windows glow "
                  "only at night far away. The engine bakes its textures, so it cannot be an instance of the master.",
    },
}

# The blends an instance sets as a property override of the master, with why each is kept. The engine compiles every
# overridden blend as a shader set of its own, so glass and the other see-through materials keep their own master in
# shader terms while sharing the one graph, and they look as they did.
BLENDS = {
    "opaque": "Walls, floors and most parts: the cheapest shaders and the master's own blend.",
    "masked": "Cut out surfaces such as leaves and gratings: opaque where the opacity map says so, nothing elsewhere.",
    "translucent": "Glass and other see-through materials: lit and sorted apart, with reflections, so "
                   "they keep a shader set of their own.",
}

# The agreed static switches of the master (issue 254), with why each one is a switch and not a plain value. Each
# switch can double the shaders the engine compiles, so a new one needs an entry here, or the checks fail.
STATIC_SWITCHES = {
    "UseBaseColorMap": "A material without a colour picture skips the texture read and uses the BaseColor value.",
    "UseNormalMap": "A flat surface skips the normal map read.",
    "UseRoughnessMap": "A plain roughness value skips the texture read.",
    "UseMetallicMap": "A plain metallic value skips the texture read.",
    "UseOpacityMap": "Only cut out and see-through materials read an opacity picture.",
    "UseOcclusionMap": "A material without an occlusion picture skips the texture read.",
    "UsePackedORM": "The link packs occlusion, roughness and metallic in one picture, read once in place of three.",
    "UseWorldMapping": "World mapping adds the world position and facing maths that mesh UVs do not need.",
    "UseHeight": "Parallax depth is costly per pixel, so it is off unless the user turns it on.",
    "UseDisplacement": "Nanite displacement is costly, so it is off unless the user turns it on.",
    "UseEmissive": "Only screens and light strips glow; the rest skip the emissive maths.",
    "UseEmissiveMap": "A glow from a picture reads a texture a plain glow colour does not.",
    "UseDetailNormal": "Tiling breakup on large tiled surfaces adds a second normal read.",
    "UseMacroVariation": "Tiling breakup on large tiled surfaces adds a noise read.",
    "MacroInWorld": "The breakup noise read from the world position, so it does not repeat with the tiles.",
    "UseTransmission": "Only glass lowers its opacity by transmission.",
    "UseTransmissionMap": "Transmission from a picture reads a texture a plain value does not.",
    "UseSubsurface": "Leaves, wax and skin use the subsurface model and its extra outputs.",
    "UseSubsurfaceMap": "Subsurface strength from a picture reads a texture a plain value does not.",
    "UseSheen": "Cloth uses the cloth model and its sheen outputs.",
    "UseSheenMap": "Sheen from a picture reads a texture a plain value does not.",
    "UseClearCoat": "Varnish and car paint use the clear coat model and its outputs.",
    "UseClearCoatMap": "Clear coat from a picture reads a texture a plain value does not.",
    "UseClearCoatNormal": "A clear coat with its own normal map moves the base normal under the coat.",
    "UseSpecular": "Most materials keep the engine's plain specular; only some set their own.",
    "UseSpecularMap": "Specular from a picture reads a texture a plain value does not.",
    "UseWeathering": "Building surfaces with weathering blend the vertex colours; furniture and glass skip it.",
    "UseShapeWear": "Only meshes sent with the baked Plynth_Shape layer read their vertex colours to put the copy's dirt "
                    "in real corners and its wear on real edges; the others spread it evenly without the read.",
    "UseInteriorMapping": "Only windows of a building sent with fake interiors follow the view into a room picture; "
                          "that ray and atlas read cost too much to run on every surface.",
    "UseNightWindows": "Only interior windows and far glass light up at night; the lit or dark choice per window and "
                       "the night collection reads cost too much to run on every surface.",
}

# Issue 245: the per copy variation (tint, wear, dirt and the random amount) is read from custom primitive data and
# per instance custom data on every surface, with no switch: at its defaults it changes nothing, and a switch would
# double the shaders for a few cheap reads. The copy values of issue 268 (colour and roughness of shared instances)
# are read the same way, for the same reason.


# Returns the static switch names the parameter tables give the master.
def table_switches():
    return sorted(name for name, kind in expected_parameters().items() if kind == "switch")


# Returns the names of a list that the agreed switches do not have.
def unlisted_switches(names):
    return sorted(set(names) - set(STATIC_SWITCHES))


# Returns the names of a list that the agreed masters do not have.
def unlisted_masters(names):
    return sorted(set(names) - set(MASTERS))


# Returns the entries of the agreed lists that have no reason written, as short texts.
def missing_reasons():
    found = ["switch %s" % name for name, reason in STATIC_SWITCHES.items() if not str(reason).strip()]
    found += ["master %s" % name for name, entry in MASTERS.items() if not str(entry.get("reason", "")).strip()]
    found += ["blend %s" % name for name, reason in BLENDS.items() if not str(reason).strip()]
    found += ["blend %s is not a blend of the link" % name for name in BLENDS if name not in BLEND_MODES]
    return found


# Returns what decides which shaders an instance needs: its blend, its shading model (only when instances set it by
# override; in the master's own mode the switches decide it), whether it shows both sides and the switches it turns on.
def combination(blend, model, two_sided, switches, model_by_override=True):
    on = tuple(sorted(name for name, state in switches.items() if state))
    return (blend, model if model_by_override else "", bool(two_sided), on)


# Returns the combination of an instance made from a plan of instance_plan.plan.
def plan_combination(wanted, model_by_override=True):
    overrides = wanted["overrides"]
    return combination(overrides["blend"], overrides["model"], overrides["two_sided"], wanted["switches"],
                       model_by_override)


# Returns the number of different combinations in a list of them: the shader permutations of the master a send uses.
def count(combinations):
    return len(set(combinations))


# Returns the line the link report shows for a count of permutations over a number of instances.
def summary(permutations, instances):
    return ("This send uses %d shader permutation%s of %s over %d material instance%s." %
            (permutations, "" if permutations == 1 else "s", MASTER_NAME, instances, "" if instances == 1 else "s"))
