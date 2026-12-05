#include "plynth/core/LogWalls.h"

#include "NamedRegistry.h"

#include <utility>

namespace plynth {

namespace {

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

// Checks the log wall values. Filled in with the log walls themselves.
Status checkLogWallValues(const LogWall& log, const std::string& path)
{
    (void)log;
    (void)path;
    return {};
}

}
