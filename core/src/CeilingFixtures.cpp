#include "plynth/core/CeilingFixtures.h"

#include "NamedRegistry.h"

#include <utility>

namespace plynth {

namespace {

// The one registry of fixture kinds.
detail::NamedRegistry<FixtureKind>& kindRegistry()
{
    static detail::NamedRegistry<FixtureKind> instance;
    return instance;
}

}

// Adds a kind unless its id is taken or badly formed.
bool registerFixtureKind(std::unique_ptr<FixtureKind> kind)
{
    return kindRegistry().add(std::move(kind));
}

FixtureKindRegistrar::FixtureKindRegistrar(std::unique_ptr<FixtureKind> kind)
{
    registerFixtureKind(std::move(kind));
}

// Finds a kind by its id.
const FixtureKind* findFixtureKind(std::string_view id)
{
    return kindRegistry().find(id);
}

// Lists every kind in order.
std::vector<const FixtureKind*> allFixtureKinds()
{
    return kindRegistry().all();
}

// Checks the fixture set values. Filled in with the fixtures themselves.
Status checkFixtureSetValues(const FixtureSet& set, const std::string& path)
{
    (void)set;
    (void)path;
    return {};
}

// No positions until the layouts are built.
std::vector<PlanXY> fixturePositions(const Floor& floor, const FixtureSet& set)
{
    (void)floor;
    (void)set;
    return {};
}

}
