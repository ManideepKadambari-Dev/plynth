#pragma once

#include "Status.h"

#include <optional>
#include <string>

namespace plynth {

// Optional finishing of the look of a build (issues 116, 117 and 119). Every default keeps the output of 0.4.0.
// Saved in project.json "look", written only when it is not the defaults.

// Dirt and wear painted into the build's vertex colours.
struct Weathering {
    double amount = 0.5;        // 0.05 to 1
    double dirtHeight = 0.6;    // metres of dirt up from the foot of outside walls
    bool streaks = true;        // streaks under sills and openings
    bool edgeWear = true;       // wear on outside corners

    bool operator==(const Weathering&) const = default;
};

struct LookSettings {
    std::optional<Weathering> weathering; // empty: none
    std::optional<double> bevel;          // metres, 0.002 to 0.05; empty: the build's bevel as today
    bool weightedNormals = false;
    bool tilingBreakup = false;           // engine parents vary large tiled surfaces (#119)

    bool operator==(const LookSettings&) const = default;
};

// Checks the values of look settings as plain sentences, with where starting at path (empty: no where).
Status checkLookSettings(const LookSettings& look, const std::string& path);

}
