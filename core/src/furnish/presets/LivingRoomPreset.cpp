#include "plynth/core/Furnish.h"

namespace plynth {

namespace {

// A TV on the longest wall, a sofa facing it, a coffee table, and in a bigger room an armchair and a shelf.
class LivingRoomPreset final : public FurnishPreset {
public:
    std::string_view id() const override { return "living_room"; }
    std::string_view name() const override { return "Living room"; }
    std::string_view roomType() const override { return "living"; }
    int sortKey() const override { return 20; }

    std::vector<FurnishSlot> fillSlots() const override
    {
        return {
    {"tv", {"tv"}, FurnishWhere::Wall, FurnishPrefer::Longest, "", 1, true, true, 0.5, 0.0, 0.05, 0.0, 0.0},
    {"sofa", {"sofa"}, FurnishWhere::InFront, FurnishPrefer::Longest, "tv", 1, true, false, 0.5, 0.0, 2.2, 0.0, 0.0},
    {"coffee_table", {"table"}, FurnishWhere::InFront, FurnishPrefer::Longest, "sofa", 1, false, false, 0.0, 0.0, 0.45, 0.0, 1.4},
    {"armchair", {"armchair", "chair"}, FurnishWhere::Wall, FurnishPrefer::FarFromDoor, "", 1, false, false, 0.5, 0.0, 0.05, 14.0, 0.0},
    {"shelf", {"shelf", "cabinet"}, FurnishWhere::Wall, FurnishPrefer::Longest, "", 1, false, false, 0.5, 0.0, 0.05, 12.0, 0.0},
        };
    }
};

const FurnishPresetRegistrar registrar(std::make_unique<LivingRoomPreset>());

}

}
