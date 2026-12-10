#pragma once

#include "ExportBudget.h"
#include "ExportJob.h"
#include "ExportMaterials.h"
#include "Plan.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// What a building costs an engine, for the whole building and for each floor (issue 255). Core works it out after
// the export worker, from what the worker measured (ExportJob.h: each mesh's triangles, slots, floor and material
// names, the pictures with their sizes, the lights) and the export's materials, so the Export page, the Unreal link
// section, "plynth export performance" and the export report all show the same numbers. It is measured on what the
// export holds, so the plain export has no lights (its files carry none).
//
// The counts:
//   meshes         mesh objects drawn; an instanced mesh counts once for each placement
//   triangles      triangles drawn, each placement of an instanced mesh counted
//   drawCalls      meshes times material slots: each mesh adds its slots (at least 1), each placement of an
//                  instanced mesh adds the slots again
//   textures       different pictures the meshes show
//   textureMemory  bytes in an engine before compression: the pictures' pixels times channels, a third more for
//                  their smaller copies (the worker's "memory", else 4 bytes a pixel)
//   libraryPlacements  how many of the meshes are placements of library assets (the parts file of the Unreal Engine
//                  link): the asset is in the engine's library, but each placement is a real draw call there, so
//                  it counts with the slots, triangles and pictures the worker measured on the asset
//   lights         lights the export holds
//   shadowLights   the lights among them that cast shadows
//
// trianglesPartial and memoryPartial say that something counted is not fully known: a library placement whose
// triangles were not measured counts its draw calls and adds no triangles, and a picture of an asset that could not
// be sized adds no memory. They are written only when true, so a figure with them is "at least".
//
// The kit (the Unreal Engine link with the kit on) is counted as its pieces are placed: each placement of a piece
// adds that piece's meshes, triangles, draw calls and pictures, at the detail the kit file holds (LOD0 only; the
// distance versions in Textures/Lods are never counted). The kit is a second way to build the same building, so
// with it on the totals hold the shell and the placed pieces; "kit" says how much of the totals the pieces are.
//
// A floor row counts the meshes built on that floor. Its textures are those its meshes show, so a picture two
// floors share counts on both and the floor rows can add up to more than the building's texture memory. The
// building's textures are every picture the export wrote, so one no mesh shows still counts. A mesh that joins
// several floors (a group joined without splitting by floor) gives each floor its triangles; its meshes, draw
// calls and textures go to the row with the empty id, "Not on one floor", which also holds what was built outside
// every floor. That row is only listed when it holds something. The floor rows plus that row add up to the
// building for meshes, triangles, draw calls, lights and shadow lights.
struct PerformanceCounts {
    int meshes = 0;
    long long triangles = 0;
    long long drawCalls = 0;
    int textures = 0;
    long long textureMemory = 0;
    int lights = 0;
    int shadowLights = 0;
    int libraryPlacements = 0;
    bool trianglesPartial = false;
    bool memoryPartial = false;

    bool operator==(const PerformanceCounts&) const = default;
};

struct PerformanceFloor {
    Id id;            // the plan floor id; empty for the row of what is not on one floor
    std::string name; // the floor's name, or "Not on one floor"
    PerformanceCounts counts;

    bool operator==(const PerformanceFloor&) const = default;
};

struct PerformanceReport {
    bool measured = false; // false for a report from before this field, or an export that stopped before the worker
    PerformanceCounts building;
    std::vector<PerformanceFloor> floors; // plan order, then the row with the empty id when it holds something
    std::optional<PerformanceCounts> kit; // what the placed kit pieces add, already in the totals; empty without a kit

    bool operator==(const PerformanceReport&) const = default;
};

// The floors of a plan for the measure: id and name, in plan order.
struct PerformanceFloorName {
    Id id;
    std::string name;

    bool operator==(const PerformanceFloorName&) const = default;
};
std::vector<PerformanceFloorName> performanceFloorNames(const Plan& plan);

// One placement of a kit piece: the piece's mesh name in the kit file and the floor it stands on.
struct PerformanceKitPlacement {
    std::string mesh;
    std::string floor;

    bool operator==(const PerformanceKitPlacement&) const = default;
};

// Measures one export. materials is the export's material set (null when the export stopped before it was worked
// out: floors then show no textures). floors lists the plan's floors; a mesh or light on a floor not listed goes to
// the row with the empty id. kitPlacements are the placements of the kit written with the export, empty without
// one; a placement whose mesh the worker did not measure adds nothing.
PerformanceReport measurePerformance(const ExportWorkerOutput& output, const ExportMaterialSet* materials,
                                     const std::vector<PerformanceFloorName>& floors,
                                     const std::vector<PerformanceKitPlacement>& kitPlacements = {});

// One limit of the budget that the measure is over.
struct PerformanceOver {
    std::string limit;   // "draw_calls", "texture_memory", "lights" or "shadow_lights"
    std::string floor;   // empty: the whole building (budgets apply to the whole building)
    long long value = 0; // what the building has
    long long budget = 0;
    std::string message; // one plain sentence

    bool operator==(const PerformanceOver&) const = default;
};

// The limits of the budget the report is over, in the order draw calls, texture memory, lights, shadow lights. A
// limit that is not set is never over, and an unmeasured report is over nothing.
std::vector<PerformanceOver> performanceOver(const PerformanceReport& report, const ExportBudget& budget);

// A byte count in plain words: "512 MB", "1.5 GB", "800 KB". Binary units with the usual names.
std::string memoryWords(long long bytes);

// The report's JSON form, schema/export-report.schema.json "performance":
//   {"building": counts, "floors": [{"id", "name", "counts"}]}
// counts: {"meshes", "triangles", "draw_calls", "textures", "texture_memory", "lights", "shadow_lights"} and,
// only when they apply, "library_placements", "triangles_partial": true and "memory_partial": true. "kit" is
// counts of the placed kit pieces and is written only with a kit. The
// row without a floor has "id": "" and is last. "over" lists what is over the budget ({"limit", "value",
// "budget", "message"}) and is written only when something is.
Json performanceToJson(const PerformanceReport& report, const ExportBudget& budget);

// Reads it back; "over" is ignored because it follows from the budget. Empty when json is null; BadFile through
// status, with where the bad field is, when a field has the wrong type or is missing.
std::optional<PerformanceReport> performanceFromJson(const Json& json, Status& status);

}
