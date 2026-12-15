#include "details/TrimAssets.h"

#include "parts/PartAssetBoxes.h"
#include "plynth/core/ArchDetails.h"
#include "plynth/core/PartAssets.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace plynth::detailassets {

namespace {

// The asset role of a kind of trim. Empty for a railing, which takes no detail asset.
std::string_view roleOf(TrimKind kind)
{
    switch (kind) {
    case TrimKind::Skirting: return kSkirtingRole;
    case TrimKind::Cornice: return kCorniceRole;
    case TrimKind::Casing: return kCasingRole;
    case TrimKind::Sill: return kSillRole;
    case TrimKind::Railing: return {};
    }
    return {};
}

// The way out from the wall a casing sweep stands: the right side of the nearest door's wall, turned to the side the
// sweep lies on.
Vec2 casingOutward(const FloorBuild& build, const std::vector<Vec3>& points)
{
    if (points.empty()) return {0.0, 0.0};
    Vec2 middle{0.0, 0.0};
    for (const Vec3& p : points) {
        middle.x += p.x;
        middle.y += p.y;
    }
    middle.x /= static_cast<double>(points.size());
    middle.y /= static_cast<double>(points.size());
    const OpeningBuild* nearest = nullptr;
    double best = std::numeric_limits<double>::max();
    for (const OpeningBuild& ob : build.openings) {
        const double d = std::hypot(ob.centre.x - middle.x, ob.centre.y - middle.y);
        if (d < best) {
            best = d;
            nearest = &ob;
        }
    }
    if (!nearest) return {0.0, 0.0};
    const double side = (middle.x - nearest->centre.x) * nearest->right.x + (middle.y - nearest->centre.y) * nearest->right.y;
    return side >= 0.0 ? nearest->right : Vec2{-nearest->right.x, -nearest->right.y};
}

}

// Puts the detail assets on a floor's trim.
TrimAssetSwap swapTrimAssets(const PartInput& input, const PlanDetails& details, std::vector<TrimBuild>& trim)
{
    TrimAssetSwap out;
    if (!input.floors || input.floorIndex >= input.floors->size()) return out;
    const FloorBuild& build = (*input.floors)[input.floorIndex];
    const Id part(kDetailsPartId);
    for (TrimBuild& made : trim) {
        const std::string_view role = roleOf(made.kind);
        if (role.empty()) continue;
        const std::optional<PartAsset>* asset = detailAssetField(details, role);
        if (!asset || !*asset || made.sweeps.empty()) continue;

        if (made.kind == TrimKind::Casing) {
            std::vector<PartAssetTarget> boxes;
            for (const Sweep& sweep : made.sweeps) {
                const std::vector<Vec3> points = partassets::sweepPoints(sweep);
                boxes.push_back(partassets::boxAround(points, casingOutward(build, points)));
            }
            PartAssetFitResult fitted = fitPartAsset(input, part, "details", role, *asset, PartAssetFit::Box, boxes);
            for (BuildProblem& p : fitted.problems) out.problems.push_back(std::move(p));
            if (fitted.usePlynthPart) continue;
            for (PartAssetPlacement& p : fitted.placements) out.placements.push_back(std::move(p));
            made.sweeps.clear();
            continue;
        }

        double shortest = 0.0;
        if (input.asset) {
            const std::optional<PartAssetState> state = input.asset((*asset)->id);
            if (state && state->size) shortest = state->size->width * kMinPartAssetScale;
        }
        std::vector<PartAssetTarget> boxes;
        std::vector<Sweep> kept;
        for (const Sweep& sweep : made.sweeps) {
            const std::size_t n = sweep.sections.size();
            if (n < 2) continue;
            const std::size_t pieces = sweep.closed ? n : n - 1;
            for (std::size_t i = 0; i < pieces; ++i) {
                Sweep piece;
                piece.sections = {sweep.sections[i], sweep.sections[(i + 1) % n]};
                const std::vector<PartAssetTarget> box = partassets::sweepPieceBoxes(piece);
                if (box.empty()) continue;
                if (box.front().width + 1e-9 < shortest) {
                    kept.push_back(std::move(piece));
                } else {
                    boxes.push_back(box.front());
                }
            }
        }
        if (boxes.empty()) continue;
        PartAssetFitResult fitted = fitPartAsset(input, part, "details", role, *asset, PartAssetFit::Run, boxes);
        for (BuildProblem& p : fitted.problems) out.problems.push_back(std::move(p));
        if (fitted.usePlynthPart) continue;
        for (PartAssetPlacement& p : fitted.placements) out.placements.push_back(std::move(p));
        made.sweeps = std::move(kept);
    }
    std::erase_if(trim, [](const TrimBuild& t) { return t.sweeps.empty(); });
    return out;
}

}
