#pragma once

#include "../PartAssetCommon.h"
#include "../Registry.h"

#include <plynth/core/Command.h>
#include <plynth/core/Plan.h>

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include <optional>
#include <string>

namespace plynth::cli {

// The half-timber and log wall options of wall set (HalfTimber.h, LogWalls.h).
struct WallFinishOptions {
    std::string halfTimber;   // a pattern id, or none to remove the framing
    std::string timberSide;   // left, right or outside
    std::optional<double> timberSpacing;
    std::optional<double> timberWidth;
    std::optional<double> timberDepth;
    std::string timberMaterial; // an id, or none
    std::string timberAsset;    // an asset id, or none
    std::string logProfile;
    std::optional<double> logSize;
    std::optional<double> logOverhang;
    std::string logNotch;
    std::string logMaterial;    // an id, or none
    std::string logCornerAsset; // an asset id, or none

    // Whether any half-timber option was given.
    bool timberGiven() const;
    // Whether any log option was given.
    bool logGiven() const;
};

// What the options name in the library, read before anything is opened for writing.
struct WallFinishRead {
    PartAssetChoice timberAsset;
    PartAssetChoice cornerAsset;
};

// Adds the half-timber and log options to wall set.
void addWallFinishOptions(CLI::App& sub, WallFinishOptions& options);

// Checks the option values and reads their assets and materials from the library. False with failed filled when
// one is refused.
bool readWallFinishOptions(const std::string& command, const RunContext& context, const std::string& library,
                           const WallFinishOptions& options, WallFinishRead& read, Answer& failed);

// Adds the change of the wall's framing to group, when a half-timber option was given. False with failed filled when
// the options do not fit the wall.
bool addHalfTimberChange(const std::string& command, const Wall& current, const WallFinishOptions& options,
                         const WallFinishRead& read, CommandGroup& group, Answer& failed);

// The log settings to give SetWallKindCommand for a wall that becomes or stays newKind: the wall's own changed by
// the options for a log wall, empty for another kind. False with failed filled when log options are given for a
// wall that is not a log wall.
bool logSettingsFor(const std::string& command, const Wall& current, WallKind newKind, const WallFinishOptions& options,
                    const WallFinishRead& read, std::optional<LogWall>& logs, Answer& failed);

// Adds "half_timber" and, for a log wall, "log" to a wall's entry in an answer.
void addWallFinishEntry(const Wall& wall, Json& entry);

}
