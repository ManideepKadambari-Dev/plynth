#pragma once

#include "Command.h"
#include "Plan.h"
#include "Status.h"

#include <string>
#include <vector>

namespace plynth {

// Round towers (issue 109, plan 0.4.1). A tower adds no keys to the plan: AddRoundTowerCommand makes the points,
// the bulged walls and a room on each floor of the range, as one undo step, and the build treats them as the
// ordinary curved walls they are. The tower itself is shell; openings on it swap through Opening::frame as before.
// A tower is arcs walls round a circle (at least 2, so each wall is an arc that is at most a half circle).

inline constexpr double kMinTowerRadius = 0.5; // metres
inline constexpr double kMaxTowerRadius = 50.0;
inline constexpr int kMinTowerArcs = 2;
inline constexpr int kMaxTowerArcs = 16;

struct RoundTower {
    PlanXY centre;
    double radius = 3.0;
    double thickness = kDefaultWallThickness;
    int arcs = 4;
    Id fromFloor;
    Id toFloor;

    bool operator==(const RoundTower&) const = default;
};

// Checks a tower against a plan: finite centre, radius, thickness and arcs in range, both floors in the plan with
// fromFloor not above toFloor. InvalidValue or NotFound with one plain sentence.
Status checkRoundTower(const RoundTower& tower, const Plan& plan);

// Adds a round tower: on every floor of its range one point per arc, one bulged wall per arc and a room that lists
// them. Ids are new and the same on redo. NotFound for an unknown floor, and whatever checkRoundTower refuses.
class AddRoundTowerCommand : public Command {
public:
    explicit AddRoundTowerCommand(RoundTower tower);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    RoundTower tower_;
    std::vector<Floor> previous_; // the floors of the range as they were
};

}
