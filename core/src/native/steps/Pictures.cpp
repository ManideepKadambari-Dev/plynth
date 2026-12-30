#include "Pictures.h"

#include <opencv2/imgcodecs.hpp>

#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

namespace plynth::nativepictures {

namespace fs = std::filesystem;

namespace {

float toLinear(float v)
{
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float toSrgb(float v)
{
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

// The old pixels one new pixel is made from, and how much of each.
struct Span {
    int first = 0;
    std::vector<float> weights;
};

std::vector<Span> spansOf(int from, int to)
{
    std::vector<Span> out(static_cast<std::size_t>(to));
    const double scale = static_cast<double>(from) / to;
    for (int i = 0; i < to; ++i) {
        Span& span = out[static_cast<std::size_t>(i)];
        if (from == to) {
            span.first = i;
            span.weights = {1.0f};
        } else if (from > to) {
            const double start = i * scale;
            const double end = (i + 1) * scale;
            span.first = std::min(static_cast<int>(std::floor(start)), from - 1);
            double total = 0.0;
            std::vector<double> covered;
            for (int k = span.first; k < from && k < end; ++k) {
                covered.push_back(std::max(0.0, std::min(end, k + 1.0) - std::max(start, static_cast<double>(k))));
                total += covered.back();
            }
            for (const double c : covered) span.weights.push_back(static_cast<float>(c / total));
        } else {
            const double centre = (i + 0.5) * scale - 0.5;
            const int low = static_cast<int>(std::floor(centre));
            if (low < 0 || low + 1 >= from) {
                span.first = std::clamp(low, 0, from - 1);
                span.weights = {1.0f};
            } else {
                const float t = static_cast<float>(centre - low);
                span.first = low;
                span.weights = {1.0f - t, t};
            }
        }
    }
    return out;
}

template <typename T>
cv::Mat resizeAs(const cv::Mat& picture, int width, int height, PictureKind kind)
{
    constexpr int kSteps = sizeof(T) == 1 ? 256 : 65536;
    const float top = static_cast<float>(kSteps - 1);
    std::vector<float> read(static_cast<std::size_t>(kSteps));
    std::vector<float> plain(static_cast<std::size_t>(kSteps));
    for (int v = 0; v < kSteps; ++v) {
        const float value = static_cast<float>(v) / top;
        plain[static_cast<std::size_t>(v)] = value;
        read[static_cast<std::size_t>(v)] = kind == PictureKind::Colour ? toLinear(value) : (kind == PictureKind::Normal ? value * 2.0f - 1.0f : value);
    }
    const int channels = picture.channels();
    const std::vector<Span> across = spansOf(picture.cols, width);
    const std::vector<Span> down = spansOf(picture.rows, height);
    cv::Mat out(height, width, picture.type());
    tbb::parallel_for(tbb::blocked_range<int>(0, height), [&](const tbb::blocked_range<int>& rows) {
        std::vector<float> sum(static_cast<std::size_t>(width * channels));
        for (int y = rows.begin(); y < rows.end(); ++y) {
            std::fill(sum.begin(), sum.end(), 0.0f);
            const Span& vertical = down[static_cast<std::size_t>(y)];
            for (std::size_t r = 0; r < vertical.weights.size(); ++r) {
                const T* source = picture.ptr<T>(vertical.first + static_cast<int>(r));
                for (int x = 0; x < width; ++x) {
                    const Span& level = across[static_cast<std::size_t>(x)];
                    for (int c = 0; c < channels; ++c) {
                        const std::vector<float>& table = c == 3 ? plain : read;
                        float value = 0.0f;
                        const T* pixel = source + level.first * channels + c;
                        for (const float weight : level.weights) {
                            value += weight * table[*pixel];
                            pixel += channels;
                        }
                        sum[static_cast<std::size_t>(x * channels + c)] += value * vertical.weights[r];
                    }
                }
            }
            T* target = out.ptr<T>(y);
            for (int x = 0; x < width; ++x) {
                float* pixel = &sum[static_cast<std::size_t>(x * channels)];
                if (kind == PictureKind::Normal && channels >= 3) {
                    const float length = std::sqrt(pixel[0] * pixel[0] + pixel[1] * pixel[1] + pixel[2] * pixel[2]);
                    // Directions that cancel out leave the surface's own. Blue, the first channel in OpenCV, points out of it.
                    const float flat[3] = {1.0f, 0.0f, 0.0f};
                    for (int c = 0; c < 3; ++c) pixel[c] = length > 1e-6f ? pixel[c] / length : flat[c];
                }
                for (int c = 0; c < channels; ++c) {
                    float value = pixel[c];
                    if (c != 3 && kind == PictureKind::Colour) value = toSrgb(value);
                    if (c != 3 && kind == PictureKind::Normal) value = (value + 1.0f) * 0.5f;
                    target[x * channels + c] = static_cast<T>(std::lround(std::clamp(value, 0.0f, 1.0f) * top));
                }
            }
        }
    });
    return out;
}

}

PictureKind kindOfRole(std::string_view role)
{
    if (role == "base_color" || role == "emission" || role == "specular_tint" || role == "sheen_tint") return PictureKind::Colour;
    if (role == "normal" || role == "coat_normal") return PictureKind::Normal;
    return PictureKind::Data;
}

cv::Mat readPicture(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return {};
    try {
        return cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
    } catch (const cv::Exception&) {
        return {};
    }
}

bool writePicture(const fs::path& file, const cv::Mat& picture)
{
    std::vector<unsigned char> encoded;
    if (!cv::imencode(".png", picture, encoded)) return false;
    fs::path part = file;
    part += ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
        out.close();
        if (!out) return false;
    }
    std::error_code ec;
    fs::rename(part, file, ec);
    return !ec;
}

bool canResize(const cv::Mat& picture)
{
    return !picture.empty() && (picture.depth() == CV_8U || picture.depth() == CV_16U);
}

cv::Mat resized(const cv::Mat& picture, int width, int height, PictureKind kind)
{
    if (picture.cols == width && picture.rows == height) return picture;
    return picture.depth() == CV_16U ? resizeAs<std::uint16_t>(picture, width, height, kind) : resizeAs<std::uint8_t>(picture, width, height, kind);
}

}
