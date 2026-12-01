#include "SymbolDetect.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <complex>
#include <numbers>
#include <string>
#include <utility>

namespace plynth {

namespace {

constexpr int kGrid = 64;            // side of the comparison grid, in cells
constexpr float kTolerance = 3.0f;   // cells: a stroke this close to the other drawing counts as matching
constexpr double kSizeSlack = 1.15;  // symbol sizes may be this much off the listed range
constexpr double kMinFurnitureSide = 0.25;  // metres
constexpr double kMaxFurnitureSide = 4.5;
constexpr double kMinFootprintSide = 0.25;
constexpr double kMaxFootprintSide = 3.5;
constexpr double kFootprintScore = 0.5;     // what a plain footprint is given as a score
constexpr double kMirrorPenalty = 0.08;     // a mirrored pose must beat the plain one by this much
constexpr double kSameLook = 0.9;           // two poses this alike are the same drawing
constexpr double kTieMargin = 0.005;        // scores closer than this are a tie, and the first pose in order keeps it
constexpr double kMinCoherence = 0.15;      // how much strokes must agree on a direction to align a frame to it
constexpr int kAlignSteps = 12;             // half degree steps tried each side of the stroke direction

// A symbol drawn on the comparison grid.
class GridCanvas : public SymbolCanvas {
public:
    GridCanvas() : mat_(cv::Mat::zeros(kGrid, kGrid, CV_8U)) {}

    void line(double x0, double y0, double x1, double y1) override
    {
        cv::line(mat_, at(x0, y0), at(x1, y1), 255, 1, cv::LINE_8);
    }
    void box(double x, double y, double w, double d) override
    {
        cv::rectangle(mat_, at(x, y), at(x + w, y + d), 255, 1, cv::LINE_8);
    }
    void ellipse(double cx, double cy, double rx, double ry) override
    {
        cv::ellipse(mat_, at(cx, cy), {static_cast<int>(std::lround(rx * (kGrid - 1))), static_cast<int>(std::lround(ry * (kGrid - 1)))},
                    0, 0, 360, 255, 1, cv::LINE_8);
    }

    // The drawing with its strokes grown to the thickness of a candidate's marks.
    cv::Mat result() const
    {
        cv::Mat out;
        cv::dilate(mat_, out, cv::getStructuringElement(cv::MORPH_RECT, {2, 2}));
        return out;
    }

private:
    static cv::Point at(double x, double y)
    {
        return {static_cast<int>(std::lround(x * (kGrid - 2))), static_cast<int>(std::lround(y * (kGrid - 2)))};
    }
    cv::Mat mat_;
};

// A symbol drawn in each of its eight poses: turned by 0 to 3 quarter turns, plain and mirrored.
struct DrawnSymbol {
    const Symbol* symbol = nullptr;
    cv::Mat pose[4][2];
    int cells[4][2] = {};
    unsigned twins[4] = {}; // for each mirrored pose, the plain poses (one bit per quarter turn) that look the same
};

// The strokes of a group as marks on the comparison grid, stretched so the group's turned rectangle fills it.
cv::Mat gridOf(const StrokeGroup& group, const StrokeFrame& f)
{
    cv::Mat grid = cv::Mat::zeros(kGrid, kGrid, CV_8U);
    for (const cv::Point& p : group.pixels) {
        const cv::Point2f d = cv::Point2f(static_cast<float>(p.x), static_cast<float>(p.y)) - f.centre;
        const float u = (d.x * f.e1.x + d.y * f.e1.y) / f.a + 0.5f;
        const float v = (d.x * f.e2.x + d.y * f.e2.y) / f.b + 0.5f;
        const int gx = std::clamp(static_cast<int>(u * kGrid), 0, kGrid - 2);
        const int gy = std::clamp(static_cast<int>(v * kGrid), 0, kGrid - 2);
        grid.at<std::uint8_t>(gy, gx) = 255;
        grid.at<std::uint8_t>(gy, gx + 1) = 255;
        grid.at<std::uint8_t>(gy + 1, gx) = 255;
        grid.at<std::uint8_t>(gy + 1, gx + 1) = 255;
    }
    return grid;
}

// Distance from every cell to the nearest set cell of a mask.
cv::Mat distanceTo(const cv::Mat& mask)
{
    cv::Mat inverted;
    cv::bitwise_not(mask, inverted);
    cv::Mat dist;
    cv::distanceTransform(inverted, dist, cv::DIST_L2, cv::DIST_MASK_PRECISE);
    return dist;
}

// How well two drawings agree: the share of each one's strokes that lies close to the other's, multiplied.
double agreement(const cv::Mat& candidate, const cv::Mat& candidateDist, int candidateCells, const cv::Mat& symbol,
                 int symbolCells)
{
    if (candidateCells == 0 || symbolCells == 0) return 0.0;
    const cv::Mat symbolDist = distanceTo(symbol);
    int near1 = 0;
    int near2 = 0;
    for (int y = 0; y < kGrid; ++y) {
        const std::uint8_t* s = symbol.ptr<std::uint8_t>(y);
        const std::uint8_t* c = candidate.ptr<std::uint8_t>(y);
        const float* dc = candidateDist.ptr<float>(y);
        const float* ds = symbolDist.ptr<float>(y);
        for (int x = 0; x < kGrid; ++x) {
            if (s[x] && dc[x] <= kTolerance) ++near1;
            if (c[x] && ds[x] <= kTolerance) ++near2;
        }
    }
    return (static_cast<double>(near1) / symbolCells) * (static_cast<double>(near2) / candidateCells);
}

// Draws every registered symbol once. The drawings do not change, so they are kept for the next run. A mirrored
// pose that looks like a plain pose of the same symbol is noted, because the plain one is the right reading.
const std::vector<DrawnSymbol>& drawnSymbols()
{
    static const std::vector<DrawnSymbol> all = [] {
        std::vector<DrawnSymbol> out;
        for (const Symbol* s : allSymbols()) {
            DrawnSymbol d;
            d.symbol = s;
            GridCanvas canvas;
            s->draw(canvas);
            const cv::Mat base = canvas.result();
            for (int mirror = 0; mirror < 2; ++mirror) {
                cv::Mat m = base;
                if (mirror) cv::flip(base, m, 1);
                for (int k = 0; k < 4; ++k) {
                    cv::Mat turned;
                    switch (k) {
                    case 0: turned = m; break;
                    case 1: cv::rotate(m, turned, cv::ROTATE_90_CLOCKWISE); break;
                    case 2: cv::rotate(m, turned, cv::ROTATE_180); break;
                    default: cv::rotate(m, turned, cv::ROTATE_90_COUNTERCLOCKWISE); break;
                    }
                    d.pose[k][mirror] = turned;
                    d.cells[k][mirror] = cv::countNonZero(turned);
                }
            }
            for (int k = 0; k < 4; ++k) {
                const cv::Mat dist = distanceTo(d.pose[k][1]);
                for (int other = 0; other < 4; ++other) {
                    if (agreement(d.pose[k][1], dist, d.cells[k][1], d.pose[other][0], d.cells[other][0]) >= kSameLook) {
                        d.twins[k] |= 1u << other;
                    }
                }
            }
            out.push_back(std::move(d));
        }
        return out;
    }();
    return all;
}

// The result of matching one group.
struct Match {
    const Symbol* symbol = nullptr;
    double score = 0.0;
    int quarterTurns = 0;
    bool mirrored = false;
};

// The turned rectangle round a group, lined up with the direction most of its strokes run in. A symbol with
// chairs on every side is a cross, and the smallest rectangle round a cross is a diamond, so the plain smallest
// rectangle would read its size and direction wrongly. Groups with no common direction use the smallest rectangle.
StrokeFrame alignedFrame(const std::vector<cv::Point>& pixels)
{
    const cv::Rect box = cv::boundingRect(pixels);
    cv::Mat mask = cv::Mat::zeros(box.height + 6, box.width + 6, CV_32F);
    for (const cv::Point& p : pixels) mask.at<float>(p.y - box.y + 3, p.x - box.x + 3) = 1.f;
    cv::Mat gx;
    cv::Mat gy;
    cv::Sobel(mask, gx, CV_32F, 1, 0, 3);
    cv::Sobel(mask, gy, CV_32F, 0, 1, 3);
    std::complex<double> sum(0.0, 0.0);
    double total = 0.0;
    for (int y = 0; y < mask.rows; ++y) {
        for (int x = 0; x < mask.cols; ++x) {
            const std::complex<double> z(gx.at<float>(y, x), gy.at<float>(y, x));
            const double w = std::norm(z);
            if (w <= 0.0) continue;
            const std::complex<double> z2 = z * z;
            sum += z2 * z2 / w;
            total += w;
        }
    }
    if (total <= 0.0 || std::abs(sum) / total < kMinCoherence) return strokeFrame(pixels, false);

    const double base = std::arg(sum) / 4.0;
    double bestArea = 0.0;
    StrokeFrame best;
    bool have = false;
    for (int k = -kAlignSteps; k <= kAlignSteps; ++k) {
        const double t = base + (0.5 * k) * std::numbers::pi / 180.0;
        const cv::Point2f e1(static_cast<float>(std::cos(t)), static_cast<float>(std::sin(t)));
        const cv::Point2f e2(-e1.y, e1.x);
        double minU = 1e18;
        double maxU = -1e18;
        double minV = 1e18;
        double maxV = -1e18;
        for (const cv::Point& p : pixels) {
            const double u = p.x * e1.x + p.y * e1.y;
            const double v = p.x * e2.x + p.y * e2.y;
            minU = std::min(minU, u);
            maxU = std::max(maxU, u);
            minV = std::min(minV, v);
            maxV = std::max(maxV, v);
        }
        const double area = (maxU - minU) * (maxV - minV);
        if (!have || area < bestArea - 1e-9) {
            have = true;
            bestArea = area;
            const double cu = (minU + maxU) / 2.0;
            const double cv2 = (minV + maxV) / 2.0;
            best.e1 = e1;
            best.e2 = e2;
            best.centre = cv::Point2f(static_cast<float>(cu * e1.x + cv2 * e2.x), static_cast<float>(cu * e1.y + cv2 * e2.y));
            best.a = static_cast<float>(maxU - minU) + 1.f;
            best.b = static_cast<float>(maxV - minV) + 1.f;
        }
    }
    return best;
}

// Tries every symbol in every pose and keeps the best fit whose size is believable.
Match bestMatch(const StrokeGroup& group, const StrokeFrame& f, double ppm)
{
    Match best;
    double bestEffective = 0.0;
    const cv::Mat candidate = gridOf(group, f);
    const int cells = cv::countNonZero(candidate);
    const cv::Mat candidateDist = distanceTo(candidate);
    const double aMetres = f.a / ppm;
    const double bMetres = f.b / ppm;
    for (const DrawnSymbol& d : drawnSymbols()) {
        const Symbol& s = *d.symbol;
        unsigned fits = 0;
        for (int k = 0; k < 4; ++k) {
            const double width = (k % 2 == 0) ? aMetres : bMetres;
            const double depth = (k % 2 == 0) ? bMetres : aMetres;
            if (width < s.minWidth() / kSizeSlack || width > s.maxWidth() * kSizeSlack) continue;
            if (depth < s.minDepth() / kSizeSlack || depth > s.maxDepth() * kSizeSlack) continue;
            fits |= 1u << k;
        }
        for (int k = 0; k < 4; ++k) {
            if (!(fits & (1u << k))) continue;
            for (int mirror = 0; mirror < 2; ++mirror) {
                // Items are never mirrored, so a mirrored pose that looks like a plain pose that fits is skipped.
                if (mirror && (d.twins[k] & fits)) continue;
                const double score = agreement(candidate, candidateDist, cells, d.pose[k][mirror], d.cells[k][mirror]);
                const double effective = score - (mirror ? kMirrorPenalty : 0.0);
                if (effective > bestEffective + kTieMargin) {
                    bestEffective = effective;
                    best.symbol = &s;
                    best.score = score;
                    best.quarterTurns = k;
                    best.mirrored = mirror != 0;
                }
            }
        }
    }
    return best;
}

// Turns an angle in degrees into the range from 0 up to 360.
double normalizedDegrees(double degrees)
{
    double r = std::fmod(degrees, 360.0);
    if (r < 0.0) r += 360.0;
    if (r >= 360.0 - 1e-9) r = 0.0;
    return r;
}

// The item rotation for a frame turned by some quarter turns: the front of the symbol faces e2 at no turn.
double rotationFor(const StrokeFrame& f, int quarterTurns)
{
    const double theta = std::atan2(f.e1.y, f.e1.x) * 180.0 / std::numbers::pi;
    return normalizedDegrees(theta + 90.0 * quarterTurns);
}

// Gives a direction as the smallest one that looks the same for a symbol with this turn period, so the answer does
// not depend on which equivalent pose scored a hair higher. When the shift is an odd number of quarter turns the
// width and depth trade places.
void settleRotation(ProposedFurniture& p, double period)
{
    if (!(period > 0.0) || period >= 360.0) return;
    const double full = p.rotation;
    double r = std::fmod(full, period);
    if (r < 0.0 || r >= period - 1e-9) r = 0.0;
    const long quarters = std::lround((full - r) / 90.0);
    if (quarters % 2 != 0) std::swap(p.width, p.depth);
    p.rotation = r;
}

// Says whether a group holds a closed loop of strokes, found as a hole in the filled shape. The size of the
// outline and how rectangular it is come back too.
struct LoopInfo {
    bool closed = false;
    bool solid = false; // the outline is a plain convex shape that fills most of its turned rectangle
};

LoopInfo loopInfo(const StrokeGroup& group, double ppm)
{
    LoopInfo info;
    cv::Rect box = cv::boundingRect(group.pixels);
    box.x -= 3;
    box.y -= 3;
    box.width += 6;
    box.height += 6;
    cv::Mat mask = cv::Mat::zeros(box.height, box.width, CV_8U);
    for (const cv::Point& p : group.pixels) mask.at<std::uint8_t>(p.y - box.y, p.x - box.x) = 255;
    cv::morphologyEx(mask, mask, cv::MORPH_CLOSE, cv::getStructuringElement(cv::MORPH_RECT, {3, 3}));
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(mask, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_NONE);
    const double minHole = std::pow(0.1 * ppm, 2.0);
    std::vector<cv::Point> outer;
    double bestOuter = 0.0;
    for (std::size_t i = 0; i < contours.size(); ++i) {
        if (hierarchy[i][3] >= 0) {
            if (cv::contourArea(contours[i]) >= minHole) info.closed = true;
        } else {
            const double a = cv::contourArea(contours[i]);
            if (a > bestOuter) {
                bestOuter = a;
                outer = contours[i];
            }
        }
    }
    if (!info.closed || outer.size() < 3) return info;
    std::vector<cv::Point> hull;
    cv::convexHull(outer, hull);
    const double hullArea = cv::contourArea(hull);
    const cv::RotatedRect rr = cv::minAreaRect(outer);
    const double rectArea = static_cast<double>(rr.size.width) * static_cast<double>(rr.size.height);
    info.solid = hullArea > 0.0 && rectArea > 0.0 && bestOuter / hullArea >= 0.9 && hullArea / rectArea >= 0.7;
    return info;
}

// Says whether a position is inside any room ring.
bool insideAnyRoom(const std::vector<std::vector<Vec2>>& rings, Vec2 p)
{
    for (const auto& ring : rings) {
        if (insidePolygon(p, ring)) return true;
    }
    return false;
}

}

std::vector<ProposedFurniture> findFurniture(const SymbolLayers& layers, std::vector<StrokeGroup>& groups,
                                             const SymbolParams& params, std::stop_token stop)
{
    std::vector<ProposedFurniture> out;
    const double ppm = layers.ppm;
    for (StrokeGroup& group : groups) {
        if (stop.stop_requested()) return {};
        if (group.claimed) continue;
        const StrokeFrame f = strokeFrame(group.pixels, false);
        const double a = f.a / ppm;
        const double b = f.b / ppm;
        const double longSide = std::max(a, b);
        const double shortSide = std::min(a, b);
        if (shortSide < kMinFurnitureSide || longSide > kMaxFurnitureSide) continue;

        if (params.furniture) {
            const StrokeFrame fa = alignedFrame(group.pixels);
            const Match m = bestMatch(group, fa, ppm);
            if (m.symbol && m.score >= params.minScore) {
                ProposedFurniture p;
                p.kind = std::string(m.symbol->kind());
                p.symbol = std::string(m.symbol->id());
                p.centre = toMetres(fa.centre, ppm);
                p.width = ((m.quarterTurns % 2 == 0) ? fa.a : fa.b) / ppm;
                p.depth = ((m.quarterTurns % 2 == 0) ? fa.b : fa.a) / ppm;
                p.height = m.symbol->height();
                p.rotation = rotationFor(fa, m.quarterTurns);
                settleRotation(p, m.symbol->rotationPeriod());
                p.score = std::min(1.0, m.score);
                out.push_back(std::move(p));
                group.claimed = true;
                continue;
            }
        }

        if (params.footprints && shortSide >= kMinFootprintSide && longSide <= kMaxFootprintSide) {
            const Vec2 centre = toMetres(f.centre, ppm);
            if (!insideAnyRoom(params.roomRings, centre)) continue;
            const LoopInfo loop = loopInfo(group, ppm);
            if (!loop.closed || !loop.solid) continue;
            ProposedFurniture p;
            p.kind = std::string(kFootprintKind);
            p.centre = centre;
            p.width = a;
            p.depth = b;
            p.height = 0.5;
            p.rotation = rotationFor(f, 0);
            p.score = kFootprintScore;
            out.push_back(std::move(p));
            group.claimed = true;
        }
    }
    return out;
}

}
