#include "../Common.h"

#include <plynth/core/Lighting.h>
#include <plynth/core/commands/LightingCommands.h>

#include <memory>
#include <optional>
#include <string>

namespace plynth::cli {

namespace {

struct ShowOptions {
    std::string project;
};

struct SetOptions {
    std::string project;
    std::string sun;
    std::string sky;
    std::string mode;
    std::optional<double> time;
    std::optional<double> latitude;
    std::optional<double> north;
    std::optional<double> azimuth;
    std::optional<double> elevation;
    std::optional<double> sunStrength;
    std::optional<double> skyStrength;
};

// The lighting answer: the settings as saved and the sun's place and light as the build uses them.
Json lightingJson(const Lighting& lighting) {
    const ResolvedLighting resolved = resolveLighting(lighting);
    Json sun = Json::object();
    sun["enabled"] = lighting.sun.enabled;
    sun["mode"] = std::string(sunModeName(lighting.sun.mode));
    sun["time"] = lighting.sun.time;
    sun["latitude"] = lighting.sun.latitude;
    sun["north"] = lighting.sun.north;
    sun["azimuth"] = lighting.sun.azimuth;
    sun["elevation"] = lighting.sun.elevation;
    sun["strength"] = lighting.sun.strength;
    Json sky = Json::object();
    sky["enabled"] = lighting.sky.enabled;
    sky["strength"] = lighting.sky.strength;
    Json now = Json::object();
    now["azimuth"] = resolved.position.azimuth;
    now["elevation"] = resolved.position.elevation;
    now["direction"] = Json::array({resolved.direction[0], resolved.direction[1], resolved.direction[2]});
    now["sun_energy"] = resolved.sunEnergy;
    Json result = Json::object();
    result["sun"] = std::move(sun);
    result["sky"] = std::move(sky);
    result["resolved"] = std::move(now);
    return result;
}

// Reads on or off. Empty when the text is anything else.
std::optional<bool> parseSwitch(const std::string& text) {
    if (text == "on") {
        return true;
    }
    if (text == "off") {
        return false;
    }
    return std::nullopt;
}

// Shows the sun and sky settings of the project.
Answer lightingShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "lighting show";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    return success(command, lightingJson(document.project().settings.lighting));
}

// Changes the sun or the sky. What is left out stays. Time and latitude switch to time mode and azimuth and
// elevation to direction mode unless --mode says which.
Answer lightingSet(const RunContext& context, const SetOptions& o) {
    const std::string command = "lighting set";
    const bool timeGiven = o.time || o.latitude;
    const bool directionGiven = o.azimuth || o.elevation;
    if (o.sun.empty() && o.sky.empty() && o.mode.empty() && !o.time && !o.latitude && !o.north && !o.azimuth &&
        !o.elevation && !o.sunStrength && !o.skyStrength) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --sun, --time, --latitude, --north, --azimuth, --elevation, "
                            "--mode, --sun-strength, --sky and --sky-strength.");
    }
    if (timeGiven && directionGiven && o.mode.empty()) {
        return badArguments(command, "bad_arguments",
                            "--time or --latitude together with --azimuth or --elevation needs --mode time or "
                            "--mode direction to say which one the sun follows.");
    }
    std::optional<bool> sunOn;
    std::optional<bool> skyOn;
    if (!o.sun.empty() && !(sunOn = parseSwitch(o.sun))) {
        return failure(command, fail(ErrorCode::InvalidValue, "--sun must be on or off, not '" + o.sun + "'."));
    }
    if (!o.sky.empty() && !(skyOn = parseSwitch(o.sky))) {
        return failure(command, fail(ErrorCode::InvalidValue, "--sky must be on or off, not '" + o.sky + "'."));
    }
    std::optional<SunMode> mode;
    if (!o.mode.empty() && !(mode = sunModeFromName(o.mode))) {
        return failure(command,
                       fail(ErrorCode::InvalidValue, "--mode must be time or direction, not '" + o.mode + "'."));
    }
    return editProject(command, context, o.project, [&](Document& document) {
        Lighting lighting = document.project().settings.lighting;
        SunSettings& sun = lighting.sun;
        sun.enabled = sunOn.value_or(sun.enabled);
        lighting.sky.enabled = skyOn.value_or(lighting.sky.enabled);
        sun.time = o.time.value_or(sun.time);
        sun.latitude = o.latitude.value_or(sun.latitude);
        sun.north = o.north.value_or(sun.north);
        sun.azimuth = o.azimuth.value_or(sun.azimuth);
        sun.elevation = o.elevation.value_or(sun.elevation);
        sun.strength = o.sunStrength.value_or(sun.strength);
        lighting.sky.strength = o.skyStrength.value_or(lighting.sky.strength);
        if (mode) {
            sun.mode = *mode;
        } else if (timeGiven) {
            sun.mode = SunMode::Time;
        } else if (directionGiven) {
            sun.mode = SunMode::Direction;
        }
        Answer failed;
        if (!runCommand(command, document, std::make_unique<SetLightingCommand>(lighting), failed)) {
            return failed;
        }
        return success(command, lightingJson(document.project().settings.lighting));
    });
}

}

std::vector<CommandSpec> lightingCommands() {
    CommandSpec show;
    show.words = {"lighting", "show"};
    show.description = "Show the project's sun and sky, and where the sun stands now.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return lightingShow(context, *options); };
    };

    CommandSpec set;
    set.words = {"lighting", "set"};
    set.description = "Change the sun and the sky light of the build, the 3D view and the renders. What is left out "
                      "stays.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--sun", options->sun, "Switch the sun.")->type_name("on|off");
        sub.add_option("--mode", options->mode,
                       "How the sun's place is given: time (time of day, latitude and north) or direction (azimuth "
                       "and elevation). Default: time when --time or --latitude is given, direction when --azimuth "
                       "or --elevation is.")
            ->type_name("time|direction");
        sub.add_option("--time", options->time, "Solar time in hours, 0 to below 24. 12 is noon.")->type_name("hours");
        sub.add_option("--latitude", options->latitude, "Degrees, -66 to 66.")->type_name("degrees");
        sub.add_option("--north", options->north,
                       "Which way north lies on the plan: degrees clockwise from the top of the plan image, 0 to "
                       "below 360.")
            ->type_name("degrees");
        sub.add_option("--azimuth", options->azimuth,
                       "Direction mode: where the sun is, degrees from north clockwise, 0 to below 360 (90 is east).")
            ->type_name("degrees");
        sub.add_option("--elevation", options->elevation,
                       "Direction mode: the sun's height above the horizon, degrees, 2 to 90.")
            ->type_name("degrees");
        sub.add_option("--sun-strength", options->sunStrength, "Sun light, 0 to 10. 1 is a clear day.")
            ->type_name("number");
        sub.add_option("--sky", options->sky, "Switch the sky light.")->type_name("on|off");
        sub.add_option("--sky-strength", options->skyStrength, "Sky light, 0 to 10.")->type_name("number");
        return [options](const RunContext& context) { return lightingSet(context, *options); };
    };

    return {show, set};
}

}
