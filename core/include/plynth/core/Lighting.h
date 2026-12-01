#pragma once

#include "Status.h"

#include <array>
#include <optional>
#include <string_view>

namespace plynth {

// The sun and the sky of a project (project format 8, project.json "lighting"). The build puts them into
// building.blend, the app's 3D view and every render use the same. FBX exports and engine links carry neither:
// a game level has its own sun. Angles in degrees.
//
// Directions on the plan: north is the plan direction "north" degrees clockwise from up the plan image (-y), so 0
// means the top of the image faces north. Azimuth is measured from north, clockwise seen from above (90 is east).
//
// Time of day uses a simple model so the same settings always give the same light: the day of the equinox
// (declination 0), solar time, at the latitude given. hour angle h = 15 * (time - 12); elevation =
// asin(cos(latitude) * cos(h)); azimuth = the compass direction of the sun from the same formulas, east in the
// morning, south at noon north of the equator, north at noon south of it.

inline constexpr double kMinSunElevation = 2.0; // below this the sun counts as under the horizon
inline constexpr double kMaxLatitude = 66.0;
inline constexpr double kMaxSunStrength = 10.0;
inline constexpr double kMaxSkyStrength = 10.0;
// What strength 1 means in Blender: the sun lamp's energy in watts per square metre.
inline constexpr double kSunEnergy = 4.0;
// The sky colours building.blend gets, linear RGB 0 to 1. The app's 3D view takes its own from the theme file.
inline constexpr std::array<double, 3> kSkyTopColour{0.30, 0.45, 0.75};
inline constexpr std::array<double, 3> kSkyHorizonColour{0.75, 0.80, 0.88};

// How the sun's place is given. Names in files: "time" (time of day), "direction" (azimuth and elevation).
enum class SunMode { Time, Direction };

struct SunSettings {
    bool enabled = true;
    SunMode mode = SunMode::Time;
    double time = 15.0;     // hours of solar time, 0 to below 24
    double latitude = 45.0; // degrees, -kMaxLatitude to kMaxLatitude
    double north = 0.0;     // degrees, 0 to below 360
    double azimuth = 225.0; // degrees from north, 0 to below 360 (direction mode)
    double elevation = 40.0; // degrees above the horizon, kMinSunElevation to 90 (direction mode)
    double strength = 1.0;  // 0 to kMaxSunStrength
    bool operator==(const SunSettings&) const = default;
};

// The light from the sky round the building: an even sky light, top colour to horizon colour.
struct SkySettings {
    bool enabled = true;
    double strength = 1.0; // 0 to kMaxSkyStrength
    bool operator==(const SkySettings&) const = default;
};

struct Lighting {
    SunSettings sun;
    SkySettings sky;
    bool operator==(const Lighting&) const = default;
};

// Checks lighting settings: every number finite and in its range above, and in time mode the sun at least
// kMinSunElevation above the horizon at that time and latitude ("The sun is below the horizon at 5.0 h."). In
// direction mode time and latitude are kept but not checked against the horizon. InvalidValue naming the field.
Status checkLighting(const Lighting& lighting);

// The names used in files for a sun mode, and the mode for a name. Empty for an unknown name.
std::string_view sunModeName(SunMode mode);
std::optional<SunMode> sunModeFromName(std::string_view name);

// The sun's place as azimuth from north and elevation, both degrees, worked out from either mode.
struct SunPosition {
    double azimuth = 0.0;
    double elevation = 0.0;
    bool operator==(const SunPosition&) const = default;
};
SunPosition sunPosition(const SunSettings& sun);

// The sun and sky as the build and the renderers use them. direction is a unit vector (x, y, z) in build world
// coordinates (BuildGeometry.h: X plan x, Y minus plan y, Z up) pointing from the sun toward the building. Kept
// free of BuildGeometry.h because Project.h includes this header.
struct ResolvedLighting {
    bool sun = true;
    std::array<double, 3> direction{0.0, 0.0, -1.0};
    double sunEnergy = kSunEnergy; // kSunEnergy times strength
    SunPosition position;
    bool sky = true;
    double skyStrength = 1.0;
    bool operator==(const ResolvedLighting&) const = default;
};
ResolvedLighting resolveLighting(const Lighting& lighting);

}
