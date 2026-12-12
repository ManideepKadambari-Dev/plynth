#include "plynth/core/BuildParts.h"
#include "plynth/core/RoofCoverings.h"
#include "plynth/core/Roofs.h"

#include <cstdio>
#include <memory>
#include <string>

namespace plynth {

namespace {

// The plynth_id of the parts of sections on the plan's roof default, which has no id of its own.
constexpr std::string_view kDefaultRoofId = "roof";

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// A covering's name as it may stand in an object name: spaces become "_".
std::string namePart(std::string_view name)
{
    std::string out(name);
    for (char& c : out) {
        if (c == ' ' || c == '-') c = '_';
    }
    return out;
}

// Says whether the roof default or any roof section entry has a covering.
bool usesCovering(const Plan& plan)
{
    if (plan.roof.covering) return true;
    for (const RoofSection& section : plan.roofSections) {
        if (section.settings.covering) return true;
    }
    return false;
}

// The plan with every roof covering taken off, so its roofs build with their plain covering and fascia.
Plan withoutCoverings(const Plan& plan)
{
    Plan bare = plan;
    bare.roof.covering.reset();
    for (RoofSection& section : bare.roofSections) section.settings.covering.reset();
    return bare;
}

// The faces a covering is built over: the covering faces of the section as the build left it (after the ruin and every
// roof cut), read from its undersides because the covering took the plain ones, and the fascia the plain roof had
// plus any rim a ruin or cut added since.
std::vector<RoofFace> facesFor(const RoofBuild& built, const RoofBuild& bare)
{
    std::vector<RoofFace> faces = coveringFacesOf(built);
    for (const RoofFace& face : bare.faces) {
        if (face.part == RoofPart::Edge) faces.push_back(face);
    }
    if (&built == &bare) return faces;
    for (const RoofFace& face : built.faces) {
        if (face.part == RoofPart::Edge) faces.push_back(face);
    }
    return faces;
}

// Makes the roof coverings (RoofCoverings.h) of every roof section that has one: the covering's parts over the faces
// the section ended with, so a hole a ruin, a lift shaft or a dormer cut in the roof is cut in the covering too. The
// plain roof (the plan with its coverings taken off) only tells where the fascia was. One part per section,
// <floor>_Roof_<NN>_<Covering>. A covering without a material of its own takes the section entry's material.
class RoofCoveringParts final : public PartMaker {
public:
    std::string_view id() const override { return "roof_coverings"; }
    int order() const override { return 51; }

    // One kind per covering: roof_ and its id, for example roof_thatch.
    std::vector<std::string> kinds() const override
    {
        std::vector<std::string> out;
        for (const RoofCoveringType* type : allRoofCoveringTypes()) out.push_back("roof_" + std::string(type->id()));
        return out;
    }

    std::string_view exportGroup() const override { return "surfaces"; }
    bool listedFor(const Project& project) const override { return usesCovering(project.plan); }

    // The covering parts of the floor's roof sections, and a warning for a covering that is not known.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels) return out;
        const Plan& plan = input.project->plan;
        if (!usesCovering(plan)) return out;
        const Floor& floor = *input.floor;
        const std::vector<RoofArea> areas = roofAreasOf(plan, floor.id);
        bool any = false;
        for (const RoofArea& area : areas) any = any || area.settings.covering.has_value();
        if (!any) return out;

        const FloorRoofs bare = floorRoofs(withoutCoverings(plan), input.floorIndex, *input.levels);
        for (const RoofArea& area : areas) {
            if (!area.settings.covering) continue;
            const RoofCovering& covering = *area.settings.covering;
            const RoofCoveringType* type = findRoofCoveringType(covering.type);
            if (!type) {
                BuildProblem problem;
                problem.code = "roof_covering_unknown";
                problem.severity = BuildSeverity::Warning;
                problem.message = "The roof covering \"" + covering.type +
                                  "\" is not known, so this roof section keeps its plain covering.";
                problem.floor = floor.id;
                problem.object = area.section;
                out.problems.push_back(std::move(problem));
                continue;
            }
            const RoofBuild* uncovered = nullptr;
            for (const RoofBuild& roof : bare.roofs) {
                if (roof.index == area.index) uncovered = &roof;
            }
            const RoofBuild* built = nullptr;
            if (input.floors && input.floorIndex < input.floors->size()) {
                for (const RoofBuild& roof : (*input.floors)[input.floorIndex].roofs) {
                    if (roof.index == area.index) built = &roof;
                }
            }
            if (!built) built = uncovered;
            if (!uncovered || !built || built->faces.empty()) continue;
            const std::vector<RoofFace> faces = facesFor(*built, *uncovered);
            if (faces.empty()) continue;

            RoofInput roofInput;
            roofInput.settings = area.settings;
            // Without a material of its own, the covering takes the section's covering material.
            if (!roofInput.settings.covering->material) roofInput.settings.covering->material = area.material;
            char number[16];
            std::snprintf(number, sizeof number, "%02d", area.index);
            const std::string object = plain(floor.id) + "_Roof_" + number + "_" + namePart(type->name());
            for (BuildPart& part : type->parts(roofInput, faces, object)) {
                part.id = area.section.empty() ? Id(kDefaultRoofId) : area.section;
                out.parts.push_back(std::move(part));
            }
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<RoofCoveringParts>());

}

}
