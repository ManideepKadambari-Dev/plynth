#include "plynth/core/commands/FlatCommands.h"

#include "plynth/core/Flats.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace plynth {

namespace {

// A flat and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    Flat* flat = nullptr;
};

// Finds a flat anywhere in the plan.
Located locate(Project& project, const Id& flatId)
{
    for (Floor& floor : project.plan.floors) {
        if (Flat* flat = findFlat(floor, flatId)) return {&floor, flat};
    }
    return {};
}

// The refusal for a flat that is not there.
Status noFlat(const Id& flatId)
{
    return fail(ErrorCode::NotFound, "There is no flat " + flatId + ".");
}

// A copy of the values with the name trimmed.
Flat cleaned(Flat flat)
{
    flat.name = trimmedFlatName(flat.name);
    return flat;
}

}

AddFlatCommand::AddFlatCommand(Id floorId, Flat flat) : floorId_(std::move(floorId)), flat_(cleaned(std::move(flat)))
{
    flat_.id.clear();
}

// The id of the new flat, empty until the first apply.
const Id& AddFlatCommand::newFlatId() const
{
    return flat_.id;
}

std::string AddFlatCommand::name() const
{
    return "Add flat";
}

// Checks the flat and adds it at the end of the floor's list, with the same id on redo.
Status AddFlatCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkFlatValues(*floor, flat_); !s.ok()) return s;
    Flat flat = flat_;
    if (flat.id.empty()) flat.id = newId(project.plan, kFlatIdPrefix);
    flat_.id = flat.id;
    floor->flats.push_back(std::move(flat));
    return {};
}

// Removes the flat that apply added.
void AddFlatCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->flats, [&](const Flat& f) { return f.id == flat_.id; });
}

unsigned AddFlatCommand::changes() const
{
    return Change::Rooms;
}

Id AddFlatCommand::floorId() const
{
    return floorId_;
}

SetFlatCommand::SetFlatCommand(Id flatId, Flat values) : flatId_(std::move(flatId)), values_(cleaned(std::move(values)))
{
    values_.id = flatId_;
}

std::string SetFlatCommand::name() const
{
    return "Change flat";
}

// Checks the new values and puts them on the flat, keeping its id.
Status SetFlatCommand::apply(Project& project)
{
    const Located found = locate(project, flatId_);
    if (!found.flat) return noFlat(flatId_);
    if (const Status s = checkFlatValues(*found.floor, values_); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = *found.flat;
    *found.flat = values_;
    return {};
}

// Puts the flat back as it was.
void SetFlatCommand::undo(Project& project)
{
    const Located found = locate(project, flatId_);
    if (found.flat) *found.flat = previous_;
}

unsigned SetFlatCommand::changes() const
{
    return Change::Rooms;
}

Id SetFlatCommand::floorId() const
{
    return floorId_;
}

RemoveFlatCommand::RemoveFlatCommand(Id flatId) : flatId_(std::move(flatId)) {}

std::string RemoveFlatCommand::name() const
{
    return "Remove flat";
}

// Removes the flat, remembering its place in the list.
Status RemoveFlatCommand::apply(Project& project)
{
    const Located found = locate(project, flatId_);
    if (!found.flat) return noFlat(flatId_);
    floorId_ = found.floor->id;
    index_ = static_cast<std::size_t>(found.flat - found.floor->flats.data());
    removed_ = *found.flat;
    found.floor->flats.erase(found.floor->flats.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the flat back at its old place.
void RemoveFlatCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    const std::size_t at = std::min(index_, floor->flats.size());
    floor->flats.insert(floor->flats.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveFlatCommand::changes() const
{
    return Change::Rooms;
}

Id RemoveFlatCommand::floorId() const
{
    return floorId_;
}

}
