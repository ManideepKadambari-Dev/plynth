#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include "../Plan.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// The commands of the plan format 15 shape fields (PlanShapes.h). Each is one undo step. A value is cleared by setting
// it to its default: a level offset, lean or batter of 0, steps at doors back on, no jali, and a removal for the
// objects. A command checks its values with the rules of plan.json (checkPlan) and refuses with InvalidValue, or
// NotFound for an id that is not there; the plan is then unchanged.

// Sets a room's level offset in metres (Room::levelOffset). 0 clears it.
class SetRoomLevelCommand : public Command {
public:
    SetRoomLevelCommand(Id roomId, double offset);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id roomId_;
    double offset_;
    Id floorId_;
    double previous_ = 0.0;
};

// Sets a room's own ceiling height in metres (Room::ceilingHeight), or clears it when height is empty so the room has its
// floor's ceiling height again. InvalidValue outside half to three times the floor's height.
class SetRoomCeilingCommand : public Command {
public:
    SetRoomCeilingCommand(Id roomId, std::optional<double> height);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id roomId_;
    std::optional<double> height_;
    Id floorId_;
    std::optional<double> previous_;
    std::vector<Item> ceilingItems_;
};

// Sets the gallery rail of a double height room (DoubleHeight.h): whether the opening in the floor above has a guard rail
// and the railing style of it. A style that is empty keeps glass, the default. InvalidValue for a style name that is not
// well formed or a railing style that does not exist, NotFound for a room that is not there.
class SetRoomGalleryCommand : public Command {
public:
    SetRoomGalleryCommand(Id roomId, bool railing, std::optional<std::string> style);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id roomId_;
    bool railing_;
    std::optional<std::string> style_;
    Id floorId_;
    bool previousRailing_ = true;
    std::optional<std::string> previousStyle_;
};

// Says whether doors between rooms at different levels of a floor get steps (Floor::stepsAtDoors). True is the default.
class SetFloorStepsAtDoorsCommand : public Command {
public:
    SetFloorStepsAtDoorsCommand(Id floorId, bool stepsAtDoors);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    bool stepsAtDoors_;
    bool previous_ = true;
};

// Sets the jali pattern of an opening and makes its fill "jali" (Opening::jali, Opening::fill), or clears it when jali is
// empty: the pattern goes and the fill goes back to the type's own when it was "jali". The fill is not checked against
// the fill registry here, because the jali fill is registered by its own feature. The part asset of the pattern is
// swapped with SetPartAssetCommand (role "jali").
class SetOpeningJaliCommand : public Command {
public:
    SetOpeningJaliCommand(Id openingId, std::optional<JaliFill> jali);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id openingId_;
    std::optional<JaliFill> jali_;
    Id floorId_;
    std::optional<JaliFill> previousJali_;
    std::optional<std::string> previousFill_;
};

// Sets a wall's lean in degrees and batter in metres (Wall::lean, Wall::batter). Both 0 clears them. A batter that would
// leave the top of the wall thinner than kMinWallTopThickness is refused.
class SetWallLeanCommand : public Command {
public:
    SetWallLeanCommand(Id wallId, double lean, double batter);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    double lean_;
    double batter_;
    Id floorId_;
    double previousLean_ = 0.0;
    double previousBatter_ = 0.0;
};

// Adds a decal to a floor (its id is ignored; the new one is newId with kDecalIdPrefix, the same on redo). A wall decal
// needs a wall of that floor. NotFound for an unknown floor or wall.
class AddDecalCommand : public Command {
public:
    AddDecalCommand(Id floorId, Decal decal);

    // The id of the new decal. Empty until apply has succeeded once.
    const Id& newDecalId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Decal decal_;
};

// Lays decals on a floor by a placement rule of the decal library (Decals.h) as one undo step, with the entry named or the
// rule's own. The same plan and seed give the same decals and ids. NotFound for an unknown floor, rule or decal,
// InvalidValue when the rule finds no place on the floor.
class PlaceDecalsCommand : public Command {
public:
    PlaceDecalsCommand(Id floorId, std::string rule, std::string decal, unsigned seed);

    // The ids of the decals added. Empty until apply has succeeded once.
    const std::vector<Id>& addedIds() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    std::string rule_;
    std::string decal_;
    unsigned seed_;
    std::vector<Id> added_;
};

// Replaces every value of a decal except its id. NotFound for an unknown decal or wall.
class SetDecalCommand : public Command {
public:
    SetDecalCommand(Id decalId, Decal values);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id decalId_;
    Decal values_;
    Id floorId_;
    Decal previous_;
};

// Removes a decal. NotFound for an unknown id.
class RemoveDecalCommand : public RemoveListedObjectCommand<Decal> {
public:
    explicit RemoveDecalCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::decals, "Remove decal") {}
};

// Adds a shell to a floor (its id is ignored; the new one is newId with kShellIdPrefix, and so is the id of each opening
// left with an empty id, the same on redo). NotFound for an unknown floor.
class AddShellCommand : public Command {
public:
    AddShellCommand(Id floorId, Shell shell);

    // The id of the new shell. Empty until apply has succeeded once.
    const Id& newShellId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Shell shell_;
};

// Replaces every value of a shell except its id, openings included (an opening with an empty id gets a new one).
// NotFound for an unknown shell.
class SetShellCommand : public Command {
public:
    SetShellCommand(Id shellId, Shell values);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id shellId_;
    Shell values_;
    Id floorId_;
    Shell previous_;
};

// Removes a shell with its openings. NotFound for an unknown id.
class RemoveShellCommand : public RemoveListedObjectCommand<Shell> {
public:
    explicit RemoveShellCommand(Id id) : RemoveListedObjectCommand(std::move(id), &Floor::shells, "Remove shell") {}

    unsigned changes() const override { return Change::Walls | Change::Rooms | Change::Roofs | Change::Outdoor; }
};

}
