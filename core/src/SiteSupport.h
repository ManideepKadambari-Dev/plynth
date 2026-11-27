#pragma once

namespace plynth::site {

// Distances shared by the site checks (Site.cpp) and the site and foundation part makers.

inline constexpr double kSamePoint = 1e-6;           // metres; closer points count as one
inline constexpr double kOnRunSlack = 1e-6;          // metres; how far a gate may reach past its straight piece
inline constexpr double kMinFoundationStep = 0.005;  // metres; the band stands at least this far out of the wall face

}
