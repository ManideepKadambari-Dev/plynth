#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// Bright cool general light, a downlight over each desk and spots on the shelves.
class OfficeRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "office"; }
    std::string_view name() const override { return "Office"; }
    int sortKey() const override { return 70; }
    std::vector<std::string> roomTypes() const override { return {"office"}; }
    double lux() const override { return 300.0; }
    double kelvin() const override { return 4000.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
        room.addOver({"desk"}, "downlight", LightRole::Task);
        room.addAimedAt({"shelf"}, "accent_spot");
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<OfficeRule>());

}

}
