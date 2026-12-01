#pragma once

#include "../Command.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Changes to how one placed asset looks (Plan.h, Item::materials and Item::hiddenParts). Commands do not know the
// library: the app and the CLI check the slot or part against the asset first (catalog/ItemOverrides.h). Each
// changes Items only. NotFound for an unknown item, InvalidValue for a generator item or what checkPlan refuses.

// Puts a library material on one material slot of a placed asset, or takes it off again (material empty), so the
// slot shows the asset's own material. Setting the material a slot already has changes nothing.
class SetItemMaterialCommand : public Command {
public:
    SetItemMaterialCommand(Id itemId, std::string slot, std::optional<std::string> material);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    std::string slot_;
    std::optional<std::string> material_;
    Id floorId_;
    std::vector<ItemMaterial> previous_;
};

// Hides one part of a placed asset (hidden true) or shows it again. Hiding a hidden part or showing a shown one
// changes nothing.
class SetItemPartHiddenCommand : public Command {
public:
    SetItemPartHiddenCommand(Id itemId, std::string part, bool hidden);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    std::string part_;
    bool hidden_;
    Id floorId_;
    std::vector<std::string> previous_;
};

// Takes every material and every hidden part off a placed asset in one step ("Reset look").
class ResetItemLookCommand : public Command {
public:
    explicit ResetItemLookCommand(Id itemId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id itemId_;
    Id floorId_;
    std::vector<ItemMaterial> previousMaterials_;
    std::vector<std::string> previousHidden_;
};

}
