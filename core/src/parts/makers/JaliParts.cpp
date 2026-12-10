#include "plynth/core/BuildParts.h"

#include "parts/PartAssetBoxes.h"

#include <memory>

namespace plynth {

namespace {

// Fits the catalog asset of every jali screen over its opening. The panel itself (the pattern cut through the opening) is
// built by the jali fill in the Blender worker, which leaves it out for an opening that has an asset placement here, so
// this maker gives no parts of its own, only the placements and what is wrong with them.
class JaliParts final : public PartMaker {
public:
    std::string_view id() const override { return "jali"; }
    int order() const override { return 16; }
    std::vector<std::string> kinds() const override { return {"jali"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // Listed only for a plan that swaps a jali panel for an asset, so other plans export as before.
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Opening& opening : floor.openings) {
                if (opening.jali && opening.jali->asset) return true;
            }
        }
        return false;
    }

    // One placement for each opening of the floor whose jali has an asset that fits, and the problems of those that do not.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Opening& opening : input.floor->openings) {
            if (!opening.jali || !opening.jali->asset) continue;
            const OpeningBuildResult built = openingBuild(*input.floor, opening, elevation);
            if (!built.status.ok() || !built.opening.jali) continue;
            const OpeningBuild& b = built.opening;
            const Vec2 middle{b.centre.x + b.right.x * b.depth, b.centre.y + b.right.y * b.depth};
            const double halfWidth = b.width / 2.0;
            const double halfDepth = b.jali->thickness / 2.0;
            const double bottom = elevation + b.sill;
            std::vector<Vec3> points;
            for (const double across : {-halfWidth, halfWidth}) {
                for (const double through : {-halfDepth, halfDepth}) {
                    for (const double z : {bottom, bottom + b.height}) {
                        points.push_back({middle.x + b.tangent.x * across + b.right.x * through,
                                          middle.y + b.tangent.y * across + b.right.y * through, z});
                    }
                }
            }
            const PartAssetTarget box = partassets::boxAround(points, b.right);
            partassets::takeFit(fitPartAsset(input, opening.id, "jali", "jali", opening.jali->asset, PartAssetFit::Box, {box}), out);
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<JaliParts>());

}

}
