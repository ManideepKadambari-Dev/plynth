from . import light_scale

# Issue 295. A glow only light strip gets no light in the Blueprint: the material on its Light_Strip slot glows instead,
# and Lumen bounces that glow onto the surfaces round it. Unreal's scene light is in candela per square metre, so an
# emissive strength of 1 is about 1 nit. The assembly gives the luminance the strip's face needs to give the strip's
# real lumens (core LightOutput.h glowNits); it is scaled like the lights (light_scale.py), so a glowing strip lights
# its cove as the light it stands in for would.
NITS_PER_STRENGTH = 1.0
# Small faces that glow very brightly make Lumen's bounce light noisy; big soft ones behave. The strength never goes
# above this.
MAX_STRENGTH = 1000.0


# Returns the luminance each glowing material needs, by its materials file key: the brightest strip that shows it.
def glow_by_material(entries):
    found = {}
    for entry in entries or []:
        key = entry.get("material") if isinstance(entry, dict) else None
        nits = entry.get("nits") if isinstance(entry, dict) else None
        if not isinstance(key, str) or not key or isinstance(nits, bool) or not isinstance(nits, (int, float)):
            continue
        found[key] = max(found.get(key, 0.0), float(nits))
    return found


# Returns the emissive strength for a face of so many nits at a light scale factor, within MAX_STRENGTH.
def strength(nits, factor):
    return round(min(float(nits) * float(factor) / NITS_PER_STRENGTH, MAX_STRENGTH), 4)


# Returns the glow entries of this send's assembly: those the assembly step already read, else read from the file the
# job names, once. A job without an assembly file has none.
def glow_entries(ctx):
    found = getattr(ctx, "glow", None)
    if found:
        return found
    read = getattr(ctx, "glow_read", None)
    if read is not None:
        return read
    read = []
    if ((getattr(ctx, "job", None) or {}).get("assembly_file")):
        from . import assembly
        path = assembly.assembly_path(ctx)
        if path is not None:
            read = [entry for entry in assembly.read(path).get("glow") or [] if isinstance(entry, dict)]
    ctx.glow_read = read
    return read


# Returns the light scale this send gives its lights, worked out once: the link's fixed scale, else the level's sun.
def scale(ctx):
    found = getattr(ctx, "glow_scale", None)
    if found is None:
        fixed = light_scale.fixed_scale(ctx)
        found = fixed if fixed is not None else light_scale.scale_for(light_scale.level_sun_lux())
        ctx.glow_scale = found
    return found


# Makes the planned instance of a material that glow only strips show glow at their strength. Other materials are
# left as they are. Returns True when it changed the plan.
def apply(ctx, entry, wanted):
    nits = glow_by_material(glow_entries(ctx)).get(entry.get("key"))
    if nits is None:
        return False
    wanted["switches"]["UseEmissive"] = True
    wanted["scalars"]["EmissiveStrength"] = strength(nits, scale(ctx))
    return True
