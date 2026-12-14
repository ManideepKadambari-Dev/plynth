#include "plynth/core/commands/DetailCommands.h"

#include "plynth/core/ArchDetails.h"

#include <algorithm>
#include <utility>

namespace plynth {

SetPlanDetailsCommand::SetPlanDetailsCommand(PlanDetails details) : details_(std::move(details)) {}

std::string SetPlanDetailsCommand::name() const
{
    return "Change details";
}

// Checks the details and puts them on the plan.
Status SetPlanDetailsCommand::apply(Project& project)
{
    if (const Status s = checkPlanDetails(details_, "/details"); !s.ok()) return s;
    previous_ = project.plan.details;
    project.plan.details = details_;
    return {};
}

// Puts the old details back.
void SetPlanDetailsCommand::undo(Project& project)
{
    project.plan.details = previous_;
}

unsigned SetPlanDetailsCommand::changes() const
{
    return Change::Settings | Change::Roofs;
}

SetRoomTypeTrimCommand::SetRoomTypeTrimCommand(std::string roomType, std::optional<bool> skirting,
                                               std::optional<bool> cornice)
    : roomType_(std::move(roomType)), skirting_(skirting), cornice_(cornice)
{
}

std::string SetRoomTypeTrimCommand::name() const
{
    return "Change trim of " + roomType_ + " rooms";
}

// Sets, changes or removes the entry of the room type.
Status SetRoomTypeTrimCommand::apply(Project& project)
{
    PlanDetails next = project.plan.details;
    std::erase_if(next.roomTypes, [this](const RoomTypeTrim& e) { return e.roomType == roomType_; });
    if (skirting_ || cornice_) next.roomTypes.push_back({roomType_, skirting_, cornice_});
    std::sort(next.roomTypes.begin(), next.roomTypes.end(),
              [](const RoomTypeTrim& a, const RoomTypeTrim& b) { return a.roomType < b.roomType; });
    if (const Status s = checkPlanDetails(next, "/details"); !s.ok()) return s;
    previous_ = project.plan.details;
    project.plan.details = std::move(next);
    return {};
}

// Puts the old details back.
void SetRoomTypeTrimCommand::undo(Project& project)
{
    project.plan.details = previous_;
}

unsigned SetRoomTypeTrimCommand::changes() const
{
    return Change::Settings;
}

}
