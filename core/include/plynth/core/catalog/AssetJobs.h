#pragma once

#include "../BlenderJob.h"
#include "../Settings.h"
#include "AssetInfo.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The two asset tasks of the Blender worker. File formats the worker reads, each one file in the worker's
// importer registry, blender/plynth/importers/: "blend", "fbx", "obj", "gltf" (.gltf and .glb), "usd" (.usd, .usda,
// .usdc and .usdz, read with the stage's own units and up axis), "zip" (unpacked first, then
// the model inside is read; with several models the order of preference is blend, fbx, glb, gltf, usd, obj, and
// two of the same best kind give several_models), and "fab" (kFormatFab in FabZip.h: the file is a Fab source
// file, schema/fab-source.schema.json, naming the zip, the one model to read and the entries to unpack; the
// materials are built from the textures by file name when the model is read, so the step material_maps below
// treats them like any other). A store model that was fetched (StoreFetch.h) is a "blend".
inline constexpr std::string_view kFormatBlend = "blend";
inline constexpr std::string_view kFormatFbx = "fbx";
inline constexpr std::string_view kFormatObj = "obj";
inline constexpr std::string_view kFormatGltf = "gltf";
inline constexpr std::string_view kFormatUsd = "usd";
inline constexpr std::string_view kFormatZip = "zip";

// The thumbnail look: three quarter view from the front right (camera 45 degrees
// round from -Y toward +X, 25 degrees up, 50 mm lens), framed so the bounding sphere fits with an 8 % margin,
// neutral white key, fill and rim area lights, a plain dark background in the theme's Ground color, the
// "Standard" view transform so that color is exact, square PNG, 8 bit RGB, rendered with Eevee.
inline constexpr int kThumbnailSize = 512;
inline constexpr std::array<double, 3> kThumbnailBackground{0.0549, 0.0667, 0.0863}; // #0E1116, sRGB 0 to 1

// Issue 167. The look check (cleanup step "compare_look", order 95) renders the asset with its original materials
// and with the rebuilt ones and flags a clear difference: the mean Delta E 2000 over the asset's pixels above
// kLookDifferenceLimit, or the worst 5 percent region above twice that. The value must equal LOOK_LIMIT in
// blender/plynth/cleanup/compare_look.py; it is tuned on the sample set. The warning is look_changed and the
// picture items/<id>/compare.png (original left, result right) is kept only when the check flagged a difference.
inline constexpr double kLookDifferenceLimit = 3.0;
inline constexpr std::string_view kComparePictureName = "compare.png";

// Margin in pixels round each island of the PlynthBake UV map, at bake_size.
inline constexpr int kBakeMarginPixels = 4;

// How normal maps are read, for models here and for materials in MaterialJobs.h.
enum class NormalConvention { Auto, OpenGl, DirectX };

// "auto", "opengl" or "directx", and back. Empty for an unknown name.
std::string_view normalConventionName(NormalConvention convention);
std::optional<NormalConvention> normalConventionFromName(std::string_view name);

struct ThumbnailSpec {
    bool render = true;
    int size = kThumbnailSize;
    std::array<double, 3> background = kThumbnailBackground;
};

// cleanup_asset: read a model, clean it to the conventions in AssetInfo.h, save asset.blend and textures/
// into outputFolder, export asset.fbx beside it, measure it, run the import checks and render thumb.png.
// Params: {"source": {"file": "D:/in/chair.obj", "format": "obj"}, "asset_id": "chair",
//          "output_folder": "D:/Library/assets/.staging/chair-3f9a07c1/item", "scale": 1.0, "rotate_z": 0,
//          "rotate_x": 0, "rotate_y": 0, "surface_bake": true, "triangle_warning": 500000,
//          "thumbnail": {"render": true, "size": 512, "background": [0.0549, 0.0667, 0.0863]}}
// Output: {"blend_file": "asset.blend", "fbx_file": "asset.fbx" or null,
//          "picked_file": "chair/chair.fbx" or null (the model used from a zip or a Fab zip),
//          "size": {"width": 0.45, "depth": 0.5, "height": 0.9}, "triangles": 1200, "objects": 2,
//          "materials": ["Wood"], "textures": ["textures/wood.png"], "missing_textures": ["oak.png"],
//          "thumbnail": {"file": "thumb.png", "engine": "eevee", "error": null}}
//          "source_info": {"title": "Old Crate", "author": "Tessa Maker (https://...)", "license_text": "CC-BY-4.0
//                          (http://creativecommons.org/licenses/by/4.0/)", "license_url": "http://...",
//                          "source_url": "https://...", "copyright": "...", "file": "license.txt"}
//          (only when the model's own files say where it is from, SourceNotes.h; every key optional)
//          "bake_size": 1024,
//          "parts": [{"name": "sofa_01", "materials": ["Fabric", "Wood"], "triangles": 800}, ...]
//          (one per mesh object of asset.blend, by name, the names of AssetInfo.h, materials by slot order)
//          "material_maps": [{"name": "Wood",
//                             "maps": {"base_color": {"file": "textures/maps/wood/base_color.png",
//                                                     "from": "file", "detail": "wood.png"}, ...},
//                             "preview_maps": {"base_color": {"file": "textures/preview/wood_base_color.png",
//                                                             "from": "file", "detail": "wood.png"}, ...}}]
// (bake_size is a param; material_maps is in the output, one per entry of materials, in the same order.)
// Material maps: before asset.blend is saved, the step "material_maps" makes the maps of
// every material with the material bakers of catalog/MaterialJobs.h ("direct", then "eevee_render" over the
// material's own UV square, one tile 1 m across, at bake_size), writes them under kAssetMapsFolder, rebuilds
// the material from them, and writes a scaled copy under kAssetPreviewFolder of any map larger than
// kPreviewTextureSize, which asset.fbx uses. A material whose nodes use object or generated coordinates is, with
// surface_bake, baked over the model's own surface instead: every object using it gets the UV map "PlynthBake"
// (a smart projection of all of them packed together, kBakeMarginPixels apart at bake_size), and each channel is
// drawn with Eevee from the surface laid out in that UV map, with the coordinates the nodes read taken from the
// surface's real place, so the maps match the material as it looked on the model. That layout is then moved into
// the first UV map of each mesh on the faces of the material, since engines read the first UV map for every
// material; what the first UV map held is kept in the UV map "PlynthSource". So "uv_map" is left out of every
// entry made now; an asset cleaned earlier may still have "uv_map": "PlynthBake". Without surface_bake, or for nodes that
// depend on the view (Fresnel, Layer Weight, Light Path, Camera Data, Ambient Occlusion, Bevel), the result
// still looks different (warning material_approximated). Cycles is never used. A material that cannot be baked
// at all keeps a constant image of its base color value (warning material_approximated too). Never fails the job.
// A failed render does not fail the job: thumbnail.file is null and thumbnail.error says why. A failed
// asset.fbx does not fail it either: fbx_file is null with the warning fbx_failed.
// Thumbnails are rendered with Eevee only. There is no engine choice and no other
// engine to fall back to: when Eevee cannot render, the render has failed.
// Issue 293: what a cleanup_asset or render_thumbnail job is asked about the face the model is fixed by (params
// "mount"). kind comes from mountKindFromWords. apply (cleanup only) lets the job turn the model when kind is not
// Unknown and it is at least kMountApplyConfidence sure. previewFile, when not empty, gets a thumbnail of the model
// turned as proposed when it was not turned.
struct MountRequest {
    MountKind kind = MountKind::Unknown;
    bool apply = false;
    std::filesystem::path previewFile;
};

struct CleanupJob {
    std::filesystem::path sourceFile;
    std::string format;
    std::string assetId;
    std::filesystem::path outputFolder;
    double scale = 1.0; // multiplies the size after the file's own units are applied
    int rotateX = 0;    // degrees, 0, 90, 180 or 270, turned first, about the world X axis
    int rotateY = 0;    // degrees, the same, turned second, about the world Y axis; rotateZ comes third
    int rotateZ = 0;    // degrees, 0, 90, 180 or 270, turned before the pivot is set
    long long triangleWarning = kDefaultTriangleWarning;
    ThumbnailSpec thumbnail;
    int bakeSize = 0; // pixels across a baked material map, 0 to follow the source images as kDefaultBakeSize in
                      // MaterialJobs.h does, so cleaning an asset again never lowers its maps; the same limits
    bool surfaceBake = true;
    // Also write asset.glb, asset-glb.json and textures/ beside asset.blend in the same Blender session (param convert_glb).
    bool convertGlb = false;
    // The convention of the model's normal maps, written as the param "normal" ("opengl" or "directx") and left
    // out for Auto. DirectX: the green of every normal and coat normal map is flipped, so the maps Plynth keeps are
    // always OpenGL. OpenGl: none is. Auto: a map with dx or directx in its image's file name is flipped, one with
    // gl or opengl is not, and one whose name says nothing follows the material's height map when it has one. A
    // model with normal maps nothing speaks for is read as OpenGL with one normal_convention warning for the whole
    // import, and none for gltf and usd, which are OpenGL by their format. Cleaning an asset's own asset.blend
    // again always passes OpenGl, so a map is never flipped twice.
    NormalConvention normal = NormalConvention::Auto;
    // Issue 167. False: an image a material uses that cannot be found stops the job with images_missing, naming
    // every missing image. True: the job goes on, each missing image's channel gets a neutral value and the warning
    // image_missing names it; written as the param "missing_images": "neutral", absent when false.
    bool allowMissingImages = false;
    // Issue 193. Folders the texture search looks in after the model's own folder, written as the param
    // "search_folders" only when not empty. Filled from ImportPlan::searchFolders.
    std::vector<std::filesystem::path> searchFolders;
    // The folder the user picked when the source is a folder, written as the param "source_folder" only when not
    // empty. The worker looks in it for a license file and a readme. A single file gets none, so a license that
    // happens to lie beside it is never taken for its own.
    std::filesystem::path sourceFolder;
    std::optional<MountRequest> mount; // written as the param "mount" only when set
};

// render_thumbnail: open an existing asset.blend without changing it, measure it when asked, render
// thumb.png, and export asset.fbx when fbx_file is given. Used for the retry button, when asset.blend changed
// on disk, and for assets that have no asset.fbx yet.
// Params: {"blend_file": "D:/Library/assets/items/chair/asset.blend",
//          "output_file": "D:/Library/assets/items/chair/thumb.png", "measure": true,
//          "fbx_file": "D:/Library/assets/items/chair/asset.fbx" or null, "thumbnail": {...}}
// Output: {"size": {...}, "triangles": 1200, "objects": 2, "materials": [...], "textures": [...],
//          "fbx_file": "asset.fbx" or null, "thumbnail": {"file": "thumb.png", "engine": "eevee", "error": null}}
// size, triangles, objects, materials and textures are null when measure is false. fbx_file in the output
// is the file name written, null when none was asked for or the export failed (warning fbx_failed). A failed
// render fails the job with render_failed.
struct ThumbnailJob {
    std::filesystem::path blendFile;
    std::filesystem::path outputFile;
    bool measure = true;
    std::filesystem::path fbxFile; // empty: no asset.fbx is written
    ThumbnailSpec thumbnail;
    std::optional<MountRequest> mount; // written as the param "mount" only when set
};

Json makeCleanupJob(const CleanupJob& job, std::string_view jobId, const std::filesystem::path& resultFile);
Json makeThumbnailJob(const ThumbnailJob& job, std::string_view jobId, const std::filesystem::path& resultFile);

// The look check's result, output key "look" of cleanup_asset (written when the step ran).
struct AssetLookResult {
    double difference = 0.0;
    bool flagged = false;

    bool operator==(const AssetLookResult&) const = default;
};

// What the asset tasks report, read and checked. BadFile when a field is missing or a size is negative or
// not finite.
struct AssetJobOutput {
    BlenderResultHeader header;
    std::string blendFile;
    std::string fbxFile; // "asset.fbx", or empty when none was written
    std::string pickedFile;
    bool measured = false;
    AssetSize size;
    long long triangles = 0;
    int objects = 0;
    std::vector<std::string> materials;
    std::vector<std::string> textures;
    std::vector<std::string> missingTextures;
    std::vector<AssetMaterial> materialMaps; // cleanup only; BadFile when a required map has no file or a file
                                             // is outside textures/
    // cleanup only: the measured supports, empty when the worker wrote none (an older worker); BadFile when they
    // are not a valid list
    std::optional<std::vector<AssetSupport>> supports;
    std::vector<AssetPart> parts; // cleanup only: empty when the worker wrote none (an older worker)
    // Issue 294: output "pieces", the separate pieces of each material, with the measures; empty when the worker wrote
    // none. BadFile when they are not valid (checkAssetPieces).
    std::optional<std::vector<AssetMaterialPieces>> pieces;
    int collisionHulls = 0;       // cleanup only: output "collision_hulls", the model's own collision shapes kept
    std::optional<AssetLookResult> look; // cleanup only: the look check's result, empty when it did not run
    // cleanup only: what the model's own files said about its source, cut to kMaxSourceNoteLength; empty when
    // they said nothing. BadFile when it is not an object of texts.
    std::optional<AssetSourceNotes> sourceInfo;
    // Output "mount", when the job asked for it: what the mount check found, and the file name of the picture of the
    // proposed turn (empty when none was rendered). BadFile when it is not valid.
    std::optional<AssetMount> mount;
    std::string mountPreviewFile;
    bool thumbnailRendered = false;
    std::string thumbnailEngine;
    std::string thumbnailError;
};

AssetJobOutput readCleanupResult(const Json& result, std::string_view jobId);
AssetJobOutput readThumbnailResult(const Json& result, std::string_view jobId);

}
