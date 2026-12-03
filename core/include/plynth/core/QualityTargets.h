#pragma once

#include "Command.h"
#include "ExportBudget.h"
#include "Project.h"
#include "Status.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Quality targets (issues 114 and 115, plan 0.4.1). A target is a named set of export numbers: texture caps, the
// budget, whether the engine uses Nanite and how many LODs a mesh without Nanite gets, the collision kind and
// whether the occlusion, roughness and metallic maps are packed. Targets are registry entries: one file each in
// core/src/quality/targets/ with a QualityTargetRegistrar at namespace scope. The built-in targets are "full" (the
// default: no caps, nothing reduced), "pc_high", "console" and "mobile".
//
// ProjectSettings::qualityTarget ("quality_target" in project.json, written only when not "full") names the target.
// Picking one writes its numbers into the budget in one undo step (SetQualityTargetCommand), so the budget stays
// the one thing the export applies.

struct QualityTarget {
    std::string id;
    std::string name;
    int sortKey = 0;                          // targets are listed by this key, then by id
    int materials = kDefaultMaterialBudget;
    std::optional<int> textureSize;           // empty: full size
    std::optional<int> smallItemTextureSize;  // empty: full size
    long long buildingTriangles = kDefaultBuildingTriangles;
    long long itemTriangles = kDefaultItemTriangles;
    bool nanite = false;
    int lodCount = 0;                         // for meshes without Nanite
    std::string collision = "simple";         // "simple" or "detailed"
    bool packOrm = false;
    std::vector<std::string> extras;          // further engine neutral switches the target turns on

    bool operator==(const QualityTarget&) const = default;
};

// Adds a target. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerQualityTarget(QualityTarget target);

// Registers a target while the program starts.
struct QualityTargetRegistrar {
    explicit QualityTargetRegistrar(QualityTarget target);
};

// The target with this id. Null when there is none.
const QualityTarget* findQualityTarget(std::string_view id);

// Every registered target, sorted by sortKey and then id.
std::vector<const QualityTarget*> allQualityTargets();

// Sets the project's quality target and writes its numbers into the budget, as one undo step. InvalidValue when the
// id is not registered.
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
