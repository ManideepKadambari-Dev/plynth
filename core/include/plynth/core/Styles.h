#pragma once

#include "FinishSettings.h"
#include "LookSettings.h"
#include "MaterialDefaults.h"
#include "Project.h"
#include "Status.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

struct EngineVariation; // ExportGroups.h

// Style presets: one choice that changes the look of the whole house together. A style names the project's
// default materials, the trim, the roof type and shape, the style of every drawn railing and the frames of every
// window. Everything a style leaves out stays as it is. A style is one file, <id>.style.json, in the format of
// schema/style.schema.json:
//   {"format": "plynth-style", "version": 1, "id": "modern", "name": "Modern", "description": "...",
//    "materials": {"wall_outside": "light_render", ...},
//    "trim": {"skirting": {"enabled": true, "profile": "square", "height": 0.08, "depth": 0.012}, ...},
//    "roof": {"type": "flat", "pitch": 30, "overhang": 0.3, "parapet": 0.3},
//    "railing": {"style": "glass"},
//    "windows": {"frame": true, "casing": false, "sill": true, "casing_profile": "square"}}
// The presets that ship with Plynth are files in samples/styles/ (sampleStylesFolder in Library.h). The user's
// own are files in the styles folder of the library (libraryStylesFolder), saved from a project.
// Version 2 (issue 126) adds "weathering", "decals" and "variation" (schema/style.schema.json). A version 1 file
// reads with none of them; every file is written as version 2. schema/style.v1.schema.json keeps the old form.

inline constexpr std::string_view kStyleFormatName = "plynth-style";
inline constexpr int kStyleFormatVersion = 2;
inline constexpr std::size_t kMaxStyleDecalRules = 16;
inline constexpr std::string_view kStyleFileSuffix = ".style.json";
inline constexpr std::string_view kLibraryStylesFolder = "styles";
inline constexpr std::size_t kMaxStyleNameLength = 64;
inline constexpr std::size_t kMaxStyleDescriptionLength = 400;

// One default material a style sets. A style names the materials it sets, so the material is never empty.
struct StyleMaterial {
    Surface surface = Surface::WallInside;
    std::string material;

    bool operator==(const StyleMaterial&) const = default;
};

// What a style changes about one kind of trim. Each field empty leaves it as it is.
struct StyleTrim {
    std::optional<bool> enabled;
    std::optional<std::string> profile;
    std::optional<double> height;
    std::optional<double> depth;

    bool operator==(const StyleTrim&) const = default;
};

struct StyleTrimEntry {
    TrimKind kind = TrimKind::Skirting;
    StyleTrim trim;

    bool operator==(const StyleTrimEntry&) const = default;
};

// The roof type of the style, and the shape numbers it sets. It is put on the plan's default roof and on every
// roof section entry. type names an entry of the roof type registry.
struct StyleRoof {
    std::string type;
    std::optional<double> pitch;
    std::optional<double> overhang;
    std::optional<double> parapet;

    bool operator==(const StyleRoof&) const = default;
};

// What a style sets on every window: Plynth's frame round it, its casing and sill, and the casing profile
// (Opening::trim, plan format 9). The frame material is the project default "frame" under materials.
struct StyleWindows {
    std::optional<bool> frame;
    std::optional<bool> casing;
    std::optional<bool> sill;
    std::optional<std::string> casingProfile;

    bool operator==(const StyleWindows&) const = default;
};

// What a style does to the project's weathering (LookSettings.h). off true turns it off ("weathering": null);
// otherwise weathering holds the values to set.
struct StyleWeathering {
    bool off = false;
    Weathering weathering;

    bool operator==(const StyleWeathering&) const = default;
};

// One decal rule a style lays on every floor (Decals.h). decal empty uses the rule's own entry.
struct StyleDecalRule {
    std::string rule;
    std::string decal;
    unsigned seed = 1;

    bool operator==(const StyleDecalRule&) const = default;
};

// The engine variation a style sets on the link options (ExportGroups.h EngineVariation without the tint). Each
// value from 0 to 1; empty leaves the link's value.
struct StyleVariation {
    std::optional<double> wear;
    std::optional<double> dirt;
    std::optional<double> random;

    bool operator==(const StyleVariation&) const = default;
};

struct Style {
    std::string id; // lower case letters, digits and "_", starting with a letter, at most 64
    std::string name;
    std::string description;
    std::vector<StyleMaterial> materials; // each surface at most once
    std::vector<StyleTrimEntry> trim;     // each kind at most once
    std::optional<StyleRoof> roof;
    std::optional<std::string> railingStyle; // an entry of the railing style registry, put on every drawn railing and fence
    std::optional<StyleWindows> windows;
    // Version 2 (issue 126). Each empty leaves the project as it is. decals set but empty only removes the decals an
    // earlier style laid.
    std::optional<StyleWeathering> weathering;
    std::optional<std::vector<StyleDecalRule>> decals; // at most kMaxStyleDecalRules
    std::optional<StyleVariation> variation;

    bool operator==(const Style&) const = default;
};

// How applying a style treats what the plan names itself. With clearOverrides (the default) the style also
// clears the material set on walls, rooms, roof sections, stairs, decks and railings for the surfaces it sets, so
// the whole house follows the style. Without it only the project defaults change and a material set on an object
// keeps winning there.
struct StyleApplyOptions {
    bool clearOverrides = true;

    bool operator==(const StyleApplyOptions&) const = default;
};

// Checks the style's own values: id, name and description, every material a well formed name, each surface and
// trim kind once, trim sizes in the range of checkTrimSettings, profile names well formed, roof numbers finite and
// the roof type a well formed name, at least one thing set. InvalidValue naming the field. Registries are not asked.
Status checkStyle(const Style& style);

// Asks the registries: the roof type, the railing style and every trim profile of the style (including the
// window casing profile) must be registered. NotFound naming the first that is not.
Status checkStyleReferences(const Style& style);

// Changes a project to the style as one whole: either everything is changed or the project is left as it was.
// Runs checkStyle and checkStyleReferences first, then checkPlan, checkTrimSettings and checkRoofSettings on the
// result. Changes the project defaults, then (see StyleApplyOptions) the plan's objects. Version 2: sets or clears
// project.settings.look.weathering; when decals is set, removes every plan decal whose style is set and lays the
// style's rules on every floor (the rule's place(), ids from the plan, Decal::style = style.id; a rule that finds
// no place on a floor is skipped there, not an error). variation is not applied here (see applyStyleVariation).
// The sample styles also set the plan's architectural details by their id (ArchDetails.h styleDetails).
// checkStyleReferences also asks the decal registries: NotFound for an unknown rule; an unknown decal id is allowed
// (a user library material, as in Decals.h).
Status applyStyle(Project& project, const Style& style, const StyleApplyOptions& options = {});

// Puts a style's variation on one engine link's variation (ExportGroups.h EngineVariation): each set value replaces
// the link's, the tint is kept. Returns false when the style has no variation and nothing changed. The app and the
// CLI call it after ApplyStyleCommand and save the export options the usual way.
bool applyStyleVariation(const Style& style, EngineVariation& variation);

// A style made from what the project uses now: every default material that is set, all five trim kinds, the
// plan's default roof type with its pitch, overhang and parapet, the style of the first drawn railing when there
// is one, the frame, casing, sill and casing profile of the first window that sets any, and the project's weathering
// when it is set. Decal rules are not captured (placed decals cannot be turned back into rules), and the variation is
// added by the caller with styleVariationFrom because it lives in the export options. The id, name and description
// are given by the caller and checked by checkStyle.
Style styleFromProject(const Project& project, std::string id, std::string name, std::string description);

// The variation a style saved from a project gets from a link's variation: its wear, dirt and random when any of them is
// above 0, else empty. The tint is not part of a style.
std::optional<StyleVariation> styleVariationFrom(const EngineVariation& variation);

// The file name of a style, <id>.style.json.
std::string styleFileName(std::string_view id);

// The file text of a style, indented with two spaces and ending in a new line.
std::string styleToJson(const Style& style);

struct StyleParse {
    Status status; // BadFile with where set to a JSON pointer
    Style style;
};

// Reads the text of a style file. Refuses text that is not JSON, a wrong format name or version, a field that
// is not part of the format and anything checkStyle refuses.
StyleParse parseStyle(std::string_view text);

// Reads and checks one style file. CannotRead when it cannot be opened.
StyleParse readStyleFile(const std::filesystem::path& file);

// One style found in a folder, and whether it ships with Plynth.
struct StyleEntry {
    Style style;
    bool sample = false;

    bool operator==(const StyleEntry&) const = default;
};

struct StyleList {
    std::vector<StyleEntry> styles;                       // the samples first, then the user's, each by id
    std::vector<std::pair<std::string, Status>> refused;  // file names that were bad or used a taken id
};

// Every style: the files ending in kStyleFileSuffix in the samples folder, then in the user's folder (the
// library's). Either may be empty or missing. A file that cannot be read or whose id is taken by an earlier file
// is listed in refused, never removed.
StyleList listStyles(const std::filesystem::path& samplesFolder, const std::filesystem::path& userFolder);

// The style with this id in a list. Null when there is none.
const Style* findStyle(const StyleList& list, std::string_view id);

// The folder the user's styles live in for a library root: <root>/styles.
std::filesystem::path libraryStylesFolder(const std::filesystem::path& libraryRoot);

// Saves a style as a file in the user's folder, making the folder when needed. AlreadyExists when the id belongs
// to a sample style, or to a user style and overwrite is false. InvalidValue from checkStyle, CannotWrite.
Status saveUserStyle(const std::filesystem::path& userFolder, const std::filesystem::path& samplesFolder,
                     const Style& style, bool overwrite = false);

// Removes a style file from the user's folder. NotFound when it is not there, InvalidValue for a sample style.
Status removeUserStyle(const std::filesystem::path& userFolder, const std::filesystem::path& samplesFolder,
                       std::string_view id);

}
