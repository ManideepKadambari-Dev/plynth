#pragma once

#include "FarBake.h"

#include "plynth/core/native/NativeOpenings.h"
#include "plynth/core/native/NativeScene.h"

#include <string_view>

namespace plynth::nativeglass {

// The names of the building's glass mesh: SM_<Building>_Glass, and SM_<Building>_Glass_Inside for the rooms' side of a
// building sent in two halves. The engine side finds the mesh by these endings.
inline constexpr std::string_view kGlassWord = "_Glass";
inline constexpr std::string_view kInsideWord = "_Inside";
inline constexpr std::string_view kStillWord = "_Still";

// Puts the glass of the whole building into one mesh in world coordinates, so the engine can light each window on its own
// and hide the panes of the leaves that swing. Goes in: every placed mesh of see-through faces alone that is neither a
// library asset nor a decal, and a copy of the glass of each door leaf and window sash that swings. The leaf itself keeps
// its glass, since the real door carries it, and gets a still copy without it.
//
// The mesh has three UV sets. The first is the material's. The second has 1 in U on the panes of leaves that swing (0
// elsewhere) and in V 1 plus the lit value of the window the pane belongs to, 0 when it faces no wall. The third has the
// index of the room the window lights in U, 0 for none. The values are the ones the far version's glow picture holds, so a
// window is lit or dark alike near and far.
//
// Gives what the openings file says of the leaves; its rooms are the order of the given table.
NativeOpeningsGlass joinBuildingGlass(NativeScene& scene, const nativefar::RoomTable& rooms);

}
