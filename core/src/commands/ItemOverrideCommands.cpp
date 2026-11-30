#include "plynth/core/commands/ItemOverrideCommands.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// An item and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    Item* item = nullptr;
};

// Finds an item anywhere in the plan.
Located locate(Project& project, const Id& itemId)
{
    Located found;
    found.floor = findFloorContaining(project.plan, itemId);
    if (found.floor) found.item = findItem(*found.floor, itemId);
    if (!found.item) found.floor = nullptr;
    return found;
}

// The refusal for an item that is not there.
Status noItem(const Id& itemId)
{
    return fail(ErrorCode::NotFound, "There is no item " + itemId + ".");
}

// The refusal for an item that runs a generator.
Status generatorItem(const Id& itemId)
{
    return fail(ErrorCode::InvalidValue,
                "The item " + itemId + " runs a generator, so it has no materials or parts to change.");
}

// Puts the look in the item, then checks the plan; on a refusal the item is as it was.
Status setLook(Project& project, Item& item, std::vector<ItemMaterial> materials, std::vector<std::string> hidden)
{
    std::vector<ItemMaterial> oldMaterials = std::move(item.materials);
    std::vector<std::string> oldHidden = std::move(item.hiddenParts);
    item.materials = std::move(materials);
    item.hiddenParts = std::move(hidden);
    const Status status = checkPlan(project.plan);
    if (!status.ok()) {
        item.materials = std::move(oldMaterials);
        item.hiddenParts = std::move(oldHidden);
    }
    return status;
}

}

SetItemMaterialCommand::SetItemMaterialCommand(Id itemId, std::string slot, std::optional<std::string> material)
    : itemId_(std::move(itemId)), slot_(std::move(slot)), material_(std::move(material))
{
}

std::string SetItemMaterialCommand::name() const
{
    return material_ ? "Set item material" : "Clear item material";
}

// Puts the material on the slot, or takes the slot's entry away.
Status SetItemMaterialCommand::apply(Project& project)
{
    const Located found = locate(project, itemId_);
    if (!found.item) return noItem(itemId_);
    if (isGeneratorItem(*found.item)) return generatorItem(itemId_);
    std::vector<ItemMaterial> materials = found.item->materials;
    const auto at = std::find_if(materials.begin(), materials.end(), [this](const ItemMaterial& m) { return m.slot == slot_; });
    if (material_) {
        if (at != materials.end()) at->material = *material_;
        else materials.push_back({slot_, *material_});
        std::sort(materials.begin(), materials.end(), [](const ItemMaterial& a, const ItemMaterial& b) { return a.slot < b.slot; });
    } else if (at != materials.end()) {
        materials.erase(at);
    }
    floorId_ = found.floor->id;
    previous_ = found.item->materials;
    if (materials == previous_) return {};
    return setLook(project, *found.item, std::move(materials), found.item->hiddenParts);
}

void SetItemMaterialCommand::undo(Project& project)
{
    const Located found = locate(project, itemId_);
    if (found.item) found.item->materials = previous_;
}

unsigned SetItemMaterialCommand::changes() const
{
    return Change::Items;
}

Id SetItemMaterialCommand::floorId() const
{
    return floorId_;
}

SetItemPartHiddenCommand::SetItemPartHiddenCommand(Id itemId, std::string part, bool hidden)
    : itemId_(std::move(itemId)), part_(std::move(part)), hidden_(hidden)
{
}

std::string SetItemPartHiddenCommand::name() const
{
    return hidden_ ? "Hide item part" : "Show item part";
}

// Adds the part to the hidden list or takes it off.
Status SetItemPartHiddenCommand::apply(Project& project)
{
    const Located found = locate(project, itemId_);
    if (!found.item) return noItem(itemId_);
    if (isGeneratorItem(*found.item)) return generatorItem(itemId_);
    std::vector<std::string> hidden = found.item->hiddenParts;
    const auto at = std::find(hidden.begin(), hidden.end(), part_);
    if (hidden_) {
        if (at == hidden.end()) hidden.push_back(part_);
        std::sort(hidden.begin(), hidden.end());
    } else if (at != hidden.end()) {
        hidden.erase(at);
    }
    floorId_ = found.floor->id;
    previous_ = found.item->hiddenParts;
    if (hidden == previous_) return {};
    return setLook(project, *found.item, found.item->materials, std::move(hidden));
}

void SetItemPartHiddenCommand::undo(Project& project)
{
    const Located found = locate(project, itemId_);
    if (found.item) found.item->hiddenParts = previous_;
}

unsigned SetItemPartHiddenCommand::changes() const
{
    return Change::Items;
}

Id SetItemPartHiddenCommand::floorId() const
{
    return floorId_;
}

ResetItemLookCommand::ResetItemLookCommand(Id itemId) : itemId_(std::move(itemId)) {}

std::string ResetItemLookCommand::name() const
{
    return "Reset item look";
}

// Empties both lists.
Status ResetItemLookCommand::apply(Project& project)
{
    const Located found = locate(project, itemId_);
    if (!found.item) return noItem(itemId_);
    floorId_ = found.floor->id;
    previousMaterials_ = found.item->materials;
    previousHidden_ = found.item->hiddenParts;
    found.item->materials.clear();
    found.item->hiddenParts.clear();
    return {};
}

void ResetItemLookCommand::undo(Project& project)
{
    const Located found = locate(project, itemId_);
    if (!found.item) return;
    found.item->materials = previousMaterials_;
    found.item->hiddenParts = previousHidden_;
}

unsigned ResetItemLookCommand::changes() const
{
    return Change::Items;
}

Id ResetItemLookCommand::floorId() const
{
    return floorId_;
}

}
