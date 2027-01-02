#pragma once

#include "BlenderJob.h"
#include "Build.h"
#include "ExportBudget.h"
#include "BuildGeometry.h"
#include "BuildJob.h"
#include "Exporter.h"
#include "Kit.h"
#include "LightBudgetPlan.h"
#include "PartSlots.h"
#include "catalog/MaterialInfo.h"
#include "Project.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// What an export is made of: the export profiles (plain for the Export button and "plynth export", unreal for the
// engine link), the settings and shaping choices, the quality check results, and what an export measured. The
// export itself is in Export.h and native/NativeExport.h.
//
// Name rules. The build names every object plainly, with no engine prefix: <floor>_Walls, <floor>_Slab,
// <floor>_<stair>_Stair, <floor>_Roof_<NN>, <asset>_<item>, <floor>_Skirting and so on (BuildJob.h), and its
// collision meshes <object>_Collision_<NN>. The unreal profile renames them SM_<mesh> and UCX_<mesh>_<NN>.

inline constexpr std::string_view kExportTexturesFolder = "Textures";
inline constexpr int kMaxQualityFindings = 50;

// The numbers the checks use. One place, passed in the job.
inline constexpr long long kObjectTriangleWarning = 1000000;
inline constexpr long long kTotalTriangleWarning = 10000000;
inline constexpr double kTexelWarningRatio = 0.5;
inline constexpr double kTexelFailRatio = 0.25;
inline constexpr double kBoundsTolerance = 0.001; // metres

enum class QualityStatus {
    Pass,    // "pass"
    Warning, // "warning": does not block
    Fail,    // "fail": blocks the export unless it is forced
    Skipped, // "skipped": did not run (a file check when nothing was written)
    Error,   // "error": the check itself broke (issue 186); never blocks, the message names the check and the log
};

std::string_view qualityStatusName(QualityStatus status);
std::optional<QualityStatus> qualityStatusFromName(std::string_view name);

enum class QualityPhase {
    Scene, // "scene": on the objects ready to export, before writing
    File,  // "file": on the written files
};

std::string_view qualityPhaseName(QualityPhase phase);
std::optional<QualityPhase> qualityPhaseFromName(std::string_view name);

// One thing a check found.
struct QualityFinding {
    std::string object; // the exported object or slot it is about; empty for none
    Id planId;          // the plan id the app can select; empty for none
    std::string message;

    bool operator==(const QualityFinding&) const = default;
};

struct QualityCheckResult {
    std::string id;      // for example "naming"
    std::string name;    // for example "Naming"
    QualityPhase phase = QualityPhase::Scene;
    QualityStatus status = QualityStatus::Pass;
    std::string message; // one plain sentence
    std::vector<QualityFinding> findings;

    bool operator==(const QualityCheckResult&) const = default;
};

// What the last build says, for the build_current and build_complete checks.
struct ExportBuildState {
    bool reportFound = false;
    bool planChanged = true;
    std::vector<BuildProblem> problems;

    bool operator==(const ExportBuildState&) const = default;
};

struct ExportBounds {
    Vec3 min;
    Vec3 max;

    bool operator==(const ExportBounds&) const = default;
};

// The world bounds of every wall solid of the project (wallSolids of each floor raised from its elevation to its
// height). Empty when the plan has no walls. rounding is the width the build rounds the upright corners with: a
// corner that points along an axis then ends up to where its rounding starts, so the bounds of a turned wall are a
// little smaller. A flat face reaches as far as before.
std::optional<ExportBounds> expectedWallBounds(const Project& project, double rounding = 0.0);

// The rounding the walls of a build or kit of the project have, in metres. A corner it does not fit has less.
double wallRoundingWidth(const Project& project);

// The export profiles above. Names in files: "plain", "unreal".
enum class ExportProfile { Plain, Unreal };

std::string_view exportProfileName(ExportProfile profile);
std::optional<ExportProfile> exportProfileFromName(std::string_view name);

struct ExportSettings {
    bool force = false; // write even when checks fail (DESIGN.md section 7.17: "unless the user overrides them")
    bool write = true;  // false runs the checks only and writes nothing
    ExportProfile profile = ExportProfile::Plain;
    ExportShaping shaping;  // hidden faces only by default; an engine link fills the rest (UnrealLink.h)
    ExportBudget budget;    // runExport overwrites it with the project's budget; the job's texture_budget
    // Issues 183 and 184, plain profile only (an engine link sets neither). The file format by its ExportFormat id
    // (ExportFormat.h), job "format", written only when not "fbx"; and the textures inside the file, job
    // "embed_textures": true, written only when true and ignored for a format that always embeds.
    std::string format = "fbx";
    bool embedTextures = false;
    // 0.5.4, plain profile only. Job "lod_groups": true, written only when true: the worker writes the simpler distance
    // versions of the meshes that are worth it into the same file as an LOD group (FBX LodGroup, or named nodes in a GLB).
    bool lodGroups = false;
    // Issue 252. The light budget worked out from the gameplay data (LightBudgetPlan.h); core fills it before the job
    // is made. Empty (not enabled) writes nothing.
    LightBudgetPlan lights;
    bool operator==(const ExportSettings&) const = default;
};

// One file the worker wrote.
struct ExportFileOutput {
    std::string group;
    std::string file; // the file name inside the staging folder
    long long objects = 0;
    long long triangles = 0;
    std::string name; // the group's name; filled by core from its groups, never read from the result
    std::string role; // "parts" for a group's file of Plynth-made parts (issue 169); empty for the shell's file
    int slotCount = 0;                    // material slots over the file's meshes; 0 when the result has none
    std::vector<ExportMeshOutput> meshes; // each mesh of the file in file order; empty when the result has none
    // Issue 241, incremental export. hash: SHA-1 of what decides the file's bytes (the sorted hashes of its meshes and
    // collision meshes, their names and slot names, the format, embed_textures and the worker's maker version), 40 hex
    // digits, empty when not worked out ("hash"). reused: the worker copied the last export's file ("reused", only when true).
    std::string hash;
    bool reused = false;

    bool operator==(const ExportFileOutput&) const = default;
};

// One library asset (and variant) the parts file places (issue 169): what the engine needs to make its slots.
struct ExportPartsAsset {
    std::string asset;
    std::string variant; // empty for the plain asset
    std::vector<std::string> hiddenParts;
    std::map<std::string, std::string> materials; // slot material name to library material id

    bool operator==(const ExportPartsAsset&) const = default;
};

// One picture of a library asset's materials, for the performance report: the image's name and what it takes in an
// engine before compression.
struct ExportAssetTexture {
    std::string key;
    long long memory = 0;

    bool operator==(const ExportAssetTexture&) const = default;
};

// What the performance report counts for one library asset mesh (an asset and variant) in the parts file: the slots
// and triangles of one placement, its pictures, and the floor of every placement. triangles is -1 when it was not
// measured. The mesh itself is in the engine's library, not in the export.
struct ExportPartsMesh {
    std::string mesh;
    std::string asset;
    std::string variant;
    int slotCount = 0;
    long long triangles = -1;
    std::vector<ExportAssetTexture> textures;
    bool texturesUnknown = false;          // a picture could not be sized, so textures leaves it out
    std::vector<std::string> floors;       // one entry for each placement

    bool operator==(const ExportPartsMesh&) const = default;
};

// The parts file the worker wrote (issue 169): <Stem>_parts.json, every library asset placement.
struct ExportPartsOutput {
    std::string file; // the file name inside the staging folder
    long long placements = 0;
    std::vector<ExportPartsAsset> assets;
    std::vector<ExportPartsMesh> meshes; // empty when the result has none

    bool operator==(const ExportPartsOutput&) const = default;
};

// The kit file the worker wrote.
struct ExportKitOutput {
    std::string file; // the file name inside the staging folder
    int pieces = 0;
    long long objects = 0; // piece meshes and their collision
    long long triangles = 0;
    std::vector<ExportMeshOutput> meshes; // each piece mesh, for the performance report; empty when the result has none
    std::vector<std::string> covers; // the kinds of object the group files no longer hold ("walls", "floor", "ceiling")
    std::vector<std::string> merged; // the pieces whose placements the worker joined into the shell (mergeParts), by id

    bool operator==(const ExportKitOutput&) const = default;
};

// The end of the names of the moving pieces' FBX file and data file, next to the group files in export/.
inline constexpr std::string_view kOpeningsFileSuffix = "_Openings.fbx";
inline constexpr std::string_view kOpeningsDataSuffix = "_openings.json";

// The end of the stem of the outside only version's file and of its data file, next to the group files in export/.
inline constexpr std::string_view kExteriorFileStemSuffix = "_Exterior"; // <Stem>_Exterior.<format>
inline constexpr std::string_view kExteriorDataSuffix = "_exterior.json";

// The outside only version of the building (issue 256): <Stem>_Exterior.<format> and its data file, as the worker wrote
// them (shaping.exterior_only). The data file lists each mesh with its hash, slot names and triangles.
struct ExportExteriorOutput {
    std::string file;      // the mesh file name inside the staging folder
    std::string data;      // the JSON file beside it
    int meshes = 0;
    long long triangles = 0;
    long long backPlanes = 0; // openings closed with a back plane

    bool operator==(const ExportExteriorOutput&) const = default;
};

// How the faces were told inside from outside (issue 123), when the job asked for the split or the outside only version.
struct ExportInteriorSplit {
    long long insideFaces = 0;
    long long outsideFaces = 0;
    long long insideTriangles = 0;
    long long outsideTriangles = 0;
    long long splitObjects = 0;                 // meshes cut in two; 0 unless the job asked for the split
    std::vector<std::string> insideOpenings;    // plan ids of the doors and windows in inside walls

    bool operator==(const ExportInteriorSplit&) const = default;
};

// The end of the name of the file that says how an engine reads the room pictures of the fake interiors (issue 257).
inline constexpr std::string_view kInteriorsFileSuffix = "_interiors.json";
inline constexpr std::string_view kMovingPiecesFileSuffix = "_openings.json";

// The room pictures of the fake interiors, made only when the export asked for them. rooms is 0 and atlas empty when the
// building has no room large enough to picture.
struct ExportInteriors {
    int rooms = 0;
    std::string atlas;               // inside the export folder, "Textures/T_<Stem>_Interiors.png"
    int columns = 0;
    int rows = 0;
    std::array<double, 3> roomSize{}; // width, height and depth in metres every room of the atlas is shown at
    std::filesystem::path file;      // <Stem>_interiors.json; absolute in an export report

    bool operator==(const ExportInteriors&) const = default;
};

// What a shell only export holds, for a building that is never entered: everything is drawn at its full detail, without the
// far version.
struct ExportShellOnly {
    long long triangles = 0;        // for every placement
    long long meshes = 0;           // different meshes
    long long textures = 0;         // pictures in the export's Textures folder
    long long backPlanes = 0;       // the planes behind doors, windows and fixed glass
    long long leftOutTriangles = 0; // what cannot be seen from outside, for every placement

    bool operator==(const ExportShellOnly&) const = default;
};

// The file of the door leaves and window sashes that swing, and its data file, as the worker wrote them (the
// unreal profile only).
struct ExportOpeningsOutput {
    std::string file; // the FBX file name inside the staging folder
    std::string data; // the JSON file beside it that says where each piece hinges
    int pieces = 0;
    long long triangles = 0;

    bool operator==(const ExportOpeningsOutput&) const = default;
};

}
