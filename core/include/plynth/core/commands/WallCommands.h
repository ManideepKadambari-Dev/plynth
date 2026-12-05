#pragma once

#include "../Command.h"
#include "../Geometry.h"
#include "../Snapping.h"
#include "RoomCommands.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Adds a straight wall between two points, on the floor that holds them. The new id comes from newId on
// the first apply and is kept for redo. NotFound for an unknown point, InvalidValue when the points are
// the same, on different floors, or thickness or height is not finite and above zero, AlreadyExists when
// a wall already joins the two points in either direction.
// When setMergeWalls(true) was called, an end where exactly one other wall ends is merged with that wall as
// DrawWallCommand describes, in the same step. wallId() is then the wall that remains.
class AddWallCommand : public Command {
public:
    AddWallCommand(Id fromPointId, Id toPointId, double thickness = kDefaultWallThickness,
                   std::optional<double> height = {});

    // The id of the new wall, or of the wall it was merged into. Empty until apply has succeeded once.
    const Id& wallId() const;
    // Asks for the new wall to be merged with straight walls it meets end to end. Off by default.
    void setMergeWalls(bool merge);
    // The walls and points removed by merging in the last apply, empty when nothing was merged.
    const std::vector<Id>& mergedAwayWallIds() const;
    const std::vector<Id>& mergedAwayPointIds() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Wall wall_;
    Id resultId_;
    bool mergeWalls_ = false;
    std::vector<Id> mergedWallIds_;
    std::vector<Id> mergedPointIds_;
    std::vector<std::unique_ptr<Command>> joins_;
};

// Removes a wall. NotFound for an unknown wall, InUse while a room lists it, an opening sits on it, a slat screen
// stands before it or an item is mounted on it.
// Undo puts it back at the same place in the list.
class RemoveWallCommand : public Command {
public:
    explicit RemoveWallCommand(Id wallId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    Id floorId_;
    Wall removed_;
    std::size_t index_ = 0;
};

// A split point must be at least this far from both ends of the wall, in metres.
inline constexpr double kMinSplitDistance = 0.001;

// Changes the thickness of a wall. NotFound for an unknown wall, InvalidValue unless finite and above zero.
// Changes with the same non zero mergeKey and wall merge into one undo step, for a spin box being stepped.
class SetWallThicknessCommand : public Command {
public:
    SetWallThicknessCommand(Id wallId, double thickness, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id wallId_;
    Id floorId_;
    double thickness_;
    double previous_ = 0.0;
    int mergeKey_;
};

// Splits a wall in two at a new point, offset metres along its true centre line from its from point.
// The wall keeps its id and runs from its from point to the new point; a new wall with a new id runs from
// the new point to the old to point, copying thickness, height and materials. A curved wall is split on its
// own circle: the new point is on the arc and each part gets the bulge that keeps it on that circle, the
// signed sagitta of its own sweep, radius * (1 - cos(sweep / 2)). Rooms that list the wall get
// the new wall listed next to it so the ring stays in order: right after it when the ring runs along the
// wall from its from point to its to point, right before it when the ring runs the other way.
// Openings past the split move to the new wall with their offset reduced. Wall items whose centre is past the
// split (wallItemSpot offset) move to the new wall; their position does not change. Cladding zones past the split
// move to the new wall the same way; a zone across it is cut in two there, the part past it getting a new id that
// redo keeps.
// NotFound for an unknown wall. InvalidValue when the offset is not finite or not at least kMinSplitDistance
// from both ends. InUse when an opening covers the split place.
class SplitWallCommand : public Command {
public:
    SplitWallCommand(Id wallId, double offset);

    // The new point and the new wall. Empty until apply has succeeded once.
    const Id& newPointId() const;
    const Id& newWallId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Points, Walls, Rooms, Openings and Items.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    double offset_;
    Id floorId_;
    Id newPointId_;
    Id newWallId_;
    std::vector<Id> newCladdingIds_;
    Floor previous_; // the floor before the split, for an exact undo
};

// Sets or clears a wall's own height, for half walls. Empty uses the floor's ceiling height.
// NotFound for an unknown wall. InvalidValue when a height is not finite and above zero, or when an opening
// on the wall would then reach above it (sill plus height above the new height; the message names it).
// Changes with the same non zero mergeKey and wall merge into one undo step.
class SetWallHeightCommand : public Command {
public:
    SetWallHeightCommand(Id wallId, std::optional<double> height, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id wallId_;
    std::optional<double> height_;
    int mergeKey_;
    Id floorId_;
    std::optional<double> previous_;
};

// Sets what a wall is built as (WallKind, Columns.h) and, for an open wall, the depth of its beam. Empty beam clears
// it; a beam on a solid wall is refused (checkOpenWall). NotFound for an unknown wall. Openings on a wall made
// open stay in the plan; the build leaves them out and says so. curtain is the grid of a curtain wall
// (CurtainWalls.h); a grid on another kind, or one checkCurtainGrid refuses, is refused. A curtain wall always gets
// a grid: curtain, or the defaults when it is empty. Any other kind loses its grid. log is the logs of a log wall
// (LogWalls.h) and is refused on another kind or when checkLogWallValues refuses it. A log wall always gets log
// settings: log, or the defaults when it is empty, and its thickness becomes the log size. Any other kind loses
// its log settings.
class SetWallKindCommand : public Command {
public:
    SetWallKindCommand(Id wallId, WallKind kind, std::optional<double> beam = {}, std::optional<CurtainGrid> curtain = {},
                       std::optional<LogWall> log = {});

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    WallKind kind_;
    std::optional<double> beam_;
    std::optional<CurtainGrid> curtain_;
    std::optional<LogWall> log_;
    Id floorId_;
    WallKind previousKind_ = WallKind::Solid;
    std::optional<double> previousBeam_;
    std::optional<CurtainGrid> previousCurtain_;
    std::optional<LogWall> previousLog_;
    double previousThickness_ = 0.0;
};

// Bends a wall into an arc or straightens it (DESIGN.md section 7.2). bulge as in Plan.h; a bulge smaller
// than kMinBulge either way is stored as 0. NotFound for an unknown wall. InvalidValue when bulge is not
// finite, is larger either way than kMaxBulgeRatio times the straight distance between the wall's points,
// or would give an arc with a radius not above half the wall's thickness. Openings keep their offsets and
// may stop fitting; openingProblems lists them. Changes with the same non zero mergeKey and wall merge into
// one undo step, so dragging the wall's middle is one step.
class SetWallBulgeCommand : public Command {
public:
    SetWallBulgeCommand(Id wallId, double bulge, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id wallId_;
    double bulge_;
    int mergeKey_;
    Id floorId_;
    double previous_ = 0.0;
};

// One end of a wall being drawn: an existing point, a place on an existing wall (which gets split there),
// or a new point.
struct WallEnd {
    enum class Kind { Point, OnWall, NewPoint };

    Kind kind = Kind::NewPoint;
    Id id;               // Point: the point. OnWall: the wall to split
    double offset = 0.0; // OnWall: distance along the wall from its from point
    Vec2 position;       // NewPoint: where the new point goes

    static WallEnd atPoint(Id pointId);
    static WallEnd onWall(Id wallId, double offset);
    static WallEnd newPoint(Vec2 position);
};

// The wall end a snapped position stands for: the point it snapped to, the wall it snapped to, or a new
// point at the snapped position. The app and the CLI both use this, so a click and a command agree.
WallEnd wallEndFromSnap(const SnapResult& snap);

// Draws one wall in a single undo step: makes each end (adding a point or splitting a wall as needed),
// then adds the wall between them, as AddWallCommand does, then splits the rooms the new wall cuts in two
// (SplitRoomsByWallCommand). The ids picked on the first apply are kept for redo.
// thickness, when given, is used as it is. When empty the new wall takes the thickness of the wall it joins at its
// start (the wall it ends on, or the first wall of that point in plan order), else at its end, else
// unjoinedThickness, so a wall drawn on from an existing one matches it.
// NotFound for an unknown floor, point or wall. InvalidValue when an end is on another floor, a position is not
// finite, both ends come to the same point, both ends are on the same wall (a wall cannot run along another
// one), or as for SplitWallCommand and AddWallCommand. AlreadyExists when a wall already joins the two ends.
// When setMergeWalls(true) was called, an end that is an existing point where exactly one other wall ends is
// merged with that wall as JoinWallsCommand does, in the same step, if checkJoinWalls accepts the pair (straight
// line, same thickness and height and materials, no third wall there). The older wall keeps its id and a wall
// drawn between two such walls makes all three one wall. Ends that cannot join are left as they are. After a
// merge wallId() is the wall that remains and a point id that was merged away (the joint) no longer exists.
class DrawWallCommand : public Command {
public:
    DrawWallCommand(Id floorId, WallEnd from, WallEnd to, std::optional<double> thickness = {},
                    std::optional<double> height = {}, double unjoinedThickness = kDefaultWallThickness);

    // Ids after apply has succeeded once. Empty before.
    const Id& wallId() const;
    const Id& fromPointId() const;
    const Id& toPointId() const;
    // The points this command added and the walls it split, in the order it made them.
    const std::vector<Id>& newPointIds() const;
    const std::vector<Id>& splitWallIds() const;
    // The rooms made by splitting a room the new wall cuts in two.
    const std::vector<Id>& newRoomIds() const;
    // Asks for the new wall to be merged with straight walls it meets end to end. Off by default.
    void setMergeWalls(bool merge);
    // The walls and points removed by merging in the last apply, empty when nothing was merged.
    const std::vector<Id>& mergedAwayWallIds() const;
    const std::vector<Id>& mergedAwayPointIds() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Points, Walls, Rooms, Openings, Items and Lights.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    bool mergeWalls_ = false;
    std::vector<Id> mergedWallIds_;
    std::vector<Id> mergedPointIds_;
    WallEnd from_;
    WallEnd to_;
    std::optional<double> thickness_;
    std::optional<double> height_;
    double unjoinedThickness_;
    Id wallId_;
    Id fromPointId_;
    Id toPointId_;
    std::vector<Id> newPointIds_;
    std::vector<Id> splitWallIds_;
    std::vector<Id> newRoomIds_;
    std::vector<std::unique_ptr<Command>> steps_; // made on the first apply, applied again for redo
};

// The thickness of the wall a wall end joins: the wall it is on, or the first wall of its point in plan order.
// Empty for a new point, a point no wall uses, or an unknown id.
std::optional<double> joinedThickness(const Floor& floor, const WallEnd& end);

// Two walls meet end to end within this angle of a straight line (about one degree) to be joined into one.
inline constexpr double kJoinWallsAngle = 0.0175;

// Merges two straight walls that meet end to end into one wall, with no seam. They must share one point that no
// third wall uses, run in a straight line (within kJoinWallsAngle), have the same thickness and height (both
// empty or both equal) and the same inside and outside materials. The first wall keeps its id and runs the
// whole way; the second wall and the shared point are removed. The ends of the merged wall are the two far points.
// Openings, wall items, slat screens and cladding zones of the second wall move to the first, with their offsets
// moved along; when the second wall ran the other way round, hinges, swings, depths and sides are mirrored so
// everything stays where it was on the plan. Rooms that list both walls list the merged one once.
// NotFound for an unknown wall. InvalidValue when the walls are the same wall, are on different floors, do not
// meet at exactly one point, another wall also ends at that point, a wall is curved, the thickness, height or a
// material differs, or they are not in a straight line (the message says which). AlreadyExists when a wall
// already joins the two far points. Undo puts the floor back exactly as it was.
class JoinWallsCommand : public Command {
public:
    JoinWallsCommand(Id wallId, Id otherWallId);

    // The wall that remains and the wall and point that were removed. Empty until apply has succeeded once.
    const Id& keptWallId() const;
    const Id& removedWallId() const;
    const Id& removedPointId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Points, Walls, Rooms, Openings, Items and Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    Id otherWallId_;
    Id floorId_;
    Id removedPointId_;
    Floor previous_; // the floor before the join, for an exact undo
};

// Says whether two walls could be joined by JoinWallsCommand, with the same refusal and message it would give.
Status checkJoinWalls(const Floor& floor, const Id& wallId, const Id& otherWallId);

// Joins a point onto another point or onto a place on a wall, for a dragged point dropped there. A place on a wall
// is split first, as SplitWallCommand does. The walls of the point then run to the other point instead and the
// point is removed. Those walls take the thickness of the wall they join (joinedThickness of the target), except
// a curved one that the new thickness would bend too tightly, which keeps its own. Rooms that a moved wall now cuts
// in two are split (SplitRoomsByWallCommand). Undo puts the floor back exactly as it was.
// NotFound for an unknown point or wall. InvalidValue when the target is a new point, on another floor, the point
// itself, a wall that ends at the point, or a point a wall of the point already runs to, or when a curved wall
// would no longer be a real arc. AlreadyExists when a wall of the point would then join the same two points as
// another wall. When setMergeWalls(true) was called and the target is a point, the walls now meeting there are
// merged as JoinWallsCommand does, in the same step, if exactly two meet there, one of them was moved and they
// can be joined; otherwise they stay two walls. A MovePointCommand of the same point and the same non zero mergeKey takes this command in, so a
// drag that ends in a join is one undo step.
class JoinPointCommand : public Command {
public:
    JoinPointCommand(Id pointId, WallEnd target, int mergeKey = 0);

    const Id& pointId() const;
    // The point the walls now run to. Empty until apply has succeeded once.
    const Id& targetPointId() const;
    int mergeKey() const;
    // Asks for two straight walls that end up meeting end to end to be merged into one. Off by default.
    void setMergeWalls(bool merge);
    // The wall that remains when two walls were merged by the last apply. Empty when none were.
    Id mergedWallId() const;
    // The rooms made by splitting rooms that a moved wall cuts in two.
    std::vector<Id> newRoomIds() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Points, Walls, Rooms, Openings, Items and Lights.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id pointId_;
    WallEnd target_;
    int mergeKey_;
    Id floorId_;
    Id targetPointId_;
    std::optional<SplitWallCommand> split_;
    std::vector<SplitRoomsByWallCommand> roomSplits_;
    bool mergeWalls_ = false;
    std::optional<JoinWallsCommand> merge_;
    Floor previous_; // the floor before the join, for an exact undo
};

}
