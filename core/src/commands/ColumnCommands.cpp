#include "plynth/core/commands/ColumnCommands.h"

#include "plynth/core/Columns.h"

#include <algorithm>
#include <utility>

namespace plynth {

AddColumnCommand::AddColumnCommand(Id floorId, Column column) : floorId_(std::move(floorId)), column_(std::move(column))
{
    column_.id.clear();
}

// The id of the new column, empty until the first apply.
const Id& AddColumnCommand::newColumnId() const
{
    return column_.id;
}

std::string AddColumnCommand::name() const
{
    return "Add column";
}

// Checks the column and adds it at the end of the floor's list, with the same id on redo.
Status AddColumnCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkColumn(column_, *floor); !s.ok()) return s;
    Column column = column_;
    if (column.id.empty()) column.id = newId(project.plan, kColumnIdPrefix);
    column_.id = column.id;
    floor->columns.push_back(std::move(column));
    return {};
}

// Removes the column that apply added.
void AddColumnCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->columns, [&](const Column& c) { return c.id == column_.id; });
}

unsigned AddColumnCommand::changes() const
{
    return Change::Outdoor;
}

Id AddColumnCommand::floorId() const
{
    return floorId_;
}

SetColumnCommand::SetColumnCommand(Id columnId, Column values, int mergeKey)
    : columnId_(std::move(columnId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = columnId_;
}

std::string SetColumnCommand::name() const
{
    return "Change column";
}

// Checks the new values and puts them on the column, keeping its id.
Status SetColumnCommand::apply(Project& project)
{
    for (Floor& floor : project.plan.floors) {
        Column* column = findColumn(floor, columnId_);
        if (!column) continue;
        if (const Status s = checkColumn(values_, floor); !s.ok()) return s;
        floorId_ = floor.id;
        previous_ = *column;
        *column = values_;
        return {};
    }
    return fail(ErrorCode::NotFound, "There is no column " + columnId_ + ".");
}

// Puts the column back as it was.
void SetColumnCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Column* column = findColumn(*floor, columnId_)) *column = previous_;
}

unsigned SetColumnCommand::changes() const
{
    return Change::Outdoor;
}

Id SetColumnCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same column in the same drag.
bool SetColumnCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetColumnCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->columnId_ != columnId_) return false;
    values_ = other->values_;
    return true;
}

}
