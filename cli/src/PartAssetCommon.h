#pragma once

#include "Registry.h"

#include <plynth/core/PartAssets.h>
#include <plynth/core/catalog/AssetInfo.h>

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include <optional>
#include <string>

namespace plynth::cli {

// What an --asset option asked for (PartAssets.h): nothing when it was not given, an empty asset for none, otherwise
// the catalog asset with its measured size.
using PartAssetChoice = std::optional<std::optional<PartAsset>>;

// Adds an asset option, for example --asset or --post-asset, that takes a catalog asset id or none.
void addPartAssetOption(CLI::App& sub, const std::string& flag, std::string& value, const std::string& what);

// Reads the library info of an asset a part uses: it must be in the library and not broken.
bool readPartAssetInfo(const std::string& command, const RunContext& context, const std::string& libraryOption,
                       const std::string& assetId, AssetInfo& info, Answer& failed);

// Turns an asset option's text into a choice before anything is opened for writing. False with failed filled for a
// bad id, or an asset that is unknown, broken or not measured yet.
bool choosePartAsset(const std::string& command, const RunContext& context, const std::string& libraryOption,
                     const std::string& flag, const std::string& text, PartAssetChoice& chosen, Answer& failed);

// Puts a choice on an asset field: nothing for no choice, the look kept when the asset stays the same.
void putPartAsset(std::optional<PartAsset>& field, const PartAssetChoice& chosen);

// An asset field in an answer: null, or {"id", "size": {"width", "depth", "height"}, "materials", "hidden_parts"}.
Json partAssetJson(const std::optional<PartAsset>& asset);

}
