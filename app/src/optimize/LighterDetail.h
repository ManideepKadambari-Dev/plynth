#pragma once

#include <plynth/core/native/AssetOptimize.h>

#include <string>

namespace plynth::app {

// The Detail slider of the lighter copy window. The right end stays closest to the original.
inline constexpr int kDetailMost = 100;
inline constexpr int kDetailDefault = 70;

// The limits of a slider position: how far the surface, the shading and the textures may move.
plynth::LighterSettings settingsForDetail(int detail);
// The slider position closest to these limits.
int detailForSettings(const plynth::LighterSettings& settings);

// A count short enough for a mark on a picture: "14.1 M", "970 k", "812".
std::string shortCount(long long count);

// What the window offers for the state of the copy.
struct LighterActions {
    bool useCopy = false;
    bool goBack = false;

    bool operator==(const LighterActions&) const = default;
};
LighterActions lighterActions(plynth::LighterState state);

}
