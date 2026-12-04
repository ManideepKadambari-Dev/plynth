#include "plynth/core/BuildParts.h"
#include "plynth/core/FacadeTrim.h"

#include "parts/PartAssetBoxes.h"

#include <memory>
#include <string>

namespace plynth {

namespace {

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Makes every projecting frame of the plan into one part of boxes each.
class FrameParts final : public PartMaker {
public:
    std::string_view id() const override { return "frames"; }
    int order() const override { return 15; }
    std::vector<std::string> kinds() const override { return {"frame"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // The frames belong to no one floor, so they come with the site's parts.
    PartOutput floorParts(const PartInput&) const override { return {}; }

    // One part for each frame that has a wall and floors to stand on, and a warning for each one that has a problem.
    PartOutput siteParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.project || !input.levels || !input.floors) return out;
        const Plan& plan = input.project->plan;
        for (const FacadeFrame& frame : plan.frames) {
            FrameBuild made = frameBuild(plan, *input.floors, *input.levels, frame);
            if (!made.code.empty()) {
                BuildProblem p;
                p.code = made.code;
                p.severity = BuildSeverity::Warning;
                p.message = made.message;
                p.floor = frame.fromFloor;
                p.object = frame.id;
                out.problems.push_back(std::move(p));
            }
            if (made.prisms.empty()) continue;
            if (frame.asset) {
                std::vector<Vec3> points;
                for (const PartPrism& prism : made.prisms) {
                    for (const Vec2& p : prism.outline) {
                        points.push_back({p.x, p.y, prism.bottom});
                        points.push_back({p.x, p.y, prism.top});
                    }
                }
                const PartAssetTarget box = partassets::boxAround(points, made.outward);
                if (!partassets::takeFit(fitPartAsset(input, frame.id, "frame", "frame", frame.asset, PartAssetFit::Box, {box}), out)) {
                    continue;
                }
            }
            const std::string slot = partSlot("Frame", "Wall_Outside", frame.material).slot;
            BuildPart part;
            part.object = plain(frame.id) + "_Frame";
            part.kind = "frame";
            part.id = frame.id;
            part.bevel = false;
            part.uv = PartUv::World;
            for (PartPrism& prism : made.prisms) {
                prism.slot = slot;
                part.prisms.push_back(std::move(prism));
            }
            part.collision = std::move(made.collision);
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<FrameParts>());

}

}
