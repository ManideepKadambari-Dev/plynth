#pragma once

#include <plynth/core/SetupCheck.h>

#include <string>

namespace plynth::app {

// Starts the graphics the 3D preview draws with and reports the interface and the card. Runs once per call.
plynth::GraphicsProbe probeGraphics();

// Run before the application starts: asks Windows for the high performance graphics card and, when it is not the
// first one in the list, tells Qt to use it. A PC with one card is left alone. QT_D3D_ADAPTER_INDEX set by the user wins.
void chooseGraphicsAdapter();

// The name of the card the 3D view draws with, empty when not known.
std::string chosenAdapterName();

// How much memory the card the 3D view draws with can give this program now, in bytes: its own memory, or less when
// Windows allows less. 0 when it is not known.
long long graphicsMemoryBytes();

// The probe made at start and kept for the whole run.
const plynth::GraphicsProbe& appGraphics();

}
