#pragma once

#include "ExportBudget.h"
#include "Exporter.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Grouped export (DESIGN.md section 7.16): automatic groups made by group rules, shown for review before an
// export, and the user's edits (rename, merge, move members between groups, new groups) kept in the project's
// export options file. Group edits are not plan changes and are not commands: they live outside plan.json and
// project.json, so changing them never makes the build out of date (planFingerprint does not see them).

// The plynth_kind values of built objects (BuildJob.h, Collision.h). Some are listed before any build makes
// them, so rules can name them; a member with an empty id of a kind nothing has is harmless.
inline constexpr std::string_view kKindWalls = "walls";           // id: the floor
inline constexpr std::string_view kKindThresholds = "thresholds"; // id: the floor
inline constexpr std::string_view kKindFloor = "floor";           // id: the room
inline constexpr std::string_view kKindCeiling = "ceiling";       // id: the room
inline constexpr std::string_view kKindDoor = "door";             // id: the opening
inline constexpr std::string_view kKindWindow = "window";         // id: the opening
inline constexpr std::string_view kKindItem = "item";             // id: an item that places an asset
inline constexpr std::string_view kKindSlab = "slab";             // id: the floor
inline constexpr std::string_view kKindStair = "stair";           // id: the stair
inline constexpr std::string_view kKindRoof = "roof";             // id: the floor
inline constexpr std::string_view kKindGenerator = "generator";   // id: an item that a generator makes
inline constexpr std::string_view kKindLight = "light";           // id: the light
inline constexpr std::string_view kKindKit = "kit";               // kit pieces (Kit.h); never in a group
inline constexpr std::string_view kKindTrim = "trim";             // id: the floor (Trim.h)
inline constexpr std::string_view kKindRailing = "railing";       // id: the stair, or a drawn railing (Railings.h)
inline constexpr std::string_view kKindGuard = "guard";           // id: the stair

// The built-in rules and the groups they make, in this order (one file each in core/src/exporters/, named
// GroupRule<Name>.cpp, so the existing exporters glob picks them up):
//   structure  order 10  group "structure", name "Walls", rest set: walls of every floor, every door and
//                        window fill (DESIGN.md: "walls, windows and doors"), and the trim of every floor with
//                        walls and rooms while a trim kind is on, then every kind of the part makers whose
//                        exportGroup is "structure" (BuildParts.h, members with an empty id)
//   surfaces   order 20  group "surfaces", name "Floors": every room's floor and ceiling, the thresholds of
//                        every floor, and every slab, stair, roof, light, railing and guard (members with an
//                        empty id), then every kind of the part makers whose exportGroup is "surfaces"
//                        (DESIGN.md: "floors, roof and lights")
//   furniture  order 30  per room that holds items, in plan order: group "furniture_<room id>" (lower case,
//                        characters other than a to z, 0 to 9 and "_" as "_"), name "Furniture <Label>" where
//                        Label is roomSlotLabel (MaterialSlots.h), with " <room id>" added when two rooms share
//                        the label; one member for each of its items, as below. Items with no room go to
//                        group "furniture", name "Furniture" (DESIGN.md: "furniture, one FBX per room")
// Exact members only for objects the plan says the build makes: walls for a floor with walls, thresholds for
// a floor with a door or plain opening at sill 0, floor and ceiling for each room, door or window for each
// opening of that type, and one member for each item. An item is an asset or a generator, never both:
//   an item that places an asset     kind "item" and the item's id, no generator member
//   an item that a generator makes   kind "generator" and the item's id, no item member
// Each is the plynth_kind and plynth_id the build gives that item's objects, so moving that one member moves
// all of the item. While an item can only place an asset, every item gets an item member.

// A group rule: makes some of the automatic groups from the plan that was built.
class ExportGroupRule {
public:
    virtual ~ExportGroupRule() = default;

    // Stable lower case id, for example "furniture".
    virtual std::string_view id() const = 0;
    // Where its groups go in the list; lower first. Ties go by id.
    virtual int order() const = 0;
    // Adds its groups to out, with id, name, members and rest. Files are named later (nameExportGroupFiles).
    virtual void addGroups(const Project& project, std::vector<ExportGroup>& out) const = 0;
};

// Adds a group rule. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerExportGroupRule(std::unique_ptr<ExportGroupRule> rule);

// Registers a group rule while the program starts.
struct ExportGroupRuleRegistrar {
    explicit ExportGroupRuleRegistrar(std::unique_ptr<ExportGroupRule> rule);
};

// Every group rule, in order.
std::vector<const ExportGroupRule*> allExportGroupRules();

// The automatic groups of a project: every rule's groups in rule order. A member a group of an earlier rule
// already has is dropped from later ones, a group that loses all its members this way is dropped, and only the
// first group with rest keeps it (the first group gets it when none has it). A group a rule gave no members
// stays. Files are named by nameExportGroupFiles.
std::vector<ExportGroup> automaticExportGroups(const Project& project);

// Gives every group its file: exportFileStem(projectName), "_", exportFileStem(group name), ".fbx", for
// example "My_Flat_Furniture_Kitchen.fbx"; a file name already taken (compared without case) gets _2, _3 and
// so on before ".fbx".
void nameExportGroupFiles(std::vector<ExportGroup>& groups, std::string_view projectName);

// A plain label for a member, for the review list, from the plan that was built: "Walls, Floor 1",
// "Thresholds, Floor 1", "Floor of Kitchen r3", "Ceiling of Kitchen r3", "Door o3", "Window o5",
// "<asset> i4" for an item member (the item's asset id), "<generator> i4" for a generator member (the
// generator's name), "Trim, Floor 1", "Railing of stair s1", "Guard of stair s1",
// "Every <kind>" for an empty id, and "<kind> <id>" for anything else.
std::string exportMemberLabel(const Plan& plan, const ExportMember& member);

// The user's group edits. They refer to group ids and plan ids, so they survive later builds; an edit that no
// longer applies is skipped with a note.
struct ExportGroupNew {
    std::string id;   // "group_" and eight characters as newId makes them, or "group_<n>" from before
    std::string name;

    bool operator==(const ExportGroupNew&) const = default;
};

struct ExportGroupRename {
    std::string group;
    std::string name;

    bool operator==(const ExportGroupRename&) const = default;
};

struct ExportGroupMerge {
    std::string group; // goes away; its members (and rest) go to into
    std::string into;

    bool operator==(const ExportGroupMerge&) const = default;
};

struct ExportMemberMove {
    ExportMember member;
    std::string to;

    bool operator==(const ExportMemberMove&) const = default;
};

struct ExportGroupEdits {
    std::vector<ExportGroupNew> added;
    std::vector<ExportGroupRename> renames;
    std::vector<ExportGroupMerge> merges;
    std::vector<ExportMemberMove> moves;

    bool empty() const;
    bool operator==(const ExportGroupEdits&) const = default;
};

// The groups after the edits, and a plain sentence for each edit that was skipped.
struct ExportGroupsApplied {
    std::vector<ExportGroup> groups;
    std::vector<std::string> notes; // for example "Group furniture_r9 is gone, so its new name was not used."
};

// Applies edits to automatic groups, in this order whatever order they were made in: added groups go after the
// automatic ones (empty), then merges in their order (a merge into a group that was merged away goes to where
// that group went; a merge of a group that is gone is skipped), then moves in their order (a member that is in
// no group, or a target that is gone, is skipped; the member leaves its group and joins the target), then
// renames (of a group that is gone: skipped). Then nameExportGroupFiles. Groups left with no member stay in
// the list and the review shows them. Such a group takes no object and is not written (Exporter.h step 3),
// unless it has rest, when it takes what is left.
ExportGroupsApplied applyExportGroupEdits(const std::vector<ExportGroup>& automatic, const ExportGroupEdits& edits,
                                          std::string_view projectName);

// Group names are English only: the letters A to Z and a to z, the digits 0 to 9, spaces, hyphens and
// underscores, with at least one letter or digit, 1 to 64 characters after trimming spaces. Nothing else is
// allowed, so no accented letters and no other alphabets. Automatic names follow the same rule. Room, floor
// and project names are not limited by it. Names are stored trimmed.
inline constexpr std::size_t kMaxExportGroupName = 64;

// The edit functions the app and the CLI use. current is applyExportGroupEdits of the automatic groups with the
// edits as they are now. Each checks first and changes edits only when it returns Ok. NotFound when a group or
// member is not in current; InvalidValue for a bad name or a merge of a group into itself; AlreadyExists for a
// name another group of current has (compared without case).
// A rename replaces an earlier rename of the same group.
Status renameExportGroup(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, std::string_view group,
                         std::string_view name);
// Adds a merge.
Status mergeExportGroups(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, std::string_view group,
                         std::string_view into);
// Adds a move, replacing an earlier move of the same member. Moving a member to the group it is in is Ok and
// changes nothing.
Status moveExportMember(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, const ExportMember& member,
                        std::string_view to);
// Adds an empty group with a new id, "group_" and eight characters as newId makes them, drawn again while a
// group or any stored edit names it. newId receives it.
Status addExportGroup(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, std::string_view name,
                      std::string& newId);

// The kit options (Kit.h). Off by default.
struct KitOptions {
    bool enabled = false;

    bool operator==(const KitOptions&) const = default;
};

// The gameplay data switch (GameplayData.h). Off by default.
struct GameplayOptions {
    bool enabled = false;

    bool operator==(const GameplayOptions&) const = default;
};

// The license report switch (LicenseReport.h). Off by default.
struct LicenseOptions {
    bool enabled = false;

    bool operator==(const LicenseOptions&) const = default;
};

// The editor project a link last delivered this building into (EngineLink.h), so a sync after a build never goes
// into another project that happens to be open.
struct EngineTarget {
    std::string projectName;        // for example "MyGame"
    std::filesystem::path projectRoot; // the folder that holds the .uproject, absolute
    std::string engineVersion;      // for example "5.8.0"

    bool operator==(const EngineTarget&) const = default;
};

// What a link run sends (issue 241): the shell (walls, floors, slabs, ceilings and roofs), the doors and windows,
// and the furniture and props. Named "shell", "openings" and "props" in the files and on the command line. All
// three are on by default.
struct EngineSendSet {
    bool shell = true;
    bool openings = true;
    bool props = true;

    bool operator==(const EngineSendSet&) const = default;
};

inline constexpr std::string_view kSendShell = "shell";
inline constexpr std::string_view kSendOpenings = "openings";
inline constexpr std::string_view kSendProps = "props";

// The names of the parts that are on, in the order shell, openings, props.
std::vector<std::string> engineSendSetNames(const EngineSendSet& set);

// The set that has exactly these names on. Nullopt for an unknown name or for none at all.
std::optional<EngineSendSet> engineSendSetFromNames(const std::vector<std::string>& names);

// Splits a comma separated list such as "shell,props" into names, with spaces around each name dropped.
std::vector<std::string> splitSendNames(std::string_view list);

// Issue 245: how one building, or one placed copy of it, varies without a material of its own. tint multiplies the
// colour (1, 1, 1 changes nothing; each part from 0 to kEngineTintLimit), wear and dirt go from 0 (none) to 1, and
// random (0 to 1) is how much each placed copy varies by its own place in the world, so copies placed by PCG differ.
// The engine reads them as six custom data numbers: tint red, green, blue, wear, dirt, random.
struct EngineVariation {
    std::array<double, 3> tint{1.0, 1.0, 1.0};
    double wear = 0.0;
    double dirt = 0.0;
    double random = 0.0;

    bool operator==(const EngineVariation&) const = default;
};

inline constexpr double kEngineTintLimit = 4.0;
// The far glass distance a user gets when they switch far glass on without giving one, in metres.
inline constexpr double kDefaultFarGlassDistance = 60.0;
// The side of one room picture in the fake interiors atlas, in pixels.
inline constexpr int kInteriorPictureSize = 1024;
// The distance in metres at which a building's lights fade out unless the link sets another, and the farthest one.
inline constexpr double kDefaultLightDistance = 40.0;
inline constexpr double kMaxLightDistance = 10000.0;
// The distance in metres from the player within which a building's doors and windows are real actors in Unreal Engine
// unless the link sets another, and the farthest one.
inline constexpr double kDefaultOpeningsRadius = 30.0;
inline constexpr double kMaxOpeningsRadius = 10000.0;
// The largest light scale a link may set: a multiplier on the real lumens of a building's lights.
inline constexpr double kMaxLightScale = 100.0;
// Issue 281: how many lights in one room cast shadows in an Unreal Engine send unless the link sets another, and the
// most it may set. Virtual Shadow Maps draw at most 16 shadowed lights on one pixel.
inline constexpr int kDefaultShadowsPerRoom = 1;
inline constexpr int kMaxShadowsPerRoom = 16;

// The variation in its file form {"tint": [r, g, b], "wear", "dirt", "random"}, and back. Reading names the first
// bad field in the status.
nlohmann::ordered_json engineVariationToJson(const EngineVariation& variation);
Status engineVariationFromJson(const nlohmann::ordered_json& json, const std::string& where, EngineVariation& out);

// One engine link's settings for this project (owner, 2026-11-27: the link stays simple, two choices).
// packMaterials: the materials and textures go over as ready material assets on the meshes; off, meshes only.
// grouped: the groups of the grouped export arrive as separate assets placed in the level; off, one building
// asset. Empty follows the project's export mode. kit and gameplay are the modular kit and the gameplay data
// file, which belong to the link (DESIGN.md section 7.16). kit is on by default (issue 236): a link whose kit is
// off differs from the defaults, so the file always keeps that choice and a file that never set it reads as on. syncAfterBuild: once the building has a target, every
// successful build updates it when that editor is open. target is set by the first delivery and cleared by
// "Unlink".
struct EngineLinkOptions {
    bool packMaterials = true;
    std::optional<bool> grouped;
    bool kit = true; // on unless a project turns it off; a project that turned it off keeps "kit": false in its file
    bool gameplay = false;
    bool starterLevel = true; // also make a starter level with sky, sun, fog and exposure, once, and never over a level that exists
    bool syncAfterBuild = true;
    // 0.7.0, on by default. liveSync: the app shows furniture and light changes in the linked editor while the plan is
    // edited, without a build, once the building has been sent ("live_sync", written only when off).
    bool liveSync = true;
    // The atlas, trim sheet, wear bake, rooms as own meshes and outside only version choices are the project's shared
    // export choices (SharedExportOptions) since version 7, no longer part of a link.
    std::optional<EngineTarget> target;
    // Version 6 (issues 241, 259 and 247). send: what a send or sync delivers. doorClass, windowClass and lightClass:
    // the Unreal class path the building's doors, windows and lights use ("/Game/..."); empty is Plynth's own class.
    // spatiallyLoaded and hlodLayer: the World Partition settings of the building ("" is no HLOD layer). grouped is
    // still read and kept but the Unreal link ignores it, the Blueprint holds the groups as components.
    EngineSendSet send;
    std::string doorClass;
    std::string windowClass;
    std::string lightClass;
    bool spatiallyLoaded = true;
    std::string hlodLayer;
    // Issue 246: the kind of building, for example "House" or "Corner shop", sent as the actor tag "Type.<type>" so
    // PCG rules and game code can pick buildings by it. Empty sends no type tag. File key "building_type".
    std::string buildingType;
    // Issues 245, 253 and 257, user choices that are off by default and change nothing until set. variation: the
    // Blueprint's own, for every placed copy ("variation", written only when not the default). copyVariations: placed
    // copies in the open level, by their label, that have their own ("copy_variations", written only when not empty).
    // farGlassDistance: from this many metres on, window glass shows as a cheap opaque twin; 0 is off. On at
    // kDefaultFarGlassDistance unless the project turned it off or set another ("far_glass_distance", written only when
    // not the default, so a saved 0 is off and a file without the key reads as on). fakeInteriors: the windows show room pictures instead of
    // glass, for buildings nobody enters ("fake_interiors", written only when on). interiorsFolder: a folder of room
    // pictures used in place of renders of the building's own rooms; empty uses the rooms ("interiors_folder").
    EngineVariation variation;
    std::map<std::string, EngineVariation> copyVariations;
    double farGlassDistance = kDefaultFarGlassDistance;
    bool fakeInteriors = false;
    std::string interiorsFolder;
    // The cost of many copies in one level (the 500 building test), on by default and written only when changed.
    // nanite: every opaque or masked mesh uses Nanite, keeping all its triangles and a full fallback ("nanite", written
    // only when off). lods: meshes without Nanite get distance versions the engine makes, the mesh itself kept whole
    // ("lods", written only when off). lightDistance: metres at which each light fades out, twice that outside the
    // rooms, 0 for never ("light_distance", written only when not kDefaultLightDistance).
    bool nanite = true;
    bool lods = true;
    double lightDistance = kDefaultLightDistance;
    // Issue 274 (0.5.5), on by default. cheapSmallProps: props up to 0.5 m stay out of Lumen's distance fields and
    // props up to 0.15 m have no collision ("cheap_small_props", written only when off; stays in file version 6).
    bool cheapSmallProps = true;
    // 0.6.0, on by default. mergeParts: the small parts that never move are joined into one mesh for each floor and the
    // placed kit pieces into the shell's meshes (ExportShaping mergeParts). Off keeps a component for each part and kit
    // piece, for games that look them up one by one ("merge_parts", written only when off; stays in file version 6).
    bool mergeParts = true;
    // Doors and windows in Unreal Engine (0.5.4). openingsNear: they are still meshes of the building and become real
    // door and window actors only near the player ("openings": "always" written only when off, which makes every one an
    // actor everywhere). openingsRadius: that distance in metres ("openings_radius", written only when not
    // kDefaultOpeningsRadius).
    bool openingsNear = true;
    double openingsRadius = kDefaultOpeningsRadius;
    // Issue 276 (0.5.5), off by default. packedLevel: also send the building as a packed level, a level of its still
    // meshes (LV_<Building>_Packed) and the Packed Level Actor Blueprint made from it (BPP_<Building>), for static
    // buildings nobody enters. It holds no lights, no real doors or windows and no interior Blueprint. BP_<Building> is
    // sent as always. File key "packed_level", written only when on; stays in file version 6.
    bool packedLevel = false;
    // 0.7.0, off by default. interiorFloors: the inside of a building with kInteriorFloorsLeast floors or more is sent
    // apart, one Blueprint for each floor, so a game can load and draw it floor by floor (ExportShaping interiorFloors).
    // File key "interior_floors", written only when on; stays in file version 7.
    bool interiorFloors = false;
    // 0.6.0, auto by default. lightScale: a fixed multiplier on the real lumens of every light the link sends, above 0
    // and up to kMaxLightScale, in place of the rule that scales lights to the level's sun or moon; empty is that rule.
    // File key "light_scale", written only when set; stays in file version 6.
    std::optional<double> lightScale;
    // 0.6.1 (issue 281). shadowsPerRoom: in each room only this many real lights cast shadows, the room's main light
    // first (LightBudgetPlan.h LightRules); 0 for none ("shadows_per_room", written only when not
    // kDefaultShadowsPerRoom). allShadows: the behaviour before 0.6.1, every real light casts shadows with no limit
    // ("light_shadows": "all", written only when on). Both stay in file version 6. A project light budget that is on
    // decides the shadows instead.
    int shadowsPerRoom = kDefaultShadowsPerRoom;
    bool allShadows = false;

    bool operator==(const EngineLinkOptions&) const = default;
};

// True for an Unreal content path such as "/Game/Gameplay/BP_MyDoor", the form of the class and HLOD layer options:
// a slash, then up to 249 letters, digits, "_", "-", "." or "/".
bool isUnrealContentPath(std::string_view text);

// True for a building type: 1 to 40 letters, digits, spaces, "_" or "-", starting with a letter or digit.
bool isBuildingType(std::string_view text);

// The project's export options file: projectFolder/export-options.json, schema/export-options.schema.json.
// It belongs to the project like project.json (it is not in build/ or export/, which can be deleted).
inline constexpr std::string_view kExportOptionsFileName = "export-options.json";
inline constexpr std::string_view kExportOptionsFormat = "plynth-export-options";
// Version 2 adds "gameplay". A version 1 file reads with gameplay data off and is written as version 2.
// Version 3 adds "licenses". Older files read with the license report off.
// Version 4 adds "links" and moves the kit and gameplay switches into links.unreal, where they belong now
// (owner, 2026-11-27). A version 3 file reads with its kit.enabled and gameplay.enabled as links.unreal.kit and
// links.unreal.gameplay and the other link settings at their defaults. Raised to 4 with that step.
// Version 5 adds "plain", the plain export's file format (issues 183 and 184). A version 4 file reads with the
// defaults and is written as version 5.
// Version 6 adds to links.unreal "send", "door_class", "window_class", "light_class", "spatially_loaded",
// "hlod_layer" and "building_type" (Unreal 2.0) and "split_interior" and "exterior_version" (issues 123 and 256). A version 5
// or older file reads with send all on, no classes, spatial loading on, no HLOD layer, no building type and both switches off,
// and is written as version 6. Later additions to links.unreal stay in version 6, each optional with its default when
// missing: "nanite", "lods", "light_distance", "openings" and "openings_radius" (0.5.4), "packed_level" and
// "cheap_small_props" (0.5.5), "light_scale" and "merge_parts" (0.6.0), "shadows_per_room" and "light_shadows" (0.6.1).
// Version 7 (0.6.2, issue 307) adds "shared" and moves atlas, trim_sheets, bake_wear, split_interior and exterior_version out
// of links.unreal into it. A version 6 file reads them from links.unreal into shared and is written as version 7. In a
// version 7 file those keys under links.unreal are refused as BadFile. Later additions stay in version 7 the same way:
// "interior_floors" (0.7.0).
inline constexpr int kExportOptionsVersion = 7;

// Issue 307 (0.6.2): the export choices the plain export and the Unreal Engine link share, saved with the project.
// File key "shared": {"atlas", "trim_sheets", "bake_wear", "split_interior", "exterior_version"}, each written only when
// on, "shared" left out when all are off. 0.7.0 adds "shell_only", also written only when on, so the version stays. The flags of one "plynth export" still switch a choice on for that export
// only, and a quality target that names an extra still forces it on.
struct SharedExportOptions {
    bool atlas = false;
    bool trimSheets = false;
    bool bakeWear = false;
    bool splitInterior = false;   // rooms as separate meshes (the _Inside meshes)
    bool exteriorVersion = false; // also an outside only version
    bool shellOnly = false;       // nothing but the outside, with room pictures in the windows ("shell_only")

    bool operator==(const SharedExportOptions&) const = default;
};

// The id of the Unreal Engine link (EngineLink.h), its key in "links".
inline constexpr std::string_view kUnrealLinkId = "unreal";

// The plain export's file settings (issues 183 and 184): the format by its ExportFormat id (ExportFormat.h),
// whether the textures go inside the file, and (0.5.4) whether the meshes that are worth it also carry simpler
// distance versions as an LOD group, for engines that do not draw with Nanite. File key "plain": {"format",
// "embed_textures", "lods"}, each left out when it is the default (lods: left out when true), and "plain" left out
// when all are. "lods" stays in file version 6: a file that never had it reads with it on.
struct PlainExportOptions {
    std::string format = "fbx";
    bool embedTextures = false;
    bool lods = true;

    bool operator==(const PlainExportOptions&) const = default;
};

struct ExportOptions {
    ExportGroupEdits groups;
    KitOptions kit;           // file version 3 and older only; read into links["unreal"].kit, never written
    GameplayOptions gameplay; // file version 3 and older only; read into links["unreal"].gameplay, never written
    LicenseOptions licenses;
    std::map<std::string, EngineLinkOptions> links; // by link id; a link with no entry has the defaults
    PlainExportOptions plain;
    SharedExportOptions shared; // version 7

    bool operator==(const ExportOptions&) const = default;
};

// The options of one link: its entry, or the defaults when there is none.
EngineLinkOptions engineLinkOptions(const ExportOptions& options, std::string_view linkId);

// Switches on in the shaping every choice the project saved as shared (issue 307). A choice the shaping already has on
// stays on, so the flags of one export and a quality target still add to it.
void applySharedExportOptions(ExportShaping& shaping, const SharedExportOptions& shared);

// Whether a link sends the grouped export: options.grouped when set, else the project's export mode is grouped.
bool linkGrouped(const EngineLinkOptions& options, const Project& project);

// The file form: {"format", "version", "groups": {"added", "renames", "merges", "moves"},
// "licenses": {"enabled"}, "links": {"unreal": {"pack_materials", "grouped", "kit", "gameplay",
// "sync_after_build", "target": {"project_name", "project_root", "engine_version"} or null}},
// "plain": {"format", "embed_textures"}}. grouped is true, false or null (follow the export mode). A link with
// default options is left out of "links"; "plain" is left out when it has the defaults.
Json exportOptionsToJson(const ExportOptions& options);

struct ExportOptionsRead {
    Status status;       // BadFile when the file is not valid, UnsupportedVersion when it is newer
    ExportOptions options;
    bool found = false;  // false when there is no file: options are the defaults and status is Ok
};

// Reads the options from their file form, with the same rules as the other project files (unknown fields
// refused, missing optional fields get their defaults).
ExportOptionsRead exportOptionsFromJson(const Json& json);

// Reads projectFolder/export-options.json. A missing file is Ok with default options.
ExportOptionsRead readExportOptions(const std::filesystem::path& projectFolder);

// Writes projectFolder/export-options.json through a temporary file and a rename. Writing the default options
// removes the file instead, so a project nobody changed has none.
Status writeExportOptions(const std::filesystem::path& projectFolder, const ExportOptions& options);

// The result of repairExportOptions.
struct ExportOptionsRepair {
    Status status;           // Ok, UnsupportedVersion for a newer file (left as it is), CannotRead or CannotWrite
    bool repaired = false;   // the file was bad and has been replaced
    ExportOptions options;   // what the project has now
};

// Makes a bad export-options.json usable again, for "plynth export groups reset" and the app's Reset groups.
// A missing or valid file is left alone (repaired false). A file written by a newer Plynth is never touched
// (UnsupportedVersion). Any other bad file, whether it is not JSON or breaks a rule such as a group name, is
// copied to export-options.json.bad and replaced by the default options, keeping the kit, gameplay and license switches
// when the old file still has readable ones. All group edits in it are dropped.
ExportOptionsRepair repairExportOptions(const std::filesystem::path& projectFolder);

// What the Export window and "plynth export groups" show before an export.
struct ExportGroupReview {
    Status status;           // the read status of the options file, or the exporter's refusal
    std::string exporter;    // the exporter id
    bool reviewable = false; // the exporter takes edits; false for single
    bool fromBuild = false;  // the groups come from build/built-plan.json; false when there is none and the
                             // project's own plan was used
    std::vector<ExportGroup> automatic; // what the exporter gives, before edits
    std::vector<ExportGroup> groups;    // after edits (the same as automatic when not reviewable)
    std::vector<std::string> notes;     // edits that were skipped
    ExportOptions options;              // as read
    Plan plan;                          // the plan the groups were made from (the built plan when fromBuild),
                                        // for exportMemberLabel(review.plan, member)
};

// Works out the review: the exporter for the project's export mode, the project with the plan of the last
// successful build when there is one, its groups, and the saved edits applied when the exporter is reviewable.
// runExport uses the same function, so the review and the export always agree.
ExportGroupReview reviewExportGroups(const std::filesystem::path& projectFolder, const Project& project);

}
