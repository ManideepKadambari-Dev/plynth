#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>
#include <vector>

namespace plynth {

// Slat screens (plan format 8): vertical timber battens or fins standing in front of a wall.
//
// The part maker "slat_screens" (order 35, kind "slat_screen", group "surfaces"),
// core/src/parts/makers/SlatScreenParts.cpp. Each screen gives one part <floor>_<screen>_SlatScreen: one box per
// slat, standing offset metres out from the face of its wall on its side, in front of any opening without cutting
// it. Every face is in one slot, the screen's material or else the project's deck default (a timber look). UVs are
// set with the "grain" mode so the grain runs along each slat. Collision: one box over the whole screen (a few on a
// curved wall), thickness slatDepth. Problems (object the screen): slat_screen_wall_missing (warning: the wall is
// gone, the screen is left out), slat_screen_outside_wall (warning: the range or top reaches past the wall, so it is
// cut to fit, or nothing is left of it and it is left out), slat_screen_too_many (warning: more than kMaxSlats
// slats, left out).

inline constexpr double kMaxSlatOffset = 2.0;  // metres
inline constexpr int kMaxSlats = 2000;         // in one screen

// The values of a screen as a plain sentence when one is wrong, with path in the status when it is not empty.
// Checks numbers are finite, the ranges (offset 0 to 2, bottom 0 to 20, top above bottom up to 20, slat width and
// depth 0.01 to 0.5, gap 0.005 to 1), start below end when both are set, the direction and the material name.
Status checkSlatScreenValues(const SlatScreen& screen, const std::string& path);

// The same, without a path.
Status checkSlatScreen(const SlatScreen& screen);

// Where the slats of one screen stand on a wall of a given length and height.
struct SlatLayout {
    double from = 0.0;   // the part of the wall's length the screen covers, after cutting to the wall
    double to = 0.0;
    double bottom = 0.0; // heights above the floor's level, after cutting to the wall's height
    double top = 0.0;
    // Each slat's extent across the screen: along the wall for vertical slats, up for horizontal ones.
    struct Slat {
        double low = 0.0;
        double high = 0.0;
    };
    std::vector<Slat> slats;
    bool cut = false;     // the range or top was cut to the wall, or nothing is left
    bool tooMany = false; // more than kMaxSlats; slats is empty
};

// Works the slats out: as many as fit across the range, evenly spaced with the screen's gap, centred so the first
// and last stay inside it. Empty when none fit.
SlatLayout layoutSlats(const SlatScreen& screen, double wallLength, double wallHeight);

}
