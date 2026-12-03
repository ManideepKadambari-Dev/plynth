#include "plynth/core/commands/PartAssetCommands.h"

#include <utility>

namespace plynth {

SetPartAssetCommand::SetPartAssetCommand(Id part, std::string role, std::optional<PartAsset> asset)
    : part_(std::move(part)), role_(std::move(role)), asset_(std::move(asset))
{
}

std::string SetPartAssetCommand::name() const
{
    return asset_ ? "Set part asset" : "Remove part asset";
}

// Stub until the part asset stream: changes nothing.
Status SetPartAssetCommand::apply(Project& project)
{
    (void)project;
    return {};
}

void SetPartAssetCommand::undo(Project& project)
{
    (void)project;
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
}

std::string SetPartAssetLookCommand::name() const
{
    return "Change part asset look";
}

// Stub until the part asset stream: changes nothing.
Status SetPartAssetLookCommand::apply(Project& project)
{
    (void)project;
    return {};
}

void SetPartAssetLookCommand::undo(Project& project)
{
    (void)project;
}

unsigned SetPartAssetLookCommand::changes() const
{
    return Change::Content;
}

bool SetPartAssetLookCommand::mergeWith(const Command& next)
{
    (void)next;
    return false;
}

}
