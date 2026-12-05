#pragma once

#include "Choices.h"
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
// sets made from its templates) and keeps its id in Room::interiorStyle, so dressing (Dressing.h, Furnish.h) picks
// assets tagged with that id first (assetsForStyle). Applied to the whole building it also sets the trim, the look
// extras (weathering and ruin amount), the window fill and Plan::interiorStyle. ApplyInteriorStyleCommand
// (commands/InteriorStyleCommands.h) does it as one undo step.
//
// A style is one file, <id>.interior.json, in the format of schema/interior-style.schema.json:
//   {"format": "plynth-interior", "version": 1, "id": "luxury", "name": "Luxury", "description": "...",
//    "materials": {"floor": "oak_planks", "wall": "white_paint", "ceiling": "white_paint"},
//    "false_ceiling": {"style": "cove", "drop": 0.3}, "fixtures": [{"kind": "downlight", "layout": "grid",
//    "spacing": 1.2}], "trim": {...}, "light_level": 1.0, "weathering": 0.0, "ruin": 0.0, "window_fill": null,
//    "dressing_tags": ["luxury"]}
// The presets that ship with Plynth are in samples/styles/interiors/, the user's own in the library's
// styles/interiors/ folder.

inline constexpr std::string_view kInteriorStyleFormatName = "plynth-interior";
inline constexpr int kInteriorStyleFormatVersion = 1;
inline constexpr std::string_view kInteriorStyleFileSuffix = ".interior.json";
inline constexpr std::string_view kLibraryInteriorStylesFolder = "styles/interiors";

// A fixture set a style puts in each room it is applied to.
struct InteriorFixtureTemplate {
    std::string kind = "downlight";
    std::string layout = "grid";
    double spacing = 1.2;

    bool operator==(const InteriorFixtureTemplate&) const = default;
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
    std::vector<std::string> dressingTags;     // asset tags dressing prefers besides the style's id

    bool operator==(const InteriorStyle&) const = default;
};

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

// The assets dressing may choose from for a style: the ones tagged with the style id first, in their order, then the
// rest. All of them, in their order, when none is tagged with it or the style id is empty.
std::vector<AssetChoice> assetsForStyle(const std::vector<AssetChoice>& choices, std::string_view styleId);

// Puts a style on one room, or on every room and the building when room is empty, as one whole: either everything is
// changed or the project is left as it was. Each room gets the materials the style sets, its false ceiling (none when
// the style has none) and new fixture sets from its templates in place of the room's own; an asset swapped onto the
// room's false ceiling or onto a set of the same kind is kept. Room::interiorStyle becomes the style id. For the
// building also: the trim, the weathering and ruin amounts (0 takes them off), the window fill on every window it fits
// (an empty window fill takes the style only fills off) and Plan::interiorStyle. NotFound for an unknown room or trim
// profile, InvalidValue from checkInteriorStyle and the checks of the result.
Status applyInteriorStyle(Project& project, const InteriorStyle& style, const std::optional<Id>& room);

// A style made from what a room uses now: its materials, false ceiling and fixture sets. With no room, the first room
// of the plan that has any of these, and the building's trim, weathering, ruin amount and the fill shared by every
// window. The id, name and description are given by the caller and checked by checkInteriorStyle.
InteriorStyle interiorStyleFromProject(const Project& project, const std::optional<Id>& room, std::string id,
                                       std::string name, std::string description);

// The interior styles that ship with Plynth: the files in sampleInteriorStylesFolder(sampleStylesFolder()). Empty when
// the samples cannot be found.
InteriorStyleList sampleInteriorStyles();

}
