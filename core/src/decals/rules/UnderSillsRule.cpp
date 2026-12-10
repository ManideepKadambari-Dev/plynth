#include "decals/RuleSupport.h"

#include "plynth/core/Openings.h"

#include <algorithm>
#include <memory>

namespace plynth {

namespace {

// A leak or stain under every window on the outside of the house, from its sill down.
class UnderSillsRule final : public DecalRule {
public:
    std::string_view id() const override { return "under_sills"; }
    std::string_view name() const override { return "Under sills"; }
    std::string_view description() const override { return "A streak running down the outside wall under each window."; }
    std::string_view defaultDecal() const override { return "decal_leak_streaks"; }

    std::vector<Decal> place(const Floor& floor, const DecalEntry& entry, std::uint32_t) const override
    {
        std::vector<Decal> out;
        for (const Opening& opening : floor.openings) {
            if (opening.type != OpeningType::Window || out.size() >= kMaxRuleDecals) continue;
            const Wall* wall = findWall(floor, opening.wall);
            if (!wall) continue;
            const std::optional<WallSide> side = exteriorSide(floor, *wall);
            if (!side) continue;
            const double height = std::min(entry.defaultHeight(), opening.sill - 0.05);
            if (height < 0.2) continue;
            const double width = std::min(entry.defaultWidth(), opening.width);
            out.push_back(decals::wallDecalAt(entry, floor, *wall, *side, opening.offset, opening.sill - height / 2.0 - 0.02,
                                              width, height, 0.0));
        }
        return out;
    }
};

const DecalRuleRegistrar registrar(std::make_unique<UnderSillsRule>());

}

}
