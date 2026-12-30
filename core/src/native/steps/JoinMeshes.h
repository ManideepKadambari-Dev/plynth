#pragma once

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/native/NativeScene.h"

#include <string>
#include <vector>

// Fewer, larger meshes for an engine link: the small parts that never move joined for each floor, and the shell of each
// floor as its walls, floors and ceilings (ExportShaping mergeParts, splitByFloor and surfacesApart). No face, UV, material
// or collision changes. Glass is left for the building's own glass mesh, and so is everything that opens.
namespace plynth::nativejoin {

// The most materials one mesh of joined parts holds, so each keeps a colour lane of its own in the engine's material.
inline constexpr int kMostPartSlots = 4;

// True for a Plynth-made part that joins its floor's others: a detail that runs along the building at any size, any other
// part up to 4 m on its largest side, and never a prop, a stair, a gate, a decal, a light or a part that glows.
bool joinsParts(const std::string& kind, Vec3 size, bool glows);

// "Walls", "Floors" (slabs with them) or "Ceilings" (roofs with them), empty for a kind that is no surface of the shell.
std::string surfaceOf(const std::string& kind);

// Joins the small parts of each floor into SM_<Building>_Merged_<floor>, with _2, _3 for more materials than one mesh holds.
void joinPartsByFloor(NativeScene& scene);

// Joins the shell into SM_<Building>_<floor>_<surface>[_Inside], with _2, _3 for more than mostSlots materials (0 for no
// limit). Without byFloor the floors share their meshes.
void joinShell(NativeScene& scene, bool byFloor, int mostSlots);

// Takes the see-through faces of the placed library assets out of their meshes and gives each placement a piece of glass
// of the building in their place, so the asset's own mesh is solid. An asset of glass alone stays whole.
void cutLibraryGlass(NativeScene& scene);

}
