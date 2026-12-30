#pragma once

#include "plynth/core/native/NativeScene.h"

#include <array>
#include <filesystem>
#include <vector>

// How the 3D view shows painted weathering. Its materials can only multiply the base colour by a vertex colour, so the
// paint is turned into the factor that takes the mean colour of the material to its weathered colour.
namespace plynth::nativeview {

// A linear colour with the paint of a point on it: dirt mixes towards brown, streaks darken, worn edges lighten.
std::array<float, 3> weatheredColour(std::array<float, 3> colour, Float4 paint);

// The mean linear base colour of a material: its flat colour times the mean of its picture. picture is empty for none.
std::array<float, 3> meanBaseColour(const NativeMaterial& material, const std::filesystem::path& picture);

// The factor of every point of a painted mesh. means holds the mean base colour of the material of each submesh.
std::vector<Float3> weatheringShade(const NativeMesh& mesh, const std::vector<std::array<float, 3>>& means);

}
