#include "../AssetHulls.h"
#include "../ConvertSupport.h"
#include "../GlbInternal.h"

#include "plynth/core/ProjectFiles.h"

#include <map>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Reads a glTF or GLB file and writes it again as the asset's GLB, with its textures copied as they are.
class GltfConverter : public AssetGlbConverter {
public:
    std::string_view id() const override { return "gltf"; }
    std::vector<std::string> extensions() const override { return {".glb", ".gltf"}; }
    bool needsBlender() const override { return false; }

    AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token) const override
    {
        AssetConvertOutcome out;
        GlbReadOptions options;
        options.imageFolder = input.outputFolder / "_images";
        GlbRead read = readGlb(input.source, options);
        if (!read.status.ok()) {
            out.status = read.status;
            return out;
        }
        NativeScene& scene = read.scene;
        if (scene.instances.empty()) {
            out.status = fail(ErrorCode::BadFile, "The file " + pathToUtf8(input.source.filename()) + " has no geometry.");
            return out;
        }
        std::map<std::string, int> used;
        for (NativeInstance& inst : scene.instances) {
            const std::string name = convert::partName(inst.object);
            const int n = ++used[name];
            inst.object = n == 1 ? name : name + "_" + std::to_string(n);
            inst.kind = "item";
            inst.group = "props";
        }
        scene.floors.clear();
        scene.others.clear();
        scene.glow.clear();
        convert::takeCollisionShapes(scene);
        convert::centreOnBottom(scene);
        out.status = convert::writeAssetScene(scene, input.outputFolder);
        std::error_code ec;
        fs::remove_all(input.outputFolder / "_images", ec);
        return out;
    }
};

const AssetGlbConverterRegistrar registrar(std::make_unique<GltfConverter>());

}

}
