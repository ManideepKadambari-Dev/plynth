#include "plynth/core/commands/StairAssetCommands.h"

#include "plynth/core/Stairs.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace plynth {

namespace {

// A stair and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    Stair* stair = nullptr;
};

// Finds a stair anywhere in the plan.
Located locate(Project& project, const Id& stairId)
{
    Located found;
    for (Floor& floor : project.plan.floors) {
        if (Stair* stair = findStair(floor, stairId)) {
            found.floor = &floor;
            found.stair = stair;
            break;
        }
    }
    return found;
}

// The refusal for a stair that is not there.
Status noStair(const Id& stairId)
{
    return fail(ErrorCode::NotFound, "There is no stair " + stairId + ".");
}

// The refusal for a stair without an asset.
Status noAsset(const Id& stairId)
{
    return fail(ErrorCode::InvalidValue, "Stair " + stairId + " is not built from an asset.");
}

}

SetStairAssetCommand::SetStairAssetCommand(Id stairId, std::optional<StairAsset> asset)
    : stairId_(std::move(stairId)), asset_(std::move(asset))
{
}

std::string SetStairAssetCommand::name() const
{
    return asset_ ? "Set stair asset" : "Remove stair asset";
}

// Puts the asset on, keeping the look only when it is the same asset, and checks the stair.
Status SetStairAssetCommand::apply(Project& project)
{
    const Located found = locate(project, stairId_);
    if (!found.stair) return noStair(stairId_);
    Stair changed = *found.stair;
    if (asset_) {
        StairAsset next = *asset_;
        const bool same = found.stair->asset && found.stair->asset->id == next.id;
        next.materials = same ? found.stair->asset->materials : std::vector<ItemMaterial>{};
        next.hiddenParts = same ? found.stair->asset->hiddenParts : std::vector<std::string>{};
        changed.asset = std::move(next);
    } else {
        changed.asset.reset();
    }
    if (const Status s = checkStair(changed); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = found.stair->asset;
    found.stair->asset = std::move(changed.asset);
    return {};
}

void SetStairAssetCommand::undo(Project& project)
{
    const Located found = locate(project, stairId_);
    if (found.stair) found.stair->asset = previous_;
}

unsigned SetStairAssetCommand::changes() const
{
    return Change::Stairs;
}

Id SetStairAssetCommand::floorId() const
{
    return floorId_;
}

SetStairAssetTopCommand::SetStairAssetTopCommand(Id stairId, double top, int mergeKey)
    : stairId_(std::move(stairId)), top_(top), mergeKey_(mergeKey)
{
}

std::string SetStairAssetTopCommand::name() const
{
    return "Set top step height";
}

// Sets the top step height when it is above 0 and within the asset's height.
Status SetStairAssetTopCommand::apply(Project& project)
{
    const Located found = locate(project, stairId_);
    if (!found.stair) return noStair(stairId_);
    if (!found.stair->asset) return noAsset(stairId_);
    const double height = found.stair->asset->size.height;
    if (!(std::isfinite(top_) && top_ > 0.0 && top_ <= height + 1e-9)) {
        return fail(ErrorCode::InvalidValue, "The top step height must be above 0 and at most the asset's height.");
    }
    floorId_ = found.floor->id;
    previous_ = found.stair->asset->top;
    found.stair->asset->top = top_;
    return {};
}

void SetStairAssetTopCommand::undo(Project& project)
{
    const Located found = locate(project, stairId_);
    if (found.stair && found.stair->asset) found.stair->asset->top = previous_;
}

unsigned SetStairAssetTopCommand::changes() const
{
    return Change::Stairs;
}

Id SetStairAssetTopCommand::floorId() const
{
    return floorId_;
}

// Folds the next change of the same stair and key into this one.
bool SetStairAssetTopCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetStairAssetTopCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->stairId_ != stairId_) return false;
    top_ = other->top_;
    return true;
}

SetStairSlotMaterialCommand::SetStairSlotMaterialCommand(Id stairId, std::string slot, std::optional<std::string> material)
    : stairId_(std::move(stairId)), slot_(std::move(slot)), material_(std::move(material))
{
}

std::string SetStairSlotMaterialCommand::name() const
{
    return material_ ? "Set stair material" : "Clear stair material";
}

// Puts the material on the slot, or takes the slot's entry away, then checks the stair.
Status SetStairSlotMaterialCommand::apply(Project& project)
{
    const Located found = locate(project, stairId_);
    if (!found.stair) return noStair(stairId_);
    if (!found.stair->asset) return noAsset(stairId_);
    std::vector<ItemMaterial> materials = found.stair->asset->materials;
    const auto at = std::find_if(materials.begin(), materials.end(), [this](const ItemMaterial& m) { return m.slot == slot_; });
    if (material_) {
        if (at != materials.end()) at->material = *material_;
        else materials.push_back({slot_, *material_});
        std::sort(materials.begin(), materials.end(), [](const ItemMaterial& a, const ItemMaterial& b) { return a.slot < b.slot; });
    } else if (at != materials.end()) {
        materials.erase(at);
    }
    floorId_ = found.floor->id;
    previous_ = found.stair->asset->materials;
    if (materials == previous_) return {};
    Stair changed = *found.stair;
    changed.asset->materials = materials;
    if (const Status s = checkStair(changed); !s.ok()) return s;
    found.stair->asset->materials = std::move(materials);
    return {};
}

void SetStairSlotMaterialCommand::undo(Project& project)
{
    const Located found = locate(project, stairId_);
    if (found.stair && found.stair->asset) found.stair->asset->materials = previous_;
}

unsigned SetStairSlotMaterialCommand::changes() const
{
    return Change::Stairs;
}

Id SetStairSlotMaterialCommand::floorId() const
{
    return floorId_;
}

SetStairPartHiddenCommand::SetStairPartHiddenCommand(Id stairId, std::string part, bool hidden)
    : stairId_(std::move(stairId)), part_(std::move(part)), hidden_(hidden)
{
}

std::string SetStairPartHiddenCommand::name() const
{
    return hidden_ ? "Hide stair part" : "Show stair part";
}

// Adds the part to the hidden list or takes it off, then checks the stair.
Status SetStairPartHiddenCommand::apply(Project& project)
{
    const Located found = locate(project, stairId_);
    if (!found.stair) return noStair(stairId_);
    if (!found.stair->asset) return noAsset(stairId_);
    std::vector<std::string> hidden = found.stair->asset->hiddenParts;
    const auto at = std::find(hidden.begin(), hidden.end(), part_);
    if (hidden_) {
        if (at == hidden.end()) hidden.push_back(part_);
        std::sort(hidden.begin(), hidden.end());
    } else if (at != hidden.end()) {
        hidden.erase(at);
    }
    floorId_ = found.floor->id;
    previous_ = found.stair->asset->hiddenParts;
    if (hidden == previous_) return {};
    Stair changed = *found.stair;
    changed.asset->hiddenParts = hidden;
    if (const Status s = checkStair(changed); !s.ok()) return s;
    found.stair->asset->hiddenParts = std::move(hidden);
    return {};
}

void SetStairPartHiddenCommand::undo(Project& project)
{
    const Located found = locate(project, stairId_);
    if (found.stair && found.stair->asset) found.stair->asset->hiddenParts = previous_;
}

unsigned SetStairPartHiddenCommand::changes() const
{
    return Change::Stairs;
}

Id SetStairPartHiddenCommand::floorId() const
{
    return floorId_;
}

ResetStairLookCommand::ResetStairLookCommand(Id stairId) : stairId_(std::move(stairId)) {}

std::string ResetStairLookCommand::name() const
{
    return "Reset stair look";
}

// Empties both lists.
Status ResetStairLookCommand::apply(Project& project)
{
    const Located found = locate(project, stairId_);
    if (!found.stair) return noStair(stairId_);
    if (!found.stair->asset) return noAsset(stairId_);
    floorId_ = found.floor->id;
    previousMaterials_ = found.stair->asset->materials;
    previousHidden_ = found.stair->asset->hiddenParts;
    found.stair->asset->materials.clear();
    found.stair->asset->hiddenParts.clear();
    return {};
}

void ResetStairLookCommand::undo(Project& project)
{
    const Located found = locate(project, stairId_);
    if (!found.stair || !found.stair->asset) return;
    found.stair->asset->materials = previousMaterials_;
    found.stair->asset->hiddenParts = previousHidden_;
}

unsigned ResetStairLookCommand::changes() const
{
    return Change::Stairs;
}

Id ResetStairLookCommand::floorId() const
{
    return floorId_;
}

}
