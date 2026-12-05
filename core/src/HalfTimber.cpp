#include "plynth/core/HalfTimber.h"

#include "NamedRegistry.h"
#include "commands/CommandSupport.h"

#include <cmath>
#include <utility>

namespace plynth {

namespace {

constexpr double kEps = 1e-9;
constexpr double kMinTimberSpacing = 0.3;
constexpr double kMaxTimberSpacing = 6.0;
constexpr double kMinTimberMemberWidth = 0.05;
constexpr double kMaxTimberMemberWidth = 0.5;
constexpr double kMaxTimberDepth = 0.2;
constexpr double kMaxTimberBottom = 20.0;

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - kEps && v <= high + kEps;
}

// A refusal naming the field under path, or no place when path is empty.
Status refuse(const std::string& message, const std::string& path, const std::string& field)
{
    return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
}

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

// Checks the framing values by the ranges in HalfTimber.h.
Status checkHalfTimberValues(const HalfTimber& timber, const std::string& path)
{
    if (!detail::isRegistryId(timber.pattern)) {
        return refuse("The half-timber pattern \"" + timber.pattern + "\" is not a valid name.", path, "pattern");
    }
    if (!inRange(timber.spacing, kMinTimberSpacing, kMaxTimberSpacing)) {
        return refuse("The half-timber spacing must be from 0.3 to 6 metres.", path, "spacing");
    }
    if (!inRange(timber.memberWidth, kMinTimberMemberWidth, kMaxTimberMemberWidth)) {
        return refuse("The half-timber member width must be from 0.05 to 0.5 metres.", path, "member_width");
    }
    if (timber.memberWidth * 2.0 > timber.spacing + kEps) {
        return refuse("The half-timber members must be at most half the spacing wide.", path, "member_width");
    }
    if (!inRange(timber.depth, 0.0, kMaxTimberDepth)) {
        return refuse("The half-timber depth must be from 0 to 0.2 metres.", path, "depth");
    }
    if (!inRange(timber.bottom, 0.0, kMaxTimberBottom)) {
        return refuse("The half-timber bottom must be from 0 to 20 metres.", path, "bottom");
    }
    if (timber.top) {
        if (!std::isfinite(*timber.top) || *timber.top > kMaxTimberBottom + kEps) {
            return refuse("The half-timber top must be a number up to 20 metres.", path, "top");
        }
        if (*timber.top < timber.bottom + 2.0 * timber.memberWidth - kEps) {
            return refuse("The half-timber top must be at least two members above its bottom.", path, "top");
        }
    }
    if (timber.material && !detail::isMaterialName(*timber.material)) {
        return refuse("The material \"" + *timber.material + "\" is not a valid name.", path, "material");
    }
    return {};
}

}
