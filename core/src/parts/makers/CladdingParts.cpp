#include "plynth/core/BuildParts.h"
#include "plynth/core/Facade.h"

#include <memory>
#include "plynth/core/Columns.h"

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

// Builds the cladding zones of every wall of a floor as thin parts on the wall faces.
class CladdingParts final : public PartMaker {
public:
    std::string_view id() const override { return "cladding"; }
    int order() const override { return 10; }
    std::vector<std::string> kinds() const override { return {"cladding"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each zone of the floor, cut by the wall's openings, and a warning for each zone cut to fit.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Wall& wall : floor.walls) {
            if (!isSolidWall(wall)) continue;
            for (const CladdingZone& zone : wall.cladding) {
                CladdingFaces made = claddingFaces(floor, wall, zone, elevation);
                if (made.cut) {
                    BuildProblem problem;
                    problem.code = "cladding_outside_wall";
                    problem.severity = BuildSeverity::Warning;
                    problem.message = made.faces.empty()
                                          ? "Cladding " + zone.id + " lies off wall " + wall.id + ", so it is left out."
                                          : "Cladding " + zone.id + " reaches past the end or top of wall " + wall.id +
                                                ", so it is cut to fit.";
                    problem.floor = floor.id;
                    problem.object = zone.id;
                    out.problems.push_back(std::move(problem));
                }
                if (made.faces.empty()) continue;
                const std::string slot = partSlot("Cladding", "Wall_Outside", zone.material).slot;
                BuildPart part;
                part.object = plain(floor.id) + "_" + plain(zone.id) + "_Cladding";
                part.kind = "cladding";
                part.id = zone.id;
                part.bevel = false;
                part.uv = PartUv::World;
                part.faces = std::move(made.faces);
                for (PartFace& face : part.faces) face.slot = slot;
                out.parts.push_back(std::move(part));
            }
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<CladdingParts>());

}

}
