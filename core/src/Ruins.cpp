#include "plynth/core/Ruins.h"

namespace plynth {

// Stub until the ruin stream: every ruin is accepted.
Status checkRuin(const Ruin& ruin, const std::string& path)
{
    (void)ruin;
    (void)path;
    return {};
}

// Stub: a floor loses nothing.
RuinFloor ruinFloor(const Project& project, std::size_t floorIndex, const std::vector<double>& levels)
{
    (void)project;
    (void)floorIndex;
    (void)levels;
    return {};
}

// Stub: an unchanged copy.
Project withRuins(const Project& project)
{
    return project;
}

}
