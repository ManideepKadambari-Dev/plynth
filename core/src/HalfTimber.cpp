#include "plynth/core/HalfTimber.h"

#include "NamedRegistry.h"

#include <utility>

namespace plynth {

namespace {

// The one registry of half-timber patterns.
detail::NamedRegistry<HalfTimberPattern>& patternRegistry()
{
    static detail::NamedRegistry<HalfTimberPattern> instance;
    return instance;
}

}

// Adds a pattern unless its id is taken or badly formed.
bool registerHalfTimberPattern(std::unique_ptr<HalfTimberPattern> pattern)
{
    return patternRegistry().add(std::move(pattern));
}

HalfTimberPatternRegistrar::HalfTimberPatternRegistrar(std::unique_ptr<HalfTimberPattern> pattern)
{
    registerHalfTimberPattern(std::move(pattern));
}

// Finds a pattern by its id.
const HalfTimberPattern* findHalfTimberPattern(std::string_view id)
{
    return patternRegistry().find(id);
}

// Lists every pattern in order.
std::vector<const HalfTimberPattern*> allHalfTimberPatterns()
{
    return patternRegistry().all();
}

// Checks the framing values. Filled in with the framing itself.
Status checkHalfTimberValues(const HalfTimber& timber, const std::string& path)
{
    (void)timber;
    (void)path;
    return {};
}

}
