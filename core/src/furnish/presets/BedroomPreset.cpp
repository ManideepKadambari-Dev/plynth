#include "plynth/core/Furnish.h"

namespace plynth {

namespace {

// A bed on the longest wall, a wardrobe in a corner, and in a bigger room a desk with its chair.
class BedroomPreset final : public FurnishPreset {
public:
    std::string_view id() const override { return "bedroom"; }
    std::string_view name() const override { return "Bedroom"; }
    std::string_view roomType() const override { return "bedroom"; }
    int sortKey() const override { return 10; }

    std::vector<FurnishSlot> fillSlots() const override
    {
        return {
    {"bed", {"bed"}, FurnishWhere::Wall, FurnishPrefer::Longest, "", 1, true, true, 0.7, 0.3, 0.05, 0.0, 0.0},
    {"wardrobe", {"wardrobe", "cabinet"}, FurnishWhere::Corner, FurnishPrefer::FarFromDoor, "", 1, true, false, 0.7, 0.0, 0.05, 6.0, 0.0},
    {"desk", {"desk"}, FurnishWhere::Wall, FurnishPrefer::FarFromDoor, "", 1, false, false, 0.9, 0.0, 0.05, 11.0, 0.0},
    {"desk_chair", {"chair"}, FurnishWhere::InFront, FurnishPrefer::Longest, "desk", 1, false, false, 0.0, 0.0, 0.05, 0.0, 0.0},
        };
    }
};

const FurnishPresetRegistrar registrar(std::make_unique<BedroomPreset>());

}

}
