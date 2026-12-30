#pragma once

#include "Status.h"

#include <optional>
#include <string>

namespace plynth {

// Optional finishing of the look of a build (issues 116, 117 and 119). Every default keeps the output of 0.4.0.
// Saved in project.json "look", written only when it is not the defaults.

inline constexpr double kMinWeatheringAmount = 0.05;
inline constexpr double kMaxWeatheringAmount = 1.0;
inline constexpr double kMaxDirtHeight = 3.0;
inline constexpr int kMaxWeatheringSeed = 2147483647;
inline constexpr double kMinLookBevel = 0.002;
inline constexpr double kMaxLookBevel = 0.05;

// Dirt and wear painted into the build's vertex colours (layer Plynth_Weathering: red dirt at the foot of outside
// walls, green streaks under sills and openings, blue wear on outside corners).
struct Weathering {
    double amount = 0.5;        // 0.05 to 1
    double dirtHeight = 0.6;    // metres of dirt up from the foot of outside walls, 0 to 3
    bool streaks = true;        // streaks under sills and openings
    bool edgeWear = true;       // wear on outside corners
    int seed = 1;               // 0 to 2147483647: the same seed gives the same pattern

    bool operator==(const Weathering&) const = default;
};

struct LookSettings {
    std::optional<Weathering> weathering; // empty: none
    std::optional<double> bevel;          // metres, 0.002 to 0.05; empty: the build's own bevel
    bool weightedNormals = false;
    bool tilingBreakup = false;           // engine parents vary large tiled surfaces (#119)

    bool operator==(const LookSettings&) const = default;
};

// Checks the values of look settings as plain sentences, with where starting at path (empty: no where).
Status checkLookSettings(const LookSettings& look, const std::string& path);

// The width the edges of the build round by, in metres: the project's own, or buildWidth without one. 0 keeps them sharp.
double lookBevelWidth(const LookSettings& look, double buildWidth);

// True when the settings change what the build makes (weathering, bevel or weighted normals), so the build job gets
// "look". Tiling breakup only changes the export's materials file.
bool lookChangesBuild(const LookSettings& look);

}
