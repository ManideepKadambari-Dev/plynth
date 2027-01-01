#pragma once

#include "plynth/core/native/NativeBuild.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Placing library assets in the scene, shared by the step that places furniture, stairs, railing and part assets (Items.cpp)
// and the one that fits catalog doors and windows into their openings (OpeningAssetsStep.cpp).
namespace plynth::nativesteps {

// What one asset placement needs besides its matrix.
struct AssetPlacement {
    std::string asset;
    NativeMatrix matrix = kNativeIdentity;
    std::vector<ItemMaterialBuild> materials;
    std::vector<std::string> hiddenParts;
    std::string object;   // the object name for a single node asset
    std::string kind;
    Id id;
    Id floor;
    std::string group = "props";
    bool interior = true;
    bool walkThrough = false; // a door or window that stands still: its meshes carry no collision, whatever the asset brought
};

// Column major product a * b.
NativeMatrix multiply(const NativeMatrix& a, const NativeMatrix& b);

// Where an asset goes: location, a turn of x then y then z (in radians) and a scale along its own axes.
NativeMatrix placementMatrix(Vec3 location, double rx, double ry, double rz, Vec3 scale);

// One node of an asset as a placement shows it: its mesh with every slot named by the asset ("ChairOak_Fabric"), or by the
// library material put on it, so no slot of an asset is ever taken for one of the building or of another asset, and the key of
// the material on each slot.
struct AssetNode {
    std::string part;         // the node's name
    NativeMatrix transform = kNativeIdentity;
    NativeMesh mesh;
    std::vector<std::string> materials;
};

// Reads assets once for each variant, converts one that has no asset.glb yet, and places them.
class AssetPlacer {
public:
    // step is the step its problems name. With quiet on, an asset that cannot be read is not reported: the caller asks why.
    AssetPlacer(NativeBuildContext& context, std::string_view step, bool quiet = false);
    ~AssetPlacer();

    // Reads the assets of the placements side by side before they are placed one by one.
    void prefetch(const std::vector<AssetPlacement>& placements);

    // Puts the meshes of every asset the placements show into the scene at once. After it only place may be called, for these
    // placements.
    void shareAll(const std::vector<AssetPlacement>& placements);

    // Why the asset of a placement cannot be read, or empty when it can.
    std::string problemOf(const AssetPlacement& placement);

    // Places every node of the asset as an instance of its shared mesh. False when the asset could not be read.
    bool place(const AssetPlacement& placement);

    // The nodes of the asset with their materials added to the scene, for a caller that makes a mesh of its own of them.
    // Empty when the asset could not be read.
    std::vector<AssetNode> nodes(const AssetPlacement& placement);

private:
    class Cache;
    std::unique_ptr<Cache> cache_;
};

}
