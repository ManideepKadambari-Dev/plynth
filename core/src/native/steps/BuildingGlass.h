#pragma once

#include "ExportState.h"
#include "FarBake.h"

#include "plynth/core/native/NativeOpenings.h"
#include "plynth/core/native/NativeScene.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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
// Gives what the openings file says of the leaves; its rooms are the order of the given table. whole is the frame of the
// whole building when the scene holds only a part of it, and used gets the frame the marks follow.
NativeOpeningsGlass joinBuildingGlass(NativeScene& scene, const nativefar::RoomTable& rooms,
                                      const nativeexport::GlassFrame* whole = nullptr, nativeexport::GlassFrame* used = nullptr);

// Keeps the frame of an export with the hashes of the glass meshes it belongs to, so a live change can mark new panes alike.
void keepGlassFrame(const std::filesystem::path& file, const NativeScene& scene, const nativeexport::GlassFrame& frame);

// The frame kept for a glass mesh, or nothing when it was kept for another one.
std::optional<nativeexport::GlassFrame> keptGlassFrame(const std::filesystem::path& file, const std::string& meshHash);

// The building's glass with a change put in.
struct GlassSwap {
    std::optional<NativeMesh> mesh; // the sent glass with the change in it, or nothing when it did not fit
    bool changed = false;           // false when the glass stays as it was sent
    // The slots the change touches, and all panes those slots hold now, for showing them as a small mesh beside the sent
    // one. No slots when the glass has collision, which only the whole mesh can show.
    std::vector<std::string> slots;
    std::optional<NativeMesh> part; // nothing when no pane is left in them
};

// Puts the difference between the glass of two versions of a part of the building into the glass of the whole. Every pane
// that goes must be in the sent mesh, corner for corner. A mesh of a null pointer has no panes.
GlassSwap swapGlass(const NativeMesh& sent, const NativeMesh* before, const NativeMesh* after);

}
