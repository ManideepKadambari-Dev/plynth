#include "plynth/core/detection/Detector.h"

#include "OrthogonalDetection.h"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace plynth {

namespace {

// Counts non-zero pixels of a mask inside a box clipped to the mask.
int countIn(const cv::Mat& mask, cv::Rect box)
{
    box &= cv::Rect(0, 0, mask.cols, mask.rows);
    return box.area() > 0 ? cv::countNonZero(mask(box)) : 0;
}

// Fills the empty space between thin outlines that lie closer together than a wall can be thick, so a wall
// drawn as two lines becomes one solid area. Gaps that join solid walls at both ends and are no wider than an
// opening are left alone: they are windows and doors, not wall.
cv::Mat fillOutlinedWalls(const cv::Mat& ink, const DetectionParams& params, double ppm, const std::stop_token& stop)
{
    int solidKernel = std::max(3, static_cast<int>(std::lround(params.minThickness * ppm)));
    if (solidKernel % 2 == 0) --solidKernel;
    solidKernel = std::max(3, solidKernel);
    cv::Mat solid;
    cv::morphologyEx(ink, solid, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(solidKernel, solidKernel)));

    int closeKernel = std::max(3, static_cast<int>(std::lround(params.maxThickness * ppm)));
    if (closeKernel % 2 == 0) ++closeKernel;
    cv::Mat closed;
    cv::morphologyEx(ink, closed, cv::MORPH_CLOSE, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(closeKernel, closeKernel)));
    cv::Mat gaps;
    cv::bitwise_and(closed, ~ink, gaps);
    cv::Mat thinInk;
    cv::bitwise_and(ink, ~solid, thinInk);

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(gaps, labels, stats, centroids, 8, CV_32S);
    cv::Mat filled = cv::Mat::zeros(ink.size(), CV_8U);
    const double maxGap = params.maxOpeningWidth * ppm;
    const int minArea = static_cast<int>(std::max(4.0, params.minThickness * ppm));
    for (int i = 1; i < count; ++i) {
        if ((i & 63) == 0 && stop.stop_requested()) break;
        const int x = stats.at<int>(i, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(i, cv::CC_STAT_TOP);
        const int w = stats.at<int>(i, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(i, cv::CC_STAT_HEIGHT);
        if (stats.at<int>(i, cv::CC_STAT_AREA) < minArea) continue;
        const cv::Rect box(x, y, w, h);
        const cv::Rect roi = (box + cv::Point(-4, -4) + cv::Size(8, 8)) & cv::Rect(0, 0, ink.cols, ink.rows);

        cv::Mat part = labels(roi) == i;
        cv::Mat around;
        cv::dilate(part, around, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
        cv::Mat ring;
        cv::bitwise_and(around, ~part, ring);
        const int thin = cv::countNonZero(ring & thinInk(roi));
        const int thick = cv::countNonZero(ring & solid(roi));
        if (thin + thick == 0 || thin < 0.9 * (thin + thick)) continue;

        const bool horizontal = w >= h;
        const double length = horizontal ? w : h;
        if (length <= maxGap) {
            const cv::Rect endA = horizontal ? cv::Rect(x - 3, y, 3, h) : cv::Rect(x, y - 3, w, 3);
            const cv::Rect endB = horizontal ? cv::Rect(x + w, y, 3, h) : cv::Rect(x, y + h, w, 3);
            const int need = (horizontal ? h : w) * 3 / 2;
            if (countIn(solid, endA) >= need && countIn(solid, endB) >= need) continue;
        }
        filled(roi).setTo(255, part);
    }
    return filled;
}

// Measures each proposed wall's thickness from the distance transform of the wall area, and keeps the one
// found along the wall's centre line when it is within a quarter of what the band tracing gave.
void refineThickness(DetectionResult& result, const cv::Mat& area, double ppm)
{
    cv::Mat dist;
    cv::distanceTransform(area, dist, cv::DIST_L2, cv::DIST_MASK_PRECISE);
    for (ProposedWall& wall : result.walls) {
        const Vec2 a{result.points[wall.from].x * ppm, result.points[wall.from].y * ppm};
        const Vec2 b{result.points[wall.to].x * ppm, result.points[wall.to].y * ppm};
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        if (length < 4.0) continue;
        std::vector<float> samples;
        for (double t = 0.2 * length; t <= 0.8 * length; t += 1.0) {
            const int px = static_cast<int>(std::floor(a.x + (b.x - a.x) * t / length));
            const int py = static_cast<int>(std::floor(a.y + (b.y - a.y) * t / length));
            if (px < 0 || py < 0 || px >= dist.cols || py >= dist.rows) continue;
            float best = 0.0f;
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    const int qx = px + dx;
                    const int qy = py + dy;
                    if (qx >= 0 && qy >= 0 && qx < dist.cols && qy < dist.rows) best = std::max(best, dist.at<float>(qy, qx));
                }
            }
            samples.push_back(best);
        }
        if (samples.empty()) continue;
        std::nth_element(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(samples.size() / 2), samples.end());
        const double measured = (2.0 * samples[samples.size() / 2] - 1.0) / ppm;
        if (measured > 0.0 && std::abs(measured - wall.thickness) <= 0.25 * wall.thickness) {
            wall.thickness = std::max(0.01, std::round(measured * 100.0) / 100.0);
        }
    }
}

// Finds walls from the filled wall area, so a wall drawn as one thick line or as two thin outlines is one wall.
class AreaDetector : public Detector {
public:
    std::string_view id() const override { return "area"; }
    std::string_view name() const override { return "Wall area"; }
    std::string_view description() const override
    {
        return "Fills walls drawn as two thin outlines, then finds horizontal and vertical walls from the solid area.";
    }

    DetectionResult detect(const GrayImage& image, double pixelsPerMetre, const DetectionParams& params,
                           std::stop_token stop) const override
    {
        const cv::Mat gray(image.height, image.width, CV_8UC1, const_cast<std::uint8_t*>(image.pixels.data()));
        const int level = orthogonalInkLevel(image, params.sensitivity);
        cv::Mat ink;
        cv::compare(gray, level, ink, cv::CMP_LT);

        const cv::Mat filled = fillOutlinedWalls(ink, params, pixelsPerMetre, stop);
        if (stop.stop_requested()) return detectOrthogonal(image, pixelsPerMetre, params, stop);

        GrayImage solid = image;
        cv::Mat out(solid.height, solid.width, CV_8UC1, solid.pixels.data());
        out.setTo(0, filled);
        DetectionResult result = detectOrthogonal(solid, pixelsPerMetre, params, std::move(stop));
        if (result.cancelled || result.walls.empty()) return result;

        cv::Mat area;
        cv::bitwise_or(ink, filled, area);
        int kernel = std::max(3, static_cast<int>(std::lround(params.minThickness * pixelsPerMetre)));
        if (kernel % 2 == 0) --kernel;
        cv::morphologyEx(area, area, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(kernel, kernel)));
        refineThickness(result, area, pixelsPerMetre);
        return result;
    }
};

const DetectorRegistrar registrar(std::make_unique<AreaDetector>());

}

}
