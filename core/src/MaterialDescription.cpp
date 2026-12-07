#include "plynth/core/MaterialDescription.h"

#include <algorithm>
#include <optional>
#include <set>

namespace plynth {

// The stable name of a surface model.
std::string_view surfaceModelName(SurfaceModel model)
{
    switch (model) {
    case SurfaceModel::Standard: return "standard";
    case SurfaceModel::Subsurface: return "subsurface";
    case SurfaceModel::ClearCoat: return "clear_coat";
    case SurfaceModel::Sheen: return "sheen";
    }
    return "standard";
}

// The stable name of a feature.
std::string_view materialFeatureName(MaterialFeature feature)
{
    switch (feature) {
    case MaterialFeature::Emission: return "emission";
    case MaterialFeature::Transmission: return "transmission";
    case MaterialFeature::Subsurface: return "subsurface";
    case MaterialFeature::Sheen: return "sheen";
    case MaterialFeature::ClearCoat: return "clear_coat";
    case MaterialFeature::Height: return "height";
    case MaterialFeature::Specular: return "specular";
    }
    return "emission";
}

namespace {

// The feature a channel switches on, when it is an extra channel.
std::optional<MaterialFeature> featureOf(MapChannel channel)
{
    switch (channel) {
    case MapChannel::Emission: return MaterialFeature::Emission;
    case MapChannel::Height: return MaterialFeature::Height;
    case MapChannel::Specular:
    case MapChannel::SpecularTint: return MaterialFeature::Specular;
    case MapChannel::Transmission: return MaterialFeature::Transmission;
    case MapChannel::Subsurface:
    case MapChannel::SubsurfaceRadius: return MaterialFeature::Subsurface;
    case MapChannel::Sheen:
    case MapChannel::SheenTint:
    case MapChannel::SheenRoughness: return MaterialFeature::Sheen;
    case MapChannel::Coat:
    case MapChannel::CoatRoughness:
    case MapChannel::CoatNormal: return MaterialFeature::ClearCoat;
    default: return std::nullopt;
    }
}

}

// Works out what a material needs from an engine.
MaterialDescription describeMaterial(const ExportMaterial& material)
{
    std::set<MaterialFeature> on;
    for (const auto& [channel, file] : material.extraTextures) {
        if (file.empty()) continue;
        if (const auto feature = featureOf(channel)) on.insert(*feature);
    }
    MaterialDescription out;
    out.features.assign(on.begin(), on.end());
    if (on.count(MaterialFeature::Height)) out.depthOff.push_back(MaterialFeature::Height);
    out.overrides.blend = material.blend;
    out.overrides.twoSided = material.twoSided;

    const MaterialFeature order[] = {MaterialFeature::ClearCoat, MaterialFeature::Subsurface, MaterialFeature::Sheen};
    const SurfaceModel models[] = {SurfaceModel::ClearCoat, SurfaceModel::Subsurface, SurfaceModel::Sheen};
    bool chosen = false;
    for (std::size_t i = 0; i < 3; ++i) {
        if (!on.count(order[i])) continue;
        if (!chosen) {
            out.overrides.model = models[i];
            chosen = true;
        } else {
            out.notCarried.push_back(order[i]);
        }
    }
    return out;
}

// Gives the description in its file form.
nlohmann::ordered_json materialDescriptionToJson(const MaterialDescription& description)
{
    using Json = nlohmann::ordered_json;
    const auto names = [](const std::vector<MaterialFeature>& list) {
        Json out = Json::array();
        for (const MaterialFeature feature : list) out.push_back(std::string(materialFeatureName(feature)));
        return out;
    };
    Json json = Json::object();
    json["features"] = names(description.features);
    json["depth_off"] = names(description.depthOff);
    json["overrides"] = Json{{"blend", std::string(materialBlendName(description.overrides.blend))},
                             {"model", std::string(surfaceModelName(description.overrides.model))},
                             {"two_sided", description.overrides.twoSided}};
    json["not_carried"] = names(description.notCarried);
    return json;
}

}
