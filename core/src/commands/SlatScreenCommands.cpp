#include "plynth/core/commands/SlatScreenCommands.h"

#include "plynth/core/SlatScreens.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace plynth {

namespace {

// A screen and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    SlatScreen* screen = nullptr;
};

// Finds a screen anywhere in the plan.
Located locate(Project& project, const Id& screenId)
{
    for (Floor& floor : project.plan.floors) {
        if (SlatScreen* screen = findSlatScreen(floor, screenId)) return {&floor, screen};
    }
    return {};
}

// The refusal for a screen that is not there.
Status noSlatScreen(const Id& screenId)
{
    return fail(ErrorCode::NotFound, "There is no slat screen " + screenId + ".");
}

}

AddSlatScreenCommand::AddSlatScreenCommand(Id floorId, SlatScreen screen) : floorId_(std::move(floorId)), screen_(std::move(screen))
{
    screen_.id.clear();
}

// The id of the new screen, empty until the first apply.
const Id& AddSlatScreenCommand::newSlatScreenId() const
{
    return screen_.id;
}

std::string AddSlatScreenCommand::name() const
{
    return "Add slat screen";
}

// Checks the screen and adds it at the end of the floor's list, with the same id on redo.
Status AddSlatScreenCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkSlatScreen(screen_); !s.ok()) return s;
    if (!findWall(*floor, screen_.wall)) return fail(ErrorCode::NotFound, "There is no wall " + screen_.wall + " on this floor.");
    SlatScreen screen = screen_;
    if (screen.id.empty()) screen.id = newId(project.plan, kSlatScreenIdPrefix);
    screen_.id = screen.id;
    floor->slatScreens.push_back(std::move(screen));
    return {};
}

// Removes the screen that apply added.
void AddSlatScreenCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->slatScreens, [&](const SlatScreen& c) { return c.id == screen_.id; });
}

unsigned AddSlatScreenCommand::changes() const
{
    return Change::Outdoor;
}

Id AddSlatScreenCommand::floorId() const
{
    return floorId_;
}

SetSlatScreenCommand::SetSlatScreenCommand(Id screenId, SlatScreen values, int mergeKey)
    : screenId_(std::move(screenId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = screenId_;
}

std::string SetSlatScreenCommand::name() const
{
    return "Change slat screen";
}

// Checks the new values and puts them on the screen, keeping its id.
Status SetSlatScreenCommand::apply(Project& project)
{
    const Located found = locate(project, screenId_);
    if (!found.screen) return noSlatScreen(screenId_);
    if (const Status s = checkSlatScreen(values_); !s.ok()) return s;
    if (!findWall(*found.floor, values_.wall)) return fail(ErrorCode::NotFound, "There is no wall " + values_.wall + " on this floor.");
    floorId_ = found.floor->id;
    previous_ = *found.screen;
    *found.screen = values_;
    found.screen->id = screenId_;
    return {};
}

// Puts the screen back as it was.
void SetSlatScreenCommand::undo(Project& project)
{
    const Located found = locate(project, screenId_);
    if (found.screen) *found.screen = previous_;
}

unsigned SetSlatScreenCommand::changes() const
{
    return Change::Outdoor;
}

Id SetSlatScreenCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same screen in the same drag.
bool SetSlatScreenCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetSlatScreenCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->screenId_ != screenId_) return false;
    values_ = other->values_;
    return true;
}

RemoveSlatScreenCommand::RemoveSlatScreenCommand(Id screenId) : screenId_(std::move(screenId)) {}

std::string RemoveSlatScreenCommand::name() const
{
    return "Remove slat screen";
}

// Removes the screen, remembering its place in the list.
Status RemoveSlatScreenCommand::apply(Project& project)
{
    const Located found = locate(project, screenId_);
    if (!found.screen) return noSlatScreen(screenId_);
    floorId_ = found.floor->id;
    index_ = static_cast<std::size_t>(found.screen - found.floor->slatScreens.data());
    removed_ = *found.screen;
    found.floor->slatScreens.erase(found.floor->slatScreens.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the screen back at its old place.
void RemoveSlatScreenCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    const std::size_t at = std::min(index_, floor->slatScreens.size());
    floor->slatScreens.insert(floor->slatScreens.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveSlatScreenCommand::changes() const
{
    return Change::Outdoor;
}

Id RemoveSlatScreenCommand::floorId() const
{
    return floorId_;
}

}
