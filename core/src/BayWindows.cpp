#include "plynth/core/BayWindows.h"

#include <utility>

namespace plynth {

// Stub until the bay window stream: no shape is kept yet.
bool registerBayShape(std::unique_ptr<BayShape> shape)
{
    (void)shape;
    return false;
}

BayShapeRegistrar::BayShapeRegistrar(std::unique_ptr<BayShape> shape)
{
    registerBayShape(std::move(shape));
}

const BayShape* findBayShape(std::string_view id)
{
    (void)id;
    return nullptr;
}

std::vector<const BayShape*> allBayShapes()
{
    return {};
}

// Stub until the bay window stream: every bay window is accepted.
Status checkBayWindowValues(const BayWindow& bay, const std::string& path)
{
    (void)bay;
    (void)path;
    return {};
}

Status checkBayWindow(const BayWindow& bay, const Plan& plan, const Floor& floor)
{
    (void)bay;
    (void)plan;
    (void)floor;
    return {};
}

// Stub: an unchanged copy.
Project withBayWindows(const Project& project)
{
    return project;
}

}
