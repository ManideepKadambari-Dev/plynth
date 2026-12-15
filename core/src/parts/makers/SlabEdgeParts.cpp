#include "plynth/core/ArchDetails.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/FacadeTrim.h"
#include "plynth/core/Materials.h"
#include "plynth/core/PartAssets.h"

#include "parts/PartAssetBoxes.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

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

// Puts a band over the slab edge at the floor line of every floor above the ground (issue 298): the slab edge profile
// swept along the outside faces of the floor's solid walls, as a facade band at the floor's level (FacadeTrim.h), then
// lowered by the slab's thickness so it covers the slab's edge. Its corners are mitred and it stops at openings, as a
// band does. One part per floor.
class SlabEdgeParts final : public PartMaker {
public:
    std::string_view id() const override { return "slab_edges"; }
    int order() const override { return 18; }
    std::vector<std::string> kinds() const override { return {"slab_edge"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // Listed when slab edges are on and the plan has more than one floor.
    bool listedFor(const Project& project) const override
    {
        return project.plan.details.slabEdge.enabled && project.plan.floors.size() > 1;
    }

    // The band of one floor, when it stands above the ground on a floor below.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || !input.levels) return out;
        if (input.floorIndex == 0 || input.floorIndex >= input.floors->size() || input.floorIndex >= input.levels->size()) {
            return out;
        }
        const SlabEdgeDetail& edge = input.project->plan.details.slabEdge;
        if (!edge.enabled || (*input.levels)[input.floorIndex] <= 1e-6) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        const SlabBuild& slab = (*input.floors)[input.floorIndex - 1].slab;
        const double drop = std::max(0.0, slab.top - slab.bottom);

        FacadeBand band;
        band.id = floor.id;
        band.kind = BandKind::Band;
        band.profile = edge.profile;
        band.height = 0.0;
        band.profileHeight = edge.height;
        band.profileDepth = edge.depth;
        BandBuild made = bandBuild(floor, build, band);
        if (made.profileMissing) {
            BuildProblem p;
            p.code = "slab_edge_profile_missing";
            p.severity = BuildSeverity::Warning;
            p.message = "The slab edge profile \"" + edge.profile + "\" is not registered, so the square profile is used.";
            p.floor = floor.id;
            p.object = floor.id;
            out.problems.push_back(std::move(p));
        }
        if (made.sweeps.empty()) return out;
        for (Sweep& sweep : made.sweeps) {
            for (std::vector<Vec3>& section : sweep.sections) {
                for (Vec3& p : section) p.z -= drop;
            }
        }

        if (input.project->plan.details.slabEdgeAsset) {
            std::vector<PartAssetTarget> boxes;
            for (const Sweep& sweep : made.sweeps) {
                for (const PartAssetTarget& box : partassets::sweepPieceBoxes(sweep)) boxes.push_back(box);
            }
            if (!partassets::takeFit(fitPartAsset(input, floor.id, "slab_edge", kSlabEdgeRole,
                                                  input.project->plan.details.slabEdgeAsset, PartAssetFit::Run, boxes),
                                     out)) {
                return out;
            }
        }

        const std::optional<std::string> material =
            edge.material ? edge.material : surfaceDefaultMaterial(*input.project, Surface::WallOutside).material;
        BuildPart part;
        part.object = plain(floor.id) + "_SlabEdge";
        part.kind = "slab_edge";
        part.id = floor.id;
        // The profile carries its own chamfer; a mesh bevel on a mitred sweep is not needed.
        part.bevel = false;
        part.uv = PartUv::World;
        const std::string slot = partSlot("SlabEdge", "Wall_Outside", material).slot;
        for (Sweep& sweep : made.sweeps) part.sweeps.push_back({std::move(sweep), slot});
        out.parts.push_back(std::move(part));
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<SlabEdgeParts>());

}

}
