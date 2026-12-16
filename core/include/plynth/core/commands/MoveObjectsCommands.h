#pragma once

#include "../Command.h"
#include "../Geometry.h"
#include "../PlanObjects.h"

#include <memory>
#include <span>
#include <vector>

namespace plynth {

struct MoveBuild {
    Status status;
    std::unique_ptr<Command> command; // named "Move", null on error
    std::vector<ObjectRef> moved;
};

// Moves the named objects of one floor, and site objects, by offset metres as one undo step (issue 304). A wall moves
// its points and a room the points of its walls; a point moves once however many listed objects use it, and other
// walls on a moved point follow it. An opening, slat screen, awning, bay window, cladding zone or wall item whose wall
// does not move slides along that wall by the part of offset that runs along it, kept on the wall; with its wall it
// keeps its place on it. An item standing on a moved item stays on it. Everything else moves by offset; rooms of items
// and lights are found again. If the result breaks a rule (checkPlan, an opening that no longer fits) the command
// refuses and the plan is unchanged. InvalidValue for an empty list or ids on two floors, NotFound for an id that is
// no plan object.
MoveBuild makeMoveCommand(const Plan& plan, std::span<const Id> ids, Vec2 offset);

}
