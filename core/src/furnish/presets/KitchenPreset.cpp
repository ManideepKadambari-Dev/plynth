#include "plynth/core/Furnish.h"

namespace plynth {

namespace {

// A row of kitchen units on the longest wall, a fridge in a corner, and in a bigger room a table with two chairs.
class KitchenPreset final : public FurnishPreset {
public:
    std::string_view id() const override { return "kitchen"; }
    std::string_view name() const override { return "Kitchen"; }
    std::string_view roomType() const override { return "kitchen"; }
    int sortKey() const override { return 30; }

    std::vector<FurnishSlot> fillSlots() const override
    {
        return {
    {"units", {"kitchen_unit"}, FurnishWhere::Wall, FurnishPrefer::Packed, "", 3, true, false, 0.9, 0.0, 0.05, 0.0, 0.0},
    {"fridge", {"appliance"}, FurnishWhere::Corner, FurnishPrefer::FarFromDoor, "", 1, false, false, 0.7, 0.0, 0.05, 0.0, 0.0},
    {"table", {"table"}, FurnishWhere::Centre, FurnishPrefer::Longest, "", 1, false, false, 0.6, 0.0, 0.05, 10.0, 1.6},
    {"chairs", {"chair"}, FurnishWhere::InFront, FurnishPrefer::Longest, "table", 2, false, false, 0.0, 0.0, 0.05, 10.0, 0.0},
        };
    }
};

const FurnishPresetRegistrar registrar(std::make_unique<KitchenPreset>());

}

}
