#include "ViewWeathering.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace plynth::nativeview {

namespace {

// Linear colours and strengths, the same as the engine's material uses (engines/unreal, parameters.py).
constexpr std::array<float, 3> kDirt{0.16f, 0.12f, 0.08f};
constexpr std::array<float, 3> kStreak{0.35f, 0.34f, 0.32f};
constexpr std::array<float, 3> kWear{0.78f, 0.76f, 0.72f};
constexpr float kDirtStrength = 0.85f;
constexpr float kStreakStrength = 0.7f;
constexpr float kWearStrength = 0.6f;
constexpr float kDarkest = 0.02f; // a nearly black material would ask for a huge factor

// The linear value of each sRGB byte.
const std::array<double, 256>& linearOfByte()
{
    static const std::array<double, 256> table = [] {
        std::array<double, 256> made{};
        for (std::size_t i = 0; i < made.size(); ++i) {
            const double v = static_cast<double>(i) / 255.0;
            made[i] = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        }
        return made;
    }();
    return table;
}

}

std::array<float, 3> weatheredColour(std::array<float, 3> colour, Float4 paint)
{
    const float dirt = std::clamp(paint.x, 0.0f, 1.0f) * kDirtStrength;
    const float streak = std::clamp(paint.y, 0.0f, 1.0f) * kStreakStrength;
    const float wear = std::clamp(paint.z, 0.0f, 1.0f) * kWearStrength;
    for (std::size_t c = 0; c < 3; ++c) {
        float v = colour[c] + (kDirt[c] - colour[c]) * dirt;
        v *= 1.0f + (kStreak[c] - 1.0f) * streak;
        colour[c] = v + (kWear[c] - v) * wear;
    }
    return colour;
}

std::array<float, 3> meanBaseColour(const NativeMaterial& material, const std::filesystem::path& picture)
{
    std::array<float, 3> mean{material.baseColour[0], material.baseColour[1], material.baseColour[2]};
    if (picture.empty()) return mean;
    std::ifstream in(picture, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return mean;
    const cv::Mat image = cv::imdecode(bytes, cv::IMREAD_REDUCED_COLOR_8);
    if (image.empty() || image.type() != CV_8UC3) return mean;
    double sum[3] = {0.0, 0.0, 0.0};
    const std::array<double, 256>& linear = linearOfByte();
    for (int y = 0; y < image.rows; ++y) {
        const unsigned char* row = image.ptr<unsigned char>(y);
        for (int x = 0; x < image.cols; ++x) {
            for (int c = 0; c < 3; ++c) sum[c] += linear[row[x * 3 + 2 - c]];
        }
    }
    const double count = static_cast<double>(image.rows) * image.cols;
    for (std::size_t c = 0; c < 3; ++c) mean[c] *= static_cast<float>(sum[c] / count);
    return mean;
}

std::vector<Float3> weatheringShade(const NativeMesh& mesh, const std::vector<std::array<float, 3>>& means)
{
    std::vector<Float3> out(mesh.positions.size(), Float3{1.0f, 1.0f, 1.0f});
    if (mesh.weathering.size() != out.size()) return {};
    for (std::size_t s = 0; s < mesh.submeshes.size() && s < means.size(); ++s) {
        std::array<float, 3> base = means[s];
        for (float& v : base) v = std::max(v, kDarkest);
        const NativeSubmesh& sub = mesh.submeshes[s];
        for (std::uint32_t k = sub.firstIndex; k < sub.firstIndex + sub.indexCount; ++k) {
            const std::uint32_t v = mesh.indices[k];
            const std::array<float, 3> shown = weatheredColour(base, mesh.weathering[v]);
            out[v] = {shown[0] / base[0], shown[1] / base[1], shown[2] / base[2]};
        }
    }
    return out;
}

}
