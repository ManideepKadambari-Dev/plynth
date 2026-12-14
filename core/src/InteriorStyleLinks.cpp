#include "InteriorStyleLinks.h"

// The light plan (issue 297) and the room type details (issue 298) are built only when their headers are there.
#if __has_include("plynth/core/LightPlan.h")
#include "plynth/core/LightFixtures.h"
#include "plynth/core/LightPlan.h"
#endif
#if __has_include("plynth/core/ArchDetails.h")
#include "plynth/core/ArchDetails.h"
#endif

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace plynth::detail {

namespace {

#if __has_include("plynth/core/LightPlan.h")

// The fixture a list of swaps turns a fixture into, or the fixture itself when no swap names it.
std::string swapped(const std::vector<InteriorLightSwap>& swaps, const std::string& fixture)
{
    for (const InteriorLightSwap& s : swaps) {
        if (s.from == fixture) return s.to;
    }
    return fixture;
}

// Says whether two fixture types are both known and hang the same way, so one can take the other's place.
bool sameMount(std::string_view a, std::string_view b)
{
    const LightFixtureType* first = findLightFixture(a);
    const LightFixtureType* second = findLightFixture(b);
    return first != nullptr && second != nullptr && first->mount() == second->mount();
}

#endif

#if __has_include("plynth/core/ArchDetails.h")

// The room type details a style gives a room type. Empty when it has no entry for the type.
InteriorRoomDetails detailsFor(const InteriorStyle& style, const std::string& roomType)
{
    for (const InteriorRoomStyle& r : style.rooms) {
        if (r.roomType == roomType) return r.details;
    }
    return {};
}

#endif

}

// Gives the planned lights of a room the look's colour temperature and fixture swaps.
int styleRoomLights(Floor& floor, const Room& room, const InteriorRoomLook& look, const InteriorRoomLook* earlierLook,
                    const InteriorOwner& owner, std::vector<InteriorKept>& kept)
{
#if __has_include("plynth/core/LightPlan.h")
    const LightPlanRule* rule = lightPlanRuleFor(room.type);
    const std::optional<double> ruleKelvin = rule != nullptr ? std::optional<double>(rule->kelvin()) : std::nullopt;
    const std::optional<double> earlierKelvin = earlierLook != nullptr ? earlierLook->light.kelvin : std::nullopt;
    int changed = 0;
    for (LightMarker& light : floor.lights) {
        if (!light.planned || light.room != room.id) continue;
        const LightMarker before = light;
        const bool styleKelvin = !owner.keepHandSet || owner.earlierUnknown || !light.kelvin || light.kelvin == ruleKelvin ||
                                 (earlierKelvin && light.kelvin == earlierKelvin);
        if (styleKelvin) {
            if (look.light.kelvin) {
                light.kelvin = look.light.kelvin;
            } else if (earlierKelvin && light.kelvin == earlierKelvin) {
                light.kelvin = ruleKelvin;
            }
        } else if (look.light.kelvin && light.kelvin != look.light.kelvin) {
            kept.push_back({light.id, "light"});
        }
        if (light.fixture) {
            const std::string target = swapped(look.light.swaps, *light.fixture);
            const LightFixtureType* oldType = findLightFixture(*light.fixture);
            const LightFixtureType* newType = findLightFixture(target);
            if (target != *light.fixture && newType != nullptr && sameMount(*light.fixture, target)) {
                // The beam profile follows the fixture when it was the old fixture's own.
                const std::string oldIes = oldType != nullptr ? std::string(oldType->iesProfile()) : std::string();
                if (!light.ies || *light.ies == oldIes) {
                    light.ies = newType->iesProfile().empty() ? std::nullopt : std::optional<std::string>(std::string(newType->iesProfile()));
                }
                light.kind = newType->kind();
                light.fixture = target;
            }
        }
        if (!(light == before)) ++changed;
    }
    return changed;
#else
    static_cast<void>(floor);
    static_cast<void>(room);
    static_cast<void>(look);
    static_cast<void>(earlierLook);
    static_cast<void>(owner);
    static_cast<void>(kept);
    return 0;
#endif
}

// Sets skirting and cornices on or off for each room type the style or its earlier style names.
void styleRoomTypeDetails(Plan& plan, const InteriorStyle& style, const InteriorOwner& owner, std::vector<InteriorKept>& kept)
{
#if __has_include("plynth/core/ArchDetails.h")
    std::set<std::string> types;
    for (const InteriorRoomStyle& r : style.rooms) types.insert(r.roomType);
    if (owner.earlier != nullptr) {
        for (const InteriorRoomStyle& r : owner.earlier->rooms) types.insert(r.roomType);
    }
    std::vector<RoomTypeTrim>& rules = plan.details.roomTypes;
    for (const std::string& type : types) {
        const InteriorRoomDetails wanted = detailsFor(style, type);
        const InteriorRoomDetails earlier = owner.earlier != nullptr ? detailsFor(*owner.earlier, type) : InteriorRoomDetails{};
        auto entry = std::find_if(rules.begin(), rules.end(), [&](const RoomTypeTrim& t) { return t.roomType == type; });
        RoomTypeTrim next;
        next.roomType = type;
        if (entry != rules.end()) next = *entry;
        bool keptHere = false;
        const std::pair<std::optional<bool> RoomTypeTrim::*, std::optional<bool> InteriorRoomDetails::*> kinds[] = {
            {&RoomTypeTrim::skirting, &InteriorRoomDetails::skirting}, {&RoomTypeTrim::cornice, &InteriorRoomDetails::cornice}};
        for (const auto& [ruleField, styleField] : kinds) {
            const std::optional<bool> current = next.*ruleField;
            const bool byHand = owner.keepHandSet && !owner.earlierUnknown && current &&
                                (owner.earlier == nullptr || current != earlier.*styleField);
            if (byHand) {
                keptHere = keptHere || (wanted.*styleField && wanted.*styleField != current);
                continue;
            }
            if (wanted.*styleField) {
                next.*ruleField = wanted.*styleField;
            } else if (current && current == earlier.*styleField) {
                (next.*ruleField).reset();
            }
        }
        if (keptHere) kept.push_back({type, "details"});
        const bool empty = !next.skirting && !next.cornice;
        if (entry != rules.end()) {
            if (empty) {
                rules.erase(entry);
            } else {
                *entry = next;
            }
        } else if (!empty) {
            rules.push_back(next);
        }
    }
#else
    static_cast<void>(plan);
    static_cast<void>(style);
    static_cast<void>(owner);
    static_cast<void>(kept);
#endif
}

// Says whether the light plan is part of this build.
bool interiorLightsBuilt()
{
#if __has_include("plynth/core/LightPlan.h")
    return true;
#else
    return false;
#endif
}

// Says whether the room type details are part of this build.
bool interiorDetailsBuilt()
{
#if __has_include("plynth/core/ArchDetails.h")
    return true;
#else
    return false;
#endif
}

}
