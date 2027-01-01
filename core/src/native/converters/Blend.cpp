#include "../../catalog/MapExtras.h"
#include "../ConvertSupport.h"
#include "../GlbInternal.h"

#include "plynth/core/BlenderJob.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/AssetLight.h"
#include "plynth/core/catalog/MaterialMaps.h"

namespace plynth {

namespace fs = std::filesystem;

namespace {

// A folder or file as text for a job: absolute, forward slashes.
std::string absoluteText(const fs::path& path)
{
    std::error_code ec;
    fs::path absolute = fs::absolute(path, ec);
    if (ec) absolute = path;
    return pathToUtf8(absolute.lexically_normal());
}

// The "maps" object of a job: the six channels, null when there is none, and the extra channels only when set.
Json mapsJson(const MaterialMaps& maps, const fs::path& folder)
{
    const auto pathOf = [&](const MaterialMap& map) -> Json {
        if (map.origin == MapOrigin::None || map.file.empty()) return nullptr;
        return absoluteText(folder / pathFromUtf8(map.file));
    };
    Json json = Json::object();
    for (const MapChannel channel : allMapChannels()) json[std::string(mapChannelName(channel))] = pathOf(materialMap(maps, channel));
    for (const MapChannel channel : extraMapChannels()) {
        const Json path = pathOf(materialMap(maps, channel));
        if (!path.is_null()) json[std::string(mapChannelName(channel))] = path;
    }
    return json;
}

// Converts .blend and USD sources with the Blender task convert_asset_glb, which realizes geometry nodes, particles
// and instances and bakes procedural materials first.
class BlendConverter : public AssetGlbConverter {
public:
    std::string_view id() const override { return "blend"; }
    std::vector<std::string> extensions() const override { return {".blend", ".usd", ".usda", ".usdc", ".usdz"}; }
    bool needsBlender() const override { return true; }

    AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token stop) const override
    {
        AssetConvertOutcome out;
        if (!input.blender || !input.blender->usable()) {
            out.status = fail(ErrorCode::BlenderNotFound, "There is no usable Blender to convert " + input.assetId + " with.");
            return out;
        }
        const fs::path folder = input.library.assetItems / pathFromUtf8(input.assetId);
        Json params = Json::object();
        params["asset_id"] = input.assetId;
        params["asset_folder"] = absoluteText(folder);
        params["source_file"] = absoluteText(input.source);
        if (glbi::lowerExtension(input.source) == ".blend") params["collection"] = input.assetId;
        params["output_folder"] = absoluteText(input.outputFolder);
        const AssetInfoRead info = readAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), input.assetId);
        if (info.status.ok()) {
            Json materials = Json::array();
            for (const AssetMaterial& material : info.info.materialMaps) {
                Json entry = Json::object();
                entry["name"] = material.name;
                entry["maps"] = mapsJson(material.maps, folder);
                if (const Json surface = mapextras::surfaceToJson(material.maps); !surface.is_null()) entry["surface"] = surface;
                if (!material.uvMap.empty()) entry["uv_map"] = material.uvMap;
                // What the model file said about the sides and the alpha, which decides a cut-out's level.
                if (material.source.twoSided) entry["two_sided"] = true;
                if (!material.source.alphaMode.empty()) entry["alpha_mode"] = material.source.alphaMode;
                if (material.source.alphaCutoff) entry["alpha_cutoff"] = *material.source.alphaCutoff;
                materials.push_back(std::move(entry));
            }
            params["materials"] = std::move(materials);
            const std::vector<AssetGlowLook> glows = assetGlowLooks(info.info.lights, info.info.glows, info.info.pieces);
            if (!glows.empty()) {
                Json list = Json::array();
                for (const AssetGlowLook& glow : glows) {
                    list.push_back(Json{{"slot", glow.slot},
                                        {"colour", Json::array({glow.colour[0], glow.colour[1], glow.colour[2]})},
                                        {"strength", glowBlenderStrength(glow.nits)}});
                }
                params["glows"] = std::move(list);
            }
        }
        const fs::path work = input.library.assetStaging / pathFromUtf8(".glb-" + input.assetId + "-work");
        std::error_code ec;
        fs::remove_all(work, ec);
        fs::create_directories(work, ec);
        const std::string jobId = newJobId("convert");
        const Json job = makeBlenderJob(kConvertAssetGlbTask, jobId, work / pathFromUtf8(kResultFileName), params);
        BlenderRunOptions options;
        options.timeout = std::chrono::seconds(1800);
        const BlenderJobRun run = runBlenderJob(input.blender->executable, job, work, options, {}, stop);
        fs::remove_all(work, ec);
        if (!run.status.ok()) {
            out.status = run.status;
            return out;
        }
        const BlenderResultHeader header = readBlenderResultHeader(run.result, kConvertAssetGlbTask, jobId);
        for (const BlenderWarning& w : header.warnings) out.warnings.push_back(w.code + ": " + w.message);
        if (!header.status.ok()) {
            out.status = header.status;
            return out;
        }
        if (!fs::is_regular_file(input.outputFolder / pathFromUtf8(kAssetGlbFileName), ec)) {
            out.status = fail(ErrorCode::BlenderFailed, "Blender did not write asset.glb for " + input.assetId + ".");
        }
        return out;
    }
};

const AssetGlbConverterRegistrar registrar(std::make_unique<BlendConverter>());

}

}
