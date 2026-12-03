#include "plynth/core/BuildParts.h"
#include "plynth/core/Facade.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/WallGeometry.h"

#include <cmath>
#include <memory>
#include <utility>

namespace plynth {

namespace {

// Fits the corner post asset of every corner window pair that has one; Plynth's own post is built with the fill.
class CornerPostParts final : public PartMaker {
public:
    std::string_view id() const override { return "corner_posts"; }
    int order() const override { return 17; }
    std::vector<std::string> kinds() const override { return {"corner_post"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Opening& opening : floor.openings) {
                if (opening.cornerPostAsset) return true;
            }
        }
        return false;
    }

    // One asset placement for each pair whose post owner has a corner post asset, made once per pair.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Opening& opening : floor.openings) {
            for (const HingeEnd end : {HingeEnd::Start, HingeEnd::End}) {
                const std::optional<OpeningCorner> corner = openingCorner(floor, opening, end);
                if (!corner || !(opening.id < corner->opening) || !corner->post) continue;
                const Opening* owner = cornerPostOwner(floor, opening, end);
                if (!owner || !owner->cornerPostAsset) continue;
                const Point* point = findPoint(floor, corner->point);
                const Wall* wall = findWall(floor, owner->wall);
                if (!point || !wall) continue;
                const WallCurve curve = wallCurve(floor, *wall);
                const Vec2 way = planToWorld(tangentAlong(curve, 0.0));
                PartAssetTarget target;
                const Vec2 at = planToWorld(positionOf(*point));
                target.base = {at.x, at.y, elevation + owner->sill};
                target.rotationZ = std::atan2(way.y, way.x);
                target.width = *corner->post;
                target.depth = *corner->post;
                target.height = owner->height;
                PartAssetFitResult fitted = fitPartAsset(input, owner->id, "corner_post", "corner_post", owner->cornerPostAsset,
                                                         PartAssetFit::Post, {target});
                for (BuildProblem& p : fitted.problems) {
                    if (p.floor.empty()) p.floor = floor.id;
                    out.problems.push_back(std::move(p));
                }
                for (PartAssetPlacement& placement : fitted.placements) out.assets.push_back(std::move(placement));
            }
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<CornerPostParts>());

}

}
