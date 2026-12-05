#include "plynth/core/commands/RoofCoveringCommands.h"

#include "plynth/core/RoofCoverings.h"

#include <utility>

namespace plynth {

namespace {

constexpr std::string_view kDefaultTarget = "default";

// The settings a target names: the roof default or a roof section entry's. Null for an unknown entry.
RoofSettings* settingsOf(Project& project, const Id& target)
{
    if (target == kDefaultTarget) return &project.plan.roof;
    RoofSection* entry = findRoofSection(project.plan, target);
    return entry ? &entry->settings : nullptr;
}

}

// Checks the values and that the covering type is registered.
Status checkRoofCoveringChoice(const RoofCovering& covering)
{
    if (const Status s = checkRoofCoveringValues(covering, ""); !s.ok()) return s;
    if (findRoofCoveringType(covering.type)) return {};
    std::string known;
    for (const RoofCoveringType* type : allRoofCoveringTypes()) {
        if (!known.empty()) known += ", ";
        known += std::string(type->id());
    }
    return fail(ErrorCode::InvalidValue,
                "The roof covering \"" + covering.type + "\" is not known. Known coverings: " + known + ".");
}

SetRoofCoveringCommand::SetRoofCoveringCommand(Id target, std::optional<RoofCovering> covering)
    : target_(std::move(target)), covering_(std::move(covering))
{
}

std::string SetRoofCoveringCommand::name() const
{
    return covering_ ? "Change roof covering" : "Remove roof covering";
}

// Checks the covering and puts it on the default or the entry.
Status SetRoofCoveringCommand::apply(Project& project)
{
    RoofSettings* settings = settingsOf(project, target_);
    if (!settings) return fail(ErrorCode::NotFound, "There is no roof section entry " + target_ + ".");
    if (covering_) {
        if (const Status s = checkRoofCoveringChoice(*covering_); !s.ok()) return s;
    }
    if (target_ != kDefaultTarget) {
        if (const RoofSection* entry = findRoofSection(project.plan, target_)) floor_ = entry->floor;
    }
    previous_ = settings->covering;
    settings->covering = covering_;
    return {};
}

// Puts the old covering back.
void SetRoofCoveringCommand::undo(Project& project)
{
    if (RoofSettings* settings = settingsOf(project, target_)) settings->covering = previous_;
}

unsigned SetRoofCoveringCommand::changes() const
{
    return Change::Roofs;
}

Id SetRoofCoveringCommand::floorId() const
{
    return floor_;
}

}
