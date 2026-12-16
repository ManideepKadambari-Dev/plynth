#pragma once

#include "Project.h"
#include "Status.h"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <span>
#include <string_view>

namespace plynth {

// ordered_json keeps keys in the order they were written, so saved files read top to bottom
// in the same order as schema/plan.schema.json.
using Json = nlohmann::ordered_json;

// Version 2 of plan.json adds "hinge" and "swing" to openings, version 3 adds "items" to floors, version 4
// adds "wall_material" to rooms, version 5 adds "slab_thickness", "image_offset" and "stairs" to floors and
// "roof" and "roof_sections" to the plan, version 6 adds "generator" to items (and lets "asset" be null for a
// generator item), version 7 adds "lights" to floors, "dressing" to rooms and "auto_frame" to openings,
// version 8 adds "cladding" to walls, "fill" to openings, "on" to items, "rise", "cheeks" and "railing" to
// stairs, "second_pitch", "break_ratio", "ridge_offset" and "rise" to roof settings, "decks", "railings",
// "canopies", "dormers" and "light_strips" to floors, and "ground_floor", "site" and "foundation" to the plan,
// version 9 adds "fit", "trim" and "depth" to openings, "materials" and "hidden_parts" to items, and "post_asset"
// and "panel_asset" to railings.
// Version 2 of project.json adds "defaults", version 3 adds "wall_item_centre" to them, version 4 adds
// "materials" (MaterialDefaults.h), version 5 adds "roof", "flat_roof" and "stair" to "materials", version 6
// adds "trim" and "variation" (FinishSettings.h) and "trim" and "railing" to "materials", version 7 adds "deck",
// "foundation", "ground", "paving", "fence" and "boundary_wall" to "materials", and version 8 of project.json adds
// "lighting" (Lighting.h) and "budget" (ExportBudget.h), optional: missing reads as the defaults.
// Version 10 adds the plan's optional "stair_cores" list and each floor's optional "flats" list, written only when there
// are some; the step from 9 adds nothing.
// Version 11 adds the 0.4.0 objects and keys (columns, open and curtain wall kinds, below ground floors, light wells, down stairs,
// awnings, pergolas, bands, opening surrounds and the large door fills), all optional and written only when used; the step from 10
// adds nothing.
// Version 12 of the plan adds optional keys (part assets, curtain walls, lifts, corner windows, bay windows, "ruin" and
// "surface_uvs"), all written only when used; the step from 11 adds nothing. Version 9 of the project adds the optional
// "quality_target" and "look", and the step from 8 turns a budget with the old automatic caps, texture_size 2048 and
// small_item_texture_size 1024, into full size (both null); any other caps are kept as the user's choice.
// Version 13 of the plan adds optional keys (floor voids, ceiling fixture sets, false ceilings, half-timber, log walls,
// roof coverings, eave lift, exposed rafters and interior styles), all written only when used; the step from 12 adds
// nothing. The project stays at version 9.
// Version 14 of the plan adds the optional item keys "tilt_x", "tilt_y" and "on_ceiling" (0.5.3), written only when used; the step
// from 13 adds nothing, and an older item reads as upright (tilt 0) and, by its wall key, as hung on a wall or on neither.
// Version 15 of the plan adds the optional shape keys of 0.5.3, each written only when used: a room's "level_offset", a
// floor's "steps_at_doors", "decals" and "shells", an opening's "jali" and a wall's "lean" and "batter" (PlanShapes.h);
// the step from 14 adds nothing, and an older plan reads with every value at its default, which builds as before.
// Version 16 of the plan adds the optional decal key "style" (0.5.4), the id of the style preset that laid the decal,
// written only when set; the step from 15 adds nothing, and an older decal reads as one the user placed.
// Version 17 of the plan (0.6.0) removes set dressing: the step from 16 drops every room's "dressing" switch.
// Version 18 of the plan (0.6.1, issue 298) adds the optional "details" (ArchDetails.h), written only when not the
// defaults; the step from 17 adds nothing, and an older plan reads with copings and slab edges off.
// Version 19 of the plan (0.6.2, issue 329) adds an item's optional "asset_size", the library size of its asset when the
// user chose another size for it, written only when set; the step from 18 adds nothing, and an older item reads at
// its library size.
// The plan is written as version 19 and the project as version 9 once the steps below are in; every older version
// stays readable for ever (docs/COMPATIBILITY.md), with a saved file of each kept under tests/data/formats/.
// The schema for the current version is schema/plan.schema.json and schema/project.schema.json; older
// versions stay as schema/plan.vN.schema.json and schema/project.vN.schema.json.
inline constexpr std::string_view kPlanFormatName = "plynth-plan";
inline constexpr int kPlanFormatVersion = 19;
inline constexpr std::string_view kProjectFormatName = "plynth-project";
inline constexpr int kProjectFormatVersion = 9;

// Turns a plan into its plan.json form. Every field is written, absent values as null. A floor's "slat_screens" list is written
// only when it has screens, so files of plans without them stay as they were.
Json planToJson(const Plan& plan);

// The answer from reading a plan: the plan, or an error saying what is wrong and where.
struct PlanRead {
    Status status;
    Plan plan;
    int fileVersion = 0;   // the version found in the file, before any upgrade
    bool migrated = false; // true when upgrade steps ran
};

// Reads a plan from its plan.json form. Checks "format", upgrades older versions with
// planMigrations(), refuses newer versions, reads every field (missing optional fields get
// their defaults, unknown fields are refused) and finally runs checkPlan.
// A newer version is UnsupportedVersion with kNewerFileMessage, naming the file's version.
PlanRead planFromJson(const Json& json);

// The sentence for a project file written by a newer Plynth. %1 is the file name and %2 its version.
inline constexpr std::string_view kNewerFileMessage =
    "%1 was saved by a newer Plynth (format version %2). Update Plynth to open this project.";

// Turns project settings into their project.json form.
Json settingsToJson(const ProjectSettings& settings);

// The answer from reading project settings.
struct SettingsRead {
    Status status;
    ProjectSettings settings;
    int fileVersion = 0;
    bool migrated = false;
};

// Reads project settings from their project.json form, with the same checks as planFromJson.
SettingsRead settingsFromJson(const Json& json);

// Upgrades a file's JSON from one version to the next, in place.
// The step does not need to change "version"; migrateJson does that after it succeeds.
using MigrationStep = std::function<Status(Json& json)>;

// One upgrade step and the version it starts from.
struct Migration {
    int fromVersion = 0;
    MigrationStep step;
};

// Runs upgrade steps until the JSON reaches currentVersion. Reads "version" from the JSON.
// BadFile when "version" is missing, not a whole number, below 1 or a step is missing.
// UnsupportedVersion when it is above currentVersion. A failing step stops and returns its status.
Status migrateJson(Json& json, int currentVersion, std::span<const Migration> steps);

// The upgrade steps for plan.json, ordered by fromVersion.
// 1 to 2: every opening gets "hinge": "start" and "swing": "right" unless it already has them.
// 2 to 3: every floor gets "items": [] unless it already has them.
// 3 to 4: every room gets "wall_material": null unless it already has one.
// 4 to 5: every floor gets "slab_thickness": 0.2, "image_offset": {"x": 0, "y": 0} and "stairs": [], and the
// plan gets "roof" with the RoofSettings defaults and "roof_sections": [], each unless already there.
// 5 to 6: every item gets "generator": null unless it already has one.
// 6 to 7: every floor gets "lights": [], every room "dressing": true and every opening "auto_frame": true, each
// unless already there.
// 7 to 8: every wall gets "cladding": [], every opening "fill": null, every item "on": null, every stair
// "rise": null, "cheeks": false and "railing": true, the roof default and every roof section's settings
// "second_pitch": 15, "break_ratio": 0.5, "ridge_offset": 0 and "rise": 1, every floor "decks", "railings",
// "canopies", "dormers" and "light_strips" as [], and the plan "ground_floor": null, "site" with the ground off
// and no boundaries or surfaces, and "foundation" off with its defaults, each unless already there.
// 8 to 9: every opening gets "fit": "stretch", "trim": {"frame": null, "casing": null, "sill": null, "casing_profile":
// null} and "depth": null, every item "materials": [] and "hidden_parts": [], every railing "post_asset": null and
// "panel_asset": null, each unless already there.
// 9 to 10: nothing is added, because "stair_cores" and "flats" are optional and read as empty when missing.
// 10 to 11: nothing is added, because every key of the 0.4.0 objects is optional and reads as the old behaviour when missing.
// 11 to 12: nothing is added, because every key of the 0.4.2 objects is optional and reads as the old behaviour when missing.
// 12 to 13: nothing is added, because every key of the 0.4.3 objects is optional and reads as the old behaviour when missing.
// 13 to 14: nothing is added, because an item's "tilt_x", "tilt_y" and "on_ceiling" are optional and read as 0, 0 and false.
// 14 to 15: nothing is added, because the shape keys (level_offset, steps_at_doors, jali, lean, batter, shells, decals) are optional.
// 15 to 16: nothing is added, because a decal's "style" is optional.
// 16 to 17: every room loses its "dressing" key, since set dressing was removed.
// 17 to 18: nothing is added, because the plan's "details", the light plan keys of a light and the plan's "light_scene" are optional.
// 18 to 19: nothing is added, because an item's "asset_size" is optional and reads as the item's own size.
// When the format changes: raise kPlanFormatVersion, add a step here, keep the old schema as
// plan.vN.schema.json and update plan.schema.json.
std::span<const Migration> planMigrations();

// The upgrade steps for project.json.
// 1 to 2: adds "defaults" with the built-in sizes unless it is already there.
// 2 to 3: adds "wall_item_centre": 1.2 to "defaults" unless it is already there.
// 3 to 4: adds "materials" with the built-in MaterialDefaults unless it is already there.
// 4 to 5: adds "roof": "roof_tiles", "flat_roof": "concrete" and "stair": "oak_planks" to "materials", each
// unless already there.
// 5 to 6: adds "trim": "painted_wood" and "railing": "brushed_steel" to "materials", and "trim" and "variation"
// with their defaults, each unless already there.
// 6 to 7: adds "deck": "oak_planks", "foundation": "concrete", "ground": "grass", "paving": "concrete",
// "fence": "painted_wood" and "boundary_wall": "red_brick" to "materials", each unless already there.
// 7 to 8: adds "lighting" with the Lighting defaults and "budget" with the ExportBudget defaults, each unless
// already there.
// 8 to 9: sets both texture caps in "budget" to null, meaning full size, only when they are the old defaults 2048
// and 1024.
std::span<const Migration> projectMigrations();

}
