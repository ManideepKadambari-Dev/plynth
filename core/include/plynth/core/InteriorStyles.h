#pragma once

#include "Choices.h"
#include "Furnish.h"
#include "Project.h"
#include "Plan.h"
#include "Status.h"
#include "Styles.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

// Interior styles (issues 156 and 157, plan 0.4.3): one choice that sets the inside look of a room or of the whole
// building. A style writes concrete values into the rooms (floor, wall and ceiling materials, a false ceiling, fixture
// sets made from its templates) and keeps its id in Room::interiorStyle, so furnishing (Furnish.h) picks
// assets tagged with that id first (assetsForStyle). Applied to the whole building it also sets the trim, the look
// extras (weathering and ruin amount), the window fill and Plan::interiorStyle. ApplyInteriorStyleCommand
// (commands/InteriorStyleCommands.h) does it as one undo step.
//
// A style is one file, <id>.interior.json, in the format of schema/interior-style.schema.json:
//   {"format": "plynth-interior", "version": 1, "id": "luxury", "name": "Luxury", "description": "...",
//    "materials": {"floor": "oak_planks", "wall": "white_paint", "ceiling": "white_paint"},
//    "false_ceiling": {"style": "cove", "drop": 0.3}, "fixtures": [{"kind": "downlight", "layout": "grid",
//    "spacing": 1.2}], "trim": {...}, "light_level": 1.0, "weathering": 0.0, "ruin": 0.0, "window_fill": null}
// A file may still carry "dressing_tags" from before 0.6.0, when set dressing was removed; it is read and ignored.
// The presets that ship with Plynth are in samples/styles/interiors/, the user's own in the library's
// styles/interiors/ folder. Every style is a file there, so adding one needs no code.
//
// Version 2 (issue 300) adds a style's light, furniture and its room types:
//   "light": {"kelvin": 2700, "swaps": {"downlight": "ceiling_light"}},
//   "furniture": ["oak_sofa", "oak_table"],
//   "rooms": {"bathroom": {"materials": {...}, "details": {"skirting": false, "cornice": false},
//             "light": {...}, "furniture": [...]}}
// A room type entry sets values over the style's own for the rooms of that type (interiorRoomLook). The light goes on
// the planned lights of the light plan (LightPlan.h): their colour temperature, and a swap of one fixture type for
// another of the same mount. The details turn skirting and cornices on or off for the room type (ArchDetails.h).
// The furniture names library assets that furnishing tries first, before assets tagged with the style and Plynth's own
// sample items (furnishPreferenceFor). A version 1 file reads with none of these; every file is written as version 2.
// schema/interior-style.v1.schema.json keeps the old form.

inline constexpr std::string_view kInteriorStyleFormatName = "plynth-interior";
inline constexpr int kInteriorStyleFormatVersion = 2;
inline constexpr int kOldestInteriorStyleFormatVersion = 1;
// The colour temperatures a style may give, in kelvin (the light plan's own range).
inline constexpr double kMinInteriorKelvin = 1000.0;
inline constexpr double kMaxInteriorKelvin = 12000.0;
inline constexpr std::size_t kMaxInteriorFurniture = 64;
inline constexpr std::string_view kInteriorStyleFileSuffix = ".interior.json";
inline constexpr std::string_view kLibraryInteriorStylesFolder = "styles/interiors";

// A fixture set a style puts in each room it is applied to.
struct InteriorFixtureTemplate {
    std::string kind = "downlight";
    std::string layout = "grid";
    double spacing = 1.2;

    bool operator==(const InteriorFixtureTemplate&) const = default;
};

// One fixture type of the light plan turned into another (LightFixtures.h ids). Only made when both are known and hang
// the same way (their mount), so the light's height still fits.
struct InteriorLightSwap {
    std::string from;
    std::string to;

    bool operator==(const InteriorLightSwap&) const = default;
};

// What a style does to the planned lights of a room: their colour temperature and fixture swaps, each from once.
struct InteriorLight {
    std::optional<double> kelvin;
    std::vector<InteriorLightSwap> swaps;

    bool operator==(const InteriorLight&) const = default;
};

// Skirting and cornices on or off in the rooms of a room type (the room type rules of ArchDetails.h). Empty leaves
// the rule as it is.
struct InteriorRoomDetails {
    std::optional<bool> skirting;
    std::optional<bool> cornice;

    bool operator==(const InteriorRoomDetails&) const = default;
};

// What a style sets for the rooms of one room type, over the style's own values. Each value left out takes the
// style's; a light swap replaces the style's swap from the same fixture; a furniture list that is not empty replaces
// the style's.
struct InteriorRoomStyle {
    std::string roomType;
    std::optional<std::string> floorMaterial;
    std::optional<std::string> wallMaterial;
    std::optional<std::string> ceilingMaterial;
    InteriorRoomDetails details;
    InteriorLight light;
    std::vector<std::string> furniture;

    bool operator==(const InteriorRoomStyle&) const = default;
};

struct InteriorStyle {
    std::string id; // lower case letters, digits and "_", starting with a letter, at most 64
    std::string name;
    std::string description;
    std::optional<std::string> floorMaterial;
    std::optional<std::string> wallMaterial;
    std::optional<std::string> ceilingMaterial;
    std::optional<FalseCeiling> falseCeiling;
    std::vector<InteriorFixtureTemplate> fixtures;
    std::vector<StyleTrimEntry> trim;          // whole building only, as in Style
    std::optional<double> lightLevel;          // a share of the usual light, 1 is as it is
    std::optional<double> weathering;          // whole building only: the look's weathering amount
    std::optional<double> ruin;                // whole building only: the ruin amount, 0 none
    std::optional<std::string> windowFill;     // whole building only: an opening fill, for example "boarded"
    // Version 2 (issue 300).
    InteriorLight light;                       // "light"
    std::vector<std::string> furniture;        // "furniture": library asset ids furnishing tries first
    std::vector<InteriorRoomStyle> rooms;      // "rooms": by room type, sorted by room type, each once

    bool operator==(const InteriorStyle&) const = default;
};

// What a style gives one room: the style's values with the entry of the room's type over them.
struct InteriorRoomLook {
    std::optional<std::string> floorMaterial;
    std::optional<std::string> wallMaterial;
    std::optional<std::string> ceilingMaterial;
    InteriorRoomDetails details;
    InteriorLight light;
    std::vector<std::string> furniture;

    bool operator==(const InteriorRoomLook&) const = default;
};

// The look a style gives the rooms of a room type. A room without a type, or of a type the style has no entry for,
// gets the style's own values.
InteriorRoomLook interiorRoomLook(const InteriorStyle& style, const std::optional<std::string>& roomType);

// Checks the style's own values: id, name and description, names well formed, numbers finite and in range. Registries
// are not asked. InvalidValue naming the field.
Status checkInteriorStyle(const InteriorStyle& style);

// The file name of a style, <id>.interior.json.
std::string interiorStyleFileName(std::string_view id);

// The file text of a style, indented with two spaces and ending in a new line.
std::string interiorStyleToJson(const InteriorStyle& style);

struct InteriorStyleParse {
    Status status; // BadFile with where set to a JSON pointer
    InteriorStyle style;
};

// Reads the text of a style file. Refuses text that is not JSON, a wrong format name or version, a field that is not
// part of the format and anything checkInteriorStyle refuses.
InteriorStyleParse parseInteriorStyle(std::string_view text);

// Reads and checks one style file. CannotRead when it cannot be opened.
InteriorStyleParse readInteriorStyleFile(const std::filesystem::path& file);

// One style found in a folder, and whether it ships with Plynth.
struct InteriorStyleEntry {
    InteriorStyle style;
    bool sample = false;

    bool operator==(const InteriorStyleEntry&) const = default;
};

struct InteriorStyleList {
    std::vector<InteriorStyleEntry> styles;               // the samples first, then the user's, each by id
    std::vector<std::pair<std::string, Status>> refused;  // file names that were bad or used a taken id
};

// Every style: the files ending in kInteriorStyleFileSuffix in the samples folder, then in the user's folder. Either
// may be empty or missing.
InteriorStyleList listInteriorStyles(const std::filesystem::path& samplesFolder, const std::filesystem::path& userFolder);

// The style with this id in a list. Null when there is none.
const InteriorStyle* findInteriorStyle(const InteriorStyleList& list, std::string_view id);

// The samples folder of interior styles for the samples styles folder (sampleStylesFolder in Library.h):
// <styles>/interiors.
std::filesystem::path sampleInteriorStylesFolder(const std::filesystem::path& samplesStylesFolder);

// The folder the user's interior styles live in for a library root: <root>/styles/interiors.
std::filesystem::path libraryInteriorStylesFolder(const std::filesystem::path& libraryRoot);

// Saves a style as a file in the user's folder, making the folder when needed. AlreadyExists when the id belongs to a
// sample style, or to a user style and overwrite is false. InvalidValue from checkInteriorStyle, CannotWrite.
Status saveUserInteriorStyle(const std::filesystem::path& userFolder, const std::filesystem::path& samplesFolder,
                             const InteriorStyle& style, bool overwrite = false);

// The assets furnishing may choose from for a style: the ones tagged with the style id first, in their order, then the
// rest. All of them, in their order, when none is tagged with it or the style id is empty.
std::vector<AssetChoice> assetsForStyle(const std::vector<AssetChoice>& choices, std::string_view styleId);

// Where a style goes and how. room: that room. floor: every room of that floor. Both empty: every room and the
// building (the trim, the weathering and ruin amounts, the window fill, the room type details and Plan::interiorStyle).
// keepHandSet keeps every value the user set by hand (see applyInteriorStyle); false puts the style on everything, as
// before issue 300. earlier are styles the rooms may carry already (Room::interiorStyle), to tell the values an earlier
// style set from the ones the user set; the style being applied is always known. furnish fills every room of the scope
// that has no item yet with the furniture of its room type's furnishing preset (Furnish.h), choosing from assets in
// the order furnishPreferenceFor gives; plynthItems are the ids of Plynth's own items (plynthItemIds).
struct InteriorApplyOptions {
    std::optional<Id> floor;
    std::optional<Id> room;
    bool keepHandSet = true;
    std::vector<InteriorStyle> earlier;
    bool furnish = false;
    std::vector<AssetChoice> assets;
    std::vector<std::string> plynthItems;
};

// A value the style left alone because the user set it by hand. what is one of "floor_material", "wall_material",
// "ceiling_material", "false_ceiling", "fixtures", "light", "details". id is the room, or the light for "light", or
// the room type for "details".
struct InteriorKept {
    Id id;
    std::string what;

    bool operator==(const InteriorKept&) const = default;
};

// What applying a style did beyond the values it set.
struct InteriorApplyReport {
    std::vector<Id> rooms;              // the rooms styled, in plan order
    std::vector<InteriorKept> kept;     // values kept as the user set them
    int lightsChanged = 0;              // planned lights given a new colour temperature or fixture
    std::vector<Id> furnished;          // the rooms that got furniture
    int itemsPlaced = 0;

    bool operator==(const InteriorApplyReport&) const = default;
};

// Puts a style on a scope as one whole: either everything is changed or the project is left as it was. Each room gets
// its look (interiorRoomLook): the materials, the style's false ceiling (none when the style has none) and new fixture
// sets from its templates, the light on its planned lights, and Room::interiorStyle becomes the style id. An asset
// swapped onto the room's false ceiling or onto a set of the same kind is kept.
// With keepHandSet a value stays as it is when the user set it by hand: when it is set and differs from what the
// room's earlier style gave it (the style named by Room::interiorStyle, looked up in options.earlier and the style
// itself). A room with no earlier style keeps every value it has; a room whose earlier style is not known takes the
// style on every value. Fixture sets of a kind the user added by hand stay, and the style adds none of that kind. A
// planned light keeps a colour temperature that is neither empty, the light plan rule's own, nor the earlier style's;
// its fixture is swapped by the look's swaps from the fixture it has now. Lights the user placed are never changed.
// Room type details keep a rule the plan has that the plan's earlier building style did not give.
// NotFound for an unknown room, floor or trim profile, InvalidValue from checkInteriorStyle and the checks of the
// result. report, when given, is filled on success.
Status applyInteriorStyle(Project& project, const InteriorStyle& style, const InteriorApplyOptions& options,
                          InteriorApplyReport* report = nullptr);

// The style on one room, or on every room and the building when room is empty, keeping values set by hand.
Status applyInteriorStyle(Project& project, const InteriorStyle& style, const std::optional<Id>& room);

// The order furnishing tries assets in for a room of a style (FurnishPreference, Furnish.h): first the look's
// furniture, then (by furnishing itself) the assets tagged with the style id, then Plynth's own items, then the rest.
FurnishPreference furnishPreferenceFor(const InteriorRoomLook& look, const std::vector<std::string>& plynthItems);

// The ids of Plynth's own items: the sample assets of samples.json beside the sample styles (Samples.h), which every
// library gets. Empty when the samples cannot be found.
std::vector<std::string> plynthItemIds();

// A style made from what a room uses now: its materials, false ceiling and fixture sets. With no room, the first room
// of the plan that has any of these, and the building's trim, weathering, ruin amount and the fill shared by every
// window. The id, name and description are given by the caller and checked by checkInteriorStyle.
InteriorStyle interiorStyleFromProject(const Project& project, const std::optional<Id>& room, std::string id,
                                       std::string name, std::string description);

// The interior styles that ship with Plynth: the files in sampleInteriorStylesFolder(sampleStylesFolder()). Empty when
// the samples cannot be found.
InteriorStyleList sampleInteriorStyles();

}
