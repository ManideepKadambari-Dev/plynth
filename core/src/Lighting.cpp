#include "plynth/core/Lighting.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace plynth {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Turns degrees into radians.
double radians(double degrees)
{
    return degrees * kPi / 180.0;
}

// Turns radians into degrees.
double degrees(double radiansValue)
{
    return radiansValue * 180.0 / kPi;
}

// Fails unless a number is finite and from low to high, allowing for rounding.
Status checkNumber(double value, double low, double high, const std::string& what, const std::string& where)
{
    if (std::isfinite(value) && value >= low - 1e-9 && value <= high + 1e-9) return {};
    char range[64];
    std::snprintf(range, sizeof range, "from %g to %g", low, high);
    return fail(ErrorCode::InvalidValue, "The " + what + " must be " + range + ".", where);
}

// Fails unless a number is finite, at least low and below high.
Status checkBelow(double value, double low, double high, const std::string& what, const std::string& where)
{
    if (std::isfinite(value) && value >= low && value < high) return {};
    char range[64];
    std::snprintf(range, sizeof range, "from %g up to %g", low, high);
    return fail(ErrorCode::InvalidValue, "The " + what + " must be " + range + ".", where);
}

}

// Checks every lighting number and, in time mode, that the sun is above the horizon.
Status checkLighting(const Lighting& lighting)
{
    const SunSettings& sun = lighting.sun;
    if (auto s = checkBelow(sun.time, 0.0, 24.0, "sun time", "/lighting/sun/time"); !s.ok()) return s;
    if (auto s = checkNumber(sun.latitude, -kMaxLatitude, kMaxLatitude, "latitude", "/lighting/sun/latitude"); !s.ok()) return s;
    if (auto s = checkBelow(sun.north, 0.0, 360.0, "north direction", "/lighting/sun/north"); !s.ok()) return s;
    if (auto s = checkBelow(sun.azimuth, 0.0, 360.0, "sun azimuth", "/lighting/sun/azimuth"); !s.ok()) return s;
    if (auto s = checkNumber(sun.elevation, kMinSunElevation, 90.0, "sun elevation", "/lighting/sun/elevation"); !s.ok()) return s;
    if (auto s = checkNumber(sun.strength, 0.0, kMaxSunStrength, "sun strength", "/lighting/sun/strength"); !s.ok()) return s;
    if (auto s = checkNumber(lighting.sky.strength, 0.0, kMaxSkyStrength, "sky strength", "/lighting/sky/strength"); !s.ok()) {
        return s;
    }
    if (sun.mode == SunMode::Time && sunPosition(sun).elevation < kMinSunElevation - 1e-9) {
        char text[64];
        std::snprintf(text, sizeof text, "The sun is below the horizon at %.1f h.", sun.time);
        return fail(ErrorCode::InvalidValue, text, "/lighting/sun/time");
    }
    return {};
}

// The name used in files for a sun mode.
std::string_view sunModeName(SunMode mode)
{
    return mode == SunMode::Direction ? "direction" : "time";
}

// The sun mode for a name used in files.
std::optional<SunMode> sunModeFromName(std::string_view name)
{
    if (name == "time") return SunMode::Time;
    if (name == "direction") return SunMode::Direction;
    return std::nullopt;
}

// Works out the sun's azimuth and elevation from the settings.
SunPosition sunPosition(const SunSettings& sun)
{
    if (sun.mode == SunMode::Direction) return SunPosition{sun.azimuth, sun.elevation};

    const double hour = radians(15.0 * (sun.time - 12.0));
    const double lat = radians(sun.latitude);
    const double up = std::cos(lat) * std::cos(hour);
    // East and north parts of the direction to the sun on the day of the equinox. Adding 0.0 turns -0.0 into 0.0.
    const double east = -std::sin(hour) + 0.0;
    const double north = -std::cos(hour) * std::sin(lat) + 0.0;

    SunPosition result;
    result.elevation = degrees(std::asin(std::fmax(-1.0, std::fmin(1.0, up))));
    double azimuth = degrees(std::atan2(east, north));
    if (azimuth < 0.0) azimuth += 360.0;
    if (azimuth >= 360.0) azimuth -= 360.0;
    result.azimuth = azimuth;
    return result;
}

// Works out the sun's direction, energy and the sky from the settings. A sun or sky switched off, or at strength
// 0, counts as off.
ResolvedLighting resolveLighting(const Lighting& lighting)
{
    ResolvedLighting out;
    out.position = sunPosition(lighting.sun);
    // Compass bearing of the sun on the plan: azimuth plus the plan's north, clockwise from up the plan image.
    const double bearing = radians(out.position.azimuth + lighting.sun.north);
    const double elevation = radians(out.position.elevation);
    // Build world: X plan x, Y minus plan y (up the image), Z up. The direction points from the sun to the building.
    out.direction = {-std::sin(bearing) * std::cos(elevation) + 0.0, -std::cos(bearing) * std::cos(elevation) + 0.0,
                     -std::sin(elevation)};
    out.sun = lighting.sun.enabled && lighting.sun.strength > 0.0;
    out.sunEnergy = kSunEnergy * lighting.sun.strength;
    out.sky = lighting.sky.enabled && lighting.sky.strength > 0.0;
    out.skyStrength = lighting.sky.strength;
    return out;
}

}
