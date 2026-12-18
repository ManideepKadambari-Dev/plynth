#pragma once

#include "../BuildJob.h"
#include "../EngineLibrary.h"
#include "../Status.h"
#include "GlbWriter.h"
#include "NativeScene.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// 0.7.0 (issue 335). The hand-off from Plynth to the Plynth Link Unreal plugin (engines/unreal/PlynthLink/, MIT).
// The plugin holds no Plynth code: it reads only these files, whose form is schema/link-bundle.schema.json. Core
// writes, next to the assembly in the link's output folder (build/links/<id>/out/):
//   <Stem>_link.json      the bundle below
//   Meshes/<hash>.glb     one file per unique building mesh (writeMeshGlb), never rewritten while its hash stays
//   <Stem>_assembly.json  the assembly (ExportAssembly.h), unchanged: components, lights, groups
// Library meshes are not copied: their files are the library's cached per mesh GLBs (LibraryGlb.h), by absolute
// path. Textures are the library's own files by absolute path, once by content hash.
//
// The plugin builds each mesh from the streams with UStaticMesh::BuildFromMeshDescriptions, every setting of
// "settings" applied before one single build, the mesh hash as the asset's id so an unchanged mesh is skipped. It
// writes <Stem>_link_result.json (the "result" form in the same schema) with a time per step.
//
// Axes in the mesh files are glTF's (Y up, metres). Plynth world is (gltf x, -gltf z, gltf y); with the placements
// files' to_unreal of (x, -y, z) in cm that makes Unreal (x, y, z) = 100 * (gltf x, gltf z, gltf y). The bundle
// writes this mapping as "to_unreal" so the plugin never assumes it.

inline constexpr std::string_view kLinkBundleFormat = "plynth-link-bundle";
inline constexpr int kLinkBundleVersion = 1;
inline constexpr std::string_view kLinkBundleSuffix = "_link.json";
inline constexpr std::string_view kLinkResultSuffix = "_link_result.json";
inline constexpr std::string_view kLinkMeshesFolder = "Meshes";

// How the plugin builds every mesh. No triangle cap: keepTrianglePercent 1 and trimRelativeError 0 always.
struct LinkBundleSettings {
    bool nanite = true;
    double keepTrianglePercent = 1.0;   // fixed; written so the plugin never guesses
    double trimRelativeError = 0.0;     // fixed
    bool lightmapUvs = false;           // the bundle carries uv1; Unreal makes none of its own either way
    bool distanceFields = true;
    bool buildInParallel = true;        // through the async static mesh compiler
    int batchMegabytes = 4096;          // a memory cap per batch of library meshes; garbage collect between
    std::string contentRoot = "/Game/Plynth"; // the Plynth root in the project

    bool operator==(const LinkBundleSettings&) const = default;
};

struct LinkBundleMesh {
    std::string id;                     // the AssemblyMesh id, for example "shell_f1" or "library:sofa_01"
    std::string hash;                   // 40 hex digits (NativeMesh::hash), the asset's PlynthSource tag
    std::string asset;                  // the engine asset name
    std::string folder;                 // inside the building's or the library's content folder
    std::filesystem::path file;         // relative to the bundle for building meshes, absolute for library meshes
    std::vector<GlbStream> streams;
    std::vector<std::string> slots;     // material slot names in submesh order
    std::vector<std::pair<std::uint32_t, std::uint32_t>> submeshes; // first index and index count per slot
    long long vertices = 0;
    long long triangles = 0;
    bool translucent = false;
    AssemblyCollision collision = AssemblyCollision::None;
    int lods = 0;                       // export LOD levels in the streams, beside level 0
    std::optional<NativeLibrarySource> library; // set for a shared library mesh
    bool changed = true;                // false when the last good send had this hash

    bool operator==(const LinkBundleMesh&) const = default;
};

struct LinkBundleMaterial {
    std::string key;                    // the materials file key
    std::string hash;
    bool changed = true;
    std::vector<std::string> textures;  // texture hashes, in role order of the materials file
    std::string materialsFile;          // the export materials file that describes it, relative to the bundle

    bool operator==(const LinkBundleMaterial&) const = default;
};

struct LinkBundle {
    std::string building;
    std::string assemblyFile;           // "<Stem>_assembly.json", relative to the bundle
    LinkBundleSettings settings;
    std::vector<LinkBundleMesh> meshes;
    std::vector<LinkBundleMaterial> materials;
    std::vector<LibraryTexture> textures; // every texture once by hash; file absolute
    std::vector<BuildStepTime> steps;   // Plynth's own steps of this send, for the plugin's report

    bool operator==(const LinkBundle&) const = default;
};

// The bundle of a built scene: writes every changed building mesh into folder/Meshes/<hash>.glb (skipping a file
// already there), and lists library meshes by their cached files. sent is the hashes of the last good send.
struct LinkBundleMade {
    Status status;
    LinkBundle bundle;
    int written = 0;                    // mesh files written by this call
    int kept = 0;                       // mesh files already there
};
LinkBundleMade makeLinkBundle(const NativeScene& scene, const std::filesystem::path& folder,
                              const LibraryPaths* library, const std::vector<std::string>& sentHashes,
                              const LinkBundleSettings& settings);

// The file form of schema/link-bundle.schema.json.
Json linkBundleToJson(const LinkBundle& bundle);

// Writes it through a temporary file and a rename.
Status writeLinkBundle(const std::filesystem::path& file, const LinkBundle& bundle);

// What the plugin did, read back from <Stem>_link_result.json (schema "result").
struct LinkResultMesh {
    std::string id;
    std::string state;                  // "built", "cached" or "failed"
    std::string message;                // why it failed; empty otherwise
    long long ms = 0;
};

struct LinkResult {
    Status status;                      // BadFile when the file breaks the schema
    bool ok = false;
    std::string engineVersion;          // for example "5.9.0"
    std::vector<BuildStepTime> steps;   // the plugin's own steps
    std::vector<LinkResultMesh> meshes;
    long long peakBytes = 0;            // the editor's peak memory during the send
};

LinkResult readLinkResult(const std::filesystem::path& file);

}
