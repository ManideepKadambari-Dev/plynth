#pragma once

#include "../Registry.h"

#include <string>
#include <vector>

namespace plynth::cli {

// The options of detect symbols.
struct SymbolDetectOptions {
    std::string project;
    std::string library;
    std::string floor;
    double minScore = -1.0;       // negative: the default
    double sensitivity = -1.0;    // negative: the default
    double railingHeight = -1.0;  // negative: the default
    std::vector<std::string> kinds;
    bool noFootprints = false;
    bool noAssets = false;
    bool apply = false;
    std::vector<std::string> only;
    std::vector<std::string> skip;
    std::vector<std::string> assets;
};

// Adds the options that only detect symbols uses.
void addSymbolDetectOptions(CLI::App& sub, SymbolDetectOptions& options);

// Finds furniture, railings and stairs in the plan image and lists them with ids. With --apply, adds the chosen
// ones to the plan as one undo step and saves.
Answer detectSymbolsCommand(const RunContext& context, const SymbolDetectOptions& options);

}
