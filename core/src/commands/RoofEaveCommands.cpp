#include "plynth/core/commands/RoofEaveCommands.h"

#include "plynth/core/EaveLift.h"
#include "plynth/core/Rafters.h"

#include <utility>

namespace plynth {

// Finds the roof settings of the default, a roof section entry or a canopy.
RoofSettings* roofSettingsOf(Plan& plan, std::string_view id)
{
    if (id.empty()) return nullptr;
    if (id == kRoofDefaultPartId) return &plan.roof;
    if (RoofSection* section = findRoofSection(plan, id)) return &section->settings;
    for (Floor& floor : plan.floors) {
        if (Canopy* canopy = findCanopy(floor, id)) return &canopy->roof;
    }
    return nullptr;
}

const RoofSettings* roofSettingsOf(const Plan& plan, std::string_view id)
{
    return roofSettingsOf(const_cast<Plan&>(plan), id);
}

SetEaveLiftCommand::SetEaveLiftCommand(Id roofId, double lift, double curve)
    : roofId_(std::move(roofId)), lift_(lift), curve_(curve)
{
}

std::string SetEaveLiftCommand::name() const
{
    return "Change eave lift";
}

// Checks the values and sets them on the default or the roof section, keeping the old ones for undo.
Status SetEaveLiftCommand::apply(Project& project)
{
    const bool known = roofId_ == kRoofDefaultPartId || findRoofSection(project.plan, roofId_) != nullptr;
    RoofSettings* settings = known ? roofSettingsOf(project.plan, roofId_) : nullptr;
    if (!settings) return fail(ErrorCode::NotFound, "There is no roof default or roof section entry " + roofId_ + ".");
    RoofSettings changed = *settings;
    changed.eaveLift = lift_;
    changed.eaveCurve = curve_;
    if (Status s = checkEaveLift(changed, ""); !s.ok()) return s;
    previousLift_ = settings->eaveLift;
    previousCurve_ = settings->eaveCurve;
    settings->eaveLift = lift_;
    settings->eaveCurve = curve_;
    return {};
}

// Puts the old lift and curve back.
void SetEaveLiftCommand::undo(Project& project)
{
    if (RoofSettings* settings = roofSettingsOf(project.plan, roofId_)) {
        settings->eaveLift = previousLift_;
        settings->eaveCurve = previousCurve_;
    }
}

unsigned SetEaveLiftCommand::changes() const
{
    return Change::Roofs;
}

SetExposedRaftersCommand::SetExposedRaftersCommand(Id roofId, std::optional<ExposedRafters> rafters, bool keepAsset)
    : roofId_(std::move(roofId)), rafters_(std::move(rafters)), keepAsset_(keepAsset)
{
}

std::string SetExposedRaftersCommand::name() const
{
    return rafters_ ? "Change exposed rafters" : "Remove exposed rafters";
}

// Checks the rafters and puts them on the roof, keeping the old ones for undo.
Status SetExposedRaftersCommand::apply(Project& project)
{
    RoofSettings* settings = roofSettingsOf(project.plan, roofId_);
    if (!settings) return fail(ErrorCode::NotFound, "There is no roof default, roof section entry or canopy " + roofId_ + ".");
    std::optional<ExposedRafters> next = rafters_;
    if (next && keepAsset_ && settings->rafters) {
        next->asset = settings->rafters->asset;
    }
    if (next) {
        if (Status s = checkExposedRaftersValues(*next, ""); !s.ok()) return s;
        if (next->asset) {
            if (Status s = checkPartAssetValues(*next->asset, ""); !s.ok()) return s;
        }
    }
    previous_ = settings->rafters;
    settings->rafters = std::move(next);
    return {};
}

// Puts the old rafters back.
void SetExposedRaftersCommand::undo(Project& project)
{
    if (RoofSettings* settings = roofSettingsOf(project.plan, roofId_)) settings->rafters = previous_;
}

unsigned SetExposedRaftersCommand::changes() const
{
    return Change::Roofs | Change::Outdoor;
}

}
