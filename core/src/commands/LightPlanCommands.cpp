#include "plynth/core/commands/LightPlanCommands.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace plynth {

namespace {

// Keeps the lights of a floor once, before the first change to it.
void keep(std::vector<std::pair<Id, std::vector<LightMarker>>>& before, const Floor& floor)
{
    for (const auto& kept : before) {
        if (kept.first == floor.id) return;
    }
    before.emplace_back(floor.id, floor.lights);
}

// Puts the kept lights back.
void restore(Project& project, const std::vector<std::pair<Id, std::vector<LightMarker>>>& before)
{
    for (const auto& [floorId, lights] : before) {
        if (Floor* floor = findFloor(project.plan, floorId)) floor->lights = lights;
    }
}

// The one floor all kept floors share, or empty.
Id sharedFloor(const std::vector<Id>& floors)
{
    if (floors.empty()) return {};
    for (const Id& f : floors) {
        if (f != floors.front()) return {};
    }
    return floors.front();
}

// Checks the place and values of a light on a floor.
Status checkPlanned(const Floor& floor, const LightMarker& light)
{
    if (!std::isfinite(light.x) || !std::isfinite(light.y)) {
        return fail(ErrorCode::InvalidValue, "The light position must be finite numbers.");
    }
    if (!std::isfinite(light.z) || light.z < 0.0 || light.z > floor.ceilingHeight + 1e-9) {
        return fail(ErrorCode::InvalidValue, "The light height must be from 0 to the ceiling height of the floor.");
    }
    if (light.fixture && !findLightFixture(*light.fixture)) {
        return fail(ErrorCode::InvalidValue, "There is no light fixture type " + *light.fixture + ".");
    }
    return checkLightPlanFields(light, {});
}

}

PlanLightingCommand::PlanLightingCommand(std::vector<PlannedRoomLights> rooms) : rooms_(std::move(rooms)) {}

const std::vector<Id>& PlanLightingCommand::lightIds() const
{
    return ids_;
}

int PlanLightingCommand::replaced() const
{
    return replaced_;
}

std::string PlanLightingCommand::name() const
{
    return "Plan lighting";
}

// Checks everything first, then for each room removes its planned lights and adds the new ones.
Status PlanLightingCommand::apply(Project& project)
{
    for (const PlannedRoomLights& room : rooms_) {
        const Floor* floor = findFloor(project.plan, room.floor);
        if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + room.floor + ".");
        if (room.room && !findRoom(*floor, *room.room)) return fail(ErrorCode::NotFound, "There is no room " + *room.room + ".");
        for (const LightMarker& light : room.lights) {
            if (Status s = checkPlanned(*floor, light); !s.ok()) return s;
        }
    }
    const bool first = ids_.empty();
    before_.clear();
    int replaced = 0;
    std::size_t next = 0;
    for (const PlannedRoomLights& room : rooms_) {
        Floor& floor = *findFloor(project.plan, room.floor);
        keep(before_, floor);
        const std::size_t count = floor.lights.size();
        std::erase_if(floor.lights, [&](const LightMarker& l) { return l.planned && l.room == room.room; });
        replaced += static_cast<int>(count - floor.lights.size());
        for (LightMarker light : room.lights) {
            if (first) {
                light.id = newId(project.plan, kLightIdPrefix);
                ids_.push_back(light.id);
            } else {
                light.id = ids_[next];
            }
            ++next;
            light.room = room.room;
            light.planned = true;
            floor.lights.push_back(std::move(light));
        }
    }
    if (first) replaced_ = replaced;
    return {};
}

void PlanLightingCommand::undo(Project& project)
{
    restore(project, before_);
}

unsigned PlanLightingCommand::changes() const
{
    return Change::Lights;
}

Id PlanLightingCommand::floorId() const
{
    std::vector<Id> floors;
    for (const PlannedRoomLights& room : rooms_) floors.push_back(room.floor);
    return sharedFloor(floors);
}

ClearPlannedLightsCommand::ClearPlannedLightsCommand(LightPlanScope scope) : scope_(std::move(scope)) {}

int ClearPlannedLightsCommand::removed() const
{
    return removed_;
}

std::string ClearPlannedLightsCommand::name() const
{
    return "Clear planned lights";
}

// Removes the planned lights of the scope's floors, only those of the room when one is named.
Status ClearPlannedLightsCommand::apply(Project& project)
{
    std::vector<Floor*> floors;
    if (scope_.room) {
        Floor* floor = findFloorContaining(project.plan, *scope_.room);
        if (!floor || !findRoom(*floor, *scope_.room) || (scope_.floor && floor->id != *scope_.floor)) {
            return fail(ErrorCode::NotFound, "There is no room " + *scope_.room + ".");
        }
        floors.push_back(floor);
    } else if (scope_.floor) {
        Floor* floor = findFloor(project.plan, *scope_.floor);
        if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + *scope_.floor + ".");
        floors.push_back(floor);
    } else {
        for (Floor& floor : project.plan.floors) floors.push_back(&floor);
    }
    const auto clears = [&](const LightMarker& l) { return l.planned && (!scope_.room || l.room == scope_.room); };
    int count = 0;
    for (const Floor* floor : floors) count += static_cast<int>(std::count_if(floor->lights.begin(), floor->lights.end(), clears));
    if (count == 0) return fail(ErrorCode::NotFound, "There are no planned lights to clear here.");
    before_.clear();
    for (Floor* floor : floors) {
        keep(before_, *floor);
        std::erase_if(floor->lights, clears);
    }
    removed_ = count;
    return {};
}

void ClearPlannedLightsCommand::undo(Project& project)
{
    restore(project, before_);
}

unsigned ClearPlannedLightsCommand::changes() const
{
    return Change::Lights;
}

Id ClearPlannedLightsCommand::floorId() const
{
    std::vector<Id> floors;
    for (const auto& kept : before_) floors.push_back(kept.first);
    return sharedFloor(floors);
}

SetLightSceneCommand::SetLightSceneCommand(std::optional<std::string> scene) : scene_(std::move(scene)) {}

std::string SetLightSceneCommand::name() const
{
    return "Set light scene";
}

Status SetLightSceneCommand::apply(Project& project)
{
    if (scene_ && !isLightScene(*scene_)) {
        return fail(ErrorCode::InvalidValue, "The light scene \"" + *scene_ + "\" is unknown. Use day, evening or night.");
    }
    previous_ = project.plan.lightScene;
    project.plan.lightScene = scene_;
    return {};
}

void SetLightSceneCommand::undo(Project& project)
{
    project.plan.lightScene = previous_;
}

unsigned SetLightSceneCommand::changes() const
{
    return Change::Lights;
}

// Copies the look fields of a light.
LightLook lightLookOf(const LightMarker& light)
{
    LightLook look;
    look.fixture = light.fixture;
    look.role = light.role;
    look.rotation = light.rotation;
    look.lumens = light.lumens;
    look.kelvin = light.kelvin;
    look.ies = light.ies;
    look.iesBrightness = light.iesBrightness;
    look.scenes = light.scenes;
    return look;
}

SetLightLookCommand::SetLightLookCommand(Id lightId, LightLook look) : lightId_(std::move(lightId)), look_(std::move(look))
{
    std::sort(look_.scenes.begin(), look_.scenes.end(), [](const SceneLevel& a, const SceneLevel& b) { return a.scene < b.scene; });
}

std::string SetLightLookCommand::name() const
{
    return "Change light";
}

// Checks the new look on a copy, then puts it on the light.
Status SetLightLookCommand::apply(Project& project)
{
    for (Floor& floor : project.plan.floors) {
        LightMarker* light = findLight(floor, lightId_);
        if (!light) continue;
        LightMarker changed = *light;
        changed.fixture = look_.fixture;
        changed.role = look_.role;
        changed.rotation = look_.rotation;
        changed.lumens = look_.lumens;
        changed.kelvin = look_.kelvin;
        changed.ies = look_.ies;
        changed.iesBrightness = look_.iesBrightness;
        changed.scenes = look_.scenes;
        if (changed.fixture) {
            const LightFixtureType* type = findLightFixture(*changed.fixture);
            if (!type) return fail(ErrorCode::InvalidValue, "There is no light fixture type " + *changed.fixture + ".");
            changed.kind = type->kind();
        }
        if (Status s = checkLightPlanFields(changed, {}); !s.ok()) return s;
        floorId_ = floor.id;
        previous_ = *light;
        *light = std::move(changed);
        return {};
    }
    return fail(ErrorCode::NotFound, "There is no light " + lightId_ + ".");
}

void SetLightLookCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) {
        if (LightMarker* light = findLight(*floor, lightId_)) *light = previous_;
    }
}

unsigned SetLightLookCommand::changes() const
{
    return Change::Lights;
}

Id SetLightLookCommand::floorId() const
{
    return floorId_;
}

}
