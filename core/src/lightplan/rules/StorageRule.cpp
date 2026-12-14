#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// One plain ceiling light.
class StorageRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "storage"; }
    std::string_view name() const override { return "Storage"; }
    int sortKey() const override { return 80; }
    std::vector<std::string> roomTypes() const override { return {"storage"}; }
    double lux() const override { return 100.0; }
    double kelvin() const override { return 4000.0; }
    void place(RoomLighting& room) const override
    {
        room.addCentre("ceiling_light", lux(), LightRole::Main);
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<StorageRule>());

}

}
