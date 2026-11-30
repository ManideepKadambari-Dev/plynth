#include "OpeningClassify.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace plynth {

namespace {

// Says whether thin ink lies within about three pixels of a point.
bool inkNear(const cv::Mat& thin, double x, double y)
{
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -3; dx <= 3; ++dx) {
            if (dx * dx + dy * dy > 10) continue;
            const int px = static_cast<int>(std::floor(x)) + dx;
            const int py = static_cast<int>(std::floor(y)) + dy;
            if (px < 0 || py < 0 || px >= thin.cols || py >= thin.rows) continue;
            if (thin.at<std::uint8_t>(py, px) != 0) return true;
        }
    }
    return false;
}

// Says whether one pixel holds thin ink.
bool inkAt(const cv::Mat& thin, double x, double y)
{
    const int px = static_cast<int>(std::floor(x));
    const int py = static_cast<int>(std::floor(y));
    return px >= 0 && py >= 0 && px < thin.cols && py < thin.rows && thin.at<std::uint8_t>(py, px) != 0;
}

// Pixel position of a point given by its place along the wall and across it.
cv::Point2d pixelAt(const WallFrame& wall, double along, double cross)
{
    return wall.axis == 0 ? cv::Point2d{along, cross} : cv::Point2d{cross, along};
}

// Tells whether thin ink forms a quarter circle of the given radius around a hinge.
bool hasArc(const cv::Mat& thin, const WallFrame& wall, double hingeAlong, double direction, double side, double radius)
{
    int hits = 0;
    int samples = 0;
    for (int deg = 20; deg <= 70; deg += 10) {
        const double theta = deg * std::numbers::pi / 180.0;
        const double along = hingeAlong + direction * radius * std::sin(theta);
        const double cross = wall.crossAt(along) + side * radius * std::cos(theta);
        const cv::Point2d p = pixelAt(wall, along, cross);
        ++samples;
        if (inkNear(thin, p.x, p.y)) ++hits;
    }
    return hits >= samples - 1;
}

// Tells whether a thin line leaves the wall square at one end of the gap and runs about the gap's width.
bool hasLeaf(const cv::Mat& thin, const WallFrame& wall, double hingeAlong, double side, double width)
{
    const double start = wall.thickness / 2.0 + 2.0;
    const double end = 0.85 * width;
    if (end <= start + 4.0) return false;
    for (int jitter = -2; jitter <= 2; ++jitter) {
        int hits = 0;
        int samples = 0;
        for (double d = start; d <= end; d += 1.0) {
            const double along = hingeAlong + jitter;
            const cv::Point2d p = pixelAt(wall, along, wall.crossAt(along) + side * d);
            ++samples;
            if (inkAt(thin, p.x, p.y)) ++hits;
        }
        if (samples > 0 && hits * 100 >= samples * 90) return true;
    }
    return false;
}

// The longest stretch of one cross row inside the gap that holds ink, as fractions of the gap width.
struct Run {
    double from = 0.0;
    double to = 0.0;
    bool valid = false;
};

Run longestRun(const cv::Mat& thin, const WallFrame& wall, double g0, double g1, double offset)
{
    const double width = g1 - g0;
    const int n = std::max(8, static_cast<int>(width / 2.0));
    Run best;
    int start = -1;
    int misses = 0;
    for (int i = 0; i <= n; ++i) {
        const double a = g0 + width * (i + 0.5) / n;
        const cv::Point2d p = pixelAt(wall, a, wall.crossAt(a) + offset);
        const bool ink = i < n && inkAt(thin, p.x, p.y);
        if (ink) {
            if (start < 0) start = i;
            misses = 0;
        } else if (start >= 0) {
            ++misses;
            if (misses > 1 || i == n) {
                const int last = i - misses;
                if (!best.valid || last + 1 - start > (best.to - best.from) * n) {
                    best = Run{static_cast<double>(start) / n, static_cast<double>(last + 1) / n, true};
                }
                start = -1;
                misses = 0;
            }
        }
    }
    return best;
}

// One thin line (a group of neighbouring rows) across the gap.
struct Line {
    double offset = 0.0;
    Run run;
};

// The thin lines found at every cross position inside the wall thickness.
std::vector<Line> findLines(const cv::Mat& thin, const WallFrame& wall, double g0, double g1)
{
    std::vector<Line> lines;
    const double half = wall.thickness / 2.0 + 1.0;
    bool inLine = false;
    for (double o = -half; o <= half + 1e-9; o += 1.0) {
        const Run run = longestRun(thin, wall, g0, g1, o);
        const bool line = run.valid && run.to - run.from >= 0.2;
        if (line && !inLine) {
            lines.push_back({o, run});
        } else if (line && run.to - run.from > lines.back().run.to - lines.back().run.from) {
            lines.back().run = run;
        }
        inLine = line;
    }
    return lines;
}

}

GapClass classifyGap(const cv::Mat& thin, const WallFrame& wall, double g0, double g1)
{
    const double width = g1 - g0;

    for (double scale : {1.0, 0.96, 1.04}) {
        const double length = width * scale;
        for (double side : {1.0, -1.0}) {
            const bool leafLow = hasLeaf(thin, wall, g0, side, length);
            const bool leafHigh = hasLeaf(thin, wall, g1, side, length);
            const bool arcLow = hasArc(thin, wall, g0, 1.0, side, length);
            const bool arcHigh = hasArc(thin, wall, g1, -1.0, side, length);
            // A leaf at both ends is not a door unless an arc picks the hinge.
            if (arcLow && !arcHigh) return {OpeningType::Door, true, side, std::nullopt};
            if (arcHigh && !arcLow) return {OpeningType::Door, false, side, std::nullopt};
            if (leafLow && !leafHigh && !arcHigh) return {OpeningType::Door, true, side, std::nullopt};
            if (leafHigh && !leafLow && !arcLow) return {OpeningType::Door, false, side, std::nullopt};
        }
    }

    const std::vector<Line> lines = findLines(thin, wall, g0, g1);
    int full = 0;
    for (const Line& l : lines) {
        if (l.run.from <= 0.15 && l.run.to >= 0.85) ++full;
    }
    if (full >= 2) return {OpeningType::Window, true, 1.0, std::nullopt};

    const Line* left = nullptr;
    const Line* right = nullptr;
    for (const Line& l : lines) {
        const double span = l.run.to - l.run.from;
        if (span < 0.35 || span > 0.8) continue;
        if (l.run.from <= 0.1 && !left) left = &l;
        else if (l.run.to >= 0.9 && !right) right = &l;
    }
    if (left && right && std::abs(left->offset - right->offset) >= 2.0 && right->run.from < left->run.to - 0.03) {
        return {OpeningType::Door, true, 1.0, std::string("sliding_door")};
    }
    return {};
}

}
