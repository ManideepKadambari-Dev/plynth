#include "plynth/core/commands/PartAssetCommands.h"

#include "plynth/core/PartAssets.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// The asset field of one role of a part, or the refusal saying why there is none.
struct Field {
    std::optional<PartAsset>* field = nullptr;
    Status status;
};

// Finds the field the commands change.
Field findField(Project& project, const Id& part, const std::string& role)
{
    Field out;
    out.field = partAssetField(project.plan, part, role);
    if (out.field) return out;
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(project.plan, part);
    if (roles.empty()) {
        out.status = fail(ErrorCode::NotFound, "There is no part " + part + " that takes an asset.");
        return out;
    }
    std::string names;
    for (const PartAssetRoleOf& r : roles) names += (names.empty() ? "" : ", ") + r.role.role;
    out.status = fail(ErrorCode::NotFound, "Part " + part + " has no role " + role + ". Its roles: " + names + ".");
    return out;
}

// The materials sorted by slot, the last one given for a slot kept, and the hidden parts sorted, each once.
void tidyLook(std::vector<ItemMaterial>& materials, std::vector<std::string>& hidden)
{
    std::vector<ItemMaterial> tidy;
    for (auto it = materials.rbegin(); it != materials.rend(); ++it) {
        const bool seen = std::any_of(tidy.begin(), tidy.end(), [&](const ItemMaterial& m) { return m.slot == it->slot; });
        if (!seen) tidy.push_back(*it);
    }
    std::sort(tidy.begin(), tidy.end(), [](const ItemMaterial& a, const ItemMaterial& b) { return a.slot < b.slot; });
    materials = std::move(tidy);
    std::sort(hidden.begin(), hidden.end());
    hidden.erase(std::unique(hidden.begin(), hidden.end()), hidden.end());
}

}

SetPartAssetCommand::SetPartAssetCommand(Id part, std::string role, std::optional<PartAsset> asset)
    : part_(std::move(part)), role_(std::move(role)), asset_(std::move(asset))
{
}

std::string SetPartAssetCommand::name() const
{
    return asset_ ? "Set part asset" : "Remove part asset";
}

// Puts the asset on the role, keeping the look only when it is the same asset, or takes it off.
Status SetPartAssetCommand::apply(Project& project)
{
    const Field found = findField(project, part_, role_);
    if (!found.field) return found.status;
    std::optional<PartAsset> next;
    if (asset_) {
        next = PartAsset{};
        next->id = asset_->id;
        next->size = asset_->size;
        const std::optional<PartAsset>& current = *found.field;
        if (current && current->id == next->id) {
            next->materials = current->materials;
            next->hiddenParts = current->hiddenParts;
        }
        if (const Status s = checkPartAssetValues(*next, ""); !s.ok()) return s;
    }
    previous_ = *found.field;
    *found.field = std::move(next);
    return {};
}

void SetPartAssetCommand::undo(Project& project)
{
    const Field found = findField(project, part_, role_);
    if (found.field) *found.field = previous_;
}

unsigned SetPartAssetCommand::changes() const
{
    return Change::Content;
}

SetPartAssetLookCommand::SetPartAssetLookCommand(Id part, std::string role, std::vector<ItemMaterial> materials,
                                                 std::vector<std::string> hiddenParts, int mergeKey)
    : part_(std::move(part)),
      role_(std::move(role)),
      materials_(std::move(materials)),
      hiddenParts_(std::move(hiddenParts)),
      mergeKey_(mergeKey)
{
    tidyLook(materials_, hiddenParts_);
}

std::string SetPartAssetLookCommand::name() const
{
    return "Change part asset look";
}

// Sets both lists of the role's asset.
Status SetPartAssetLookCommand::apply(Project& project)
{
    const Field found = findField(project, part_, role_);
    if (!found.field) return found.status;
    if (!found.field->has_value()) {
        return fail(ErrorCode::InvalidValue, "The " + role_ + " of " + part_ + " has no asset.");
    }
    PartAsset changed = **found.field;
    changed.materials = materials_;
    changed.hiddenParts = hiddenParts_;
    if (const Status s = checkPartAssetValues(changed, ""); !s.ok()) return s;
    previousMaterials_ = (*found.field)->materials;
    previousHidden_ = (*found.field)->hiddenParts;
    **found.field = std::move(changed);
    return {};
}

void SetPartAssetLookCommand::undo(Project& project)
{
    const Field found = findField(project, part_, role_);
    if (!found.field || !found.field->has_value()) return;
    (*found.field)->materials = previousMaterials_;
    (*found.field)->hiddenParts = previousHidden_;
}

unsigned SetPartAssetLookCommand::changes() const
{
    return Change::Content;
}

// Folds the next look change of the same part, role and key into this one.
bool SetPartAssetLookCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetPartAssetLookCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->part_ != part_ || other->role_ != role_) {
        return false;
    }
    materials_ = other->materials_;
    hiddenParts_ = other->hiddenParts_;
    return true;
}

}
