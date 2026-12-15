#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/IesProfiles.h>
#include <plynth/core/LightFixtures.h>
#include <plynth/core/LightPlan.h>
#include <plynth/core/catalog/BuildChoices.h>
#include <plynth/core/commands/LightPlanCommands.h>

#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct ScopeOptions {
    std::string project;
    std::string library;
    std::string room;
    std::string floor;
    bool noOutside = false;
};

struct SceneOptions {
    std::string project;
    std::string scene;
};

struct LookOptions {
    std::string project;
    std::string library;
    std::string id;
    std::optional<std::string> fixture;
    std::optional<std::string> role;
    std::optional<double> rotation;
    std::optional<std::string> lumens;
    std::optional<std::string> kelvin;
    std::optional<std::string> ies;
    std::optional<std::string> iesBrightness;
    std::vector<std::string> scenes;
};

// The scope named by --room and --floor; both empty is the building.
LightPlanScope scopeOf(const ScopeOptions& options) {
    LightPlanScope scope;
    if (!options.room.empty()) scope.room = options.room;
    if (!options.floor.empty()) scope.floor = options.floor;
    return scope;
}

// A light with its light plan values, as the light commands show it.
Json plannedEntry(const Id& floor, const LightMarker& light) {
    Json entry = Json::object();
    entry["id"] = light.id;
    entry["floor"] = floor;
    entry["kind"] = std::string(lightKindName(light.kind));
    entry["room"] = light.room ? Json(*light.room) : Json(nullptr);
    entry["x"] = light.x;
    entry["y"] = light.y;
    entry["z"] = light.z;
    entry["rotation"] = light.rotation;
    entry["fixture"] = light.fixture ? Json(*light.fixture) : Json(nullptr);
    entry["role"] = light.role ? Json(std::string(lightRoleName(*light.role))) : Json(nullptr);
    entry["lumens"] = light.lumens ? Json(*light.lumens) : Json(nullptr);
    entry["kelvin"] = light.kelvin ? Json(*light.kelvin) : Json(nullptr);
    entry["ies"] = light.ies ? Json(*light.ies) : Json(nullptr);
    entry["ies_brightness"] = light.iesBrightness;
    Json scenes = Json::object();
    for (const SceneLevel& scene : light.scenes) scenes[scene.scene] = scene.level;
    entry["scenes"] = std::move(scenes);
    entry["asset"] = light.asset ? Json(*light.asset) : Json(nullptr);
    entry["planned"] = light.planned;
    return entry;
}

// Reads a number option that may also be "default", which clears it. False when it is neither.
bool numberOrDefault(const std::string& text, std::optional<double>& out) {
    if (text == "default") {
        out.reset();
        return true;
    }
    try {
        std::size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size() || !std::isfinite(value)) return false;
        out = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Checks that a profile is one of Plynth's own or in the library. Fills failed when it is not.
bool checkProfile(const std::string& command, const RunContext& context, const std::string& libraryOption,
                  const std::string& name, Answer& failed) {
    if (builtInIesText(name)) return true;
    MachineSettings settings;
    LibraryPaths paths;
    if (!chooseLibraryFolder(command, context, libraryOption, settings, paths, failed)) return false;
    if (findIesProfile(paths.root, name)) return true;
    failed = failure(command, fail(ErrorCode::NotFound, "There is no IES profile " + name + ". Run 'plynth ies list' to see them."));
    return false;
}

// Plans the lights of a room, a floor or the building from the rules of their room types, as one undo step.
Answer lightPlan(const RunContext& context, const ScopeOptions& options) {
    const std::string command = "light plan";
    if (!options.room.empty() && !options.floor.empty()) {
        return badArguments(command, "bad_arguments", "Give --room or --floor, not both.");
    }
    LightPlanInputs inputs;
    inputs.outside = !options.noOutside;
    OpenedCatalog opened;
    Answer failed;
    const bool library = openCatalog(command, context, options.library, opened, failed);
    if (!library && !options.library.empty()) return failed;
    std::map<std::string, std::vector<std::string>> categories;
    if (library) {
        const BuildChoices choices = buildChoicesFrom(opened.catalog.get(), nullptr);
        for (const AssetChoice& choice : choices.assets) categories[choice.id] = choice.categories;
        inputs.lamps = choices.assets;
    }
    inputs.categoriesOf = [&categories](const std::string& asset) {
        const auto it = categories.find(asset);
        return it == categories.end() ? std::vector<std::string>{} : it->second;
    };
    return editProject(command, context, options.project, [&](Document& document) {
        const LightPlanResult planned = planLighting(document.plan(), scopeOf(options), inputs);
        if (!planned.status.ok()) return failure(command, planned.status);
        auto made = std::make_unique<PlanLightingCommand>(planned.rooms);
        PlanLightingCommand* raw = made.get();
        Answer refused;
        if (!runCommand(command, document, std::move(made), refused)) return refused;
        Json rooms = Json::array();
        std::size_t next = 0;
        int total = 0;
        for (const PlannedRoomLights& room : planned.rooms) {
            Json lights = Json::array();
            for (std::size_t i = 0; i < room.lights.size(); ++i, ++next) {
                const Floor* floor = findFloor(document.plan(), room.floor);
                const LightMarker* light = floor ? findLight(*floor, raw->lightIds()[next]) : nullptr;
                if (light) lights.push_back(plannedEntry(room.floor, *light));
            }
            total += static_cast<int>(room.lights.size());
            Json entry = Json::object();
            entry["floor"] = room.floor;
            entry["room"] = room.room ? Json(*room.room) : Json(nullptr);
            entry["rule"] = room.rule;
            entry["lights"] = std::move(lights);
            rooms.push_back(std::move(entry));
        }
        Json result = Json::object();
        result["rooms"] = std::move(rooms);
        result["placed"] = total;
        result["replaced"] = raw->replaced();
        result["library"] = library;
        return success(command, std::move(result));
    });
}

// Removes the planned lights of a room, a floor or the building.
Answer lightClear(const RunContext& context, const ScopeOptions& options) {
    const std::string command = "light clear";
    if (!options.room.empty() && !options.floor.empty()) {
        return badArguments(command, "bad_arguments", "Give --room or --floor, not both.");
    }
    return edit(
        command, context, options.project, [&](const Plan&) { return std::make_unique<ClearPlannedLightsCommand>(scopeOf(options)); },
        [&](const Plan&, const ClearPlannedLightsCommand& done) {
            Json result = Json::object();
            result["removed"] = done.removed();
            return result;
        });
}

// Chooses the light scene the build and exports use, or none for every light at full.
Answer lightScene(const RunContext& context, const SceneOptions& options) {
    const std::string command = "light scene";
    std::optional<std::string> scene;
    if (options.scene != "none") scene = options.scene;
    return edit(
        command, context, options.project, [&](const Plan&) { return std::make_unique<SetLightSceneCommand>(scene); },
        [&](const Plan& plan, const SetLightSceneCommand&) {
            Json result = Json::object();
            result["scene"] = plan.lightScene ? Json(*plan.lightScene) : Json(nullptr);
            return result;
        });
}

// Changes the fixture, role, output, colour temperature, IES profile or scene levels of one light.
Answer lightLook(const RunContext& context, const LookOptions& options) {
    const std::string command = "light look";
    if (!options.fixture && !options.role && !options.rotation && !options.lumens && !options.kelvin && !options.ies &&
        !options.iesBrightness && options.scenes.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --fixture, --role, --rotation, --lumens, --kelvin, --ies, --ies-brightness and --scene.");
    }
    if (options.ies && *options.ies != "none") {
        Answer failed;
        if (!checkProfile(command, context, options.library, *options.ies, failed)) return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const LightMarker* current = floor ? findLight(*floor, options.id) : nullptr;
        if (!current) return failure(command, fail(ErrorCode::NotFound, "There is no light " + options.id + "."));
        LightLook look = lightLookOf(*current);
        if (options.fixture) {
            if (*options.fixture == "none") look.fixture.reset();
            else look.fixture = *options.fixture;
        }
        if (options.role) {
            if (*options.role == "none") look.role.reset();
            else look.role = lightRoleFromName(*options.role);
        }
        if (options.rotation) look.rotation = *options.rotation;
        if (options.lumens && !numberOrDefault(*options.lumens, look.lumens)) {
            return failure(command, fail(ErrorCode::InvalidValue, "--lumens must be a number or default."));
        }
        if (options.kelvin && !numberOrDefault(*options.kelvin, look.kelvin)) {
            return failure(command, fail(ErrorCode::InvalidValue, "--kelvin must be a number or default."));
        }
        if (options.ies) {
            if (*options.ies == "none") look.ies.reset();
            else look.ies = *options.ies;
        }
        if (options.iesBrightness) look.iesBrightness = *options.iesBrightness == "on";
        for (const std::string& text : options.scenes) {
            const std::size_t eq = text.find('=');
            std::optional<double> level;
            if (eq == std::string::npos || !numberOrDefault(text.substr(eq + 1), level) || !level) {
                return failure(command, fail(ErrorCode::InvalidValue, "--scene must be written as scene=level, for example night=0.2."));
            }
            const std::string name = text.substr(0, eq);
            std::erase_if(look.scenes, [&](const SceneLevel& s) { return s.scene == name; });
            look.scenes.push_back({name, *level});
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetLightLookCommand>(options.id, look), refused)) return refused;
        const Floor* changed = findFloorContaining(document.plan(), options.id);
        return success(command, plannedEntry(changed->id, *findLight(*changed, options.id)));
    });
}

// Lists the fixture types. Needs no project.
Answer lightFixtures() {
    Json fixtures = Json::array();
    for (const LightFixtureType* type : allLightFixtures()) {
        Json entry = Json::object();
        entry["id"] = std::string(type->id());
        entry["name"] = std::string(type->name());
        entry["mount"] = std::string(fixtureMountName(type->mount()));
        entry["role"] = std::string(lightRoleName(type->role()));
        entry["kind"] = std::string(lightKindName(type->kind()));
        entry["beam"] = std::string(fixtureBeamName(type->beam()));
        entry["light"] = std::string(type->lightType());
        entry["angle"] = type->beamAngle();
        entry["lumens"] = type->lumens();
        entry["ies"] = type->iesProfile().empty() ? Json(nullptr) : Json(std::string(type->iesProfile()));
        fixtures.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["fixtures"] = std::move(fixtures);
    return success("light fixtures", std::move(result));
}

// Lists the room lighting rules. Needs no project.
Answer lightRules() {
    Json rules = Json::array();
    for (const LightPlanRule* rule : allLightPlanRules()) {
        Json entry = Json::object();
        entry["id"] = std::string(rule->id());
        entry["name"] = std::string(rule->name());
        entry["room_types"] = rule->roomTypes();
        entry["lux"] = rule->lux();
        entry["kelvin"] = rule->kelvin();
        rules.push_back(std::move(entry));
    }
    Json scenes = Json::array();
    for (std::string_view scene : kLightScenes) scenes.push_back(std::string(scene));
    Json result = Json::object();
    result["rules"] = std::move(rules);
    result["scenes"] = std::move(scenes);
    return success("light rules", std::move(result));
}

// Adds --room and --floor.
void addScopeOptions(CLI::App& sub, ScopeOptions& options) {
    sub.add_option("--room", options.room, "Only this room.")->type_name("id");
    sub.add_option("--floor", options.floor, "Only this floor, and its outside when it is the ground floor.")->type_name("id");
}

}

std::vector<CommandSpec> lightPlanCommands() {
    CommandSpec plan;
    plan.words = {"light", "plan"};
    plan.description = "Plan the lights of a room, a floor or the whole building by room type, in main, task and accent "
                       "layers, as one undo step.";
    plan.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ScopeOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addScopeOptions(sub, *options);
        sub.add_flag("--no-outside", options->noOutside,
                     "Leave the outside of the ground floor (entrance lights, facade uplights, path bollards) unplanned.");
        return [options](const RunContext& context) { return lightPlan(context, *options); };
    };

    CommandSpec clear;
    clear.words = {"light", "clear"};
    clear.description = "Remove the lights the light plan placed in a room, a floor or the whole building. Lights placed by hand stay.";
    clear.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ScopeOptions>();
        addProjectOption(sub, options->project);
        addScopeOptions(sub, *options);
        return [options](const RunContext& context) { return lightClear(context, *options); };
    };

    CommandSpec scene;
    scene.words = {"light", "scene"};
    scene.description = "Choose the light scene the build and exports use: day, evening, night, or none for every light at full.";
    scene.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SceneOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("scene", options->scene, "The scene.")
            ->type_name("day|evening|night|none")
            ->required()
            ->check(CLI::IsMember({"day", "evening", "night", "none"}));
        return [options](const RunContext& context) { return lightScene(context, *options); };
    };

    CommandSpec look;
    look.words = {"light", "look"};
    look.description = "Change a light's fixture, role, output, colour temperature, IES profile or scene levels.";
    look.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LookOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the light.")->type_name("id")->required();
        sub.add_option("--fixture", options->fixture,
                       "A fixture type (see 'plynth light fixtures') that Plynth builds round the light, or none.")
            ->type_name("type|none");
        sub.add_option("--role", options->role, "The light's layer in its room.")
            ->type_name("main|task|accent|none")
            ->check(CLI::IsMember({"main", "task", "accent", "none"}));
        sub.add_option("--rotation", options->rotation, "Degrees clockwise on the plan, the way a wall fixture faces.")
            ->type_name("degrees");
        sub.add_option("--lumens", options->lumens, "The light's output, or default for its kind's.")->type_name("lumens|default");
        sub.add_option("--kelvin", options->kelvin, "Colour temperature from 1000 to 12000, or default for Plynth's warm white.")
            ->type_name("kelvin|default");
        sub.add_option("--ies", options->ies, "The IES profile that shapes the beam in Unreal, or none.")->type_name("profile|none");
        sub.add_option("--ies-brightness", options->iesBrightness, "on takes the brightness from the IES profile, off from lumens.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--scene", options->scenes, "The level from 0 to 1 in a scene, as scene=level. Repeatable.")
            ->type_name("scene=level");
        return [options](const RunContext& context) { return lightLook(context, *options); };
    };

    CommandSpec fixtures;
    fixtures.words = {"light", "fixtures"};
    fixtures.description = "List the light fixture types the light plan places and a light may have.";
    fixtures.setup = [](CLI::App&) -> Handler { return [](const RunContext&) { return lightFixtures(); }; };

    CommandSpec rules;
    rules.words = {"light", "rules"};
    rules.description = "List the room lighting rules of the light plan, with their light level and colour temperature, and the light scenes.";
    rules.setup = [](CLI::App&) -> Handler { return [](const RunContext&) { return lightRules(); }; };

    return {plan, clear, scene, look, fixtures, rules};
}

}
