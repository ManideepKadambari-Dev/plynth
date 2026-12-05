#pragma once

#include "../Command.h"
#include "../Plan.h"
#include "../Project.h"

#include <optional>
#include <string>
#include <string_view>

namespace plynth {

// Eave lift (EaveLift.h, issue 142) and exposed rafters (Rafters.h, issue 137) of a roof. A roof is named by the
// id "roof" for the plan's roof default, by a RoofSection id, or (rafters only) by a Canopy id. These ids are also
// the part ids the rafters host answers on.

inline constexpr std::string_view kRoofDefaultPartId = "roof";

// The roof settings an id names: the default for "roof", a roof section entry's, or a canopy's. Null for none.
RoofSettings* roofSettingsOf(Plan& plan, std::string_view id);
const RoofSettings* roofSettingsOf(const Plan& plan, std::string_view id);

// Sets how far the eaves of the default or a roof section rise at the corners and how much of each edge the lift
// curves over. NotFound for an unknown id or a canopy; InvalidValue with the rule of checkEaveLift.
class SetEaveLiftCommand : public Command {
public:
    SetEaveLiftCommand(Id roofId, double lift, double curve);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Roofs.
    unsigned changes() const override;

private:
    Id roofId_;
    double lift_ = 0.0;
    double curve_ = 0.3;
    double previousLift_ = 0.0;
    double previousCurve_ = 0.3;
};

// Sets or clears (empty) the exposed rafters of the default, a roof section or a canopy. When keepAsset is set the
// asset already on the rafters there stays (new values carry their own otherwise). NotFound for an unknown id;
// InvalidValue with the rules of checkExposedRaftersValues and checkPartAssetValues.
class SetExposedRaftersCommand : public Command {
public:
    SetExposedRaftersCommand(Id roofId, std::optional<ExposedRafters> rafters, bool keepAsset = true);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Roofs, and Outdoor since a canopy may be named.
    unsigned changes() const override;

private:
    Id roofId_;
    std::optional<ExposedRafters> rafters_;
    bool keepAsset_ = true;
    std::optional<ExposedRafters> previous_;
};

}
