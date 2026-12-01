#pragma once

#include "../detection/PlanSymbols.h"
#include "AssetCatalog.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Picks library assets for furniture proposals (detection/PlanSymbols.h). Proposals stay editable: the asset set
// here is only a first choice, and the user may swap it or clear it.

// Which assets a kind of furniture can be: the catalog category, and words of which one must start a word of the
// asset's name or tags when the category holds several kinds (appliance covers stoves and fridges).
struct SymbolAssetRule {
    std::string category;
    std::vector<std::string> words; // empty: any asset of the category
};

// The rule for a kind from the symbol set: bed and sofa and table and toilet and bath and shower map to the
// category of the same name, basin to sink, kitchen_counter to kitchen_unit, stove and fridge to appliance with
// words. Empty for kFootprintKind and for an unknown kind.
std::optional<SymbolAssetRule> symbolAssetRule(std::string_view kind);

// Sets asset, width, depth and height on every furniture proposal that has none and whose kind has a rule, to the
// library asset of that category whose width and depth are closest in proportion to the detected size. Assets that
// are broken, missing or not measured are not picked. A proposal the library has nothing for keeps its detected
// size and an empty asset. Returns how many proposals were given an asset.
std::size_t assignSymbolAssets(const AssetCatalog& catalog, SymbolProposals& proposals);

}
