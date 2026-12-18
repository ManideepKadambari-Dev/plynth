#pragma once

#include "Blender.h"
#include "BlenderJob.h"
#include "ExportBudget.h"
#include "ExportJob.h"
#include "Library.h"
#include "LibraryRef.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Issue 168. The shared library in a game engine. Each library asset (each placed variant) and each library
// material a building uses is exported once per content, cached on this machine, and put once into the editor,
// where every building of the project shares it. Unreal (UnrealLink.h): /Game/Plynth/Library/
//   Assets/<AssetPascal>/     SM_<AssetPascal>[_<variant>], UCX_ hulls, MI_<AssetPascal>_<Material>
//   Textures/                 T_<first name>_<6 hex>: every texture once by content hash, for assets, library
//                             materials and buildings alike (each building keeps its own MI_ for its materials)
//   Master/                   M_Plynth_Master and the default textures
// Every shared asset carries the tags PlynthLibrary ("asset:<id>", "texture:<hash>" or "master") and
// PlynthSource (the content key). A newer key imports over the same path, so every building that uses it
// updates. Plynth never deletes a shared asset; a building's cleanup never looks outside its own folder.
// The engine neutral part (keys, cached exports, the manifest below) is here in core; the folder layout above is
// the Unreal link's mapping (engines/unreal).
//
// The library manifest, written by core next to the link's job as <Stem>_library.json
// (schema/library-manifest.schema.json, format "plynth-library-manifest" version 1), engine neutral:
//   {"format", "version", "assets": [{"id", "key", "variant", "folder", "mesh_file", "meshes": [{"name",
//    "translucent", "triangles"}], "materials_file"}], "materials": [{"id", "key", "folder", "materials_file"}],
//    "textures": [{"hash", "file" (absolute), "role" (the channel name), "colour_space": "srgb" or "linear",
//    "bits": 8 or 16, "width", "height"}]}
// libraryManifestToJson writes it; engines read only this file and the export materials files, never core's types.

inline constexpr std::string_view kEngineLibraryFolder = "Library";   // under the engine's Plynth root
inline constexpr std::string_view kLibraryCacheFolder = "cache";      // <library>/cache/<link id>/
inline constexpr std::string_view kLibraryKeysFileName = "keys.json"; // <library>/cache/keys.json
// Raised when the cached export changes, so old caches go unused (2: issue 182 cuts, 3: issue 284 names and issue 290 lamp glow, 4: the key reads asset.glb and textures/ of a converted asset).
inline constexpr int kLibraryExportVersion = 4;
inline constexpr std::string_view kLibraryManifestFormat = "plynth-library-manifest";
inline constexpr int kLibraryManifestVersion = 1;
inline constexpr std::string_view kLibraryManifestSuffix = "_library.json";

// LibraryEntryKind and LibraryRef are in LibraryRef.h, so ExportMaterials.h can use them without this header.

// How one placement shows an asset: its hidden parts and the library materials on its slots (Plan.h Item).
struct LibraryAssetVariant {
    std::vector<std::string> hiddenParts;                         // sorted
    std::vector<std::pair<std::string, std::string>> materials;   // slot material name, library material id; sorted

    bool operator==(const LibraryAssetVariant&) const = default;
};

// "" for the plain asset; otherwise 6 hex digits of the variant's content.
std::string libraryVariantName(const LibraryAssetVariant& variant);

// The content key, 16 hex digits over what makes the item look as it does: for an asset asset.blend and every
// file under textures/maps/, for a material every file under textures/, plus the variant, the export profile,
// the texture budget cap and ORM packing of the export, and kLibraryExportVersion. Equal content gives an equal
// key on every machine. File hashes are kept by size and write time in <library>/cache/keys.json, so a file is
// read again only when it changed. NotFound for an unknown id, CannotRead. (S3 writes it.)
struct LibraryKey {
    Status status;
    std::string key;
};
LibraryKey libraryContentKey(const LibraryPaths& library, LibraryEntryKind kind, std::string_view id,
                             const LibraryAssetVariant& variant, const ExportShaping& shaping,
                             const ExportBudget& budget);  // only textureSize and smallItemTextureSize count

// One cached export, ready to send.
struct LibraryExport {
    LibraryEntryKind kind = LibraryEntryKind::Asset;
    std::string id;
    std::string key;
    std::string variant;               // libraryVariantName
    std::filesystem::path folder;      // <library>/cache/<link>/<assets|materials>/<id>/<key>/
    std::string meshFile;              // assets: "SM_ChairOak.fbx"; materials: empty
    std::vector<std::string> meshes;   // assets: the mesh names in meshFile, first the asset, then its glass part
    std::vector<bool> translucent;     // one per mesh
    std::vector<long long> triangles;  // one per mesh, for the manifest
    std::string materialsFile;         // "<Pascal>_materials.json", export-materials form, files in folder/Textures
    bool pluginBuilt = false;          // assets: the plugin builds the meshes from the asset's GLB, so meshFile is not written

    bool operator==(const LibraryExport&) const = default;
};

// One texture of the manifest: every texture of every cached export and of the building, once by content hash.
struct LibraryTexture {
    std::string hash;                  // 16 hex digits of the file's content
    std::filesystem::path file;        // absolute
    std::string role;                  // the channel name: "base_color", "orm", "emission" and so on
    std::string colourSpace = "linear"; // "srgb" or "linear"
    int bits = 8;                      // 8 or 16
    int width = 0;
    int height = 0;

    bool operator==(const LibraryTexture&) const = default;
};

// The manifest in its file form, schema/library-manifest.schema.json. Folders and files are absolute, forward
// slashes. The asset entries and the material entries keep the order of exports.
Json libraryManifestToJson(const std::vector<LibraryExport>& exports, const std::vector<LibraryTexture>& textures);

struct LibraryWanted {
    LibraryEntryKind kind = LibraryEntryKind::Asset;
    std::string id;
    LibraryAssetVariant variant;
};

struct LibraryExportRequest {
    LibraryPaths library;
    std::string link;                  // "unreal"
    ExportProfile profile = ExportProfile::Unreal;
    ExportShaping shaping;
    ExportBudget budget;
    BlenderInstall blender;
    BlenderRunOptions run{true, kBuildTimeout, {}};
    std::vector<LibraryWanted> wanted;
    bool reuse = true;                 // false makes every export again (#170 comparison)
};

struct LibraryExportOutcome {
    Status status;
    std::vector<LibraryExport> exports; // one per wanted entry, in the same order
    int made = 0;                       // exported by this run
    int reused = 0;                     // taken from the cache
    std::vector<BlenderWarning> warnings;
};

// Issue 172. The Blender task that makes every missing library export of one send in one Blender session:
// params {"entries": [<an export_library params object>]} (schema/blender-job-library.schema.json, "many"); result
// output {"entries": [{"id", "ok": true, "output": <exportLibraryOutput>} or {"id", "ok": false, "error": {"code",
// "message"}}]} (schema/blender-result.schema.json, exportLibraryManyOutput), one progress step per entry. Each
// entry's output folder is its own temporary folder, as with the single task.
inline constexpr std::string_view kExportLibraryManyTask = "export_library_many";

// Makes sure every wanted entry has its cached export: reuses a complete cache folder of its key, otherwise runs
// the Blender task "export_library" for it into a temporary folder and renames it into place. Blocks. (S3 writes
// it.)
LibraryExportOutcome prepareLibraryExports(const LibraryExportRequest& request,
                                           const std::function<void(const BlenderProgress&)>& onProgress = {},
                                           std::stop_token stop = {});

}
