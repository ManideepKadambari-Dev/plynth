#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// General light from the ceiling, a light either side of the mirror at face height and a downlight over the shower.
class BathroomRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "bathroom"; }
    std::string_view name() const override { return "Bathroom"; }
    int sortKey() const override { return 50; }
    std::vector<std::string> roomTypes() const override { return {"bathroom"}; }
    double lux() const override { return 200.0; }
    double kelvin() const override { return 3000.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
        room.addFlanking({"sink", "mirror"}, "mirror_light", kVanityLightHeight, kVanityLightGap);
        room.addOver({"shower", "bath"}, "downlight", LightRole::Task);
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<BathroomRule>());

}

}
