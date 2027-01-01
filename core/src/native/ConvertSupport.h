#pragma once

#include "plynth/core/native/LibraryGlb.h"

#include <cstdint>
#include <filesystem>
#include <vector>
#include <string>

// What the library GLB converters share. Not a public header.
namespace plynth::convert {

// Reads outputFolder/asset.glb and fills the manifest's meshes, textures (files relative to outputFolder) and bounds.
// BadFile or NoGeometry style failures come back as a status.
Status describeOutput(const std::filesystem::path& outputFolder, AssetGlbManifest& manifest);

// Repairs the UVs of outputFolder/asset.glb as the Blender export does (UvFix.h) and writes the file again when
// anything changed.
Status repairUvs(const std::filesystem::path& outputFolder);

// The content key: 16 hex digits over asset.glb and every file under textures/ of an asset folder.
std::string contentKey(const std::filesystem::path& assetFolder);

// A part name from any text: lower case letters, digits and underscores, starting with a letter.
std::string partName(const std::string& text);

// Moves every instance so the bottom centre of the scene's bounds is at the origin, as the import does.
void centreOnBottom(NativeScene& scene);

// Copies each texture file into outputFolder/textures byte for byte, points the scene at the copies and writes
// outputFolder/asset.glb without embedding them.
Status writeAssetScene(NativeScene& scene, const std::filesystem::path& outputFolder);

// Smooth normals of triangles, each weighted by its area.
std::vector<Float3> smoothNormals(const std::vector<Float3>& positions, const std::vector<std::uint32_t>& indices);

// Adds a mesh made by a converter with its instance: a part of the asset in the origin frame. Gives the mesh's index.
void addPart(NativeScene& scene, NativeMesh mesh, const std::string& name);

// The first 16 hex digits of a file's SHA-256, empty when it cannot be read.
std::string fileHash16(const std::filesystem::path& file);

}
