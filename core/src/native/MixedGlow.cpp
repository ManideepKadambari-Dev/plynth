#include "plynth/core/native/MixedGlow.h"
#include "GlbInternal.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialMaps.h"
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <optional>
#include <vector>

namespace plynth {

namespace fs = std::filesystem;

// Says whether a picture is one flat grey between black and white, which no real glow is.
static bool isFlatGrey(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (bytes.empty()) return false;
    const cv::Mat image = cv::imdecode(bytes, cv::IMREAD_COLOR);
    if (image.empty()) return false;
    cv::Scalar mean, spread;
    cv::meanStdDev(image, mean, spread);
    const auto [low, high] = std::minmax({mean[0], mean[1], mean[2]});
    return high - low <= 2.0 && low >= 5.0 && high <= 250.0 && std::max({spread[0], spread[1], spread[2]}) < 8.0;
}

void dropMixedGlow(const fs::path& assetFolder, NativeScene& scene)
{
    const auto glowPicture = [](NativeMaterial& m) {
        return std::find_if(m.textures.begin(), m.textures.end(), [](const LibraryTexture& t) { return t.role == "emission"; });
    };
    std::optional<AssetInfoRead> info;
    for (NativeMaterial& m : scene.materials) {
        const auto picture = glowPicture(m);
        if (picture == m.textures.end() || m.emissionStrength != 1.0f || m.emission != std::array<float, 3>{1.0f, 1.0f, 1.0f}) continue;
        if (!info) info = readAssetInfo(assetFolder / pathFromUtf8(kAssetInfoFileName));
        if (!info->status.ok() || info->info.trueGlow) return;
        const fs::path file = (assetFolder / picture->file).lexically_normal();
        for (const AssetMaterial& own : info->info.materialMaps) {
            const MaterialMap& map = materialMap(own.maps, MapChannel::Emission);
            if (map.origin != MapOrigin::Baked || map.file.empty()) continue;
            if ((assetFolder / pathFromUtf8(map.file)).lexically_normal() != file) continue;
            const MaterialMap& small = materialMap(own.previewMaps, MapChannel::Emission);
            if (!isFlatGrey(small.file.empty() ? file : assetFolder / pathFromUtf8(small.file))) break;
            m.textures.erase(picture);
            m.emission = {0.0f, 0.0f, 0.0f};
            m.emissionStrength = 0.0f;
            m.hash = glbi::materialHashOf(m);
            break;
        }
    }
}

}
