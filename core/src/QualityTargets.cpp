#include "plynth/core/QualityTargets.h"

#include <algorithm>
#include <mutex>
#include <utility>

namespace plynth {

namespace {

// The registered targets. Each is kept behind a pointer so the pointers handed out stay valid.
struct Registry {
    std::mutex mutex;
    std::vector<std::unique_ptr<QualityTarget>> targets;
};

// The one registry.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether text is a lower case name: letters, digits and "_", starting with a letter, at most 64 characters.
bool lowerCaseName(std::string_view text)
{
    if (text.empty() || text.size() > 64) return false;
    if (text.front() < 'a' || text.front() > 'z') return false;
    return std::all_of(text.begin(), text.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

}

// Checks the values of one target.
Status checkQualityTarget(const QualityTarget& target)
{
    if (!lowerCaseName(target.id)) {
        return fail(ErrorCode::InvalidValue, "A quality target id must be a lower case name of letters, digits and \"_\" that starts with a letter.");
    }
    if (target.name.empty()) return fail(ErrorCode::InvalidValue, "The quality target " + target.id + " needs a name.");
    if (const Status s = checkExportBudget(qualityTargetBudget(target)); !s.ok()) {
        return fail(ErrorCode::InvalidValue, "The quality target " + target.id + " has a bad budget. " + s.message);
    }
    if (target.lodCount < 0 || target.lodCount > kMaxLodCount) {
        return fail(ErrorCode::InvalidValue,
                    "The quality target " + target.id + " must have from 0 to " + std::to_string(kMaxLodCount) + " distance versions.");
    }
    if (target.collision != "simple" && target.collision != "detailed") {
        return fail(ErrorCode::InvalidValue, "The collision of the quality target " + target.id + " must be simple or detailed.");
    }
    for (const std::string& extra : target.extras) {
        if (!lowerCaseName(extra)) {
            return fail(ErrorCode::InvalidValue, "Each extra of the quality target " + target.id + " must be a lower case name.");
        }
    }
    return {};
}

// Adds a target unless its id is taken or its values are refused.
bool registerQualityTarget(QualityTarget target)
{
    if (!checkQualityTarget(target).ok()) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.targets) {
        if (existing->id == target.id) return false;
    }
    r.targets.push_back(std::make_unique<QualityTarget>(std::move(target)));
    return true;
}

QualityTargetRegistrar::QualityTargetRegistrar(QualityTarget target)
{
    registerQualityTarget(std::move(target));
}

// Finds a target by id.
const QualityTarget* findQualityTarget(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& target : r.targets) {
        if (target->id == id) return target.get();
    }
    return nullptr;
}

// Every target, sorted by sort key and then id.
std::vector<const QualityTarget*> allQualityTargets()
{
    Registry& r = registry();
    std::vector<const QualityTarget*> out;
    {
        std::lock_guard lock(r.mutex);
        for (const auto& target : r.targets) out.push_back(target.get());
    }
    std::sort(out.begin(), out.end(), [](const QualityTarget* a, const QualityTarget* b) {
        if (a->sortKey != b->sortKey) return a->sortKey < b->sortKey;
        return a->id < b->id;
    });
    return out;
}

// The ids of every target as one phrase.
std::string qualityTargetIdList()
{
    std::string out;
    for (const QualityTarget* target : allQualityTargets()) {
        if (!out.empty()) out += ", ";
        out += target->id;
    }
    return out;
}

// The budget numbers of a target.
ExportBudget qualityTargetBudget(const QualityTarget& target)
{
    ExportBudget budget;
    budget.materials = target.materials;
    budget.textureSize = target.textureSize;
    budget.smallItemTextureSize = target.smallItemTextureSize;
    budget.buildingTriangles = target.buildingTriangles;
    budget.itemTriangles = target.itemTriangles;
    return budget;
}

// Puts a target's engine switches on the shaping.
void applyQualityTarget(ExportShaping& shaping, const QualityTarget& target)
{
    shaping.nanite = target.nanite;
    shaping.lodCount = target.lodCount;
    shaping.collision = target.collision;
    shaping.extras = target.extras;
    shaping.packOrm = shaping.packOrm || target.packOrm;
    for (const std::string& extra : target.extras) {
        if (extra == "atlas") shaping.atlas = true;
        if (extra == "trim_sheet") shaping.trimSheet = true;
        if (extra == "bake_wear") shaping.bakeWear = true;
    }
}

// Puts the project's target on the shaping, when that target is known.
void applyProjectQualityTarget(ExportShaping& shaping, const ProjectSettings& settings)
{
    if (const QualityTarget* target = findQualityTarget(settings.qualityTarget)) applyQualityTarget(shaping, *target);
}

// A target in its JSON form.
Json qualityTargetToJson(const QualityTarget& target)
{
    const auto cap = [](const std::optional<int>& size) { return size ? Json(*size) : Json(nullptr); };
    Json json = Json::object();
    json["id"] = target.id;
    json["name"] = target.name;
    json["description"] = target.description;
    json["materials"] = target.materials;
    json["texture_size"] = cap(target.textureSize);
    json["small_item_texture_size"] = cap(target.smallItemTextureSize);
    json["building_triangles"] = target.buildingTriangles;
    json["item_triangles"] = target.itemTriangles;
    json["nanite"] = target.nanite;
    json["lod_count"] = target.lodCount;
    json["collision"] = target.collision;
    json["pack_orm"] = target.packOrm;
    json["extras"] = target.extras;
    return json;
}

SetQualityTargetCommand::SetQualityTargetCommand(std::string id) : id_(std::move(id)) {}

std::string SetQualityTargetCommand::name() const
{
    return "Set quality target";
}

// Sets the target and writes its numbers into the budget.
Status SetQualityTargetCommand::apply(Project& project)
{
    const QualityTarget* target = findQualityTarget(id_);
    if (!target) {
        return fail(ErrorCode::InvalidValue, "There is no quality target \"" + id_ + "\". The targets are " + qualityTargetIdList() + ".");
    }
    previous_ = project.settings;
    project.settings.qualityTarget = target->id;
    // The performance limits are the project's own choice, so a target keeps them.
    ExportBudget budget = qualityTargetBudget(*target);
    budget.drawCalls = previous_.budget.drawCalls;
    budget.textureMemory = previous_.budget.textureMemory;
    budget.lights = previous_.budget.lights;
    budget.shadowLights = previous_.budget.shadowLights;
    // So are the choices that keep an export light (BudgetChoices.h).
    budget.partTextures = previous_.budget.partTextures;
    budget.lightBudget = previous_.budget.lightBudget;
    budget.cull = previous_.budget.cull;
    budget.farProxy = previous_.budget.farProxy;
    project.settings.budget = budget;
    return {};
}

// Puts the target and the budget back.
void SetQualityTargetCommand::undo(Project& project)
{
    project.settings.qualityTarget = previous_.qualityTarget;
    project.settings.budget = previous_.budget;
}

unsigned SetQualityTargetCommand::changes() const
{
    return Change::Settings;
}

}
