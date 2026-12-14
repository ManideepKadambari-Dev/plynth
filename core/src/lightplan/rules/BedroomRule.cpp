#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// One ceiling light, a reading light on the wall each side of the bed head and a spot on the wardrobe.
class BedroomRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "bedroom"; }
    std::string_view name() const override { return "Bedroom"; }
    int sortKey() const override { return 40; }
    std::vector<std::string> roomTypes() const override { return {"bedroom"}; }
    double lux() const override { return 100.0; }
    double kelvin() const override { return 2700.0; }
    void place(RoomLighting& room) const override
    {
        room.addCentre("ceiling_light", lux(), LightRole::Main);
        room.addBesideHead({"bed"}, "bedside_light", kBedsideLightHeight);
        room.addAimedAt({"wardrobe"}, "accent_spot");
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<BedroomRule>());

}

}
