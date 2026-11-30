#pragma once

#include "../Command.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Changes to the catalog asset a stair is built from and to its look (Plan.h, Stair::asset; StairAssets.h).
// Commands do not know the library: the app and the CLI make the StairAsset with stairAssetFor and check slots and
// parts with checkItemSlot and checkItemPart first. Each changes Stairs only and is one undo step. NotFound for an
// unknown stair, InvalidValue for what checkStair refuses.

// Puts an asset on a stair, swaps it for another, or takes it off (asset empty) so the stair's type builds its
// steps again. Only the id, size and top of asset are used: the stair keeps its look when the id is the one it has
// (a new size or top), and starts with an empty look otherwise. InvalidValue "A ramp cannot use a stair asset." on
// a ramp.
class SetStairAssetCommand : public Command {
public:
    SetStairAssetCommand(Id stairId, std::optional<StairAsset> asset);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id stairId_;
    std::optional<StairAsset> asset_;
    Id floorId_;
    std::optional<StairAsset> previous_;
};

// Sets the height of the asset's top step (StairAsset::top), for an asset whose guess was wrong. InvalidValue
// "Stair s2 is not built from an asset." without one, and for a top that is not above 0 or above the asset's
// height. Changes with the same non zero mergeKey and stair merge into one undo step, for a spin box.
class SetStairAssetTopCommand : public Command {
public:
    SetStairAssetTopCommand(Id stairId, double top, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id stairId_;
    double top_;
    int mergeKey_;
    Id floorId_;
    double previous_ = 0.0;
};

// Puts a library material on one material slot of a stair's asset, or takes it off again (material empty).
// InvalidValue "Stair s2 is not built from an asset." without one. Setting the material a slot has changes nothing.
class SetStairSlotMaterialCommand : public Command {
public:
    SetStairSlotMaterialCommand(Id stairId, std::string slot, std::optional<std::string> material);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id stairId_;
    std::string slot_;
    std::optional<std::string> material_;
    Id floorId_;
    std::vector<ItemMaterial> previous_;
};

// Hides one part of a stair's asset (hidden true) or shows it again. InvalidValue without an asset.
class SetStairPartHiddenCommand : public Command {
public:
    SetStairPartHiddenCommand(Id stairId, std::string part, bool hidden);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id stairId_;
    std::string part_;
    bool hidden_;
    Id floorId_;
    std::vector<std::string> previous_;
};

// Takes every material and every hidden part off a stair's asset in one step ("Reset look"). InvalidValue without
// an asset.
class ResetStairLookCommand : public Command {
public:
    explicit ResetStairLookCommand(Id stairId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id stairId_;
    Id floorId_;
    std::vector<ItemMaterial> previousMaterials_;
    std::vector<std::string> previousHidden_;
};

}
