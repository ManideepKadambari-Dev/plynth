#pragma once

#include "Choices.h"
#include "Geometry.h"
#include "Plan.h"
#include "Status.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Furnishing a room in one step: a preset such as "bedroom" lists slots (a bed, a wardrobe, a desk with its
// chair), and planFurnishing fills them with assets of the library that fit the room: inside its floor area, clear
// of walls, doors, windows and each other, with free space in front where the slot asks for it. The result is
// ordinary items (Item), placed by FurnishRoomCommand (commands/FurnishCommands.h) as one undo step, each one
// editable like any other item.
//
// Presets are registry entries: a built-in preset is one file in core/src/furnish/presets/ with a
// FurnishPresetRegistrar at namespace scope, so adding one never means editing existing code.
//
// The built-in presets (sort key in brackets), and the room type each suits:
//   bedroom     (10)  bedroom: bed on the longest wall, wardrobe in a corner, a desk and its chair in a big room
//   living_room (20)  living: TV on the longest wall, sofa facing it, coffee table, armchair and shelf in a big room
//   kitchen     (30)  kitchen: a row of kitchen units on the longest wall, a fridge in a corner, a table and two
//                     chairs in a big room
//   office      (40)  office: desk away from the door with its chair, a shelf and a cabinet
//
// Placement rules: items stand on the floor (z 0) with their back on a wall face (slots on a wall) or placed
// relative to another slot's item. Only assets that are measured and in the categories the slot lists are used. The
// same seed always gives the same result; seed 0 takes the first fitting asset of each slot by id, other seeds
// start the choice at another asset.

// Where a slot goes.
//   Wall     back against a wall face of the room, front into the room
//   Corner   as Wall, and touching a second wall as well
//   InFront  in front of the first item of slot `target`, facing it; the second item of a slot with a count goes
//            behind it instead
//   Beside   next to the item of slot `target`, back to the same wall, the first to its right, the second to its left
//   Centre   in the middle of the room
enum class FurnishWhere { Wall, Corner, InFront, Beside, Centre };

// How a Wall or Corner slot chooses between the places that fit.
//   Longest      the longest wall
//   FarFromDoor  the place furthest from every door
//   Packed       the place next to the slot's previous item, or the start of the longest wall for the first
enum class FurnishPrefer { Longest, FarFromDoor, Packed };

struct FurnishSlot {
    std::string id;                      // for example "bed"
    std::vector<std::string> categories; // catalog categories, any one matches
    FurnishWhere where = FurnishWhere::Wall;
    FurnishPrefer prefer = FurnishPrefer::Longest;
    std::string target;                  // the slot an InFront or Beside slot goes by
    int count = 1;
    bool required = true;                // a missing item of a required slot is reported as skipped
    bool centred = false;                // Wall: prefer the middle of the wall
    double frontClearance = 0.5;         // free floor in front, metres
    double sideClearance = 0.0;          // free floor on each side, metres
    double gap = 0.05;                   // InFront and Beside: space to the target's item
    double minRoomArea = 0.0;            // the slot is left out of a smaller room, square metres
    double maxWidth = 0.0;               // assets wider than this are not used, 0 for no limit
};

class FurnishPreset {
public:
    virtual ~FurnishPreset() = default;

    // Stable id, for example "bedroom". Lower case letters, digits and "_".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Bedroom".
    virtual std::string_view name() const = 0;
    // The room type this preset suits, for example "bedroom", used when a room is furnished without naming one.
    virtual std::string_view roomType() const = 0;
    virtual int sortKey() const = 0;
    // The slots, in the order they are filled: a slot comes after the one it targets.
    virtual std::vector<FurnishSlot> fillSlots() const = 0;
};

// Adds a preset to the registry. Returns false and drops it when its id is taken or not a well formed lower case
// name.
bool registerFurnishPreset(std::unique_ptr<FurnishPreset> preset);

// Registers a preset while the program starts, from namespace scope in its file.
struct FurnishPresetRegistrar {
    explicit FurnishPresetRegistrar(std::unique_ptr<FurnishPreset> preset);
};

// The preset with this id. Null when there is none.
const FurnishPreset* findFurnishPreset(std::string_view id);

// The first preset that suits a room type. Null when none does.
const FurnishPreset* furnishPresetForRoomType(std::string_view roomType);

// Every registered preset, sorted by sortKey and then id.
std::vector<const FurnishPreset*> allFurnishPresets();

// The free space kept in front of a door, in metres from the wall face: the door's width, at least this much.
inline constexpr double kDoorClearance = 0.9;
// The free space kept in front of a window for anything taller than its sill, in metres from the wall face.
inline constexpr double kWindowClearance = 0.4;

// One item the planner chose, with the slot it fills.
struct FurnishedItem {
    std::string slot;
    Item item; // id empty, room set, z 0, size from the library

    bool operator==(const FurnishedItem&) const = default;
};

// A slot, or one of its items, that could not be placed, and why in one plain sentence.
struct FurnishSkip {
    std::string slot;
    std::string reason;

    bool operator==(const FurnishSkip&) const = default;
};

struct FurnishPlan {
    Status status; // NotFound for a room that is not on the floor, InvalidValue for a room whose walls do not close
    std::vector<FurnishedItem> items;
    std::vector<FurnishSkip> skipped;
};

// The order assets are tried in beyond the usual one (issue 300, InteriorStyles.h furnishPreferenceFor). first: these
// ids before every other asset, in this order. fallback: these ids after the assets tagged with the room's interior
// style and before the rest, in this order. Ids the library does not have are passed over. Both empty: the usual order.
struct FurnishPreference {
    std::vector<std::string> first;
    std::vector<std::string> fallback;

    bool operator==(const FurnishPreference&) const = default;
};

// Works out the items a preset puts in a room. assets are the library's choices (Choices.h), tried in id order with
// those tagged with the room's interior style first, or in the order preference gives. Another seed starts the choice
// at another asset among the first group (the preferred and tagged ones) when there is one, else among all.
// The room's existing items stay where they are and are kept clear of, like walls. Never changes the floor.
FurnishPlan planFurnishing(const Floor& floor, const Room& room, const FurnishPreset& preset,
                           const std::vector<AssetChoice>& assets, std::uint32_t seed = 0,
                           const FurnishPreference& preference = {});

}
