#include "plynth/core/RoundTowers.h"

#include <utility>

namespace plynth {

// Stub until the round tower stream: every tower is accepted.
Status checkRoundTower(const RoundTower& tower, const Plan& plan)
{
    (void)tower;
    (void)plan;
    return {};
}

AddRoundTowerCommand::AddRoundTowerCommand(RoundTower tower) : tower_(std::move(tower)) {}

std::string AddRoundTowerCommand::name() const
{
    return "Add round tower";
}

// Stub until the round tower stream: changes nothing.
Status AddRoundTowerCommand::apply(Project& project)
{
    (void)project;
    return {};
}

void AddRoundTowerCommand::undo(Project& project)
{
    (void)project;
}

unsigned AddRoundTowerCommand::changes() const
{
    return Change::Points | Change::Walls | Change::Rooms | Change::Floors;
}

}
