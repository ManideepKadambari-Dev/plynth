#include "plynth/core/Furnish.h"

namespace plynth {

namespace {

// A desk away from the door with its chair, a shelf and a cabinet.
class OfficePreset final : public FurnishPreset {
public:
    std::string_view id() const override { return "office"; }
    std::string_view name() const override { return "Office"; }
    std::string_view roomType() const override { return "office"; }
    int sortKey() const override { return 40; }

    std::vector<FurnishSlot> fillSlots() const override
    {
        return {
    {"desk", {"desk", "table"}, FurnishWhere::Wall, FurnishPrefer::FarFromDoor, "", 1, true, true, 0.9, 0.0, 0.05, 0.0, 0.0},
    {"chair", {"chair"}, FurnishWhere::InFront, FurnishPrefer::Longest, "desk", 1, true, false, 0.0, 0.0, 0.05, 0.0, 0.0},
    {"shelf", {"shelf"}, FurnishWhere::Wall, FurnishPrefer::Longest, "", 1, false, false, 0.5, 0.0, 0.05, 8.0, 0.0},
    {"cabinet", {"cabinet"}, FurnishWhere::Wall, FurnishPrefer::Longest, "", 1, false, false, 0.5, 0.0, 0.05, 10.0, 0.0},
        };
    }
};

const FurnishPresetRegistrar registrar(std::make_unique<OfficePreset>());

}

}
