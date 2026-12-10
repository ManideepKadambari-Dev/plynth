#include "plynth/core/BuildParts.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/SplitLevels.h"

#include "parts/PartAssetBoxes.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace plynth {

namespace {

// How far the first step reaches into the wall, so no face lies on the wall's face.
constexpr double kStepEmbed = 0.01;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    std::replace(out.begin(), out.end(), '-', '_');
    return out;
}

// One block of the steps: a rectangle across the door from distance d0 to d1 outward from the wall's centre line,
// raised from bottom to top.
void addBlock(BuildPart& part, const DoorStep& step, double d0, double d1, double bottom, double top, const std::string& slot)
{
    const double half = step.width / 2.0;
    const auto at = [&](double across, double out) {
        return planToWorld({step.centre.x + step.along.x * across + step.outward.x * out,
                            step.centre.y + step.along.y * across + step.outward.y * out});
    };
    std::vector<Vec2> ring{at(-half, d0), at(half, d0), at(half, d1), at(-half, d1)};
    if (signedArea(ring) < 0.0) std::reverse(ring.begin(), ring.end());
    PartPrism prism;
    prism.outline = ring;
    prism.bottom = bottom;
    prism.top = top;
    prism.slot = slot;
    part.prisms.push_back(std::move(prism));
    part.collision.push_back({ring, bottom, top});
}

// Makes the steps on the lower side of every door that joins two levels of a floor (SplitLevels.h).
class LevelStepMaker final : public PartMaker {
public:
    std::string_view id() const override { return "level_steps"; }
    int order() const override { return 26; }
    std::vector<std::string> kinds() const override { return {"level_step"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // Only a plan with a room at another level lists the kind, so every other export job stays as it was.
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Room& room : floor.rooms) {
                if (room.levelOffset != 0.0) return true;
            }
        }
        return false;
    }

    // The steps of one floor: one object for each door that has them.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        if (!floor.stepsAtDoors) return out;
        const double elevation = (*input.levels)[input.floorIndex];
        const std::string slot = partSlot(*input.project, Surface::Stair, std::nullopt).slot;
        for (const DoorStep& step : doorSteps(floor)) {
            const double rise = step.rise();
            if (rise > kMaxDoorStepRise + 1e-9) continue;
            const int risers = doorStepRisers(rise);
            if (risers < 2) continue;
            const double riser = rise / risers;
            const double lowZ = elevation + step.lower;
            const double highZ = elevation + step.upper;
            const double face = step.thickness / 2.0;
            // A library asset takes the whole run when the opening has one and it fits; Plynth's steps are the fallback.
            if (const Opening* opening = findOpening(floor, step.opening); opening && opening->stepsAsset) {
                const double half = step.width / 2.0;
                const double depth = (risers - 1) * kDoorStepGoing;
                std::vector<Vec3> points;
                for (const double across : {-half, half}) {
                    for (const double reach : {face, face + depth}) {
                        const Vec2 w = planToWorld({step.centre.x + step.along.x * across + step.outward.x * reach,
                                                    step.centre.y + step.along.y * across + step.outward.y * reach});
                        points.push_back({w.x, w.y, lowZ});
                        points.push_back({w.x, w.y, highZ - riser});
                    }
                }
                const PartAssetTarget box = partassets::boxAround(points, planToWorld(step.outward));
                if (!partassets::takeFit(fitPartAsset(input, step.opening, "level_step", "level_step", opening->stepsAsset,
                                                      PartAssetFit::Box, {box}),
                                         out)) {
                    continue;
                }
            }
            BuildPart part;
            part.object = floor.id + "_" + plain(step.opening) + "_Steps";
            part.kind = "level_step";
            part.id = step.opening;
            for (int j = 1; j < risers; ++j) {
                const double d0 = face + (j - 1) * kDoorStepGoing - (j == 1 ? kStepEmbed : 0.0);
                const double d1 = face + j * kDoorStepGoing;
                addBlock(part, step, d0, d1, lowZ, highZ - j * riser, slot);
            }
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<LevelStepMaker>());

}

}
