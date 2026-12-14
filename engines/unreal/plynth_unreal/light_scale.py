import unreal

from . import ue

# Plynth's lights carry real lumens (core LightOutput.h). Real lumens only look right beside a real sun of about
# 100,000 lux with exposure that follows it. Unreal's templates, Plynth's starter level and most game levels light
# the day with a sun of about 10 lux, so a real 800 lm lamp would outshine the sun and glare. Exposure scales the
# sun and the lamps alike, so only the ratio between them matters: lights are scaled to the level's sun.
#
# A sun at or above PHYSICAL_SUN_LUX is physically scaled and the lights keep their real lumens. Below it the lights
# get sun / PHYSICAL_SUN_LUX of their lumens, which puts a lit room of about 100 lux at a twentieth of the sun's
# light, so by day the lights barely show. A night level is scaled to its moon (below). Lights are written at the
# send, so a level that changes between day and night is sent again to match.
#
# A link may set a fixed scale instead (job key "light_scale", plynth link unreal set --light-scale): every light then
# gets that multiple of its real lumens, by day and by night, and the level's sun is not read.
PHYSICAL_SUN_LUX = 2000.0
# A level whose directional light is dimmer than this is a night scene, as in screenshot.py, and that light is the
# moon. At night the lamps are what lights the street, so they are scaled to the moon instead: a lit room of about
# 100 lux gets NIGHT_ROOM_TIMES the moon's light (moon / NIGHT_MOON_SHARE of the real lumens, 16 percent with a 0.4 lux
# moon). Real rooms get 1000 times the moon or more, which no exposure shows without burning the rooms out or losing
# the street; at 40 times lit rooms read warm and bright under white while moonlit rooms and walls stay dim and blue.
# At 5 times (0.6.0 before) moonlight through the glass lit unlit rooms as brightly as the lamps lit the others.
# A moon of 0 counts as DEFAULT_MOON_LUX. A level with no directional light is scaled like a DAY_SUN_LUX day, the sun
# of Unreal's templates.
NIGHT_SUN_LUX = 3.0
NIGHT_ROOM_TIMES = 40.0
NIGHT_MOON_SHARE = 100.0 / NIGHT_ROOM_TIMES
DEFAULT_MOON_LUX = 0.4
DAY_SUN_LUX = 10.0
# Plynth's warm white, (1.0, 0.9, 0.8), comes out of Unreal's tone curve nearly white, so lights of that colour are
# sent as a warm lamp of about 2800 K, as household lamps are. Other colours are kept. Unreal takes a light's colour as
# linear, so this is the linear colour of 2800 K, the same as the night glow of the windows far away
# (parameters.py NightWindowColor), so lit rooms keep their colour as the building goes far. The earlier colour,
# (1.0, 0.7, 0.42), was that of about 2900 K written as screen values, which in linear is about 4000 K and lit white
# walls cream instead of warm.
PLYNTH_WARM_WHITE = (1.0, 0.9, 0.8)
LAMP_COLOUR = (1.0, 0.47, 0.16)
SAME_COLOUR = 0.02


# Returns the factor for a level whose sun (or moon, below NIGHT_SUN_LUX) gives so many lux, None when it has none.
def scale_for(sun_lux):
    if sun_lux is None:
        return min(1.0, DAY_SUN_LUX / PHYSICAL_SUN_LUX)
    if sun_lux < NIGHT_SUN_LUX:
        moon = float(sun_lux) if sun_lux > 0.0 else DEFAULT_MOON_LUX
        return min(1.0, moon / NIGHT_MOON_SHARE)
    return min(1.0, float(sun_lux) / PHYSICAL_SUN_LUX)


# Returns the colour a light is sent with: the warm lamp for Plynth's warm white, else its own.
def lamp_colour(colour):
    if colour is not None and len(colour) >= 3 and all(abs(float(colour[i]) - PLYNTH_WARM_WHITE[i]) <= SAME_COLOUR
                                                       for i in range(3)):
        return list(LAMP_COLOUR) + [float(c) for c in colour[3:]]
    return colour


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


# Returns the fixed light scale the job sets, or None when the lights follow the level's sun or moon.
def fixed_scale(ctx):
    value = (getattr(ctx, "job", None) or {}).get("light_scale")
    if isinstance(value, bool) or not isinstance(value, (int, float)) or value <= 0.0:
        return None
    return float(value)


# Returns the factor this send scales the lights by, worked out once for the send: the glow of a lamp asset's bulb is
# scaled by it too (issue 290), before the lights are planned, so a bulb is as much brighter than the room as its light.
def glow_scale(ctx):
    found = getattr(ctx, "glow_scale", None)
    if found is None:
        fixed = fixed_scale(ctx)
        found = fixed if fixed is not None else scale_for(level_sun_lux())
        ctx.glow_scale = found
    return found


# Scales the brightness of every planned light, Plynth's own and the user's light class, to the link's fixed scale or
# else to the level's sun or moon, sends Plynth's warm white as a warm lamp, and notes the factor in the result.
# Returns the factor.
def apply(ctx, specs):
    fixed = fixed_scale(ctx)
    sun = None if fixed is not None else level_sun_lux()
    factor = fixed if fixed is not None else scale_for(sun)
    ctx.light_scale = factor
    lights = 0
    for item in specs:
        values = item.get("values") or {}
        if item.get("kind") == "light" and "lumens" in values:
            values["lumens"] = round(float(values["lumens"]) * factor, 4)
            if "color" in values:
                values["color"] = lamp_colour(values["color"])
            lights += 1
        elif item.get("kind") == "child" and isinstance(values.get("data"), dict) and "Intensity" in values["data"]:
            data = values["data"]
            data["Intensity"] = round(float(data["Intensity"]) * factor, 4)
            if "LightColor" in data:
                data["LightColor"] = lamp_colour(data["LightColor"])
            lights += 1
    if lights and fixed is not None:
        ctx.result.note("The building's %d lights give %.4g%% of their real lumens, the light scale %.4g the link sets; "
                        "set it to auto to follow the level's sun or moon." % (lights, factor * 100.0, factor))
    elif lights and factor < 1.0:
        if sun is None:
            where = "a level with no sun, taken as a day sun of %g lux" % DAY_SUN_LUX
        elif sun < NIGHT_SUN_LUX:
            where = "a night level with a moon of %.4g lux" % (sun if sun > 0.0 else DEFAULT_MOON_LUX)
        else:
            where = "a sun of %.4g lux" % sun
        ctx.result.note("The building's %d lights give %.3g%% of their real lumens to match %s; a sun of %g lux or "
                        "more keeps real lumens, and a level that turns from day to night is sent again to match."
                        % (lights, factor * 100.0, where, PHYSICAL_SUN_LUX))
    return factor
