#pragma once

#include "../Blender.h"
#include "../Library.h"
#include "../Status.h"
#include "GlbReader.h"
#include "GlbWriter.h"
#include "NativeScene.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// 0.7.0 (issue 334). Library assets as a cached GLB plus textures, made once per asset, so a build, an export and a
// send never open a .blend. Layout of one asset (DESIGN.md section 5):
//   Library/assets/items/<id>/
//     asset.glb          every mesh and material of the asset, one node per part (the node name is the part name
//                        that hiddenParts uses), images not embedded: URIs point into textures/
//     asset-glb.json     the manifest below (schema/asset-glb.schema.json)
//     asset-light.glb    a lighter copy the user made, used in place of asset.glb once accepted (AssetOptimize.h), with
//     asset-light.json   its settings and numbers (schema/asset-light.schema.json)
//     textures/          the asset's own texture files, unchanged (the maps an import already wrote stay here)
//     asset.blend        kept when the asset came from a .blend, as the source of a later conversion; never needed
//                        to build, export or send
//     info.json, thumb.png  as before
// Per mesh cache for the Plynth Link (LinkBundle.h): <library>/cache/glb/<hash>.glb, one per unique asset mesh,
// made from asset.glb on first send.
//
// The content key of an asset (EngineLibrary.h libraryContentKey) hashes asset.glb, or its accepted lighter copy, and every
// file under textures/ when asset.glb is current, otherwise asset.blend as before; kLibraryExportVersion rises with it.
//
// Converters are registry entries by source file type, one file each in core/src/native/converters/:
//   "blend" and "usd"  the Blender task "convert_asset_glb" (blender/; realizes geometry nodes and particles and
//                      bakes procedural materials first, as the import does today)
//   "fbx"              ufbx (vendored, MIT)
//   "glb", "gltf"      Plynth's own GLB reader (GlbReader.h)
//   "obj"              tinyobjloader

inline constexpr std::string_view kAssetGlbFileName = "asset.glb";
inline constexpr std::string_view kAssetGlbManifestName = "asset-glb.json";
inline constexpr std::string_view kAssetGlbFormat = "plynth-asset-glb";
inline constexpr int kAssetGlbVersion = 1;
// Raised when a converter changes what it writes, so older conversions show as stale and are made again. 3: the
// materials of a Blender converted asset name their opacity map and extra maps (plynth_textures) and say whether an
// opacity map cuts out or fades (issue 342). 4: asset.glb keeps the collision shapes the model file brought, in the
// plynth_hulls of its first mesh.
inline constexpr int kAssetGlbConverterVersion = 4;
inline constexpr std::string_view kLibraryGlbCacheFolder = "cache/glb";
inline constexpr std::string_view kConvertAssetGlbTask = "convert_asset_glb";

struct AssetGlbMesh {
    std::string name;            // the node and part name
    long long triangles = 0;
    long long vertices = 0;
    bool translucent = false;
    std::vector<std::string> slots;
    std::string hash;            // NativeMesh::hash

    bool operator==(const AssetGlbMesh&) const = default;
};

struct AssetGlbManifest {
    int converterVersion = kAssetGlbConverterVersion;
    std::string converter;       // the converter id that made it, for example "blend" or "fbx"
    std::string sourceFile;      // inside the asset folder, for example "asset.blend" or "source/chair.fbx"
    std::string sourceHash;      // 16 hex digits of the source file when it was converted
    std::string key;             // 16 hex digits over asset.glb and every file under textures/
    std::vector<AssetGlbMesh> meshes;
    std::vector<LibraryTexture> textures; // files relative to the asset folder in the file form
    Vec3 boundsMin;              // metres, Plynth axes, the asset's own frame
    Vec3 boundsMax;

    bool operator==(const AssetGlbManifest&) const = default;
};

Json assetGlbManifestToJson(const AssetGlbManifest& manifest);

struct AssetGlbManifestRead {
    Status status;               // NotFound, BadFile, UnsupportedVersion
    AssetGlbManifest manifest;
};
AssetGlbManifestRead readAssetGlbManifest(const std::filesystem::path& assetFolder);
Status writeAssetGlbManifest(const std::filesystem::path& assetFolder, const AssetGlbManifest& manifest);

// Missing: no asset.glb. Stale: the source changed or the converter version is older. Current: ready to use.
enum class AssetGlbState { Missing, Stale, Current };
AssetGlbState assetGlbState(const LibraryPaths& library, std::string_view assetId);

// What a converter is given and gives.
struct AssetConvertInput {
    LibraryPaths library;
    std::string assetId;
    std::filesystem::path source;          // absolute
    std::filesystem::path outputFolder;    // a temporary folder; the caller renames it into place
    std::optional<BlenderInstall> blender; // for the Blender converters; empty when none is set up
};

struct AssetConvertOutcome {
    Status status;                         // BlenderNotFound when the source needs Blender and there is none
    AssetGlbManifest manifest;
    std::vector<std::string> warnings;
};

class AssetGlbConverter {
public:
    virtual ~AssetGlbConverter() = default;
    virtual std::string_view id() const = 0;                   // "blend", "fbx", ...
    virtual std::vector<std::string> extensions() const = 0;    // lower case with the dot: ".fbx"
    virtual bool needsBlender() const = 0;
    virtual AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token stop) const = 0;
};

bool registerAssetGlbConverter(std::unique_ptr<AssetGlbConverter> converter);

struct AssetGlbConverterRegistrar {
    explicit AssetGlbConverterRegistrar(std::unique_ptr<AssetGlbConverter> converter);
};

// The converter for a file by its extension. Null when there is none.
const AssetGlbConverter* findAssetGlbConverter(const std::filesystem::path& source);

// Converts one asset: finds its source (asset.blend, else the file named in info.json), runs the converter into a
// temporary folder, checks the result reads back (readGlb), and puts asset.glb, the textures and the manifest in
// place. Never deletes the source.
AssetConvertOutcome convertAssetToGlb(const LibraryPaths& library, std::string_view assetId,
                                      const std::optional<BlenderInstall>& blender, std::stop_token stop = {});

// The most assets that are ever in Blender at once on a PC with so much free memory and so many cores: one for every 4 GB
// and every 4 cores, at least one and at most six.
int blenderConversionsAtOnce(long long freeMemoryBytes, unsigned cores);

// About how much memory Blender takes to convert the asset in this folder: 4 GB, and more for every pixel of its maps. One
// chair with five 8K maps of 16 bits takes 10 GB. Reads only the headers of the pictures.
long long blenderConversionMemory(const std::filesystem::path& assetFolder);

// Which waiting conversion starts next: the first that fits in the free memory beside the running ones, or the first of all
// when none runs, so an asset too large for the PC still gets its turn alone. Empty when nothing may start now.
std::optional<std::size_t> nextBlenderConversion(const std::vector<long long>& waiting, long long usedBytes, int running,
                                                 long long freeMemoryBytes);

// Converts several assets, the ones that need Blender a few at once, as many as fit in the PC's free memory
// (blenderConversionsAtOnce, blenderConversionMemory), and the rest on all cores.
// The outcomes are in the order of the ids; one that a stop kept from starting is Cancelled. onProgress gives done and
// total, one call at a time but from any thread.
std::vector<AssetConvertOutcome> convertAssetsToGlb(const LibraryPaths& library, const std::vector<std::string>& ids,
                                                    const std::optional<BlenderInstall>& blender,
                                                    const std::function<void(int done, int total)>& onProgress = {},
                                                    std::stop_token stop = {});

// The one-time conversion of a whole library: every asset that is Missing or Stale, by convertAssetsToGlb. Progress gives
// done and total.
struct LibraryConvertOutcome {
    Status status;
    int converted = 0;
    int current = 0;                       // already current, left alone
    std::vector<std::pair<std::string, std::string>> failed; // asset id, plain message
};
LibraryConvertOutcome convertLibraryToGlb(const LibraryPaths& library, const std::optional<BlenderInstall>& blender,
                                          const std::function<void(int done, int total)>& onProgress = {},
                                          std::stop_token stop = {});

// The asset as a scene, read from its asset.glb or its accepted lighter copy, with hidden parts left out and slot materials swapped as the
// variant says. NotFound when it is not converted.
GlbRead readLibraryAsset(const LibraryPaths& library, std::string_view assetId, const LibraryAssetVariant& variant);

// The cached per mesh GLB of one asset mesh for the link, written on first use: <library>/cache/glb/<hash>.glb.
GlbMeshFile libraryMeshFile(const LibraryPaths& library, const NativeMesh& mesh);

}
