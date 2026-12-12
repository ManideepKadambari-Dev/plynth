#pragma once

#include <plynth/core/BuildGeometry.h>

#include <cmath>
#include <vector>

namespace plynth::test {

// Says whether a roof collision hull is one of the thin upright ones of a gable fill or glazing (Collision.h): its
// points come in two halves of equal heights, the face and the same points further in.
inline bool isUprightHull(const std::vector<Vec3>& hull)
{
    if (hull.size() < 6 || hull.size() % 2 != 0) return false;
    const std::size_t half = hull.size() / 2;
    for (std::size_t i = 0; i < half; ++i) {
        if (std::fabs(hull[i].z - hull[i + half].z) > 1e-9) return false;
    }
    // A covering hull has its lower half kRoofThickness down, so it is told apart by that; a flat covering hull
    // never has equal heights either.
    return true;
}

}
