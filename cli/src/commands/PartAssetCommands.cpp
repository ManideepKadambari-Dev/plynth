#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/PartAssets.h>
#include <plynth/core/catalog/ItemOverrides.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct RolesOptions {
    std::string project;
    std::string id;
};

struct AssetOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string role;
    std::string asset;
};

struct LookOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string role;
    std::string slot;
    std::string material;
    std::string hide;
    std::string show;
    bool reset = false;
};

// The name of a fit in answers.
std::string fitName(PartAssetFit fit) {
    switch (fit) {
    case PartAssetFit::Box: return "box";
    case PartAssetFit::Post: return "post";
    case PartAssetFit::Run: return "run";
    case PartAssetFit::Panel: return "panel";
    case PartAssetFit::Scatter: return "scatter";
    }
    return "box";
}

// Every role of a part with the asset on it.
Json rolesJson(const Plan& plan, const Id& id) {
    Json roles = Json::array();
    for (const PartAssetRoleOf& r : partAssetRolesFor(plan, id)) {
        Json entry = Json::object();
        entry["role"] = r.role.role;
        entry["label"] = r.role.label;
        entry["host"] = std::string(r.host->id());
        entry["fit"] = fitName(r.role.fit);
        entry["category"] = r.role.category;
        const std::optional<PartAsset>* field = partAssetField(plan, id, r.role.role);
        entry["asset"] = partAssetJson(field ? *field : std::optional<PartAsset>{});
        roles.push_back(std::move(entry));
    }
    Json out = Json::object();
    out["part"] = id;
    out["roles"] = std::move(roles);
    return out;
}

// The role a command works on: the one given, or the part's only role. Empty, with failed filled, when there is no
// such part or the role is needed.
std::optional<std::string> resolveRole(const std::string& command, const Plan& plan, const Id& id, const std::string& role,
                                       Answer& failed) {
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(plan, id);
    if (roles.empty()) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no part " + id + " that takes an asset."));
        return std::nullopt;
    }
    std::string names;
    for (const PartAssetRoleOf& r : roles) {
        names += (names.empty() ? "" : ", ") + r.role.role;
        if (r.role.role == role) {
            return role;
        }
    }
    if (role.empty() && roles.size() == 1) {
        return roles.front().role.role;
    }
    failed = role.empty() ? badArguments(command, "bad_arguments", "Part " + id + " has more than one role. Give --role: " + names + ".")
                          : failure(command, fail(ErrorCode::NotFound, "Part " + id + " has no role " + role + ". Its roles: " + names + "."));
    return std::nullopt;
}

// The look of the asset on one role: its slots and parts with what is set on them, from the library when known.
Json lookJson(const Id& id, const std::string& role, const PartAsset& asset, const AssetInfo* info) {
    Json slots = Json::array();
    std::vector<std::string> seen;
    if (info != nullptr) {
        for (const std::string& slot : info->materials) {
            const auto own = std::ranges::find_if(asset.materials, [&](const ItemMaterial& m) { return m.slot == slot; });
            Json entry = Json::object();
            entry["slot"] = slot;
            entry["material"] = own != asset.materials.end() ? Json(own->material) : Json(nullptr);
            entry["in_asset"] = true;
            slots.push_back(std::move(entry));
            seen.push_back(slot);
        }
    }
    for (const ItemMaterial& own : asset.materials) {
        if (std::ranges::find(seen, own.slot) == seen.end()) {
            Json entry = Json::object();
            entry["slot"] = own.slot;
            entry["material"] = own.material;
            entry["in_asset"] = info != nullptr ? Json(false) : Json(nullptr);
            slots.push_back(std::move(entry));
        }
    }
    const bool partsKnown = info != nullptr && info->parts.has_value();
    Json parts = Json::array();
    std::vector<std::string> seenParts;
    if (partsKnown) {
        for (const AssetPart& part : *info->parts) {
            Json entry = Json::object();
            entry["part"] = part.name;
            entry["hidden"] = std::ranges::find(asset.hiddenParts, part.name) != asset.hiddenParts.end();
            entry["materials"] = part.materials;
            entry["in_asset"] = true;
            parts.push_back(std::move(entry));
            seenParts.push_back(part.name);
        }
    }
    for (const std::string& hidden : asset.hiddenParts) {
        if (std::ranges::find(seenParts, hidden) == seenParts.end()) {
            Json entry = Json::object();
            entry["part"] = hidden;
            entry["hidden"] = true;
            entry["materials"] = Json::array();
            entry["in_asset"] = partsKnown ? Json(false) : Json(nullptr);
            parts.push_back(std::move(entry));
        }
    }
    Json out = Json::object();
    out["part"] = id;
    out["role"] = role;
    out["asset"] = asset.id;
    out["parts_known"] = partsKnown;
    out["slots"] = std::move(slots);
    out["parts"] = std::move(parts);
    out["customised"] = !asset.materials.empty() || !asset.hiddenParts.empty();
    return out;
}

// Lists the roles a part offers and the asset on each.
Answer partRoles(const RunContext& context, const RolesOptions& options) {
    const std::string command = "part roles";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    if (partAssetRolesFor(document.plan(), options.id).empty()) {
        return failure(command, fail(ErrorCode::NotFound, "There is no part " + options.id + " that takes an asset."));
    }
    return success(command, rolesJson(document.plan(), options.id));
}

// Puts a catalog asset on one role of a part, or takes it off with none.
Answer partAsset(const RunContext& context, const AssetOptions& options) {
    const std::string command = "part asset";
    PartAssetChoice chosen;
    Answer failed;
    if (!choosePartAsset(command, context, options.library, "--asset", options.asset, chosen, failed)) {
        return failed;
    }
    if (!chosen) {
        return badArguments(command, "bad_arguments", "Give --asset, a catalog asset id or none.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const std::optional<std::string> role = resolveRole(command, document.plan(), options.id, options.role, refused);
        if (!role) {
            return refused;
        }
        if (!runCommand(command, document, std::make_unique<SetPartAssetCommand>(options.id, *role, *chosen), refused)) {
            return refused;
        }
        return success(command, rolesJson(document.plan(), options.id));
    });
}

// Shows the look of the asset on one role, or changes it: a material on a slot, a part hidden or shown, or every
// setting taken off with --reset.
Answer partLook(const RunContext& context, const LookOptions& options) {
    const std::string command = "part look";
    const bool setMaterial = !options.slot.empty() || !options.material.empty();
    const bool changes = setMaterial || !options.hide.empty() || !options.show.empty() || options.reset;
    if (setMaterial && (options.slot.empty() || options.material.empty())) {
        return badArguments(command, "bad_arguments", "Give --slot and --material together.");
    }
    if (options.reset && (setMaterial || !options.hide.empty() || !options.show.empty())) {
        return badArguments(command, "bad_arguments", "--reset takes every setting off; give it alone.");
    }
    if (setMaterial && options.material != "none") {
        Answer invalid;
        if (!checkIdArgument(command, options.material, invalid)) {
            return invalid;
        }
    }
    const auto lookOf = [&](const Plan& plan, std::string& role, const PartAsset*& asset, Answer& failed) {
        const std::optional<std::string> resolved = resolveRole(command, plan, options.id, options.role, failed);
        if (!resolved) {
            return false;
        }
        role = *resolved;
        const std::optional<PartAsset>* field = partAssetField(plan, options.id, role);
        if (field == nullptr || !field->has_value()) {
            failed = failure(command, fail(ErrorCode::InvalidValue, "The " + role + " of " + options.id + " has no asset."));
            return false;
        }
        asset = &**field;
        return true;
    };
    if (!changes) {
        Document document;
        Answer failed;
        if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
            return failed;
        }
        std::string role;
        const PartAsset* asset = nullptr;
        if (!lookOf(document.plan(), role, asset, failed)) {
            return failed;
        }
        AssetInfo info;
        if (!readPartAssetInfo(command, context, options.library, asset->id, info, failed)) {
            return failed;
        }
        return success(command, lookJson(options.id, role, *asset, &info));
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        std::string role;
        const PartAsset* asset = nullptr;
        if (!lookOf(document.plan(), role, asset, failed)) {
            return failed;
        }
        AssetInfo info;
        const bool known = readPartAssetInfo(command, context, options.library, asset->id, info, failed);
        if (!known && !options.reset) {
            return failed;
        }
        std::vector<ItemMaterial> materials = asset->materials;
        std::vector<std::string> hidden = asset->hiddenParts;
        if (options.reset) {
            materials.clear();
            hidden.clear();
        }
        if (setMaterial) {
            const auto at = std::ranges::find_if(materials, [&](const ItemMaterial& m) { return m.slot == options.slot; });
            if (options.material == "none") {
                if (at != materials.end()) {
                    materials.erase(at);
                }
            } else {
                const Status slot = checkItemSlot(info, options.slot);
                if (!slot.ok()) {
                    return failure(command, slot);
                }
                OpenedMaterialCatalog opened;
                if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
                    return failed;
                }
                const MaterialForUse usable = materialForUse(*opened.catalog, options.material);
                if (!usable.status.ok()) {
                    return failure(command, usable.status);
                }
                if (at != materials.end()) {
                    at->material = options.material;
                } else {
                    materials.push_back({options.slot, options.material});
                }
            }
        }
        if (!options.hide.empty()) {
            const Status part = checkItemPart(info, options.hide);
            if (!part.ok()) {
                return failure(command, part);
            }
            hidden.push_back(options.hide);
        }
        if (!options.show.empty()) {
            hidden.erase(std::remove(hidden.begin(), hidden.end(), options.show), hidden.end());
        }
        const Id id = options.id;
        if (!runCommand(command, document,
                        std::make_unique<SetPartAssetLookCommand>(id, role, std::move(materials), std::move(hidden)), failed)) {
            return failed;
        }
        const std::optional<PartAsset>* field = partAssetField(document.plan(), id, role);
        return success(command, lookJson(id, role, **field, known ? &info : nullptr));
    });
}

}

std::vector<CommandSpec> partAssetCommands() {
    CommandSpec roles;
    roles.words = {"part", "roles"};
    roles.description = "List the roles of a part that can be swapped for a catalog asset (a column, a pergola and its "
                        "posts, an awning, a band, an opening's surround, a frame, a light well's grating and others) "
                        "with the asset on each.";
    roles.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RolesOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the part. For a surround, the opening's id.")->type_name("id")->required();
        return [options](const RunContext& context) { return partRoles(context, *options); };
    };

    CommandSpec asset;
    asset.words = {"part", "asset"};
    asset.description = "Build a catalog asset in place of Plynth's own part, or one role of it, fitted to its size. "
                        "Plynth's part is built again with none, and whenever the asset is missing or cannot fit.";
    asset.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<AssetOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the part. For a surround, the opening's id.")->type_name("id")->required();
        sub.add_option("--role", options->role, "The role to swap. part roles lists them. Default: the part's only role.")
            ->type_name("role");
        sub.add_option("--asset", options->asset, "Catalog asset id, or none for Plynth's own part.")
            ->type_name("id|none")
            ->required();
        return [options](const RunContext& context) { return partAsset(context, *options); };
    };

    CommandSpec look;
    look.words = {"part", "look"};
    look.description = "Show the material slots and parts of the asset on a part with what is set on them, or put a "
                       "library material on a slot, hide or show a part of it, or take every setting off.";
    look.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LookOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the part. For a surround, the opening's id.")->type_name("id")->required();
        sub.add_option("--role", options->role, "The role whose asset to change. Default: the part's only role.")
            ->type_name("role");
        sub.add_option("--slot", options->slot, "Name of a material slot of the asset. part look lists them.")->type_name("name");
        sub.add_option("--material", options->material, "Material id for --slot, or none to show the asset's own.")
            ->type_name("id|none");
        sub.add_option("--hide", options->hide, "Name of a part of the asset to leave out.")->type_name("name");
        sub.add_option("--show", options->show, "Name of a hidden part of the asset to show again.")->type_name("name");
        sub.add_flag("--reset", options->reset, "Take every material and every hidden part off the asset.");
        return [options](const RunContext& context) { return partLook(context, *options); };
    };

    return {roles, asset, look};
}

}
