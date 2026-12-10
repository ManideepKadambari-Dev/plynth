#include "plynth/core/Decals.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/Selection.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace plynth {

namespace {

struct DecalRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<DecalEntry>> entries;
    std::vector<std::unique_ptr<DecalRule>> rules;
};

// The one registry, made on first use so registrars in any file can use it while the program starts.
DecalRegistry& decalRegistry()
{
    static DecalRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isLowerName(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// The place of a category in kDecalCategories, after the last for one that is not there.
std::size_t categoryRank(std::string_view category)
{
    std::size_t rank = 0;
    for (const std::string_view known : kDecalCategories) {
        if (known == category) return rank;
        ++rank;
    }
    return rank;
}

}

// Adds an entry unless its id is taken or badly formed.
bool registerDecalEntry(std::unique_ptr<DecalEntry> entry)
{
    if (!entry) return false;
    const std::string id(entry->id());
    if (!isLowerName(id)) return false;
    DecalRegistry& r = decalRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.entries) {
        if (existing->id() == id) return false;
    }
    r.entries.push_back(std::move(entry));
    return true;
}

// Adds the entry to the registry when the program starts.
DecalEntryRegistrar::DecalEntryRegistrar(std::unique_ptr<DecalEntry> entry)
{
    registerDecalEntry(std::move(entry));
}

// Finds an entry by its id.
const DecalEntry* findDecalEntry(std::string_view id)
{
    DecalRegistry& r = decalRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& entry : r.entries) {
        if (entry->id() == id) return entry.get();
    }
    return nullptr;
}

// Lists every entry by category, then id.
std::vector<const DecalEntry*> allDecalEntries()
{
    DecalRegistry& r = decalRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const DecalEntry*> out;
    for (const auto& entry : r.entries) out.push_back(entry.get());
    std::sort(out.begin(), out.end(), [](const DecalEntry* a, const DecalEntry* b) {
        const std::size_t ra = categoryRank(a->category());
        const std::size_t rb = categoryRank(b->category());
        return ra != rb ? ra < rb : a->id() < b->id();
    });
    return out;
}

// A decal of an entry at its default size.
std::optional<Decal> newDecalOf(std::string_view id, DecalSurface surface)
{
    const DecalEntry* entry = findDecalEntry(id);
    if (!entry) return std::nullopt;
    Decal decal;
    decal.decal = std::string(entry->id());
    decal.surface = surface;
    decal.width = entry->defaultWidth();
    decal.height = entry->defaultHeight();
    decal.z = surface == DecalSurface::Wall ? std::min(1.0, entry->defaultHeight() / 2.0 + 0.05) : 0.0;
    return decal;
}

// The side of a wall with no room on it, when the other side has one.
std::optional<WallSide> exteriorSide(const Floor& floor, const Wall& wall)
{
    const std::optional<double> outward = wallOutwardBearing(floor, wall, 0.0);
    if (!outward) return std::nullopt;
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return std::nullopt;
    const Vec2 right = rightOf(tangentAlong(curve, curve.length / 2.0));
    double difference = std::fabs(compassBearing(right, 0.0) - *outward);
    if (difference > 180.0) difference = 360.0 - difference;
    return difference < 90.0 ? WallSide::Right : WallSide::Left;
}

// Adds a rule unless its id is taken or badly formed.
bool registerDecalRule(std::unique_ptr<DecalRule> rule)
{
    if (!rule) return false;
    const std::string id(rule->id());
    if (!isLowerName(id)) return false;
    DecalRegistry& r = decalRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.rules) {
        if (existing->id() == id) return false;
    }
    r.rules.push_back(std::move(rule));
    return true;
}

// Adds the rule to the registry when the program starts.
DecalRuleRegistrar::DecalRuleRegistrar(std::unique_ptr<DecalRule> rule)
{
    registerDecalRule(std::move(rule));
}

// Finds a rule by its id.
const DecalRule* findDecalRule(std::string_view id)
{
    DecalRegistry& r = decalRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& rule : r.rules) {
        if (rule->id() == id) return rule.get();
    }
    return nullptr;
}

// Lists every rule by id.
std::vector<const DecalRule*> allDecalRules()
{
    DecalRegistry& r = decalRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const DecalRule*> out;
    for (const auto& rule : r.rules) out.push_back(rule.get());
    std::sort(out.begin(), out.end(), [](const DecalRule* a, const DecalRule* b) { return a->id() < b->id(); });
    return out;
}

}
