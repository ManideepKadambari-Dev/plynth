#pragma once

#include "StepKit.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace plynth::nativekit {

// The lightmap UV map of a mesh: islands inside the 0 to 1 square that do not overlap, 2 texels apart at about 16 texels
// a metre. A corner on a seam gets a point of its own. The mesh's own points keep their numbers and the new ones come after
// them, so everything that names a point still names the same one.
struct LightmapLayout {
    std::vector<std::uint32_t> extra;   // the point each new point is a copy of
    std::vector<Float2> uv;             // for the mesh's own points, then the new ones
    std::vector<std::uint32_t> indices; // as many as the mesh has, triangle by triangle in the same order
};

// Unwraps a mesh with xatlas. Empty when it could not be done.
std::optional<LightmapLayout> makeLightmapLayout(const NativeMesh& mesh);

// Adds a layout to the mesh it was made for, as its last UV set. False, with the mesh untouched, when it does not fit it.
bool applyLightmapLayout(NativeMesh& mesh, const LightmapLayout& layout);

// Both in one.
bool addLightmapUvs(NativeMesh& mesh);

// Keeps a layout in a file and reads it back. The read is empty when there is no whole file.
void writeLightmapLayout(const std::filesystem::path& file, const LightmapLayout& layout);
std::optional<LightmapLayout> readLightmapLayout(const std::filesystem::path& file);

// Where the sends of a project keep the layouts of its large meshes, inside the build folder.
std::filesystem::path sentLightmapFolder(const std::filesystem::path& build);

}
