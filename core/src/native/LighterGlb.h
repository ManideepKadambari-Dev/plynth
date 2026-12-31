#pragma once

#include "plynth/core/native/AssetOptimize.h"

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

// Reduces the meshes of a GLB file and leaves everything else in it alone (issue 354). Not a public header.
namespace plynth::lighter {

struct LighterGlb {
    Status status;
    std::string bytes;            // the whole new file
    long long originalTriangles = 0; // a mesh used by two nodes counts twice, as in the asset's manifest
    long long triangles = 0;
    double worst = 0.0;           // metres
};

// Reads a GLB and gives it back with lighter meshes. Names, nodes, materials, picture addresses, extras and collision hulls
// stay as they are. A mesh that is small, or that holds something the reducer cannot carry, stays as it is too.
LighterGlb lightenGlb(const std::filesystem::path& file, const LighterSettings& settings, const std::function<void(double)>& progress,
                      const std::stop_token& stop);

// The hash of an asset's accepted copy, 16 hex digits. Empty when the asset uses its original.
std::string hashInUse(const std::filesystem::path& assetFolder);

}
