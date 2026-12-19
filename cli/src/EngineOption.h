#pragma once

#include "Answer.h"

#include <plynth/core/Settings.h>

#include <CLI/CLI.hpp>

#include <optional>
#include <string>

namespace plynth::cli {

// Adds --engine native to a command that builds, exports or sends. The native engine is the only one, so the option
// is only kept so that a script written with it keeps working; blender is refused with a clear message.
inline void addEngineOption(CLI::App& sub, std::string& value) {
    sub.add_option("--engine", value,
                   "Accepted for scripts. The native engine is the only build engine; blender is refused.")
        ->type_name("native");
}

// Refuses any --engine word but native, with the refusal in failed. True when the run must stop.
inline bool refuseEngine(const std::string& command, const std::string& option, Answer& failed) {
    if (option.empty() || option == "native") {
        return false;
    }
    if (option == "blender") {
        failed = badArguments(command, "bad_arguments",
                              "The Blender build engine was removed in 0.7.0. The native engine is the only build engine.");
    } else {
        failed = badArguments(command, "bad_arguments", "--engine takes native, not '" + option + "'.");
    }
    return true;
}

}
