#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// Pendants over the table, softer downlights round it, and spots on a sideboard or decor.
class DiningRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "dining"; }
    std::string_view name() const override { return "Dining room"; }
    int sortKey() const override { return 30; }
    std::vector<std::string> roomTypes() const override { return {"dining"}; }
    double lux() const override { return 200.0; }
    double kelvin() const override { return 2700.0; }
    void place(RoomLighting& room) const override
    {
        // The pendants light the table, so the downlights give half the room's level.
        room.addMainGrid("downlight", lux() / 2.0, "ceiling_light");
        room.addPendantsOver({"table"}, "pendant");
        room.addAimedAt({"cabinet", "decor"}, "accent_spot");
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<DiningRule>());

}

}
