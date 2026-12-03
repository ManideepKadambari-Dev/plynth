#include "PartAssetCommon.h"

#include "CatalogCommon.h"
#include "Common.h"

namespace plynth::cli {

// Adds the option with its help text.
void addPartAssetOption(CLI::App& sub, const std::string& flag, std::string& value, const std::string& what) {
    sub.add_option(flag, value,
                   "Catalog asset built in place of " + what + ", fitted to its size, or none for Plynth's own. Plynth's "
                   "own is also built when the asset is missing or cannot fit.")
        ->type_name("id|none");
}

// Opens the library and reads the asset's info.json.
bool readPartAssetInfo(const std::string& command, const RunContext& context, const std::string& libraryOption,
                       const std::string& assetId, AssetInfo& info, Answer& failed) {
    OpenedCatalog opened;
    if (!openCatalog(command, context, libraryOption, opened, failed)) {
        return false;
    }
    const std::optional<AssetRecord> record = opened.catalog->asset(assetId);
    if (!record) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no asset " + assetId + " in the library."));
        return false;
    }
    if (record->state == AssetState::Broken) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "The asset " + assetId + " is broken: " + record->problem));
        return false;
    }
    const AssetInfoRead read = readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        failed = failure(command, read.status);
        return false;
    }
    info = read.info;
    return true;
}

// Reads the option's text.
bool choosePartAsset(const std::string& command, const RunContext& context, const std::string& libraryOption,
                     const std::string& flag, const std::string& text, PartAssetChoice& chosen, Answer& failed) {
    if (text.empty()) {
        return true;
    }
    if (text == "none") {
        chosen = std::optional<PartAsset>{};
        return true;
    }
    if (!checkIdArgument(command, text, failed)) {
        return false;
    }
    AssetInfo info;
    if (!readPartAssetInfo(command, context, libraryOption, text, info, failed)) {
        return false;
    }
    std::optional<PartAsset> asset = partAssetFor(info);
    if (!asset) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "The asset " + text + " of " + flag +
                                                                    " has no size yet. Refresh it in the Assets window first."));
        return false;
    }
    chosen = std::move(asset);
    return true;
}

// Swaps the asset, keeping the look only for the same asset.
void putPartAsset(std::optional<PartAsset>& field, const PartAssetChoice& chosen) {
    if (!chosen) {
        return;
    }
    if (!*chosen) {
        field.reset();
        return;
    }
    PartAsset next = **chosen;
    if (field && field->id == next.id) {
        next.materials = field->materials;
        next.hiddenParts = field->hiddenParts;
    } else {
        next.materials.clear();
        next.hiddenParts.clear();
    }
    field = std::move(next);
}

// The field as the answers show it.
Json partAssetJson(const std::optional<PartAsset>& asset) {
    if (!asset) {
        return Json(nullptr);
    }
    Json size = Json::object();
    size["width"] = asset->size.width;
    size["depth"] = asset->size.depth;
    size["height"] = asset->size.height;
    Json materials = Json::array();
    for (const ItemMaterial& m : asset->materials) {
        materials.push_back(Json{{"slot", m.slot}, {"material", m.material}});
    }
    Json out = Json::object();
    out["id"] = asset->id;
    out["size"] = std::move(size);
    out["materials"] = std::move(materials);
    out["hidden_parts"] = asset->hiddenParts;
    return out;
}

}
