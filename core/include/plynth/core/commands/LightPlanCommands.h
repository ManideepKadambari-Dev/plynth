#pragma once

#include "../Command.h"
#include "../LightPlan.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

// The commands of the light plan (LightPlan.h). Each changes Lights.

// Puts the lights planLighting worked out into the plan as one undo step: for each room (or floor's outside) it
// first removes the planned lights it had, then adds the new ones with new ids (the same on redo). Lights the user
// placed by hand stay. NotFound for an unknown floor or room, InvalidValue for a light whose values break the plan's
// rules; the plan is then unchanged.
class PlanLightingCommand : public Command {
public:
    explicit PlanLightingCommand(std::vector<PlannedRoomLights> rooms);

    // The ids of the new lights, room by room in the order given. Empty until apply has succeeded once.
    const std::vector<Id>& lightIds() const;
    // How many planned lights the first apply removed.
    int replaced() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    std::vector<PlannedRoomLights> rooms_;
    std::vector<Id> ids_;
    int replaced_ = 0;
    std::vector<std::pair<Id, std::vector<LightMarker>>> before_;
};

// Removes the planned lights of a scope (LightPlanScope): of one room, of one floor (its outside too), or of the
// whole building. Lights placed by hand stay. NotFound for an unknown floor or room, or when the scope has no planned
// light.
class ClearPlannedLightsCommand : public Command {
public:
    explicit ClearPlannedLightsCommand(LightPlanScope scope);

    // How many lights the first apply removed.
    int removed() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    LightPlanScope scope_;
    int removed_ = 0;
    std::vector<std::pair<Id, std::vector<LightMarker>>> before_;
};

// Chooses the light scene the build and exports use (Plan::lightScene), or none for every light at full.
// InvalidValue for a name that is not in kLightScenes.
class SetLightSceneCommand : public Command {
public:
    explicit SetLightSceneCommand(std::optional<std::string> scene);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    std::optional<std::string> scene_;
    std::optional<std::string> previous_;
};

// The plan format 18 values of one light that a user edits after the plan placed it.
struct LightLook {
    std::optional<std::string> fixture;
    std::optional<LightRole> role;
    double rotation = 0.0;
    std::optional<double> lumens;
    std::optional<double> kelvin;
    std::optional<std::string> ies;
    bool iesBrightness = false;
    std::vector<SceneLevel> scenes;

    bool operator==(const LightLook&) const = default;
};

// The look a light has now.
LightLook lightLookOf(const LightMarker& light);

// Sets the look of a light. A fixture also sets the light's kind to the fixture's. Scenes are sorted by name. NotFound
// for an unknown light, InvalidValue for a fixture type Plynth does not know or a value checkLightPlanFields refuses.
// The command does not know the library: the front ends check that an IES profile exists.
class SetLightLookCommand : public Command {
public:
    SetLightLookCommand(Id lightId, LightLook look);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id lightId_;
    LightLook look_;
    Id floorId_;
    LightMarker previous_;
};

}
