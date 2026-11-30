#include "SymbolDetect.h"

#include "plynth/core/detection/Detector.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plynth {

namespace {

constexpr double kGroupJoinRadius = 0.05; // metres: strokes closer than this are one group
constexpr double kMinGroupInk = 0.3;      // metres of stroke: smaller specks are ignored

// Picks the grey level below which a pixel counts as ink: Otsu's threshold scaled by the sensitivity, the same
// rule the wall detector uses.
int inkLevel(const GrayImage& image, double sensitivity)
{
    std::array<std::uint64_t, 256> hist{};
    for (std::uint8_t v : image.pixels) ++hist[v];
    const double total = static_cast<double>(image.pixels.size());
    double sumAll = 0.0;
    for (int i = 0; i < 256; ++i) sumAll += i * static_cast<double>(hist[static_cast<std::size_t>(i)]);

    std::array<double, 256> between{};
    double best = -1.0;
    double weightBack = 0.0;
    double sumBack = 0.0;
    for (int t = 0; t < 256; ++t) {
        weightBack += static_cast<double>(hist[static_cast<std::size_t>(t)]);
        sumBack += t * static_cast<double>(hist[static_cast<std::size_t>(t)]);
        const double weightFront = total - weightBack;
        double v = 0.0;
        if (weightBack > 0.0 && weightFront > 0.0) {
            const double diff = sumBack / weightBack - (sumAll - sumBack) / weightFront;
            v = weightBack * weightFront * diff * diff;
        }
        between[static_cast<std::size_t>(t)] = v;
        best = std::max(best, v);
    }
    int first = -1;
    int last = -1;
    for (int t = 0; t < 256; ++t) {
        if (between[static_cast<std::size_t>(t)] >= best * (1.0 - 1e-9)) {
            if (first < 0) first = t;
            last = t;
        }
    }
    const double middle = (first + last) / 2.0;
    const double level = std::round((middle + 1.0) * (0.5 + sensitivity));
    return static_cast<int>(std::clamp(level, 1.0, 254.0));
}

// Splits the ink into thick and thin strokes.
SymbolLayers makeLayers(const GrayImage& image, double ppm, const SymbolParams& params)
{
    SymbolLayers layers;
    layers.ppm = ppm;
    const cv::Mat gray(image.height, image.width, CV_8U, const_cast<std::uint8_t*>(image.pixels.data()));
    cv::threshold(gray, layers.ink, inkLevel(image, params.sensitivity) - 1, 255, cv::THRESH_BINARY_INV);

    const int k = std::max(3, static_cast<int>(std::lround(0.8 * params.minWallThickness * ppm)));
    cv::morphologyEx(layers.ink, layers.thick, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, {k, k}));
    cv::dilate(layers.thick, layers.thickNear, cv::getStructuringElement(cv::MORPH_RECT, {3, 3}));
    cv::subtract(layers.ink, layers.thickNear, layers.thin);
    return layers;
}

// Groups the thin strokes that touch or nearly touch.
std::vector<StrokeGroup> makeGroups(const SymbolLayers& layers)
{
    const int r = std::max(1, static_cast<int>(std::lround(kGroupJoinRadius * layers.ppm)));
    cv::Mat grown;
    cv::dilate(layers.thin, grown, cv::getStructuringElement(cv::MORPH_ELLIPSE, {2 * r + 1, 2 * r + 1}));
    cv::Mat labels;
    const int count = cv::connectedComponents(grown, labels, 8, CV_32S);
    std::vector<StrokeGroup> groups(static_cast<std::size_t>(std::max(0, count - 1)));
    for (int y = 0; y < layers.thin.rows; ++y) {
        const std::uint8_t* row = layers.thin.ptr<std::uint8_t>(y);
        const int* lab = labels.ptr<int>(y);
        for (int x = 0; x < layers.thin.cols; ++x) {
            if (row[x] && lab[x] > 0) groups[static_cast<std::size_t>(lab[x] - 1)].pixels.push_back({x, y});
        }
    }
    const std::size_t minPixels = static_cast<std::size_t>(std::max(4.0, kMinGroupInk * layers.ppm));
    std::erase_if(groups, [&](const StrokeGroup& g) { return g.pixels.size() < minPixels; });
    return groups;
}

// The outer rings of the rooms the straight wall detector finds, for plans that came without room outlines.
std::vector<std::vector<Vec2>> roomRingsOf(const GrayImage& image, double ppm, std::stop_token stop)
{
    DetectionParams p;
    p.openings = false;
    p.rooms = true;
    const DetectionResult result = runDetection(kDefaultDetectorId, image, ppm, p, stop);
    std::vector<std::vector<Vec2>> rings;
    if (!result.status.ok() || result.cancelled) return rings;
    for (const ProposedRoom& room : result.rooms) {
        if (!room.rings.empty()) rings.push_back(room.rings.front());
    }
    return rings;
}

}

StrokeFrame strokeFrame(const std::vector<cv::Point>& pixels, bool longFirst)
{
    const cv::RotatedRect rr = cv::minAreaRect(pixels);
    cv::Point2f p[4];
    rr.points(p);
    StrokeFrame f;
    f.centre = rr.center;
    cv::Point2f d = p[1] - p[0];
    f.a = static_cast<float>(std::hypot(d.x, d.y));
    f.b = static_cast<float>(std::hypot(p[2].x - p[1].x, p[2].y - p[1].y));
    f.e1 = f.a > 0.f ? d * (1.f / f.a) : cv::Point2f(1.f, 0.f);
    f.e2 = {-f.e1.y, f.e1.x};
    // Pixel centres sit half a pixel inside the stroke's edge.
    f.a += 1.f;
    f.b += 1.f;
    if (longFirst && f.b > f.a) {
        std::swap(f.a, f.b);
        f.e1 = f.e2;
        f.e2 = {-f.e1.y, f.e1.x};
    }
    return f;
}

Vec2 toMetres(cv::Point2f p, double ppm)
{
    return {p.x / ppm, p.y / ppm};
}

SymbolFindings findSymbols(const GrayImage& image, double ppm, const SymbolParams& params, std::stop_token stop)
{
    SymbolFindings out;
    const SymbolLayers layers = makeLayers(image, ppm, params);
    if (stop.stop_requested()) return out;
    std::vector<StrokeGroup> groups = makeGroups(layers);
    if (stop.stop_requested()) return out;

    SymbolParams working = params;
    if (working.roomRings.empty() && (working.footprints || working.railings)) {
        working.roomRings = roomRingsOf(image, ppm, stop);
        if (stop.stop_requested()) return out;
    }

    if (params.stairs) out.stairs = findStairs(layers, groups, working, stop);
    if (stop.stop_requested()) return out;
    if (params.furniture || params.footprints) out.furniture = findFurniture(layers, groups, working, stop);
    if (stop.stop_requested()) return out;
    if (params.railings) out.railings = findRailings(layers, groups, working, stop);
    return out;
}

}
