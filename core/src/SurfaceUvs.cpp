#include "plynth/core/SurfaceUvs.h"

#include <utility>

namespace plynth {

// Stub until the texture placement stream: every placement is accepted.
Status checkSurfaceUv(const SurfaceUv& uv, const std::string& path)
{
    (void)uv;
    (void)path;
    return {};
}

SetSurfaceUvCommand::SetSurfaceUvCommand(std::string slot, std::optional<SurfaceUv> placement)
    : slot_(std::move(slot)), placement_(std::move(placement))
{
}

std::string SetSurfaceUvCommand::name() const
{
    return placement_ ? "Place texture" : "Reset texture placement";
}

// Stub until the texture placement stream: changes nothing.
Status SetSurfaceUvCommand::apply(Project& project)
{
    (void)project;
    return {};
}

void SetSurfaceUvCommand::undo(Project& project)
{
    (void)project;
}

unsigned SetSurfaceUvCommand::changes() const
{
    return Change::Content;
}

}
