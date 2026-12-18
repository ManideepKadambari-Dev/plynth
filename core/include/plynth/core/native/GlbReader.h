#pragma once

#include "../Status.h"
#include "NativeScene.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <span>

namespace plynth {

// 0.7.0. Reads a binary or text glTF 2.0 into a NativeScene (Plynth's own reader, on nlohmann json): the build's own building.glb (with the
// Plynth extras of GlbWriter.h, which come back unchanged), a library asset's asset.glb (LibraryGlb.h), a Blender
// export written as GLB (the parity harness) and any GLB a user imports. Axes turn back from glTF (x, y, z) to
// Plynth (x, -z, y). Node transforms are multiplied out down the tree, so every instance holds its world matrix.
// Meshes are made unique by hash. A file without Plynth extras gets kind "item", group "props", no floor.

struct GlbReadOptions {
    // Embedded images are written here once by content hash and the materials point at them. Empty: embedded
    // images are left out (their LibraryTexture has an empty file) and the material keeps its factors.
    std::filesystem::path imageFolder;
    bool lods = true;                   // read MSFT_lod and plynth_lods levels
    bool hulls = true;                  // read collision hulls
    // Texture hashes already known, by the file's normalized path in generic form. A texture found here is not
    // read again to work its hash out. Null: every texture file is hashed.
    const std::map<std::string, std::string>* textureHashes = nullptr;
};

struct GlbRead {
    Status status;                      // NotFound, CannotRead, BadFile with what is wrong, UnsupportedVersion
    NativeScene scene;
};

GlbRead readGlb(const std::filesystem::path& file, const GlbReadOptions& options = {});

// The same from bytes in memory. Relative image URIs are taken from baseFolder.
GlbRead readGlbFromMemory(std::span<const std::byte> bytes, const std::filesystem::path& baseFolder,
                          const GlbReadOptions& options = {});

}
