#include "plynth/core/LogWalls.h"

#include "NamedRegistry.h"
#include "commands/CommandSupport.h"

#include <cmath>
#include <utility>

namespace plynth {

namespace {

constexpr double kEps = 1e-9;
constexpr double kMinLogSize = 0.1;
constexpr double kMaxLogSize = 0.6;
constexpr double kMaxLogOverhang = 1.0;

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

// The one registry of log profiles.
detail::NamedRegistry<LogProfile>& profileRegistry()
{
    static detail::NamedRegistry<LogProfile> instance;
    return instance;
}

// The one registry of log notches.
detail::NamedRegistry<LogNotch>& notchRegistry()
{
    static detail::NamedRegistry<LogNotch> instance;
    return instance;
}

}

// Adds a profile unless its id is taken or badly formed.
bool registerLogProfile(std::unique_ptr<LogProfile> profile)
{
    return profileRegistry().add(std::move(profile));
}

// Adds a notch unless its id is taken or badly formed.
bool registerLogNotch(std::unique_ptr<LogNotch> notch)
{
    return notchRegistry().add(std::move(notch));
}

LogProfileRegistrar::LogProfileRegistrar(std::unique_ptr<LogProfile> profile)
{
    registerLogProfile(std::move(profile));
}

LogNotchRegistrar::LogNotchRegistrar(std::unique_ptr<LogNotch> notch)
{
    registerLogNotch(std::move(notch));
}

// Finds a profile by its id.
const LogProfile* findLogProfile(std::string_view id)
{
    return profileRegistry().find(id);
}

// Finds a notch by its id.
const LogNotch* findLogNotch(std::string_view id)
{
    return notchRegistry().find(id);
}

// Lists every profile in order.
std::vector<const LogProfile*> allLogProfiles()
{
    return profileRegistry().all();
}

// Lists every notch in order.
std::vector<const LogNotch*> allLogNotches()
{
    return notchRegistry().all();
}

// Checks the log wall values by the ranges in LogWalls.h.
Status checkLogWallValues(const LogWall& log, const std::string& path)
{
    if (!detail::isRegistryId(log.profile)) {
        return refuse("The log profile \"" + log.profile + "\" is not a valid name.", path, "profile");
    }
    if (!inRange(log.size, kMinLogSize, kMaxLogSize)) {
        return refuse("The log size must be from 0.1 to 0.6 metres.", path, "size");
    }
    if (!inRange(log.overhang, 0.0, kMaxLogOverhang)) {
        return refuse("The log overhang must be from 0 to 1 metre.", path, "overhang");
    }
    if (!detail::isRegistryId(log.notch)) {
        return refuse("The log notch \"" + log.notch + "\" is not a valid name.", path, "notch");
    }
    if (log.material && !detail::isMaterialName(*log.material)) {
        return refuse("The material \"" + *log.material + "\" is not a valid name.", path, "material");
    }
    return {};
}

}
