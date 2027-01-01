#pragma once

#include "../Status.h"

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace plynth {

// Issue 354. A lighter copy of a heavy library asset, which the user compares with the original and accepts or not.
// asset.glb is never changed. The copy sits beside it as asset-light.glb with its settings in asset-light.json, and
// builds, exports, sends and the 3D view read it only after it was accepted. Materials and textures stay the same.

inline constexpr const char* kLighterGlbFileName = "asset-light.glb";
inline constexpr const char* kLighterInfoFileName = "asset-light.json";
// Assets with at least this many triangles are marked as heavy.
inline constexpr long long kHeavyAssetTriangles = 500000;

struct LighterSettings {
    double distanceMm = 0.15;     // how far the surface may move, 0.05 to 2
    double normalDegrees = 4.0;   // how far the shading may turn
    double uvShiftMm = 0.5;       // how far a texture may slide over the surface

    bool operator==(const LighterSettings&) const = default;
};

enum class LighterState {
    None,     // no copy made
    Made,     // made, not accepted: nothing uses it
    Accepted, // builds, exports, sends and the 3D view use it
    Stale,    // the original changed since: the original is used again
};

struct LighterInfo {
    Status status;
    LighterState state = LighterState::None;
    LighterSettings settings;
    long long originalTriangles = 0;
    long long lighterTriangles = 0;
    long long originalBytes = 0;
    long long lighterBytes = 0;
    double seconds = 0.0;
    double worstDistanceMm = 0.0; // measured both ways between the two surfaces
    bool heavy = false;
};

// What is known about an asset's lighter copy. Reads small files only.
LighterInfo lighterInfo(const std::filesystem::path& library, const std::string& assetId);

// Makes the copy, or makes it again with other settings. An accepted copy goes back to Made. A cancelled or failed run
// leaves the asset as it was. progress gets 0 to 1 and may be called from any thread.
LighterInfo makeLighterCopy(const std::filesystem::path& library, const std::string& assetId,
                            const LighterSettings& settings, const std::function<void(double)>& progress = {},
                            std::stop_token stop = {});

// Uses the copy from now on.
Status acceptLighterCopy(const std::filesystem::path& library, const std::string& assetId);

// Uses the original again. The copy stays, so it can be accepted again, unless remove is true.
Status useOriginalAsset(const std::filesystem::path& library, const std::string& assetId, bool remove = false);

// The model file everything reads: the accepted copy, otherwise asset.glb.
std::filesystem::path assetGlbInUse(const std::filesystem::path& assetFolder);

}
