#include "plynth/core/RoofCoverings.h"

#include "NamedRegistry.h"
#include "commands/CommandSupport.h"

#include <cmath>
#include <utility>

namespace plynth {

namespace {

// The thickness a covering may have, in metres.
constexpr double kMinCoveringThickness = 0.05;
constexpr double kMaxCoveringThickness = 1.0;

// The one registry of roof coverings.
detail::NamedRegistry<RoofCoveringType>& coveringRegistry()
{
    static detail::NamedRegistry<RoofCoveringType> instance;
    return instance;
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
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

// Checks a covering's own values: a well formed type, the thickness, a rounding no more than the thickness, and
// the material's name. An unknown type is allowed here, so a plan from a newer Plynth still opens; the build then
// keeps the plain covering.
Status checkRoofCoveringValues(const RoofCovering& covering, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!detail::isRegistryId(covering.type)) return bad("The roof covering type must be a lower case name.", "type");
    if (!inRange(covering.thickness, kMinCoveringThickness, kMaxCoveringThickness)) {
        return bad("The roof covering thickness must be from 0.05 to 1 metre.", "thickness");
    }
    if (!inRange(covering.rounding, 0.0, covering.thickness)) {
        return bad("The roof covering rounding must be from 0 up to its thickness.", "rounding");
    }
    if (covering.material && !detail::isMaterialName(*covering.material)) {
        return bad("The material \"" + *covering.material + "\" is not a valid name.", "material");
    }
    return {};
}

// Lets the section's covering take over its faces. An unknown covering leaves them as the type built them.
std::vector<RoofFace> applyRoofCovering(const RoofInput& input, std::vector<RoofFace> faces)
{
    if (!input.settings.covering) return faces;
    const RoofCoveringType* type = findRoofCoveringType(input.settings.covering->type);
    if (!type) return faces;
    return type->covering(input, faces);
}

}
