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

// A warning about one band.
BuildProblem problem(const char* code, std::string message, const Floor& floor, const FacadeBand& band)
{
    BuildProblem p;
    p.code = code;
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor.id;
    p.object = band.id;
    return p;
}

// Makes every band and cornice of a floor into one swept part each.
class BandParts final : public PartMaker {
public:
    std::string_view id() const override { return "bands"; }
    int order() const override { return 14; }
    std::vector<std::string> kinds() const override { return {"band"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each band that has a face to stand on, and a warning for each one that has a problem.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        for (const FacadeBand& band : floor.bands) {
            const BandBuild made = bandBuild(floor, build, band);
            for (const Id& wall : made.missingWalls) {
                const bool left = made.missingWalls.size() < band.walls.size();
                out.problems.push_back(problem("band_wall_missing",
                                               "The wall " + wall + " of band " + band.id + " is gone, so " +
                                                   (left ? "the band skips it." : "the band is left out."),
                                               floor, band));
            }
            if (made.profileMissing) {
                out.problems.push_back(problem("band_profile_missing",
                                               "The profile \"" + band.profile + "\" of band " + band.id +
                                                   " is not registered, so the square profile is used.",
                                               floor, band));
            }
            if (made.sweeps.empty()) {
                if (made.missingWalls.empty()) {
                    out.problems.push_back(problem("band_no_face",
                                                   "Band " + band.id + " has no outside wall face at its height on floor " + floor.id +
                                                       ", so it is left out.",
                                                   floor, band));
                }
                continue;
            }
            if (band.asset) {
                std::vector<PartAssetTarget> boxes;
                for (const Sweep& sweep : made.sweeps) {
                    for (const PartAssetTarget& box : partassets::sweepPieceBoxes(sweep)) boxes.push_back(box);
                }
                if (!partassets::takeFit(fitPartAsset(input, band.id, "band", "band", band.asset, PartAssetFit::Run, boxes), out)) {
                    continue;
                }
            }
            const bool cornice = band.kind == BandKind::Cornice;
            BuildPart part;
            part.object = plain(floor.id) + "_" + plain(band.id) + (cornice ? "_Cornice" : "_Band");
            part.kind = "band";
            part.id = band.id;
            part.bevel = false;
            part.uv = PartUv::World;
            const std::string slot = partSlot(cornice ? "Cornice" : "Band", "Wall_Outside", band.material).slot;
            for (const Sweep& sweep : made.sweeps) part.sweeps.push_back({sweep, slot});
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<BandParts>());

}

}
