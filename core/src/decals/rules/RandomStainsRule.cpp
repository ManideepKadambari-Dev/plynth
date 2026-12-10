#include "decals/RuleSupport.h"

#include "plynth/core/SeededChoice.h"

#include <memory>
#include <string>

namespace plynth {

namespace {

// One stain on about every second outside wall, at a repeatable place, size and turn.
class RandomStainsRule final : public DecalRule {
public:
    std::string_view id() const override { return "random_stains"; }
    std::string_view name() const override { return "Scattered stains"; }
    std::string_view description() const override { return "A stain here and there on the outside walls."; }
    std::string_view defaultDecal() const override { return "decal_damp_patch"; }

    std::vector<Decal> place(const Floor& floor, const DecalEntry& entry, std::uint32_t seed) const override
    {
        std::vector<Decal> out;
        for (const Wall& wall : floor.walls) {
            const std::optional<WallSide> side = exteriorSide(floor, wall);
            const double length = wallLength(floor, wall);
            if (!side || length < 1.5 || out.size() >= kMaxRuleDecals) continue;
            const std::string key = wall.id + "/stain";
            if (seededUnit(seed, key + "/has") < 0.5) continue;
            const double scale = 0.7 + 0.6 * seededUnit(seed, key + "/size");
            const double width = entry.defaultWidth() * scale;
            const double height = entry.defaultHeight() * scale;
            const double along = length * (0.2 + 0.6 * seededUnit(seed, key + "/at"));
            const double top = wallHeight(floor, wall);
            const double z = std::min(top - height / 2.0 - 0.1, 1.2 + 1.2 * seededUnit(seed, key + "/z"));
            if (z - height / 2.0 < 0.0 || decals::meetsOpening(floor, wall, along, width / 2.0, z + height / 2.0)) continue;
            out.push_back(decals::wallDecalAt(entry, floor, wall, *side, along, z, width, height,
                                              360.0 * seededUnit(seed, key + "/turn") * 0.999));
        }
        return out;
    }
};

const DecalRuleRegistrar registrar(std::make_unique<RandomStainsRule>());

}

}
