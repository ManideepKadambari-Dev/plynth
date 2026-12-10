#pragma once

#include "Plan.h"
#include "Status.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Decals (issue 125): stains, cracks, leaks and dirt laid on walls, floors and ceilings as flat detail.
//
// The decal library is a registry. Each entry is one file in core/src/decals/entries/ with a DecalEntryRegistrar at
// namespace scope, so adding one never means editing existing code. An entry's id is also the id of the library material
// that holds its picture (a base colour map and an opacity map, both drawn for Plynth and shipped in the samples as
// decals/<id>), so a build puts a decal on a surface with the same material path as every other surface: it travels
// through the FBX, the glTF and the Unreal materials with its opacity. A decal id that is not in the registry is allowed:
// it names a material of the user's own library.
//
// Rules place decals by where they belong (under sills, near the ground). They are registry entries too, one file each
// in core/src/decals/rules/.

// The names a decal's picture can have, as the library groups it.
inline constexpr std::string_view kDecalCategories[] = {"stain", "crack", "leak", "dirt"};

class DecalEntry {
public:
    virtual ~DecalEntry() = default;

    // Stable id: the plan's Decal::decal and the library material id, for example "decal_wall_crack".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Wall crack".
    virtual std::string_view name() const = 0;
    // "stain", "crack", "leak" or "dirt".
    virtual std::string_view category() const = 0;
    // The size in metres a new decal of this kind gets.
    virtual double defaultWidth() const = 0;
    virtual double defaultHeight() const = 0;
    // Whether the picture suits a surface.
    virtual bool fits(DecalSurface surface) const = 0;
};

// Adds an entry. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerDecalEntry(std::unique_ptr<DecalEntry> entry);

struct DecalEntryRegistrar {
    explicit DecalEntryRegistrar(std::unique_ptr<DecalEntry> entry);
};

// The entry with this id. Null when there is none.
const DecalEntry* findDecalEntry(std::string_view id);

// Every entry, sorted by category (in the order of kDecalCategories) and then id.
std::vector<const DecalEntry*> allDecalEntries();

// A decal of the registry's entry with its default size on a surface. Its id and place are not set. Empty when the id
// is not in the registry.
std::optional<Decal> newDecalOf(std::string_view id, DecalSurface surface);

// The side of a wall that looks into no room, when the wall has a room on one side only. Empty for a wall between rooms,
// a free standing wall or a loose wall.
std::optional<WallSide> exteriorSide(const Floor& floor, const Wall& wall);

class DecalRule {
public:
    virtual ~DecalRule() = default;

    // Stable id, for example "under_sills".
    virtual std::string_view id() const = 0;
    virtual std::string_view name() const = 0;
    // One plain sentence on where it puts decals.
    virtual std::string_view description() const = 0;
    // The registry entry used when none is named.
    virtual std::string_view defaultDecal() const = 0;
    // The decals of this rule on a floor, without ids, laid out from the entry's size. seed makes the same layout every
    // time: the same plan and seed give the same decals. At most kMaxRuleDecals.
    virtual std::vector<Decal> place(const Floor& floor, const DecalEntry& entry, std::uint32_t seed) const = 0;
};

inline constexpr std::size_t kMaxRuleDecals = 64;

// Adds a rule. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerDecalRule(std::unique_ptr<DecalRule> rule);

struct DecalRuleRegistrar {
    explicit DecalRuleRegistrar(std::unique_ptr<DecalRule> rule);
};

const DecalRule* findDecalRule(std::string_view id);

// Every rule, sorted by id.
std::vector<const DecalRule*> allDecalRules();

}
