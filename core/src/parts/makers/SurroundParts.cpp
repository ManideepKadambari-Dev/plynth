#include "plynth/core/BuildParts.h"
#include "plynth/core/FacadeTrim.h"

#include "parts/PartAssetBoxes.h"

#include <algorithm>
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

// Makes the frame round every opening of a floor that has a surround, one swept part each.
class SurroundParts final : public PartMaker {
public:
    std::string_view id() const override { return "surrounds"; }
    int order() const override { return 16; }
    std::vector<std::string> kinds() const override { return {"surround"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each opening with a surround that is built. An opening that does not fit its wall is not built,
    // so it has no frame (the build already reports it).
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        for (const Opening& opening : floor.openings) {
            if (!opening.surround) continue;
            const auto built = std::find_if(build.openings.begin(), build.openings.end(),
                                            [&](const OpeningBuild& o) { return o.id == opening.id; });
            if (built == build.openings.end()) continue;
            const std::optional<SurroundBuild> made = surroundBuild(floor, build, *built, opening);
            if (!made || made->sweeps.empty()) continue;
            if (made->profileMissing) {
                BuildProblem p;
                p.code = "surround_profile_missing";
                p.severity = BuildSeverity::Warning;
                p.message = "The surround profile \"" + opening.surround->profile.value_or("") + "\" of opening " + opening.id +
                            " is not registered, so the square profile is used.";
                p.floor = floor.id;
                p.object = opening.id;
                out.problems.push_back(std::move(p));
            }
            if (opening.surround->asset) {
                std::vector<Vec3> points;
                for (const Sweep& sweep : made->sweeps) {
                    const std::vector<Vec3> more = partassets::sweepPoints(sweep);
                    points.insert(points.end(), more.begin(), more.end());
                }
                const double sign = made->side == WallSide::Right ? 1.0 : -1.0;
                const PartAssetTarget box = partassets::boxAround(points, {built->right.x * sign, built->right.y * sign});
                if (!partassets::takeFit(fitPartAsset(input, opening.id, "surround", "surround", opening.surround->asset,
                                                      PartAssetFit::Box, {box}),
                                         out)) {
                    continue;
                }
            }
            BuildPart part;
            part.object = plain(floor.id) + "_" + plain(opening.id) + "_Surround";
            part.kind = "surround";
            part.id = opening.id;
            part.bevel = false;
            part.uv = PartUv::World;
            const std::string slot = partSlot("Surround", "Wall_Outside", opening.surround->material).slot;
            for (const Sweep& sweep : made->sweeps) part.sweeps.push_back({sweep, slot});
            part.hulls = made->hulls;
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<SurroundParts>());

}

}
