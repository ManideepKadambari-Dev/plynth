#pragma once

#include "../Command.h"

#include <optional>
#include <string>

namespace plynth {

// Replaces the plan's architectural details (ArchDetails.h): copings, slab edges, the detail assets and the rules per
// room type. One undo step. InvalidValue for what checkPlanDetails refuses.
class SetPlanDetailsCommand : public Command {
public:
    explicit SetPlanDetailsCommand(PlanDetails details);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings and Roofs: the project page and the roofs show them.
    unsigned changes() const override;

private:
    PlanDetails details_;
    PlanDetails previous_;
};

// Sets whether rooms of one type get skirting and cornices; an empty value goes back to the built-in rule for that
// kind. An entry that sets neither is removed. One undo step. InvalidValue for a room type that is not a valid name.
class SetRoomTypeTrimCommand : public Command {
public:
    SetRoomTypeTrimCommand(std::string roomType, std::optional<bool> skirting, std::optional<bool> cornice);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings.
    unsigned changes() const override;

private:
    std::string roomType_;
    std::optional<bool> skirting_;
    std::optional<bool> cornice_;
    PlanDetails previous_;
};

}
