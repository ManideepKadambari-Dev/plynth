#pragma once

#include "plynth/core/catalog/MaterialMaps.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace plynth::mapextras {

using Json = nlohmann::ordered_json;

// A problem found while reading, with the JSON pointer of the bad value.
struct Problem {
    std::string where;
    std::string message;
};

// The names of the extra channels, for the lists of keys a reader allows.
inline std::vector<std::string> extraNames()
{
    std::vector<std::string> names;
    for (const MapChannel channel : extraMapChannels()) names.emplace_back(mapChannelName(channel));
    return names;
}

// The surface numbers whose map is there (has says which channels are), as written to files. A null value when there
// are none to write.
template <class Has>
Json surfaceToJson(const MaterialSurface& s, Has has)
{
    Json json = Json::object();
    if (has(MapChannel::Emission)) json["emission_strength"] = s.emissionStrength;
    if (has(MapChannel::Height)) {
        json["height_scale"] = s.heightScale;
        json["height_midlevel"] = s.heightMidlevel;
        json["displacement"] = s.displacement;
    }
    if (has(MapChannel::Transmission) || has(MapChannel::Specular)) json["ior"] = s.ior;
    if (has(MapChannel::SubsurfaceRadius)) json["subsurface_scale"] = s.subsurfaceScale;
    if (has(MapChannel::Coat)) json["coat_ior"] = s.coatIor;
    if (json.empty()) return Json(nullptr);
    return json;
}

// The same for a set of maps.
inline Json surfaceToJson(const MaterialMaps& maps)
{
    return surfaceToJson(maps.surface, [&](MapChannel channel) { return materialMap(maps, channel).origin != MapOrigin::None; });
}

// Reads a "surface" object into maps.surface. Every key is optional.
inline std::optional<Problem> surfaceFromJson(const Json& json, const std::string& where, MaterialMaps& maps)
{
    if (!json.is_object()) return Problem{where, "Must be an object."};
    MaterialSurface s;
    const auto number = [&](const char* key, double low, double high, double& out) -> std::optional<Problem> {
        if (!json.contains(key)) return std::nullopt;
        const Json& v = json[key];
        if (!v.is_number()) return Problem{where + "/" + key, "Must be a number."};
        const double d = v.get<double>();
        if (!std::isfinite(d) || d < low || d > high) return Problem{where + "/" + key, "Out of range."};
        out = d;
        return std::nullopt;
    };
    for (const auto& [key, value] : json.items()) {
        static const char* known[] = {"emission_strength", "height_scale", "height_midlevel", "displacement",
                                      "ior", "subsurface_scale", "coat_ior"};
        bool found = false;
        for (const char* k : known) found = found || key == k;
        if (!found) return Problem{where + "/" + key, "Unknown field \"" + key + "\"."};
    }
    if (auto p = number("emission_strength", 0.0, 1000.0, s.emissionStrength)) return p;
    if (auto p = number("height_scale", 0.0, 100.0, s.heightScale)) return p;
    if (auto p = number("height_midlevel", 0.0, 1.0, s.heightMidlevel)) return p;
    if (auto p = number("ior", 1.0, 100.0, s.ior)) return p;
    if (auto p = number("subsurface_scale", 0.0, 100.0, s.subsurfaceScale)) return p;
    if (auto p = number("coat_ior", 1.0, 100.0, s.coatIor)) return p;
    if (json.contains("displacement")) {
        const Json& v = json["displacement"];
        if (!v.is_string()) return Problem{where + "/displacement", "Must be text."};
        const std::string text = v.get<std::string>();
        if (text != "bump" && text != "displacement" && text != "both") {
            return Problem{where + "/displacement", "Must be bump, displacement or both."};
        }
        s.displacement = text;
    }
    maps.surface = s;
    return std::nullopt;
}

// Reads what a model file said about a material from its entry: "two_sided", the alpha mode under modeKey
// ("alpha_mode" in info.json and jobs, "alpha_source" in the build's materials file) and "alpha_cutoff". Each key
// is optional.
inline std::optional<Problem> sourceSurfaceFromJson(const Json& entry, const std::string& where, SourceSurface& out,
                                                    const char* modeKey = "alpha_mode")
{
    SourceSurface found;
    if (entry.contains("two_sided")) {
        if (!entry["two_sided"].is_boolean()) return Problem{where + "/two_sided", "Must be true or false."};
        found.twoSided = entry["two_sided"].get<bool>();
    }
    if (entry.contains(modeKey)) {
        const Json& mode = entry[modeKey];
        if (!mode.is_string() || (mode.get<std::string>() != "mask" && mode.get<std::string>() != "blend")) {
            return Problem{where + "/" + modeKey, "Must be mask or blend."};
        }
        found.alphaMode = mode.get<std::string>();
    }
    if (entry.contains("alpha_cutoff")) {
        const Json& cutoff = entry["alpha_cutoff"];
        if (!cutoff.is_number() || !(cutoff.get<double>() >= 0.0) || !(cutoff.get<double>() <= 1.0)) {
            return Problem{where + "/alpha_cutoff", "Must be a number from 0 to 1."};
        }
        if (found.alphaMode == "mask") found.alphaCutoff = cutoff.get<double>();
    }
    out = found;
    return std::nullopt;
}

// Writes what a model file said about a material into its entry, each key only when there is something to say.
inline void addSourceSurface(Json& entry, const SourceSurface& source, const char* modeKey = "alpha_mode")
{
    if (source.twoSided) entry["two_sided"] = true;
    if (!source.alphaMode.empty()) entry[modeKey] = source.alphaMode;
    if (source.alphaMode == "mask" && source.alphaCutoff) entry["alpha_cutoff"] = *source.alphaCutoff;
}

// Reads a "not_exact" list of names.
inline std::optional<Problem> notExactFromJson(const Json& json, const std::string& where, std::vector<std::string>& out)
{
    if (!json.is_array()) return Problem{where, "Must be a list."};
    std::vector<std::string> names;
    for (std::size_t i = 0; i < json.size(); ++i) {
        if (!json[i].is_string() || json[i].get<std::string>().empty()) {
            return Problem{where + "/" + std::to_string(i), "Must be text."};
        }
        names.push_back(json[i].get<std::string>());
    }
    out = std::move(names);
    return std::nullopt;
}

}
