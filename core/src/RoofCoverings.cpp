#include "plynth/core/RoofCoverings.h"

#include "NamedRegistry.h"

#include <utility>

namespace plynth {

namespace {

// The one registry of roof coverings.
detail::NamedRegistry<RoofCoveringType>& coveringRegistry()
{
    static detail::NamedRegistry<RoofCoveringType> instance;
    return instance;
}

}

// Adds a covering unless its id is taken or badly formed.
bool registerRoofCoveringType(std::unique_ptr<RoofCoveringType> type)
{
    return coveringRegistry().add(std::move(type));
}

RoofCoveringTypeRegistrar::RoofCoveringTypeRegistrar(std::unique_ptr<RoofCoveringType> type)
{
    registerRoofCoveringType(std::move(type));
}

// Finds a covering by its id.
const RoofCoveringType* findRoofCoveringType(std::string_view id)
{
    return coveringRegistry().find(id);
}

// Lists every covering in order.
std::vector<const RoofCoveringType*> allRoofCoveringTypes()
{
    return coveringRegistry().all();
}

// Checks a covering's own values. Filled in with the coverings themselves.
Status checkRoofCoveringValues(const RoofCovering& covering, const std::string& path)
{
    (void)covering;
    (void)path;
    return {};
}

// Gives the faces back as they are until coverings are built.
std::vector<RoofFace> applyRoofCovering(const RoofInput& input, std::vector<RoofFace> faces)
{
    (void)input;
    return faces;
}

}
