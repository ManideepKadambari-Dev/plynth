#pragma once

#include "Build.h"
#include "Plan.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// One material slot per part in every export (issue 70). The build keeps its shared slots (MaterialSlots.h:
// Living_Wall, Exterior_Wall and so on), so building.blend, building.fbx and the 3D preview are unchanged. The
// export (both profiles) gives every wall face and every other building part its own slot, named after plan ids
// so the name stays the same from one build to the next. Each part slot shows the material of the shared slot
// it came from (its base), so nothing looks different until a user puts their own material on it in the engine.
// Items, generator items, lights and kit pieces keep their own slots.
//
// Names (letters, digits and "_"; ids with other characters get "_" for them):
//   a wall face, one per wall and side            Wall_<wall>_Left, Wall_<wall>_Right
//     Left and Right are seen walking from the wall's start point to its end. End faces go to the side of the
//     same wall whose faces look into the same room, else to Left. Reveals go where their face attributes say,
//     by the same rule.
//   wall tops and bottoms of a floor              WallTop_<floor>
//   a door or window threshold                    Threshold_<opening>
//   a door or window fill part                    <Base>_<opening>: Door_o3, Frame_o3, Glass_o3, Handle_o3
//   a room's floor and ceiling                    Floor_<room>, Ceiling_<room>
//   a slab                                        SlabEdge_<floor>, StairWell_<floor>, SlabSoffit_<floor>
//   a stair, railing or guard                     Stair_<stair>, Railing_<id>, Guard_<stair>
//                                                 (an asset stair keeps its asset's own slots, like an item, and
//                                                 gets no Stair_<stair>)
//   a roof section, each covering plane           Roof_<floor>_<NN>_<PP>  (NN the roof index, PP the plane:
//                                                 the covering face's place among the section's covering faces)
//   a roof section, other parts                   Fascia_<floor>_<NN>, RoofSoffit_<floor>_<NN>,
//                                                 Gable_<floor>_<NN>, Glazing_<floor>_<NN>
//   trim of a floor                               <Kind>_<floor>: Skirting_f1, Cornice_f1, Casing_f1, Sill_f1
//   a build part (deck, canopy, site, light strip) <Base>_<object>, for example Deck_f1_d1_Deck
//   a catalog asset put on a part (PartAssets.h)  none: it keeps the asset's own slots, like an item
// <Base> is the shared slot name without its material ending (slotNameWithMaterial), so changing a material in
// Plynth never renames a part slot. A name that another slot of the export already has (case ignored) gets _2,
// _3 and so on.
// Fallbacks for a building.blend whose faces lack the newer attributes: thresholds without an opening go to
// Threshold_<floor>, roof faces without a face index to Roof_<floor>_<NN>.

// What a part slot stands for, for the app's list, the CLI and the materials file.
enum class PartKind {
    WallFace,   // "wall_face"
    WallTop,    // "wall_top"
    Threshold,  // "threshold"
    Fill,       // "fill"
    RoomFloor,  // "room_floor"
    RoomCeiling,// "room_ceiling"
    Slab,       // "slab"
    Stair,      // "stair"
    Railing,    // "railing"
    Roof,       // "roof"
    Trim,       // "trim"
    BuildPart,  // "build_part"
};

std::string_view partKindName(PartKind kind);
std::optional<PartKind> partKindFromName(std::string_view name);

// Which faces of a built object a part slot takes. Empty fields do not narrow. The worker tries, for each face,
// the entries of its object in this order: wall and side (or top) from the face attributes plynth_wall,
// plynth_side; opening from plynth_opening; roofFace from plynth_roof_face; then slot (the face's shared slot);
// then an entry with no match fields, which takes the whole object. A face no entry takes keeps its shared slot.
struct PartMatch {
    Id wall;
    std::optional<WallSide> side;
    bool top = false;               // wall tops and bottoms
    Id opening;                     // thresholds
    std::optional<int> roofFace;    // index into the roof entry's faces list of the build job
    std::string slot;               // the shared slot name, as in building.blend

    bool operator==(const PartMatch&) const = default;
};

struct PartSlot {
    std::string name;        // for example "Wall_w3_Left"
    PartKind kind = PartKind::WallFace;
    std::string object;      // the built object name, for example "f1_Walls"
    PartMatch match;
    Id floor;
    Id planId;               // the wall, opening, room, stair, railing or floor it belongs to
    std::string label;       // plain words for people, for example "Wall w3, left side, facing Kitchen r3"

    bool operator==(const PartSlot&) const = default;
};

// The part slots of a built project: from the plan of the last successful build (build/built-plan.json) and
// build/materials.json (its objects and their shared slots), in object order and then name order. Objects that
// keep their own slots get no entry. The same plan and materials always give the same list.
std::vector<PartSlot> partSlots(const Plan& builtPlan, const std::vector<BuiltMaterial>& materials,
                                const std::vector<BuiltObjectSlots>& objects);

// What a build made that the part slots are worked out from, saved as build/part-slots.json: every slot with the material
// or neutral surface it shows, and every object with its slots. Only name, material and surface of a material are kept.
struct BuiltSlots {
    std::vector<BuiltMaterial> materials;
    std::vector<BuiltObjectSlots> objects;
};

inline constexpr std::string_view kBuiltSlotsFileName = "part-slots.json";
inline constexpr std::string_view kBuiltSlotsFormat = "plynth-built-slots";
inline constexpr int kBuiltSlotsVersion = 1;

// Writes build/part-slots.json of a project through a temporary file. CannotWrite.
Status writeBuiltSlots(const std::filesystem::path& projectFolder, const BuiltSlots& slots);

// Reads it back. Empty when there is none or it cannot be read.
std::optional<BuiltSlots> readBuiltSlots(const std::filesystem::path& projectFolder);

// The part slots a build of this plan can place textures on (SurfaceUvs.h): partSlots of the plan with the
// objects of the last build in projectFolder (build/part-slots.json, or build/materials.json of a build made before
// 0.7.0, when there is one) and the objects every build of the plan makes whatever their materials (the walls, thresholds, room floors and ceilings, stairs, roof
// sections and trim of each floor). A slot that needs the material slots of an object the last build did not make
// (a slab part, a fill part, a deck) is missing until that object has been built once.
std::vector<PartSlot> buildPartSlots(const Plan& plan, const std::filesystem::path& projectFolder);

// A text with every character other than a letter, digit or "_" turned into "_", as part slot names use ids.
std::string plainSlotName(std::string_view text);

// The match of one part slot as the job writes it: {"wall", "side", "top", "opening", "roof_face", "slot"}, with
// the fields that are set and nothing else.
Json partMatchToJob(const PartMatch& match);

// The export job's "part_slots" list (ExportJob.h):
//   [{"name", "object", "match": {"wall", "side", "top", "opening", "roof_face", "slot"}}]
// with the match fields that are set and nothing else.
Json partSlotsToJob(const std::vector<PartSlot>& partSlots);

// What an export says of each part slot it made (the report's "part_slots"): the slot, its shared
// slot and the object. Only slots that got at least one face are listed.
struct UsedPartSlot {
    std::string name;
    std::string base;   // the shared slot name whose material it shows
    std::string object; // the exported object that holds it
    std::string label;  // plain words from the PartSlot; empty in older reports

    bool operator==(const UsedPartSlot&) const = default;
};

}
