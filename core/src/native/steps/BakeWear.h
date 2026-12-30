#pragma once

#include "plynth/core/native/NativeMesh.h"
#include "plynth/core/native/NativeScene.h"

#include <array>
#include <vector>

// The baked wear colour layer of the native export (the bake wear choice): ambient occlusion, edge and thickness of every
// point of a mesh, found by casting rays at the building's own triangles.
namespace plynth::nativewear {

// The name of the layer, as the engine side reads it.
inline constexpr const char* kLayer = "Plynth_Shape";
// Rays a point casts for occlusion, and how far they look, in metres.
inline constexpr int kRays = 24;
inline constexpr double kAoDistance = 1.0;
// The thickness that reads as 1, in metres.
inline constexpr double kThicknessLimit = 0.5;
// Edges whose faces bend less than this many radians count as flat; the bend that gives the full edge value.
inline constexpr double kFlatAngle = 5.0 * 3.14159265358979323846 / 180.0;
inline constexpr double kFullAngle = 3.14159265358979323846 / 2.0;
// A ray starts this far off the surface, so it never hits the face it left.
inline constexpr double kOffset = 1e-4;

// The directions of a hemisphere (z up), the same every time.
std::vector<std::array<double, 3>> hemisphere(int count);

double occlusion(const std::vector<double>& distances, double limit);
double thickness(double distance, double limit);
double edgeValue(double angle);

// The signed angle of the sharpest edge at each point of a mesh in radians.
std::vector<double> edgeAngles(const NativeMesh& mesh);

}
