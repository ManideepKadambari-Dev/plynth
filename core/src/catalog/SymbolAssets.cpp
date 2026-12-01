#include "plynth/core/catalog/SymbolAssets.h"

#include "plynth/core/catalog/ItemAssets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace plynth {

namespace {

// Lower case copy of a text.
std::string lower(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Says whether a word starts a word of the text.
bool startsAWord(const std::string& text, const std::string& word)
{
    for (std::size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
        if (at == 0 || !std::isalnum(static_cast<unsigned char>(text[at - 1]))) return true;
    }
    return false;
}

// Says whether an asset record fits the words of a rule.
bool fitsWords(const AssetRecord& record, const std::vector<std::string>& words)
{
    if (words.empty()) return true;
    std::string text = lower(record.name) + " " + lower(record.id);
    for (const std::string& tag : record.tags) text += " " + lower(tag);
    return std::any_of(words.begin(), words.end(), [&](const std::string& w) { return startsAWord(text, w); });
}

// How different two sizes are, as the sum of the absolute logs of the ratios of width and of depth.
double sizeGap(double width, double depth, const AssetSize& size)
{
    return std::fabs(std::log(width / size.width)) + std::fabs(std::log(depth / size.depth));
}

}

std::optional<SymbolAssetRule> symbolAssetRule(std::string_view kind)
{
    if (kind == "bed") return SymbolAssetRule{"bed", {}};
    if (kind == "sofa") return SymbolAssetRule{"sofa", {}};
    if (kind == "table") return SymbolAssetRule{"table", {}};
    if (kind == "toilet") return SymbolAssetRule{"toilet", {}};
    if (kind == "basin") return SymbolAssetRule{"sink", {}};
    if (kind == "bath") return SymbolAssetRule{"bath", {}};
    if (kind == "shower") return SymbolAssetRule{"shower", {}};
    if (kind == "kitchen_counter") return SymbolAssetRule{"kitchen_unit", {}};
    if (kind == "stove") return SymbolAssetRule{"appliance", {"stove", "cooker", "oven", "hob", "range"}};
    if (kind == "fridge") return SymbolAssetRule{"appliance", {"fridge", "refrigerator", "freezer"}};
    return std::nullopt;
}

std::size_t assignSymbolAssets(const AssetCatalog& catalog, SymbolProposals& proposals)
{
    std::size_t given = 0;
    for (ProposedFurniture& f : proposals.furniture) {
        if (!f.asset.empty()) continue;
        const std::optional<SymbolAssetRule> rule = symbolAssetRule(f.kind);
        if (!rule) continue;
        AssetQuery query;
        query.category = rule->category;
        const std::vector<AssetRecord> found = catalog.search(query);
        const AssetRecord* best = nullptr;
        double bestGap = std::numeric_limits<double>::max();
        for (const AssetRecord& record : found) {
            if (record.state == AssetState::Broken || !isMeasured(record.size)) continue;
            if (!fitsWords(record, rule->words)) continue;
            if (!itemAssetFor(catalog, record.id).status.ok()) continue;
            const double gap = sizeGap(f.width, f.depth, record.size);
            if (gap < bestGap - 1e-9) {
                best = &record;
                bestGap = gap;
            }
        }
        if (!best) continue;
        f.asset = best->id;
        f.width = best->size.width;
        f.depth = best->size.depth;
        f.height = best->size.height;
        ++given;
    }
    return given;
}

}
