#include "plynth/core/commands/CeilingFixtureCommands.h"

#include "plynth/core/CeilingFixtures.h"

#include <utility>
#include <vector>

namespace plynth {

namespace {

// A fixture set and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    FixtureSet* set = nullptr;
};

// Finds a fixture set anywhere in the plan.
Located locate(Project& project, const Id& setId)
{
    for (Floor& floor : project.plan.floors) {
        if (FixtureSet* found = findFixtureSet(floor, setId)) return {&floor, found};
    }
    return {};
}

// Checks a fixture set against the floor it goes on, and that its kind is known.
Status checkSet(const FixtureSet& set, const Floor& floor)
{
    if (!findRoom(floor, set.room)) return fail(ErrorCode::NotFound, "There is no room " + set.room + " on this floor.");
    if (const Status s = checkFixtureSetValues(set, std::string()); !s.ok()) return s;
    if (!findFixtureKind(set.kind)) {
        std::string names;
        for (const FixtureKind* kind : allFixtureKinds()) names += (names.empty() ? "" : ", ") + std::string(kind->id());
        return fail(ErrorCode::InvalidValue, "There is no ceiling fixture kind " + set.kind + ". The kinds are " + names + ".");
    }
    return {};
}

}

AddFixtureSetCommand::AddFixtureSetCommand(Id floorId, FixtureSet set) : floorId_(std::move(floorId)), set_(std::move(set))
{
    set_.id.clear();
}

// The id of the new set, empty until the first apply.
const Id& AddFixtureSetCommand::newFixtureSetId() const
{
    return set_.id;
}

std::string AddFixtureSetCommand::name() const
{
    return "Add ceiling fixtures";
}

// Checks the set and adds it at the end of the floor's list, with the same id on redo.
Status AddFixtureSetCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkSet(set_, *floor); !s.ok()) return s;
    FixtureSet added = set_;
    if (added.id.empty()) added.id = newId(project.plan, kFixtureSetIdPrefix);
    set_.id = added.id;
    floor->fixtures.push_back(std::move(added));
    return {};
}

// Removes the set that apply added.
void AddFixtureSetCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->fixtures, [&](const FixtureSet& f) { return f.id == set_.id; });
}

unsigned AddFixtureSetCommand::changes() const
{
    return Change::Lights;
}

Id AddFixtureSetCommand::floorId() const
{
    return floorId_;
}

SetFixtureSetCommand::SetFixtureSetCommand(Id setId, FixtureSet values, int mergeKey)
    : setId_(std::move(setId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = setId_;
}

std::string SetFixtureSetCommand::name() const
{
    return "Change ceiling fixtures";
}

// Checks the new values and puts them on the set, keeping its id.
Status SetFixtureSetCommand::apply(Project& project)
{
    const Located found = locate(project, setId_);
    if (!found.set) return fail(ErrorCode::NotFound, "There is no ceiling fixture set " + setId_ + ".");
    if (const Status s = checkSet(values_, *found.floor); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = *found.set;
    *found.set = values_;
    found.set->id = setId_;
    return {};
}

// Puts the set back as it was.
void SetFixtureSetCommand::undo(Project& project)
{
    const Located found = locate(project, setId_);
    if (found.set) *found.set = previous_;
}

unsigned SetFixtureSetCommand::changes() const
{
    return Change::Lights;
}

Id SetFixtureSetCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same set in the same drag.
bool SetFixtureSetCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetFixtureSetCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->setId_ != setId_) return false;
    values_ = other->values_;
    return true;
}

}
