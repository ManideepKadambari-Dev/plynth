#pragma once

#include "StepKit.h"

#include "plynth/core/LookSettings.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// The look's weathering, painted into a mesh as the layer Plynth_Weathering: red dirt at the foot of outside walls, green
// streaks under sills and openings, blue wear on outside corners, alpha 1.
namespace plynth::nativeweather {

// Faces steeper than this (the up part of their normal below it) count as walls for dirt and streaks.
inline constexpr double kVertical = 0.5;
// Streaks run this far down from the bottom of an opening, in metres, never below the ground.
inline constexpr double kStreakLength = 0.9;
// The cut lines under an opening are at most this far apart, so a streak can vary across it.
inline constexpr double kStreakSpacing = 0.25;
// Edge wear fades out this far from an outside corner.
inline constexpr double kEdgeBand = 0.06;
// Noise features are about this many metres across.
inline constexpr double kNoiseCell = 0.35;

// An opening that gets streaks under it.
struct StreakOpening {
    Vec2 centre;
    Vec2 tangent;
    Vec2 right;
    double halfWidth = 0.0;
    double halfThickness = 0.0;
    double bottom = 0.0; // world height
};

// What the painting of a building needs.
struct Paint {
    Weathering look;
    double ground = 0.0;
    std::vector<StreakOpening> openings;
    std::map<std::string, std::string> surfaceOf; // slot name to the surface it stands for
};

// How one object is painted.
struct ObjectRules {
    bool wallTops = false;                       // its level wall top faces cover the edges round them, so those do not wear
    std::function<bool(Vec3 a, Vec3 b)> covered; // true for an edge something stands against
};

// True when a surface weathers: those only found outside. Surfaces also found inside, such as trim, frames and doors, stay
// clean so rooms never get dirt.
bool weathers(std::string_view surface);

// Smooth noise from 0 to 1 at a point in metres, the same each time for the same seed.
double noise(double x, double y, double z, int seed, double cell = kNoiseCell);

// The dirt at height z: full at the ground, gone at ground plus height, varied by the noise n.
double dirt(double z, double ground, double height, double amount, double n);

// The streak at u across an opening (0 at its middle) and v below its bottom (negative further down).
double streak(double u, double v, double halfWidth, double length, double amount, double n);

// The openings that get streaks: windows and plain openings with a sill, never doors or ruined ones.
std::vector<StreakOpening> streakOpenings(const BuildPlan& plan);

// Cuts the faces of a mesh in world coordinates where the paint needs a line to fade to, then paints it. The shape stays
// the same and closed. False, with the mesh untouched, when no face of it weathers.
bool paintMesh(NativeMesh& mesh, const Paint& paint, const ObjectRules& rules = {});

}
