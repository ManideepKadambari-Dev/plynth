#pragma once

#include "BuildParts.h"
#include "BuildProblem.h"
#include "OpeningAssets.h"
#include "Plan.h"
#include "catalog/AssetInfo.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// The one swap mechanism for every part that is not shell (issue 149, plan 0.4.1). A part object of the plan has an
// optional PartAsset per role (Plan.h). When it is set the asset replaces the Plynth part, or one role of it, and
// the part maker leaves its own pieces for that role out. When it is not set, or it cannot fit, Plynth's part is
// built.

// How an asset is fitted into the boxes a part gives (each box: base at its bottom centre, turned rotationZ, width
// along its own x, depth along its own y with the front toward -y, height up).
//   Box     one copy per box, each axis stretched to the box
//   Post    one copy per box, x and y scaled alike so its larger plan side matches the box's, z stretched to height
//   Run     n = max(1, round(box width / asset width)) copies side by side along x, each stretched to width / n,
//           y and z stretched to the box
//   Panel   one copy per box, x and z stretched, depth kept
//   Scatter one copy per box, scaled alike on all axes so its largest side matches the box's largest side
enum class PartAssetFit { Box, Post, Run, Panel, Scatter };

struct PartAssetTarget {
    Vec3 base;
    double rotationZ = 0.0;
    double width = 0.0;
    double depth = 0.0;
    double height = 0.0;
    double rotationX = 0.0; // radians about the asset's own x before rotationZ, passed on to every placement
};

// A scale on any axis below kMinPartAssetScale or above kMaxPartAssetScale cannot fit: Plynth's part is built and
// part_asset_cannot_fit (warning) says why. Off by more than kPartAssetStretchWarning: part_asset_stretched
// (warning).
inline constexpr double kMinPartAssetScale = 0.5;
inline constexpr double kMaxPartAssetScale = 2.0;
inline constexpr double kPartAssetStretchWarning = 0.1;

// PartAssetPlacement is declared in BuildParts.h, because a maker's output holds it.

struct PartAssetFitResult {
    bool usePlynthPart = true;          // false: the asset replaces this role; the maker leaves its own pieces out
    std::vector<PartAssetPlacement> placements;
    // missing_asset and asset_broken (errors), asset_unmeasured, part_asset_cannot_fit and part_asset_stretched
    // (warnings); object is the part.
    std::vector<BuildProblem> problems;
};

// Fits one part's asset into its boxes by the rules above. Every box must fit or none is used (no half swapped part).
PartAssetFitResult fitPartAsset(const PartInput& input, const Id& part, std::string_view kind, std::string_view role,
                                const std::optional<PartAsset>& asset, PartAssetFit fit,
                                const std::vector<PartAssetTarget>& targets);

// One role a part offers.
struct PartAssetRole {
    std::string role;
    PartAssetFit fit = PartAssetFit::Box;
    std::string category; // the catalog category the app offers first
    std::string label;    // shown in the app
};

// One kind of part that takes assets. Hosts are registry entries: one file each in core/src/parts/hosts/ with a
// PartAssetHostRegistrar at namespace scope, so the generic command, the app's asset group and the CLI work for
// every kind without edits.
class PartAssetHost {
public:
    virtual ~PartAssetHost() = default;

    // Stable lower case id, for example "column", "pergola", "awning".
    virtual std::string_view id() const = 0;
    virtual std::vector<PartAssetRole> roles() const = 0;
    // The asset field of one role of one part; null when the id is not this host's or the role is unknown.
    virtual std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const = 0;
};

// Adds a host. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerPartAssetHost(std::unique_ptr<PartAssetHost> host);

// Registers a host while the program starts.
struct PartAssetHostRegistrar {
    explicit PartAssetHostRegistrar(std::unique_ptr<PartAssetHost> host);
};

// Every host, sorted by id.
std::vector<const PartAssetHost*> allPartAssetHosts();

// The host that owns this part id: the first by id that has a field for it. Null when none does. Some ids have
// more than one host (an opening with a surround and a corner post); partAssetRolesFor lists them all.
const PartAssetHost* partAssetHostFor(const Plan& plan, std::string_view partId);

// The asset field of one role of one part, from whichever host has it. Null when the part or the role is unknown.
const std::optional<PartAsset>* partAssetField(const Plan& plan, std::string_view partId, std::string_view role);

// The same field to change. Null when the part or the role is unknown.
std::optional<PartAsset>* partAssetField(Plan& plan, std::string_view partId, std::string_view role);

// Every role a part offers now, over every host, in host id then role order. Empty when the id has no host.
struct PartAssetRoleOf {
    const PartAssetHost* host = nullptr;
    PartAssetRole role;
};
std::vector<PartAssetRoleOf> partAssetRolesFor(const Plan& plan, std::string_view partId);

// A PartAsset for a catalog asset with its measured size. Empty when the asset has no size yet.
std::optional<PartAsset> partAssetFor(const AssetInfo& info);

// A role as it stands in a placement's object name: "lift_door" gives "LiftDoor".
std::string partAssetRoleWord(std::string_view role);

// The role of a host with this name. Empty when the host has no such role.
std::optional<PartAssetRole> findPartAssetRole(const PartAssetHost& host, std::string_view role);

}
