#pragma once

#include "Command.h"
#include "ExportBudget.h"
#include "Project.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Quality targets (issues 114 and 115, plan 0.4.1). A target is a named set of export numbers: texture caps, the
// budget, whether the engine uses Nanite and how many LODs a mesh without Nanite gets, the collision kind and
// whether the occlusion, roughness and metallic maps are packed. Targets are registry entries: one file each in
// core/src/quality/targets/ with a QualityTargetRegistrar at namespace scope. The built-in targets are "full" (the
// default: no caps, nothing reduced), "pc_high", "console" and "mobile".
//
// ProjectSettings::qualityTarget ("quality_target" in project.json, written only when not "full") names the target.
// Picking one writes its numbers into the budget in one undo step (SetQualityTargetCommand), so the budget stays
// the one thing the export applies.

// The id of the default target, which keeps every texture and mesh at full detail.
inline constexpr std::string_view kFullQualityTarget = "full";

struct QualityTarget {
    std::string id;
    std::string name;
    std::string description;                  // one plain sentence for the app and the CLI
    int sortKey = 0;                          // targets are listed by this key, then by id
    int materials = kDefaultMaterialBudget;
    std::optional<int> textureSize;           // empty: full size
    std::optional<int> smallItemTextureSize;  // empty: full size
    long long buildingTriangles = kDefaultBuildingTriangles;
    long long itemTriangles = kDefaultItemTriangles;
    bool nanite = true;                       // the engine draws opaque meshes with its own detail system
    int lodCount = kDefaultLodCount;          // the most distance versions a mesh without it gets, 0 to kMaxLodCount
    std::string collision = "simple";         // "simple" or "detailed"
    bool packOrm = false;
    std::vector<std::string> extras;          // further engine neutral switches the target turns on

    bool operator==(const QualityTarget&) const = default;
};

// Checks a target. InvalidValue with one plain sentence when the id is not a lower case name of letters, digits
// and "_" starting with a letter (at most 64 characters), the name is empty, its budget fails checkExportBudget,
// lodCount is outside 0 to kMaxLodCount, collision is not "simple" or "detailed", or an extra is not a lower case
// name.
Status checkQualityTarget(const QualityTarget& target);

// Adds a target. False, and it is dropped, when its id is taken or checkQualityTarget refuses it.
bool registerQualityTarget(QualityTarget target);

// Registers a target while the program starts.
struct QualityTargetRegistrar {
    explicit QualityTargetRegistrar(QualityTarget target);
};

// The target with this id. Null when there is none.
const QualityTarget* findQualityTarget(std::string_view id);

// Every registered target, sorted by sortKey and then id.
std::vector<const QualityTarget*> allQualityTargets();

// The ids of every registered target, in the order of allQualityTargets, joined with ", ", for messages.
std::string qualityTargetIdList();

// The budget a target writes into the project: its materials, texture caps and triangle counts.
ExportBudget qualityTargetBudget(const QualityTarget& target);

// Sets the target's nanite, lodCount, collision and extras on the shaping, and packOrm when the target packs
// (a shaping that already packs keeps packing). An extra named "atlas", "trim_sheet" or "bake_wear" switches that
// choice on (never off). The full target changes nothing.
void applyQualityTarget(ExportShaping& shaping, const QualityTarget& target);

// The shaping of an export for the project's target: applyQualityTarget with the registered target of that id;
// an id that is not registered (a file from a newer Plynth) leaves the shaping as it is.
void applyProjectQualityTarget(ExportShaping& shaping, const ProjectSettings& settings);

// A target in its CLI and app form: {"id", "name", "description", "materials", "texture_size" (null: full size),
// "small_item_texture_size", "building_triangles", "item_triangles", "nanite", "lod_count", "collision",
// "pack_orm", "extras"}.
Json qualityTargetToJson(const QualityTarget& target);

// Sets the project's quality target and writes its numbers into the budget, as one undo step. InvalidValue when the
// id is not registered. Undo puts the target and the budget back as they were.
class SetQualityTargetCommand : public Command {
public:
    explicit SetQualityTargetCommand(std::string id);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings.
    unsigned changes() const override;

private:
    std::string id_;
    ProjectSettings previous_;
};

}
