#pragma once

#include "../EngineLibrary.h"
#include "../Status.h"
#include "LinkBundle.h"
#include "NativeScene.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// 0.7.0. The shared library of a native send, with no Blender. The meshes of a library asset are already in the link
// bundle (LinkBundle.h, by their cached per mesh GLBs). What the Unreal link's library steps still read is the library
// manifest (EngineLibrary.h, schema/library-manifest.schema.json): for each asset and variant its content key, its
// meshes, and a materials file with the textures it uses. Core writes it from the built scene.
//
// Per asset and variant a folder is kept in <library>/cache/native-library/<Pascal>_<key>[_<variant>]/ holding
// <Pascal>_materials.json, Textures/ (the asset's own texture files, hard linked, copied when that is not possible, with
// file names the materials file allows) and <Pascal>.fbx, an empty placeholder: the plugin builds the meshes from the
// bundle, and the name only has to exist. Every texture is also listed once by content hash in the manifest.
inline constexpr std::string_view kNativeLibraryCacheFolder = "cache/native-library";

struct NativeLibraryOutcome {
    Status status;
    std::string manifestName;                // empty when the building uses no library asset
    int made = 0;                            // assets whose folder was written by this call
    int reused = 0;                          // assets whose folder was already right
    std::vector<LibraryExport> exports;
    std::vector<LibraryTexture> textures;
};

// Writes folder/<stem>_library.json for the library meshes of the bundle. Each asset and variant once. Needs the
// built scene (for the slot to material mapping) and the bundle made from it. Never starts Blender.
NativeLibraryOutcome writeNativeLibrary(const NativeScene& scene, const LinkBundle& bundle, const LibraryPaths& library,
                                        const std::filesystem::path& folder, std::string_view stem);

}
