#pragma once

#include <plynth/core/LiveLink.h>

#include <nlohmann/json.hpp>

// The paint half of live changes: what a full send keeps for it, as a file.
namespace plynth {

// Writes the facts as JSON.
nlohmann::ordered_json livePaintToJson(const LivePaintFacts& facts);

// Reads the facts back. Anything broken gives none, so no paint goes live.
LivePaintFacts livePaintFromJson(const nlohmann::ordered_json& json);

}
