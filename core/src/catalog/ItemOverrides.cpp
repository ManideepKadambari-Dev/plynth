#include "plynth/core/catalog/ItemOverrides.h"

#include <algorithm>

namespace plynth {

namespace {

// The names as a list for a message, "a, b", or "none".
std::string listed(const std::vector<std::string>& names)
{
    if (names.empty()) return "none";
    std::string out;
    for (const std::string& name : names) {
        if (!out.empty()) out += ", ";
        out += name;
    }
    return out;
}

// A warning found before Blender starts.
BuildProblem lookProblem(std::string code, std::string message, const Floor& floor, const Item& item)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor.id;
    p.object = item.id;
    p.step = std::string(kCheckStep);
    return p;
}

}

// Checks that the asset has a material slot of this name.
Status checkItemSlot(const AssetInfo& asset, std::string_view slot)
{
    if (std::find(asset.materials.begin(), asset.materials.end(), slot) != asset.materials.end()) return {};
    return fail(ErrorCode::NotFound, "The asset " + asset.id + " has no material called " + std::string(slot) +
                                         ". It has: " + listed(asset.materials) + ".");
}

// Checks that the asset has a part of this name.
Status checkItemPart(const AssetInfo& asset, std::string_view part)
{
    if (!asset.parts) {
        return fail(ErrorCode::InvalidValue,
                    "This asset was imported before parts were listed. Refresh it in the Assets window first.");
    }
    std::vector<std::string> names;
    for (const AssetPart& p : *asset.parts) {
        if (p.name == part) return {};
        names.push_back(p.name);
    }
    return fail(ErrorCode::NotFound, "The asset " + asset.id + " has no part called " + std::string(part) +
                                         ". It has: " + listed(names) + ".");
}

// The slots and parts of an item's look that its asset no longer has.
std::vector<BuildProblem> itemLookProblems(const Floor& floor, const Item& item, const AssetInfo& asset)
{
    std::vector<BuildProblem> out;
    for (const ItemMaterial& m : item.materials) {
        if (checkItemSlot(asset, m.slot).ok()) continue;
        out.push_back(lookProblem("item_slot_missing",
                                  "Item " + item.id + " puts a material on " + m.slot + ", which the asset " + item.asset +
                                      " does not have any more, so the slot keeps its own material.",
                                  floor, item));
    }
    if (!asset.parts) return out;
    for (const std::string& part : item.hiddenParts) {
        if (checkItemPart(asset, part).ok()) continue;
        out.push_back(lookProblem("item_part_missing",
                                  "Item " + item.id + " hides the part " + part + ", which the asset " + item.asset +
                                      " does not have any more.",
                                  floor, item));
    }
    return out;
}

}
