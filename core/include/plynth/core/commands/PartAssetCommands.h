#pragma once

#include "../Command.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Changes to the catalog asset a part is built from and to its look (PartAssets.h). Commands do not know the
// library: the app and the CLI make the PartAsset with partAssetFor first. Each is one undo step and works for every
// kind of part through the part asset host registry. NotFound for an unknown part or role.

// Puts an asset on one role of a part, swaps it for another, or takes it off (asset empty) so Plynth's part is built
// again. Only the id and size of asset are used: the look is cleared when the id changes and kept when it stays.
class SetPartAssetCommand : public Command {
public:
    SetPartAssetCommand(Id part, std::string role, std::optional<PartAsset> asset);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    Id part_;
    std::string role_;
    std::optional<PartAsset> asset_;
    std::optional<PartAsset> previous_;
};

// Sets the look of the asset on one role: library materials on its slots and the parts of it that are left out.
// InvalidValue when the role has no asset. Changes with the same non zero mergeKey, part and role merge into one
// undo step.
class SetPartAssetLookCommand : public Command {
public:
    SetPartAssetLookCommand(Id part, std::string role, std::vector<ItemMaterial> materials,
                            std::vector<std::string> hiddenParts, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    Id part_;
    std::string role_;
    std::vector<ItemMaterial> materials_;
    std::vector<std::string> hiddenParts_;
    int mergeKey_;
    std::vector<ItemMaterial> previousMaterials_;
    std::vector<std::string> previousHidden_;
};

}
