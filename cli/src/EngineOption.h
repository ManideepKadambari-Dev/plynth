#pragma once

#include "Answer.h"

#include <plynth/core/Settings.h>
#include <plynth/core/native/BuildEngine.h>

#include <CLI/CLI.hpp>

#include <optional>
#include <string>

namespace plynth::cli {

// Adds --engine blender|native to a command that builds, exports or sends. Without it the machine setting decides.
inline void addEngineOption(CLI::App& sub, std::string& value) {
    sub.add_option("--engine", value,
                   "Build engine for this run: blender, or native (preview, needs no Blender). Default: the "
                   "'build-engine' setting, which is blender until you change it.")
        ->type_name("blender|native");
}

// The engine of a run: the --engine word, else the setting. Empty with the refusal in failed for any other word.
inline std::optional<BuildEngine> chooseEngine(const std::string& command, const std::string& option,
                                               const MachineSettings& settings, Answer& failed) {
    if (option.empty()) {
        return settings.buildEngine;
    }
    const std::optional<BuildEngine> engine = buildEngineFromName(option);
    if (!engine) {
        failed = badArguments(command, "bad_arguments", "--engine takes blender or native, not '" + option + "'.");
    }
    return engine;
}

}
