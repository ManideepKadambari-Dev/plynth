#include "WallFinishOptions.h"

#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/HalfTimber.h>
#include <plynth/core/LogWalls.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/commands/WallFinishCommands.h>

#include <memory>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

// Checks a material option against the library. Nothing to check for none or empty.
bool checkFinishMaterial(const std::string& command, const RunContext& context, const std::string& library,
                         const std::string& material, Answer& failed) {
    if (material.empty() || material == "none") {
        return true;
    }
    if (!checkIdArgument(command, material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Puts a material option into a field: none clears it.
void putFinishMaterial(const std::string& option, std::optional<std::string>& field) {
    if (option == "none") {
        field.reset();
    } else if (!option.empty()) {
        field = option;
    }
}

// The ids of registry entries joined with commas, for messages.
template <typename Entry>
std::string idList(const std::vector<const Entry*>& entries) {
    std::string out;
    for (const Entry* entry : entries) {
        if (!out.empty()) {
            out += ", ";
        }
        out += std::string(entry->id());
    }
    return out;
}

// The ids and names of registry entries for an answer.
template <typename Entry>
Json entryList(const std::vector<const Entry*>& entries) {
    Json out = Json::array();
    for (const Entry* entry : entries) {
        Json item = Json::object();
        item["id"] = std::string(entry->id());
        item["name"] = std::string(entry->name());
        out.push_back(std::move(item));
    }
    return out;
}

// Lists the half-timber patterns, log profiles and log notches with their names.
Answer wallFinishes() {
    Json result = Json::object();
    result["half_timber_patterns"] = entryList(allHalfTimberPatterns());
    result["log_profiles"] = entryList(allLogProfiles());
    result["log_notches"] = entryList(allLogNotches());
    return success("wall finishes", std::move(result));
}

}

// Whether any half-timber option was given.
bool WallFinishOptions::timberGiven() const {
    return !halfTimber.empty() || !timberSide.empty() || timberSpacing || timberWidth || timberDepth || !timberMaterial.empty() ||
           !timberAsset.empty();
}

// Whether any log option was given.
bool WallFinishOptions::logGiven() const {
    return !logProfile.empty() || logSize || logOverhang || !logNotch.empty() || !logMaterial.empty() || !logCornerAsset.empty();
}

// Adds the half-timber and log options.
void addWallFinishOptions(CLI::App& sub, WallFinishOptions& options) {
    sub.add_option("--half-timber", options.halfTimber,
                   "Timber framing on one face of the wall: a pattern (panels, braced, close_studding, cross, or another "
                   "listed by plynth wall finishes), or none to remove it.")
        ->type_name("pattern|none");
    sub.add_option("--timber-side", options.timberSide,
                   "The face the framing is on: left, right, or outside for the face that looks into no room. Default: outside.")
        ->type_name("left|right|outside");
    sub.add_option("--timber-spacing", options.timberSpacing,
                   "Half-timber: the most distance between posts, centre to centre, 0.3 to 6 metres. Default: 1.2.")
        ->type_name("metres");
    sub.add_option("--timber-width", options.timberWidth,
                   "Half-timber: the width of posts, rails and braces seen from the front, 0.05 to 0.5 metres and at most "
                   "half the spacing. Default: 0.2.")
        ->type_name("metres");
    sub.add_option("--timber-depth", options.timberDepth,
                   "Half-timber: how far the members stand out from the wall face, 0 (flush) to 0.2 metres. Default: 0.03.")
        ->type_name("metres");
    sub.add_option("--timber-material", options.timberMaterial,
                   "Half-timber: material id of the members, or none for the neutral dark timber look.")
        ->type_name("id|none");
    addPartAssetOption(sub, "--timber-asset", options.timberAsset, "each bay of the framing (posts, rails and braces)");
    sub.add_option("--log-profile", options.logProfile, "Log walls: the section of the logs, round, square or d_shaped. Default: round.")
        ->type_name("profile");
    sub.add_option("--log-size", options.logSize,
                   "Log walls: the log diameter or side, 0.1 to 0.6 metres. It is also the wall's thickness. Default: 0.25.")
        ->type_name("metres");
    sub.add_option("--log-overhang", options.logOverhang,
                   "Log walls: how far the logs stick out past a corner, 0 to 1 metre. Default: 0.3.")
        ->type_name("metres");
    sub.add_option("--log-notch", options.logNotch,
                   "Log walls: how logs meet at a corner: saddle (they cross and stick out), dovetail or butt (they end "
                   "flush). Default: saddle.")
        ->type_name("notch");
    sub.add_option("--log-material", options.logMaterial, "Log walls: material id of the logs, or none for the neutral wood look.")
        ->type_name("id|none");
    addPartAssetOption(sub, "--log-corner-asset", options.logCornerAsset, "each corner where the logs cross");
}

// Checks the option values and reads what they name in the library.
bool readWallFinishOptions(const std::string& command, const RunContext& context, const std::string& library,
                           const WallFinishOptions& options, WallFinishRead& read, Answer& failed) {
    if (!options.halfTimber.empty() && options.halfTimber != "none" && findHalfTimberPattern(options.halfTimber) == nullptr) {
        failed = badArguments(command, "bad_arguments",
                              "There is no half-timber pattern " + options.halfTimber + ". Use one of " +
                                  idList(allHalfTimberPatterns()) + ", or none.");
        return false;
    }
    if (options.halfTimber == "none" && (!options.timberSide.empty() || options.timberSpacing || options.timberWidth ||
                                         options.timberDepth || !options.timberMaterial.empty() || !options.timberAsset.empty())) {
        failed = badArguments(command, "bad_arguments", "--half-timber none removes the framing, so it takes no other timber option.");
        return false;
    }
    if (!options.timberSide.empty() && options.timberSide != "left" && options.timberSide != "right" &&
        options.timberSide != "outside") {
        failed = badArguments(command, "bad_arguments", "--timber-side is left, right or outside.");
        return false;
    }
    if (!options.logProfile.empty() && findLogProfile(options.logProfile) == nullptr) {
        failed = badArguments(command, "bad_arguments",
                              "There is no log profile " + options.logProfile + ". Use one of " + idList(allLogProfiles()) + ".");
        return false;
    }
    if (!options.logNotch.empty() && findLogNotch(options.logNotch) == nullptr) {
        failed = badArguments(command, "bad_arguments",
                              "There is no log notch " + options.logNotch + ". Use one of " + idList(allLogNotches()) + ".");
        return false;
    }
    return checkFinishMaterial(command, context, library, options.timberMaterial, failed) &&
           checkFinishMaterial(command, context, library, options.logMaterial, failed) &&
           choosePartAsset(command, context, library, "--timber-asset", options.timberAsset, read.timberAsset, failed) &&
           choosePartAsset(command, context, library, "--log-corner-asset", options.logCornerAsset, read.cornerAsset, failed);
}

// Adds SetWallHalfTimberCommand with the wall's framing changed by the options.
bool addHalfTimberChange(const std::string& command, const Wall& current, const WallFinishOptions& options,
                         const WallFinishRead& read, CommandGroup& group, Answer& failed) {
    if (!options.timberGiven()) {
        return true;
    }
    if (options.halfTimber == "none") {
        group.add(std::make_unique<SetWallHalfTimberCommand>(current.id, std::nullopt));
        return true;
    }
    if (options.halfTimber.empty() && !current.halfTimber) {
        failed = badArguments(command, "bad_arguments", "Wall " + current.id + " has no framing yet: add --half-timber with a pattern.");
        return false;
    }
    HalfTimber timber = current.halfTimber.value_or(HalfTimber{});
    if (!options.halfTimber.empty()) {
        timber.pattern = options.halfTimber;
    }
    if (options.timberSide == "left") {
        timber.side = WallSide::Left;
    } else if (options.timberSide == "right") {
        timber.side = WallSide::Right;
    } else if (options.timberSide == "outside") {
        timber.side.reset();
    }
    if (options.timberSpacing) {
        timber.spacing = *options.timberSpacing;
    }
    if (options.timberWidth) {
        timber.memberWidth = *options.timberWidth;
    }
    if (options.timberDepth) {
        timber.depth = *options.timberDepth;
    }
    putFinishMaterial(options.timberMaterial, timber.material);
    putPartAsset(timber.asset, read.timberAsset);
    group.add(std::make_unique<SetWallHalfTimberCommand>(current.id, timber));
    return true;
}

// The log settings for SetWallKindCommand.
bool logSettingsFor(const std::string& command, const Wall& current, WallKind newKind, const WallFinishOptions& options,
                    const WallFinishRead& read, std::optional<LogWall>& logs, Answer& failed) {
    logs.reset();
    if (newKind != WallKind::Log) {
        if (options.logGiven()) {
            failed = badArguments(command, "bad_arguments", "The log options need a log wall: add --kind log.");
            return false;
        }
        return true;
    }
    LogWall values = current.kind == WallKind::Log ? current.log.value_or(LogWall{}) : LogWall{};
    if (!options.logProfile.empty()) {
        values.profile = options.logProfile;
    }
    if (options.logSize) {
        values.size = *options.logSize;
    }
    if (options.logOverhang) {
        values.overhang = *options.logOverhang;
    }
    if (!options.logNotch.empty()) {
        values.notch = options.logNotch;
    }
    putFinishMaterial(options.logMaterial, values.material);
    putPartAsset(values.cornerAsset, read.cornerAsset);
    logs = values;
    return true;
}

// Adds the framing and the logs of a wall to its entry.
void addWallFinishEntry(const Wall& wall, Json& entry) {
    if (wall.halfTimber) {
        const HalfTimber& t = *wall.halfTimber;
        Json timber = Json::object();
        timber["pattern"] = t.pattern;
        timber["side"] = t.side ? Json(*t.side == WallSide::Left ? "left" : "right") : Json(nullptr);
        timber["spacing"] = t.spacing;
        timber["member_width"] = t.memberWidth;
        timber["depth"] = t.depth;
        timber["bottom"] = t.bottom;
        timber["top"] = t.top ? Json(*t.top) : Json(nullptr);
        timber["material"] = t.material ? Json(*t.material) : Json(nullptr);
        timber["asset"] = partAssetJson(t.asset);
        entry["half_timber"] = std::move(timber);
    }
    if (wall.kind == WallKind::Log) {
        const LogWall l = wall.log.value_or(LogWall{});
        Json log = Json::object();
        log["profile"] = l.profile;
        log["size"] = l.size;
        log["overhang"] = l.overhang;
        log["notch"] = l.notch;
        log["material"] = l.material ? Json(*l.material) : Json(nullptr);
        log["corner_asset"] = partAssetJson(l.cornerAsset);
        entry["log"] = std::move(log);
    }
}

// The list of wall finishes.
std::vector<CommandSpec> wallFinishCommands() {
    CommandSpec finishes;
    finishes.words = {"wall", "finishes"};
    finishes.description = "List the half-timber patterns, log profiles and log notches wall set takes.";
    finishes.setup = [](CLI::App& sub) -> Handler {
        (void)sub;
        return [](const RunContext&) { return wallFinishes(); };
    };
    return {finishes};
}

}
