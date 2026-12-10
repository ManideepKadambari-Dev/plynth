#include "decals/RuleSupport.h"

#include "plynth/core/SeededChoice.h"

#include <memory>
#include <string>

namespace plynth {

namespace {

// Dirt along the foot of every outside wall, in strips side by side, left out where a door or low opening is.
class NearGroundRule final : public DecalRule {
public:
    std::string_view id() const override { return "near_ground"; }
    std::string_view name() const override { return "Near the ground"; }
    std::string_view description() const override { return "A band of dirt along the foot of the outside walls."; }
    std::string_view defaultDecal() const override { return "decal_ground_dirt"; }

    std::vector<Decal> place(const Floor& floor, const DecalEntry& entry, std::uint32_t seed) const override
    {
        std::vector<Decal> out;
        for (const Wall& wall : floor.walls) {
            const std::optional<WallSide> side = exteriorSide(floor, wall);
            if (!side) continue;
            const double length = wallLength(floor, wall);
            const double step = entry.defaultWidth() * 0.92;
            const int count = std::max(1, static_cast<int>(length / step));
            const double each = length / count;
            for (int k = 0; k < count && out.size() < kMaxRuleDecals; ++k) {
                const double along = (k + 0.5) * each;
                const double height = entry.defaultHeight();
                if (decals::meetsOpening(floor, wall, along, each / 2.0, height)) continue;
                const double turn = seededUnit(seed, wall.id + "/" + std::to_string(k)) < 0.5 ? 0.0 : 180.0;
                out.push_back(decals::wallDecalAt(entry, floor, wall, *side, along, height / 2.0, each * 1.05, height, turn));
            }
        }
        return out;
    }
};

const DecalRuleRegistrar registrar(std::make_unique<NearGroundRule>());

}

}
