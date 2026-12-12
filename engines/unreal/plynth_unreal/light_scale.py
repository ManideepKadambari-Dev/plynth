import unreal

from . import ue

# Plynth's lights carry real lumens (core LightOutput.h). Real lumens only look right beside a real sun of about
# 100,000 lux with exposure that follows it. Unreal's templates, Plynth's starter level and most game levels light
# the day with a sun of about 10 lux, so a real 800 lm lamp would outshine the sun and glare. Exposure scales the
# sun and the lamps alike, so only the ratio between them matters: lights are scaled to the level's sun.
#
# A sun at or above PHYSICAL_SUN_LUX is physically scaled and the lights keep their real lumens. Below it the lights
# get sun / PHYSICAL_SUN_LUX of their lumens, which puts a lit room of about 100 lux at a twentieth of the sun's
# light: by day the lights barely show, and at night, with a moon near a thirtieth of the day sun and the exposure
# raised for it, rooms and soffits read lit without burning out. Real life is 1 to 1000, which a level with a 10
# lux sun and a moon of 0.4 lux cannot show at both times of day.
PHYSICAL_SUN_LUX = 2000.0
# A level whose sun is dimmer than this is a night scene, as in screenshot.py. Its lights are scaled as if the day
# sun were DAY_SUN_LUX, the sun of Unreal's templates, so a night send and a day send give the same lights.
NIGHT_SUN_LUX = 3.0
DAY_SUN_LUX = 10.0


# Returns the factor for a level whose sun gives so many lux (None when it has no sun).
def scale_for(sun_lux):
    sun = DAY_SUN_LUX if sun_lux is None or sun_lux < NIGHT_SUN_LUX else float(sun_lux)
    return min(1.0, sun / PHYSICAL_SUN_LUX)


# Returns the intensity of the level's sun in lux: the brightest directional light that lights the sky, else the
# brightest directional light, or None when the level has none or it cannot be read.
def level_sun_lux():
    try:
        found = list(ue.actors().get_all_level_actors())
    except Exception:
        return None
    sky_suns, others = [], []
    for actor in found:
        if not isinstance(actor, getattr(unreal, "DirectionalLight", ())):
            continue
        light = ue.try_get(actor, "directional_light_component")
        lux = ue.try_get(light, "intensity") if light is not None else None
        if lux is None:
            continue
        (sky_suns if ue.try_get(light, "atmosphere_sun_light") else others).append(float(lux))
    if sky_suns:
        return max(sky_suns)
    return max(others) if others else None


# Scales the brightness of every planned light, Plynth's own and the user's light class, to the level's sun, and
# notes the factor in the result. Returns the factor.
def apply(ctx, specs):
    sun = level_sun_lux()
    factor = scale_for(sun)
    ctx.light_scale = factor
    lights = 0
    for item in specs:
        values = item.get("values") or {}
        if item.get("kind") == "light" and "lumens" in values:
            values["lumens"] = round(float(values["lumens"]) * factor, 4)
            lights += 1
        elif item.get("kind") == "child" and isinstance(values.get("data"), dict) and "Intensity" in values["data"]:
            values["data"]["Intensity"] = round(float(values["data"]["Intensity"]) * factor, 4)
            lights += 1
    if lights and factor < 1.0:
        where = "a sun of %.4g lux" % sun if sun is not None and sun >= NIGHT_SUN_LUX else (
            "a night level, taken as a day sun of %g lux" % DAY_SUN_LUX)
        ctx.result.note("The building's %d lights give %.3g%% of their real lumens to match %s; a sun of %g lux or "
                        "more keeps real lumens." % (lights, factor * 100.0, where, PHYSICAL_SUN_LUX))
    return factor
