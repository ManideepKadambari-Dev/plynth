#include "../Common.h"

#include <plynth/core/BudgetChoices.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/LightBudgetPlan.h>
#include <plynth/core/Plan.h>
#include <plynth/core/commands/ExportBudgetCommands.h>

#include <algorithm>
#include <charconv>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

// What the choice commands take. One struct serves them all; each command only adds the options it uses.
struct ChoiceOptions {
    std::string project;
    bool reset = false;
    std::string enabled;
    // parts
    std::vector<std::string> sizes;
    std::vector<std::string> clear;
    std::vector<std::string> hero;
    std::vector<std::string> unhero;
    std::string streaming;
    // lights
    std::string shadows;
    std::string fitRange;
    std::string roomShadowLimit;
    // light <id>
    std::string id;
    std::string shadow;
    std::string range;
    std::string role;
    std::string realLight;
    // cull
    std::vector<std::string> distances;
    // far
    std::string textureSize;
    std::string triangles;
    std::string distance;
};

// A refusal with the invalid_value code.
Answer refuse(const std::string& command, const std::string& message) {
    return failure(command, fail(ErrorCode::InvalidValue, message));
}

// The part texture choice with every field, for the answers.
Json partsJson(const PartTextureBudget& parts) {
    Json sizes = Json::object();
    for (const auto& [kind, size] : parts.sizes) {
        sizes[kind] = size;
    }
    Json out = Json::object();
    out["sizes"] = std::move(sizes);
    out["hero_materials"] = parts.heroMaterials;
    out["streaming"] = parts.streaming;
    return out;
}

// The light choice with every field, for the answers.
Json lightsJson(const LightBudget& lights) {
    Json perLight = Json::object();
    for (const auto& [id, choice] : lights.perLight) {
        Json entry = Json::object();
        entry["shadow"] = choice.shadow ? Json(*choice.shadow) : Json(nullptr);
        entry["range"] = choice.range ? Json(*choice.range) : Json(nullptr);
        entry["role"] = choice.role ? Json(std::string(lightRoleName(*choice.role))) : Json(nullptr);
        entry["real_light"] = choice.realLight ? Json(*choice.realLight) : Json(nullptr);
        perLight[id] = std::move(entry);
    }
    Json out = Json::object();
    out["enabled"] = lights.enabled;
    out["shadows"] = lights.shadows;
    out["fit_range"] = lights.fitRange;
    out["shadow_lights_per_room"] = lights.shadowLightsPerRoom ? Json(*lights.shadowLightsPerRoom) : Json(nullptr);
    out["lights"] = std::move(perLight);
    return out;
}

// The cull choice with the distance every class has, whether the choice is on or not.
Json cullJson(const CullBudget& cull) {
    CullBudget on = cull;
    on.enabled = true;
    Json classes = Json::array();
    for (const CullClass& c : cullClasses(on)) {
        classes.push_back(Json{{"name", c.name}, {"max_side", c.maxSide}, {"distance", c.distance}});
    }
    Json out = Json::object();
    out["enabled"] = cull.enabled;
    out["classes"] = std::move(classes);
    return out;
}

// The far version choice with every field. enabled is what plain exports do; unreal_sends is what the Unreal link
// sends do (on unless the choice was saved as off); chosen says whether a choice was saved at all.
Json farJson(const FarProxyBudget& farChoice) {
    Json out = Json::object();
    out["enabled"] = farChoice.enabledFor(false);
    out["unreal_sends"] = farChoice.enabledFor(true);
    out["chosen"] = farChoice.chosen;
    out["texture_size"] = farChoice.textureSize;
    out["triangles"] = farChoice.triangles;
    out["distance"] = farChoice.distance;
    return out;
}

// Reads on or off. False with the refusal in failed for anything else.
bool parseSwitch(const std::string& command, const char* option, const std::string& text, bool& target, Answer& failed) {
    if (text == "on") {
        target = true;
        return true;
    }
    if (text == "off") {
        target = false;
        return true;
    }
    failed = refuse(command, std::string(option) + " is on or off, not '" + text + "'.");
    return false;
}

// Reads a whole number. False with the refusal in failed for anything else.
bool parseWhole(const std::string& command, const char* option, const std::string& text, long long& value, Answer& failed) {
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [stop, error] = std::from_chars(begin, end, value);
    if (text.empty() || error != std::errc() || stop != end || value < -2000000000LL || value > 2000000000LL) {
        failed = refuse(command, std::string(option) + " must be a whole number, not '" + text + "'.");
        return false;
    }
    return true;
}

// Reads a number of metres. False with the refusal in failed for anything else.
bool parseMetres(const std::string& command, const char* option, const std::string& text, double& value, Answer& failed) {
    std::size_t used = 0;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (text.empty() || used != text.size()) {
        failed = refuse(command, std::string(option) + " must be a number of metres, not '" + text + "'.");
        return false;
    }
    return true;
}

// Splits NAME=VALUE. False with the refusal in failed when there is no equals sign.
bool splitPair(const std::string& command, const char* option, const std::string& text, std::string& name,
               std::string& value, Answer& failed) {
    const std::size_t at = text.find('=');
    if (at == std::string::npos || at == 0 || at + 1 >= text.size()) {
        failed = refuse(command, std::string(option) + " takes NAME=VALUE, for example " + option + " item=1024.");
        return false;
    }
    name = text.substr(0, at);
    value = text.substr(at + 1);
    return true;
}

// Changes the project's budget through one command (one undo step) and answers with the section before and after.
// change edits a copy and returns a failure answer, or an empty optional when it worked.
template <typename Change, typename Section>
Answer setBudget(const std::string& command, const RunContext& context, const std::string& project,
                 const std::string& key, Change change, Section section) {
    return editProject(command, context, project, [&](Document& document) {
        const ExportBudget previous = document.project().settings.budget;
        ExportBudget budget = previous;
        if (std::optional<Answer> refused = change(budget)) {
            return *refused;
        }
        Answer failed;
        if (!runCommand(command, document, std::make_unique<SetExportBudgetCommand>(budget), failed)) {
            return failed;
        }
        const ExportBudget& now = document.project().settings.budget;
        Json result = Json::object();
        result[key] = section(now);
        result["previous"] = section(previous);
        result["is_default"] = section(now) == section(ExportBudget{});
        result["defaults"] = section(ExportBudget{});
        return success(command, std::move(result));
    });
}

// Shows one section of the budget without changing it.
template <typename Section>
Answer showBudget(const std::string& command, const RunContext& context, const std::string& project,
                  const std::string& key, Section section) {
    const std::filesystem::path folder = resolveProjectFolder(context, project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportBudget& budget = document.project().settings.budget;
    Json result = Json::object();
    result[key] = section(budget);
    result["defaults"] = section(ExportBudget{});
    result["is_default"] = section(budget) == section(ExportBudget{});
    return success(command, std::move(result));
}

// budget parts: texture sizes by kind of part, hero materials and streaming.
Answer partsCommand(const ChoiceOptions& options, const RunContext& context) {
    const std::string command = "budget parts";
    const auto section = [](const ExportBudget& b) { return partsJson(b.partTextures); };
    if (!options.reset && options.sizes.empty() && options.clear.empty() && options.hero.empty() && options.unhero.empty() &&
        options.streaming.empty()) {
        return showBudget(command, context, options.project, "part_textures", section);
    }
    return setBudget(command, context, options.project, "part_textures",
                     [&](ExportBudget& budget) -> std::optional<Answer> {
                         PartTextureBudget& parts = budget.partTextures;
                         if (options.reset) {
                             parts = {};
                         }
                         Answer failed;
                         for (const std::string& text : options.sizes) {
                             std::string kind;
                             std::string value;
                             long long size = 0;
                             if (!splitPair(command, "--size", text, kind, value, failed) ||
                                 !parseWhole(command, "--size", value, size, failed)) {
                                 return failed;
                             }
                             if (!isPartTextureKind(kind)) {
                                 return refuse(command, "'" + kind + "' is not a kind of part. Use item, door, window, "
                                                        "railing, stair or part.");
                             }
                             parts.sizes[kind] = static_cast<int>(std::clamp(size, 0LL, 1000000LL));
                         }
                         for (const std::string& kind : options.clear) {
                             if (!isPartTextureKind(kind)) {
                                 return refuse(command, "'" + kind + "' is not a kind of part. Use item, door, window, "
                                                        "railing, stair or part.");
                             }
                             parts.sizes.erase(kind);
                         }
                         for (const std::string& id : options.hero) {
                             if (std::ranges::find(parts.heroMaterials, id) == parts.heroMaterials.end()) {
                                 parts.heroMaterials.push_back(id);
                             }
                         }
                         for (const std::string& id : options.unhero) {
                             std::erase(parts.heroMaterials, id);
                         }
                         if (!options.streaming.empty() &&
                             !parseSwitch(command, "--streaming", options.streaming, parts.streaming, failed)) {
                             return failed;
                         }
                         return std::nullopt;
                     },
                     section);
}

// budget lights: the project's light defaults.
Answer lightsCommand(const ChoiceOptions& options, const RunContext& context) {
    const std::string command = "budget lights";
    const auto section = [](const ExportBudget& b) { return lightsJson(b.lightBudget); };
    if (!options.reset && options.enabled.empty() && options.shadows.empty() && options.fitRange.empty() &&
        options.roomShadowLimit.empty()) {
        return showBudget(command, context, options.project, "light_budget", section);
    }
    return setBudget(command, context, options.project, "light_budget",
                     [&](ExportBudget& budget) -> std::optional<Answer> {
                         LightBudget& lights = budget.lightBudget;
                         if (options.reset) {
                             lights = {};
                         }
                         Answer failed;
                         if ((!options.enabled.empty() &&
                              !parseSwitch(command, "--enabled", options.enabled, lights.enabled, failed)) ||
                             (!options.shadows.empty() &&
                              !parseSwitch(command, "--shadows", options.shadows, lights.shadows, failed)) ||
                             (!options.fitRange.empty() &&
                              !parseSwitch(command, "--fit-range", options.fitRange, lights.fitRange, failed))) {
                             return failed;
                         }
                         if (!options.roomShadowLimit.empty()) {
                             if (options.roomShadowLimit == "none") {
                                 lights.shadowLightsPerRoom.reset();
                             } else {
                                 long long value = 0;
                                 if (!parseWhole(command, "--room-shadow-limit", options.roomShadowLimit, value, failed)) {
                                     return failed;
                                 }
                                 lights.shadowLightsPerRoom = static_cast<int>(value);
                             }
                         }
                         return std::nullopt;
                     },
                     section);
}

// Says whether a plan id names a light marker, a light strip, an item (a lamp) or a ceiling fixture set.
bool isLightId(const Plan& plan, const std::string& id) {
    for (const Floor& floor : plan.floors) {
        if (findLight(floor, id) != nullptr || findLightStrip(floor, id) != nullptr || findItem(floor, id) != nullptr ||
            findFixtureSet(floor, id) != nullptr) {
            return true;
        }
    }
    return false;
}

// budget light <id>: one light's own shadow, range, role and real light choice.
Answer lightCommand(const ChoiceOptions& options, const RunContext& context) {
    const std::string command = "budget light";
    const auto section = [&](const ExportBudget& b) {
        Json out = Json::object();
        const auto found = b.lightBudget.perLight.find(options.id);
        const LightChoice choice = found == b.lightBudget.perLight.end() ? LightChoice{} : found->second;
        out["id"] = options.id;
        out["shadow"] = choice.shadow ? Json(*choice.shadow) : Json(nullptr);
        out["range"] = choice.range ? Json(*choice.range) : Json(nullptr);
        out["role"] = choice.role ? Json(std::string(lightRoleName(*choice.role))) : Json(nullptr);
        out["real_light"] = choice.realLight ? Json(*choice.realLight) : Json(nullptr);
        return out;
    };
    if (options.shadow.empty() && options.range.empty() && options.role.empty() && options.realLight.empty()) {
        return showBudget(command, context, options.project, "light", section);
    }
    return editProject(command, context, options.project, [&](Document& document) {
        if (!isLightId(document.plan(), options.id)) {
            return failure(command, fail(ErrorCode::NotFound,
                                         options.id + " is not a light marker, a light strip, an item or a ceiling "
                                                      "fixture set. Find the ids with 'light list'."));
        }
        const ExportBudget previous = document.project().settings.budget;
        ExportBudget budget = previous;
        LightChoice choice;
        if (const auto found = budget.lightBudget.perLight.find(options.id); found != budget.lightBudget.perLight.end()) {
            choice = found->second;
        }
        Answer failed;
        if (options.shadow == "on" || options.shadow == "off") {
            choice.shadow = options.shadow == "on";
        } else if (options.shadow == "default") {
            choice.shadow.reset();
        }
        if (options.range == "default") {
            choice.range.reset();
        } else if (!options.range.empty()) {
            double metres = 0.0;
            if (!parseMetres(command, "--range", options.range, metres, failed)) {
                return failed;
            }
            choice.range = metres;
        }
        if (options.role == "default") {
            choice.role.reset();
        } else if (!options.role.empty()) {
            choice.role = lightRoleFromName(options.role);
        }
        if (options.realLight == "on" || options.realLight == "off") {
            choice.realLight = options.realLight == "on";
        } else if (options.realLight == "default") {
            choice.realLight.reset();
        }
        if (choice.isDefault()) {
            budget.lightBudget.perLight.erase(options.id);
        } else {
            budget.lightBudget.perLight[options.id] = choice;
        }
        if (!runCommand(command, document, std::make_unique<SetExportBudgetCommand>(budget), failed)) {
            return failed;
        }
        Json result = Json::object();
        result["light"] = section(document.project().settings.budget);
        result["previous"] = section(previous);
        result["budget_on"] = document.project().settings.budget.lightBudget.enabled;
        Answer answer = success(command, std::move(result));
        if (!document.project().settings.budget.lightBudget.enabled && (!options.shadow.empty() || !options.range.empty())) {
            answer.warnings.push_back({"budget_off", "The light budget is off, so this choice has no effect until you run "
                                                     "'budget lights --enabled on'."});
        }
        return answer;
    });
}

// budget cull: the distance each size class of small prop stops drawing at.
Answer cullCommand(const ChoiceOptions& options, const RunContext& context) {
    const std::string command = "budget cull";
    const auto section = [](const ExportBudget& b) { return cullJson(b.cull); };
    if (!options.reset && options.enabled.empty() && options.distances.empty()) {
        return showBudget(command, context, options.project, "cull", section);
    }
    return setBudget(command, context, options.project, "cull",
                     [&](ExportBudget& budget) -> std::optional<Answer> {
                         CullBudget& cull = budget.cull;
                         if (options.reset) {
                             cull = {};
                         }
                         Answer failed;
                         for (const std::string& text : options.distances) {
                             std::string name;
                             std::string value;
                             double metres = 0.0;
                             if (!splitPair(command, "--distance", text, name, value, failed)) {
                                 return failed;
                             }
                             if (!isCullClassName(name)) {
                                 return refuse(command, "'" + name + "' is not a size class. Use tiny, small or medium.");
                             }
                             if (value == "default") {
                                 cull.distances.erase(name);
                             } else if (value == "never") {
                                 cull.distances[name] = 0.0;
                             } else if (!parseMetres(command, "--distance", value, metres, failed)) {
                                 return failed;
                             } else {
                                 cull.distances[name] = metres;
                             }
                         }
                         if (!options.enabled.empty() &&
                             !parseSwitch(command, "--enabled", options.enabled, cull.enabled, failed)) {
                             return failed;
                         }
                         return std::nullopt;
                     },
                     section);
}

// budget far: the far version of the building.
Answer farCommand(const ChoiceOptions& options, const RunContext& context) {
    const std::string command = "budget far";
    const auto section = [](const ExportBudget& b) { return farJson(b.farProxy); };
    if (!options.reset && options.enabled.empty() && options.textureSize.empty() && options.triangles.empty() &&
        options.distance.empty()) {
        return showBudget(command, context, options.project, "far_proxy", section);
    }
    return setBudget(command, context, options.project, "far_proxy",
                     [&](ExportBudget& budget) -> std::optional<Answer> {
                         FarProxyBudget& farChoice = budget.farProxy;
                         if (options.reset) {
                             farChoice = {};
                         }
                         Answer failed;
                         long long value = 0;
                         if (!options.enabled.empty()) {
                             if (!parseSwitch(command, "--enabled", options.enabled, farChoice.enabled, failed)) {
                                 return failed;
                             }
                             farChoice.chosen = true;
                         }
                         if (!options.textureSize.empty()) {
                             if (!parseWhole(command, "--texture-size", options.textureSize, value, failed)) {
                                 return failed;
                             }
                             farChoice.textureSize = static_cast<int>(value);
                         }
                         if (!options.triangles.empty()) {
                             if (!parseWhole(command, "--triangles", options.triangles, value, failed)) {
                                 return failed;
                             }
                             farChoice.triangles = static_cast<int>(value);
                         }
                         if (!options.distance.empty() &&
                             !parseMetres(command, "--distance", options.distance, farChoice.distance, failed)) {
                             return failed;
                         }
                         return std::nullopt;
                     },
                     section);
}

// budget show: the four choices and what the last export did with them.
Answer showCommand(const ChoiceOptions& options, const RunContext& context) {
    const std::string command = "budget show";
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportBudget& budget = document.project().settings.budget;
    Json result = Json::object();
    result["part_textures"] = partsJson(budget.partTextures);
    result["light_budget"] = lightsJson(budget.lightBudget);
    result["cull"] = cullJson(budget.cull);
    result["far_proxy"] = farJson(budget.farProxy);
    result["last_export"] = nullptr;
    const ExportReportRead read = readExportReport(folder);
    if (!read.status.ok() || !read.report.exported) {
        return success(command, std::move(result));
    }
    const ExportBudgetReport& report = read.report.budget;
    Json last = Json::object();
    last["light_budget"] = lightBudgetOutcomeToJson(report.lightBudget);
    last["culled_props"] = report.culledProps;
    Json farJsonValue = nullptr;
    if (report.farOutput) {
        farJsonValue = Json{{"file", report.farOutput->file},
                   {"texture", report.farOutput->texture},
                   {"texture_size", report.farOutput->textureSize},
                   {"triangles", report.farOutput->triangles},
                   {"source_triangles", report.farOutput->sourceTriangles},
                   {"distance", report.farOutput->distance}};
    }
    last["far_proxy"] = std::move(farJsonValue);
    Json capped = Json::array();
    for (const ExportTextureOutput& texture : report.textures) {
        if (!texture.partKind.empty()) {
            capped.push_back(Json{{"file", texture.file},
                                  {"part_kind", texture.partKind},
                                  {"width", texture.width},
                                  {"height", texture.height}});
        }
    }
    last["part_textures"] = std::move(capped);
    result["last_export"] = std::move(last);
    Answer answer = success(command, std::move(result));
    for (const LostShadow& lost : report.lightBudget.lost) {
        answer.warnings.push_back({"shadow_lost", "Light " + lost.light + (lost.room ? " in room " + *lost.room : std::string()) +
                                                      " is sent without shadows because its room is at its limit."});
    }
    return answer;
}

}

std::vector<CommandSpec> budgetChoiceCommands() {
    CommandSpec parts;
    parts.words = {"budget", "parts"};
    parts.description =
        "Show or set the largest texture size for the textures only one kind of part uses (item, door, window, railing, "
        "stair, part), the hero materials that always keep their full size, and whether those textures import with "
        "mipmaps and streaming. Off by default: every texture keeps its size.";
    parts.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ChoiceOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--size", options->sizes,
                       "KIND=SIZE: cap the textures only that kind of part uses at SIZE pixels, a power of two from 128 to "
                       "8192. Repeat for more kinds.")
            ->type_name("KIND=SIZE");
        sub.add_option("--clear", options->clear, "Take the cap off a kind of part. Repeat for more kinds.")->type_name("KIND");
        sub.add_option("--hero", options->hero,
                       "Mark a catalog material as a hero surface: its textures never get a part cap. Repeat for more.")
            ->type_name("id");
        sub.add_option("--unhero", options->unhero, "Take a material off the hero list. Repeat for more.")->type_name("id");
        sub.add_option("--streaming", options->streaming, "Import the capped textures with mipmaps and streaming in the engine.")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_flag("--reset", options->reset, "Put every part texture choice back to its default first.");
        return [options](const RunContext& context) { return partsCommand(*options, context); };
    };

    CommandSpec lights;
    lights.words = {"budget", "lights"};
    lights.description =
        "Show or set the light budget of the project. On, lights send without shadows unless you say otherwise, each range "
        "is fitted to its room, and a room keeps at most the shadow lights you allow. Off by default: lights keep today's "
        "values.";
    lights.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ChoiceOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--enabled", options->enabled, "Turn the light budget on or off.")->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--shadows", options->shadows, "Whether lights without their own choice cast shadows.")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--fit-range", options->fitRange, "Fit each light's range to its room.")->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--room-shadow-limit", options->roomShadowLimit,
                       "The most lights in one room that cast shadows, or none for no limit.")
            ->type_name("N|none");
        sub.add_flag("--reset", options->reset,
                     "Put every light budget choice back to its default first, the choices of single lights too.");
        return [options](const RunContext& context) { return lightsCommand(*options, context); };
    };

    CommandSpec light;
    light.words = {"budget", "light"};
    light.description =
        "Show or set one light's own shadow, range, role and real light choice. The id is a light marker, a light strip, "
        "an item such as a lamp, or a ceiling fixture set. Use default to go back to the project's choice. The role and "
        "the real light choice count whether the light budget is on or not: in an Unreal Engine send an accent light "
        "(by default every light strip) only glows, with no real light, unless you turn its real light on.";
    light.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ChoiceOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Plan id of the light.")->type_name("id")->required();
        sub.add_option("--shadow", options->shadow, "Whether this light casts shadows.")
            ->check(CLI::IsMember({"on", "off", "default"}));
        sub.add_option("--range", options->range, "This light's range in metres, 0.5 to 500, or default for the fitted range.")
            ->type_name("metres|default");
        sub.add_option("--role", options->role,
                       "What the light is for: main (lights the room), task (lights a place), accent (only shows), or default "
                       "for the role its kind gives: strips accent, ceiling markers and fixture sets main, the rest task.")
            ->check(CLI::IsMember({"main", "task", "accent", "default"}));
        sub.add_option("--real-light", options->realLight,
                       "Whether an Unreal Engine send makes a real light for it (on) or only its glow (off); default: on for "
                       "main and task, off for accent.")
            ->check(CLI::IsMember({"on", "off", "default"}));
        return [options](const RunContext& context) { return lightCommand(*options, context); };
    };

    CommandSpec cull;
    cull.words = {"budget", "cull"};
    cull.description =
        "Show or set the distance beyond which small props stop drawing, by size class: tiny (up to 0.15 m), small (up to "
        "0.5 m) and medium (up to 1.5 m). Off by default.";
    cull.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ChoiceOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--enabled", options->enabled, "Turn culling on or off.")->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--distance", options->distances,
                       "CLASS=METRES, 1 to 10000, or never, or default. Repeat for more classes.")
            ->type_name("CLASS=METRES");
        sub.add_flag("--reset", options->reset, "Put every culling choice back to its default first.");
        return [options](const RunContext& context) { return cullCommand(*options, context); };
    };

    CommandSpec farSpec;
    farSpec.words = {"budget", "far"};
    farSpec.description =
        "Show or set the far version of each building: one merged, simplified mesh with one baked texture, written next to "
        "the full building for use at long distances. Unreal link sends make it unless you turn it off; plain exports make it "
        "only when you turn it on.";
    farSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ChoiceOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--enabled", options->enabled, "Make the far version on every export (on), or on none, Unreal sends too (off). Without a choice, Unreal sends "
                       "make it and plain exports do not.")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--texture-size", options->textureSize,
                       "Side of the baked texture in pixels, a power of two from 128 to 8192. Default 1024.")
            ->type_name("pixels");
        sub.add_option("--triangles", options->triangles, "The most triangles of the far mesh, 100 to 200000. Default 3000.")
            ->type_name("N");
        sub.add_option("--distance", options->distance, "Metres from where the engine swaps to it, 10 to 100000. Default 200.")
            ->type_name("metres");
        sub.add_flag("--reset", options->reset, "Put every far version choice back to its default first, which also clears an on or off.");
        return [options](const RunContext& context) { return farCommand(*options, context); };
    };

    CommandSpec show;
    show.words = {"budget", "show"};
    show.description =
        "Show the four budget choices (part textures, lights, culling, far version) and what the last export did with them: "
        "the lights that lost their shadows, the props that got a cull distance and the far version.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ChoiceOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return showCommand(*options, context); };
    };

    return {parts, lights, light, cull, farSpec, show};
}

}
