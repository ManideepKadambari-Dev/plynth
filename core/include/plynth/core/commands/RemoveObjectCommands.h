#pragma once

#include "../Command.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

// Removes one object from a list of a floor and puts it back at the same place on undo. The commands below it
// are the removals of the plan 0.4.0 floor objects; their Add and Set commands live in the files of the stream
// that owns each object.
template <typename T>
class RemoveListedObjectCommand : public Command {
public:
    RemoveListedObjectCommand(Id objectId, std::vector<T> Floor::* list, std::string name)
        : objectId_(std::move(objectId)), list_(list), name_(std::move(name))
    {
    }

    std::string name() const override { return name_; }

    // Takes the object out of whichever floor holds it, remembering its place in the list.
    Status apply(Project& project) override
    {
        for (Floor& floor : project.plan.floors) {
            std::vector<T>& list = floor.*list_;
            const auto it = std::find_if(list.begin(), list.end(), [&](const T& o) { return o.id == objectId_; });
            if (it == list.end()) continue;
            floorId_ = floor.id;
            index_ = static_cast<std::size_t>(it - list.begin());
            removed_ = *it;
            list.erase(it);
            return {};
        }
        return fail(ErrorCode::NotFound, "There is no " + name_.substr(7) + " " + objectId_ + ".");
    }

    // Puts the object back at its old place.
    void undo(Project& project) override
    {
        Floor* floor = findFloor(project.plan, floorId_);
        if (!floor) return;
        std::vector<T>& list = floor->*list_;
        const std::size_t at = std::min(index_, list.size());
        list.insert(list.begin() + static_cast<std::ptrdiff_t>(at), removed_);
    }

    unsigned changes() const override { return Change::Outdoor; }
    Id floorId() const override { return floorId_; }

private:
    Id objectId_;
    std::vector<T> Floor::* list_;
    std::string name_;
    Id floorId_;
    T removed_{};
    std::size_t index_ = 0;
};

// Removes a column. NotFound for an unknown id.
class RemoveColumnCommand : public RemoveListedObjectCommand<Column> {
public:
    explicit RemoveColumnCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::columns, "Remove column") {}
};

// Removes a pergola. NotFound for an unknown id.
class RemovePergolaCommand : public RemoveListedObjectCommand<Pergola> {
public:
    explicit RemovePergolaCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::pergolas, "Remove pergola") {}
};

// Removes an awning. NotFound for an unknown id.
class RemoveAwningCommand : public RemoveListedObjectCommand<Awning> {
public:
    explicit RemoveAwningCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::awnings, "Remove awning") {}
};

// Removes a band or cornice. NotFound for an unknown id.
class RemoveBandCommand : public RemoveListedObjectCommand<FacadeBand> {
public:
    explicit RemoveBandCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::bands, "Remove band") {}
};

// Removes a light well. NotFound for an unknown id.
class RemoveLightWellCommand : public RemoveListedObjectCommand<LightWell> {
public:
    explicit RemoveLightWellCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::lightWells, "Remove light well") {}
};

// Removes a bay window. NotFound for an unknown id.
class RemoveBayWindowCommand : public RemoveListedObjectCommand<BayWindow> {
public:
    explicit RemoveBayWindowCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::bayWindows, "Remove bay window") {}
};

// Removes a floor void (FloorVoids.h). NotFound for an unknown id.
class RemoveFloorVoidCommand : public RemoveListedObjectCommand<FloorVoid> {
public:
    explicit RemoveFloorVoidCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::voids, "Remove floor void") {}
};

// Removes a ceiling fixture set (CeilingFixtures.h). NotFound for an unknown id.
class RemoveFixtureSetCommand : public RemoveListedObjectCommand<FixtureSet> {
public:
    explicit RemoveFixtureSetCommand(Id id)
        : RemoveListedObjectCommand(std::move(id), &Floor::fixtures, "Remove ceiling fixture set")
    {
    }
};

}
