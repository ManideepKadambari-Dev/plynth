#pragma once

#include <plynth/core/LiveLink.h>

#include <nlohmann/json.hpp>

// The paint half of live changes: what a full send keeps for it, as a file.
namespace plynth {

// Writes the facts as JSON.
nlohmann::ordered_json livePaintToJson(const LivePaintFacts& facts);

// Reads the facts back. Anything broken gives none, so no paint goes live.
LivePaintFacts livePaintFromJson(const nlohmann::ordered_json& json);

// Says whether the build itself picks materials, so what the plan names is not what it shows.
bool picksMaterials(const VariationSettings& variation);

// Says whether the pictures of a material are the files they were at the send.
bool sameFiles(const LiveLook& look);

// The entry of a material as a full send writes it for another slot. Null when it cannot go live.
nlohmann::ordered_json entryFor(const LiveLook& look, const std::string& slot);

// The project with the paint a change already shows put back to what was sent, so what is left is the rest of the change.
// Nothing when it cannot be put back for certain.
std::optional<Project> withoutShownPaint(const LiveBase& base, const Project& sent, Project project, const LiveChange& change);

}
