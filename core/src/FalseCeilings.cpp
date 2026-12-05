#include "plynth/core/FalseCeilings.h"

#include "NamedRegistry.h"
#include "ceilings/CeilingShapes.h"
#include "commands/CommandSupport.h"

#include <cmath>
#include <utility>

namespace plynth {

namespace {

// The one registry of false ceiling styles.
detail::NamedRegistry<FalseCeilingStyle>& styleRegistry()
{
    static detail::NamedRegistry<FalseCeilingStyle> instance;
    return instance;
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool within(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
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

// Checks each value of a false ceiling against the rules of plan.json. A style that is not registered is allowed
// here: the build reports it and builds a flat one.
Status checkFalseCeilingValues(const FalseCeiling& ceiling, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!detail::isRegistryId(ceiling.style)) return bad("The false ceiling style must be a lower case name.", "style");
    if (!std::isfinite(ceiling.drop) || ceiling.drop <= 0.0 || ceiling.drop > ceilings::kMaxDrop + 1e-9) {
        return bad("The false ceiling drop must be above 0 and at most 2 metres.", "drop");
    }
    if (!within(ceiling.border, 0.0, ceilings::kMaxBorder)) return bad("The false ceiling border must be from 0 to 10 metres.", "border");
    if (!within(ceiling.step, 0.0, ceilings::kMaxStep)) return bad("The false ceiling step must be from 0 to 1 metre.", "step");
    const FalseCeilingStyle* style = findFalseCeilingStyle(ceiling.style);
    if (style && style->usesStep() && ceiling.step + ceilings::kBoardThickness > ceiling.drop + 1e-9) {
        return bad("The false ceiling step must leave its middle below the ceiling: at most the drop less 0.02 metres.", "step");
    }
    if (!within(ceiling.cofferSize, ceilings::kMinCofferSize, ceilings::kMaxCofferSize)) {
        return bad("The false ceiling coffer size must be from 0.3 to 10 metres.", "coffer_size");
    }
    if (ceiling.material && !detail::isMaterialName(*ceiling.material)) {
        return bad("The material \"" + *ceiling.material + "\" is not a valid name.", "material");
    }
    return {};
}

}
