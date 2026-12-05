#include "plynth/core/FalseCeilings.h"

#include "NamedRegistry.h"

#include <utility>

namespace plynth {

namespace {

// The one registry of false ceiling styles.
detail::NamedRegistry<FalseCeilingStyle>& styleRegistry()
{
    static detail::NamedRegistry<FalseCeilingStyle> instance;
    return instance;
}

}

// Adds a style unless its id is taken or badly formed.
bool registerFalseCeilingStyle(std::unique_ptr<FalseCeilingStyle> style)
{
    return styleRegistry().add(std::move(style));
}

FalseCeilingStyleRegistrar::FalseCeilingStyleRegistrar(std::unique_ptr<FalseCeilingStyle> style)
{
    registerFalseCeilingStyle(std::move(style));
}

// Finds a style by its id.
const FalseCeilingStyle* findFalseCeilingStyle(std::string_view id)
{
    return styleRegistry().find(id);
}

// Lists every style in order.
std::vector<const FalseCeilingStyle*> allFalseCeilingStyles()
{
    return styleRegistry().all();
}

// Checks the false ceiling values. Filled in with the false ceilings themselves.
Status checkFalseCeilingValues(const FalseCeiling& ceiling, const std::string& path)
{
    (void)ceiling;
    (void)path;
    return {};
}

}
