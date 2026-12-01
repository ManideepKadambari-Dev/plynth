#include "SymbolDetect.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <cstdint>
#include <optional>
#include <utility>

namespace plynth {

namespace {

constexpr double kMinStairWidth = 0.55;     // metres
constexpr double kMaxStairWidth = 3.5;
constexpr double kMinGoing = 0.15;          // tread depth, metres
constexpr double kMaxGoing = 0.45;
constexpr double kGoingSpread = 0.3;        // how far a gap may differ from the middle gap, as a share of it
constexpr int kMinTreadLines = 4;
constexpr double kCrossShare = 0.4;         // a line counts as a tread when it crosses this share of the width

constexpr double kMinRailingLength = 0.6;   // metres
constexpr double kRailingGap = 0.35;        // the widest gap in a dashed line
constexpr double kRailingPair = 0.15;       // two parallel lines closer than this are one railing
constexpr double kCornerSnap = 0.25;
constexpr double kAttachReach = 0.2;        // how close a line end must come to a wall to be attached to it
constexpr double kMaxPostSide = 0.2;        // a solid block no wider than this beside a railing line is a post
constexpr double kOpeningProbe = 0.3;       // how far past an end a wall must continue to make a window symbol

// Turns an angle in degrees into the range from 0 up to 360.
double normalizedDegrees(double degrees)
{
    double r = std::fmod(degrees, 360.0);
    if (r < 0.0) r += 360.0;
    if (r >= 360.0 - 1e-9) r = 0.0;
    return r;
}

// What one tread analysis found along one axis of a group.
struct TreadScan {
    std::vector<double> lines; // positions along the axis, in pixels
    double going = 0.0;        // pixels between lines (the middle gap)
    double spread = 0.0;       // the largest difference from the middle gap, as a share of it
    double vMin = 0.0;         // lateral extent of the tread lines
    double vMax = 0.0;
};

// Looks along one axis of the frame for lines that cross it, evenly spaced.
std::optional<TreadScan> scanTreads(const StrokeGroup& group, const StrokeFrame& f, double ppm)
{
    const double length = f.a;
    const double width = f.b;
    if (width < kMinStairWidth * ppm || width > kMaxStairWidth * ppm) return std::nullopt;
    if (length < kMinGoing * kMinTreadLines * ppm) return std::nullopt;
    const int bins = static_cast<int>(std::ceil(length)) + 1;
    std::vector<int> count(static_cast<std::size_t>(bins), 0);
    const auto along = [&](const cv::Point& p) {
        const cv::Point2f d = cv::Point2f(static_cast<float>(p.x), static_cast<float>(p.y)) - f.centre;
        return std::pair<double, double>{d.x * f.e1.x + d.y * f.e1.y + length / 2.0, d.x * f.e2.x + d.y * f.e2.y};
    };
    for (const cv::Point& p : group.pixels) {
        const int t = static_cast<int>(std::floor(along(p).first));
        if (t >= 0 && t < bins) ++count[static_cast<std::size_t>(t)];
    }
    TreadScan scan;
    int t = 0;
    while (t < bins) {
        if (count[static_cast<std::size_t>(t)] < kCrossShare * width) {
            ++t;
            continue;
        }
        const int start = t;
        while (t < bins && count[static_cast<std::size_t>(t)] >= kCrossShare * width) ++t;
        scan.lines.push_back((start + t - 1) / 2.0 + 0.5);
    }
    // A thick or doubled line gives two runs close together; they are one line.
    std::vector<double> merged;
    for (double p : scan.lines) {
        if (!merged.empty() && p - merged.back() < kMinGoing * ppm * 0.5) {
            merged.back() = (merged.back() + p) / 2.0;
        } else {
            merged.push_back(p);
        }
    }
    scan.lines = merged;
    if (static_cast<int>(scan.lines.size()) < kMinTreadLines) return std::nullopt;
    std::vector<double> gaps;
    for (std::size_t i = 0; i + 1 < scan.lines.size(); ++i) gaps.push_back(scan.lines[i + 1] - scan.lines[i]);
    std::vector<double> sorted = gaps;
    std::sort(sorted.begin(), sorted.end());
    scan.going = sorted[sorted.size() / 2];
    if (scan.going < kMinGoing * ppm || scan.going > kMaxGoing * ppm) return std::nullopt;
    for (double g : gaps) scan.spread = std::max(scan.spread, std::fabs(g - scan.going) / scan.going);
    if (scan.spread > kGoingSpread) return std::nullopt;

    scan.vMin = 1e18;
    scan.vMax = -1e18;
    for (const cv::Point& p : group.pixels) {
        const auto [u, v] = along(p);
        for (double line : scan.lines) {
            if (std::fabs(u - line) <= 1.5) {
                scan.vMin = std::min(scan.vMin, v);
                scan.vMax = std::max(scan.vMax, v);
                break;
            }
        }
    }
    if (!(scan.vMax > scan.vMin)) return std::nullopt;
    return scan;
}

// Reads the arrow, when there is one: a long line down the middle with a head at one end. Returns +1 when the
// head is at the far end of the axis, -1 at the near end, 0 when there is no arrow or the head is not clear.
int arrowDirection(const StrokeGroup& group, const StrokeFrame& f, const TreadScan& scan, double ppm, bool& arrow)
{
    arrow = false;
    const double first = scan.lines.front();
    const double last = scan.lines.back();
    const double span = last - first;
    const double width = scan.vMax - scan.vMin;
    const double mid = (scan.vMin + scan.vMax) / 2.0;
    int shaft = 0;
    int headNear = 0;
    int headFar = 0;
    for (const cv::Point& p : group.pixels) {
        const cv::Point2f d = cv::Point2f(static_cast<float>(p.x), static_cast<float>(p.y)) - f.centre;
        const double u = d.x * f.e1.x + d.y * f.e1.y + f.a / 2.0;
        const double v = d.x * f.e2.x + d.y * f.e2.y - mid;
        bool onTread = false;
        for (double line : scan.lines) {
            if (std::fabs(u - line) <= 2.5) {
                onTread = true;
                break;
            }
        }
        if (onTread) continue;
        const double av = std::fabs(v);
        if (av <= 0.05 * width + 1.0 && u >= first && u <= last) ++shaft;
        if (av >= 0.08 * width && av <= 0.4 * width) {
            if (u >= first - 0.1 * span && u <= first + 0.35 * span) ++headNear;
            if (u >= last - 0.35 * span && u <= last + 0.1 * span) ++headFar;
        }
    }
    if (shaft < 0.5 * span) return 0;
    arrow = true;
    const int minHead = std::max(6, static_cast<int>(0.05 * ppm));
    if (headFar >= minHead && headFar >= 1.8 * headNear) return 1;
    if (headNear >= minHead && headNear >= 1.8 * headFar) return -1;
    return 0;
}

// Tries the stair test on one group along its long axis, then along its short one.
std::optional<ProposedStair> stairOf(const StrokeGroup& group, double ppm)
{
    for (int which = 0; which < 2; ++which) {
        StrokeFrame f = strokeFrame(group.pixels, true);
        if (which == 1) {
            std::swap(f.a, f.b);
            f.e1 = f.e2;
            f.e2 = {-f.e1.y, f.e1.x};
        }
        // Keep the axis pointing down or right on the plan, so a guessed climb is the same every time.
        if (f.e1.y < -1e-6f || (std::fabs(f.e1.y) <= 1e-6f && f.e1.x < 0.f)) {
            f.e1 = -f.e1;
            f.e2 = {-f.e1.y, f.e1.x};
        }
        const std::optional<TreadScan> scan = scanTreads(group, f, ppm);
        if (!scan) continue;

        bool arrow = false;
        const int towards = arrowDirection(group, f, *scan, ppm, arrow);
        const bool climbsForward = towards >= 0;
        const double bottom = climbsForward ? scan->lines.front() : scan->lines.back();
        const double top = climbsForward ? scan->lines.back() : scan->lines.front();
        const double mid = (scan->vMin + scan->vMax) / 2.0;
        const cv::Point2f origin = f.centre - f.e1 * static_cast<float>(f.a / 2.0);
        const cv::Point2f climb = climbsForward ? f.e1 : -f.e1;
        const cv::Point2f start = origin + f.e1 * static_cast<float>(bottom) + f.e2 * static_cast<float>(mid);

        ProposedStair s;
        s.start = toMetres(start, ppm);
        s.rotation = normalizedDegrees(std::atan2(-climb.x, climb.y) * 180.0 / std::numbers::pi);
        s.width = (scan->vMax - scan->vMin + 1.0) / ppm;
        s.length = std::fabs(top - bottom) / ppm;
        s.treads = static_cast<int>(scan->lines.size());
        s.going = scan->going / ppm;
        s.arrow = arrow;
        s.directionKnown = towards != 0;
        const double evenness = 1.0 - scan->spread;
        s.score = std::clamp(evenness * std::min(1.0, 0.5 + 0.1 * s.treads), 0.0, 1.0);
        return s;
    }
    return std::nullopt;
}

// A straight run of a railing in pixels.
struct Run {
    cv::Point2f a;
    cv::Point2f b;
    bool doubled = false;
    double lengthMetres = 0.0;
};

double crossProduct(cv::Point2f u, cv::Point2f v)
{
    return static_cast<double>(u.x) * v.y - static_cast<double>(u.y) * v.x;
}

// A line fit from segments that lie along one another: a reference point and direction, and the extent covered.
struct Cluster {
    cv::Point2f origin;
    cv::Point2f dir;
    std::vector<std::pair<double, double>> extents; // along dir
    std::vector<double> offsets;                    // across dir, one per segment, with weights
    std::vector<double> weights;
    double minOffset = 1e18;
    double maxOffset = -1e18;
};

// Gathers the segments Hough found into runs: segments that point the same way, lie within a hand's width of one
// another and overlap or nearly touch are one run, drawn as one line or as a pair.
std::vector<Run> mergeSegments(const std::vector<cv::Vec4i>& segments, double ppm)
{
    std::vector<Cluster> clusters;
    std::vector<cv::Vec4i> sorted = segments;
    std::sort(sorted.begin(), sorted.end(), [](const cv::Vec4i& p, const cv::Vec4i& q) {
        return std::hypot(p[2] - p[0], p[3] - p[1]) > std::hypot(q[2] - q[0], q[3] - q[1]);
    });
    for (const cv::Vec4i& s : sorted) {
        const cv::Point2f p(static_cast<float>(s[0]), static_cast<float>(s[1]));
        const cv::Point2f q(static_cast<float>(s[2]), static_cast<float>(s[3]));
        const double len = std::hypot(q.x - p.x, q.y - p.y);
        if (len < 1.0) continue;
        const cv::Point2f dir = (q - p) * static_cast<float>(1.0 / len);
        Cluster* home = nullptr;
        for (Cluster& c : clusters) {
            const double sine = std::fabs(crossProduct(c.dir, dir));
            if (sine > std::sin(3.0 * std::numbers::pi / 180.0)) continue;
            const cv::Point2f mid = (p + q) * 0.5f - c.origin;
            const double across = crossProduct(c.dir, mid);
            if (across < c.minOffset - kRailingPair * ppm || across > c.maxOffset + kRailingPair * ppm) continue;
            home = &c;
            break;
        }
        if (!home) {
            clusters.push_back({p, dir, {}, {}, {}});
            home = &clusters.back();
        }
        const double u0 = (p - home->origin).dot(home->dir);
        const double u1 = (q - home->origin).dot(home->dir);
        home->extents.push_back({std::min(u0, u1), std::max(u0, u1)});
        const double across = crossProduct(home->dir, (p + q) * 0.5f - home->origin);
        home->offsets.push_back(across);
        home->weights.push_back(len);
        home->minOffset = std::min(home->minOffset, across);
        home->maxOffset = std::max(home->maxOffset, across);
    }

    std::vector<Run> runs;
    for (Cluster& c : clusters) {
        // Join extents that overlap or are within the gap of a dashed line.
        std::vector<std::pair<double, double>> e = c.extents;
        std::sort(e.begin(), e.end());
        std::vector<std::pair<double, double>> joined;
        for (const auto& x : e) {
            if (!joined.empty() && x.first - joined.back().second <= kRailingGap * ppm) {
                joined.back().second = std::max(joined.back().second, x.second);
            } else {
                joined.push_back(x);
            }
        }
        double sum = 0.0;
        double weight = 0.0;
        for (std::size_t i = 0; i < c.offsets.size(); ++i) {
            sum += c.offsets[i] * c.weights[i];
            weight += c.weights[i];
        }
        const double across = weight > 0.0 ? sum / weight : 0.0;
        const cv::Point2f normal(-c.dir.y, c.dir.x);
        for (const auto& range : joined) {
            if ((range.second - range.first) / ppm < kMinRailingLength) continue;
            Run run;
            run.a = c.origin + c.dir * static_cast<float>(range.first) + normal * static_cast<float>(across);
            run.b = c.origin + c.dir * static_cast<float>(range.second) + normal * static_cast<float>(across);
            run.doubled = (c.maxOffset - c.minOffset) >= 0.03 * ppm;
            run.lengthMetres = (range.second - range.first) / ppm;
            runs.push_back(run);
        }
    }
    return runs;
}

// Where two lines through the runs cross, when it is near both runs' ends.
std::optional<cv::Point2f> crossing(const Run& r, const Run& s)
{
    const cv::Point2f d1 = r.b - r.a;
    const cv::Point2f d2 = s.b - s.a;
    const double denom = crossProduct(d1, d2);
    if (std::fabs(denom) < 1e-6 * std::hypot(d1.x, d1.y) * std::hypot(d2.x, d2.y)) return std::nullopt;
    const double t = crossProduct(s.a - r.a, d2) / denom;
    return r.a + d1 * static_cast<float>(t);
}

// Counts how much of a mask is set along a short stretch.
bool maskedAt(const cv::Mat& mask, cv::Point2f p)
{
    const int x = static_cast<int>(std::lround(p.x));
    const int y = static_cast<int>(std::lround(p.y));
    return x >= 0 && y >= 0 && x < mask.cols && y < mask.rows && mask.at<std::uint8_t>(y, x) != 0;
}

// Says whether a wall comes within reach of a point.
bool touchesWall(const SymbolLayers& layers, cv::Point2f p, double reach)
{
    const int r = static_cast<int>(std::ceil(reach * layers.ppm));
    const int cx = static_cast<int>(std::lround(p.x));
    const int cy = static_cast<int>(std::lround(p.y));
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy > r * r) continue;
            if (maskedAt(layers.thick, cv::Point2f(static_cast<float>(cx + dx), static_cast<float>(cy + dy)))) return true;
        }
    }
    return false;
}

// Says whether a run is a window symbol: the wall carries on past both of its ends along the same direction.
bool looksLikeOpeningSymbol(const SymbolLayers& layers, const Run& run)
{
    const cv::Point2f d = run.b - run.a;
    const double len = std::hypot(d.x, d.y);
    if (len < 1.0) return false;
    const cv::Point2f dir = d * static_cast<float>(1.0 / len);
    const double probe = kOpeningProbe * layers.ppm;
    return maskedAt(layers.thick, run.b + dir * static_cast<float>(probe)) &&
           maskedAt(layers.thick, run.a - dir * static_cast<float>(probe));
}

// How far a point is from the segment from a to b.
double pointToSegment(cv::Point2f p, cv::Point2f a, cv::Point2f b)
{
    const cv::Point2f d = b - a;
    const double len2 = static_cast<double>(d.x) * d.x + static_cast<double>(d.y) * d.y;
    double t = len2 > 0.0 ? (p - a).dot(d) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const cv::Point2f c = a + d * static_cast<float>(t);
    return std::hypot(p.x - c.x, p.y - c.y);
}

}

std::vector<ProposedStair> findStairs(const SymbolLayers& layers, std::vector<StrokeGroup>& groups,
                                      const SymbolParams&, std::stop_token stop)
{
    std::vector<ProposedStair> out;
    for (StrokeGroup& group : groups) {
        if (stop.stop_requested()) return {};
        if (group.claimed) continue;
        if (const std::optional<ProposedStair> s = stairOf(group, layers.ppm)) {
            out.push_back(*s);
            group.claimed = true;
        }
    }
    return out;
}

std::vector<ProposedRailing> findRailings(const SymbolLayers& layers, const std::vector<StrokeGroup>& groups,
                                          const SymbolParams& params, std::stop_token stop)
{
    const double ppm = layers.ppm;
    // The strokes no group has claimed.
    cv::Mat free = layers.thin.clone();
    std::vector<int> groupOf(static_cast<std::size_t>(layers.thin.rows) * static_cast<std::size_t>(layers.thin.cols), -1);
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const cv::Point& p : groups[g].pixels) {
            if (groups[g].claimed) free.at<std::uint8_t>(p.y, p.x) = 0;
            groupOf[static_cast<std::size_t>(p.y) * static_cast<std::size_t>(layers.thin.cols) + static_cast<std::size_t>(p.x)] = static_cast<int>(g);
        }
    }
    if (stop.stop_requested()) return {};
    cv::Mat freeNear;
    cv::dilate(free, freeNear, cv::getStructuringElement(cv::MORPH_RECT, {5, 5}));

    // Posts are small solid blocks, thicker than a thin stroke, so they sit in the thick layer.
    std::vector<cv::Point> postPixels;
    {
        cv::Mat labels;
        cv::Mat stats;
        cv::Mat centroids;
        const int count = cv::connectedComponentsWithStats(layers.thick, labels, stats, centroids, 8, CV_32S);
        const int maxSide = static_cast<int>(std::lround(kMaxPostSide * ppm));
        std::vector<char> isPost(static_cast<std::size_t>(std::max(count, 1)), 0);
        for (int i = 1; i < count; ++i) {
            isPost[static_cast<std::size_t>(i)] =
                stats.at<int>(i, cv::CC_STAT_WIDTH) <= maxSide && stats.at<int>(i, cv::CC_STAT_HEIGHT) <= maxSide ? 1 : 0;
        }
        for (int y = 0; y < labels.rows; ++y) {
            const int* lab = labels.ptr<int>(y);
            for (int x = 0; x < labels.cols; ++x) {
                if (lab[x] > 0 && isPost[static_cast<std::size_t>(lab[x])]) postPixels.push_back({x, y});
            }
        }
    }

    std::vector<cv::Vec4i> segments;
    const int threshold = std::max(15, static_cast<int>(0.3 * ppm));
    cv::HoughLinesP(free, segments, 1.0, std::numbers::pi / 180.0, threshold, std::max(8.0, kMinRailingLength * ppm),
                    kRailingGap * ppm);
    if (stop.stop_requested()) return {};

    std::vector<Run> runs = mergeSegments(segments, ppm);
    std::erase_if(runs, [&](const Run& r) { return looksLikeOpeningSymbol(layers, r); });
    if (runs.empty()) return {};

    // Join runs that meet at a corner into chains, by their ends.
    struct Chain {
        std::vector<cv::Point2f> points;
        bool doubled = false;
        std::vector<std::size_t> runs;
    };
    std::vector<bool> used(runs.size(), false);
    std::vector<Chain> chains;
    for (std::size_t i = 0; i < runs.size(); ++i) {
        if (used[i]) continue;
        used[i] = true;
        Chain chain;
        chain.points = {runs[i].a, runs[i].b};
        chain.doubled = runs[i].doubled;
        chain.runs.push_back(i);
        bool grew = true;
        while (grew) {
            grew = false;
            for (std::size_t j = 0; j < runs.size() && !grew; ++j) {
                if (used[j]) continue;
                for (int end = 0; end < 2 && !grew; ++end) {
                    cv::Point2f& tip = end == 0 ? chain.points.front() : chain.points.back();
                    for (int jEnd = 0; jEnd < 2; ++jEnd) {
                        const cv::Point2f other = jEnd == 0 ? runs[j].a : runs[j].b;
                        const cv::Point2f far = jEnd == 0 ? runs[j].b : runs[j].a;
                        if (std::hypot(tip.x - other.x, tip.y - other.y) > kCornerSnap * ppm) continue;
                        // The run the tip belongs to, to work out the corner.
                        const std::size_t tipRun = end == 0 ? chain.runs.front() : chain.runs.back();
                        std::optional<cv::Point2f> corner = crossing(runs[tipRun], runs[j]);
                        cv::Point2f joinAt = other;
                        if (corner && std::hypot(corner->x - tip.x, corner->y - tip.y) <= kCornerSnap * ppm * 1.5) joinAt = *corner;
                        tip = joinAt;
                        if (end == 0) {
                            chain.points.insert(chain.points.begin(), far);
                        } else {
                            chain.points.push_back(far);
                        }
                        if (end == 0) {
                            chain.runs.insert(chain.runs.begin(), j);
                        } else {
                            chain.runs.push_back(j);
                        }
                        chain.doubled = chain.doubled || runs[j].doubled;
                        used[j] = true;
                        grew = true;
                        break;
                    }
                }
            }
        }
        chains.push_back(std::move(chain));
    }

    std::vector<ProposedRailing> out;
    for (const Chain& chain : chains) {
        if (stop.stop_requested()) return {};
        // A chain joined to another run at both ends is a closed loop when its ends meet.
        const cv::Point2f first = chain.points.front();
        const cv::Point2f last = chain.points.back();
        const bool closed = chain.points.size() >= 4 && std::hypot(first.x - last.x, first.y - last.y) <= kCornerSnap * ppm;

        bool attached = closed;
        if (!attached) attached = touchesWall(layers, first, kAttachReach) || touchesWall(layers, last, kAttachReach);
        if (!attached) continue;

        // Railings stand outside the rooms; a line that lies in a room is a drawn feature of the room.
        bool inRoom = false;
        for (std::size_t i = 0; i + 1 < chain.points.size() && !inRoom; ++i) {
            const Vec2 m = toMetres((chain.points[i] + chain.points[i + 1]) * 0.5f, ppm);
            for (const auto& ring : params.roomRings) {
                if (insidePolygon(m, ring)) {
                    inRoom = true;
                    break;
                }
            }
        }
        if (inRoom) continue;

        // The groups the chain lies in must be made of the chain: a door arc or a piece of text beside a line
        // is not a railing.
        double chainInk = 0.0;
        double otherInk = 0.0;
        double postInk = 0.0;
        std::vector<int> seen;
        const double reach = (chain.doubled ? 0.12 : 0.07) * ppm;
        for (const cv::Point2f& pt : chain.points) {
            const int x = std::clamp(static_cast<int>(std::lround(pt.x)), 0, layers.thin.cols - 1);
            const int y = std::clamp(static_cast<int>(std::lround(pt.y)), 0, layers.thin.rows - 1);
            const int r = static_cast<int>(std::ceil(0.1 * ppm));
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    const int px = x + dx;
                    const int py = y + dy;
                    if (px < 0 || py < 0 || px >= layers.thin.cols || py >= layers.thin.rows) continue;
                    const int g = groupOf[static_cast<std::size_t>(py) * static_cast<std::size_t>(layers.thin.cols) + static_cast<std::size_t>(px)];
                    if (g >= 0 && std::find(seen.begin(), seen.end(), g) == seen.end() && !groups[static_cast<std::size_t>(g)].claimed) seen.push_back(g);
                }
            }
        }
        for (int g : seen) {
            for (const cv::Point& px : groups[static_cast<std::size_t>(g)].pixels) {
                const cv::Point2f p(static_cast<float>(px.x), static_cast<float>(px.y));
                double nearest = 1e18;
                for (std::size_t i = 0; i + 1 < chain.points.size(); ++i) {
                    nearest = std::min(nearest, pointToSegment(p, chain.points[i], chain.points[i + 1]));
                }
                if (nearest <= reach) {
                    ++chainInk;
                    if (nearest > 0.02 * ppm) ++postInk;
                } else {
                    ++otherInk;
                }
            }
        }
        for (const cv::Point& px : postPixels) {
            const cv::Point2f p(static_cast<float>(px.x), static_cast<float>(px.y));
            double nearest = 1e18;
            for (std::size_t i = 0; i + 1 < chain.points.size(); ++i) {
                nearest = std::min(nearest, pointToSegment(p, chain.points[i], chain.points[i + 1]));
            }
            if (nearest <= reach && nearest > 0.02 * ppm) ++postInk;
        }
        const double explained = chainInk + otherInk > 0.0 ? chainInk / (chainInk + otherInk) : 1.0;
        if (explained < 0.75) continue;

        ProposedRailing r;
        for (const cv::Point2f& pt : chain.points) r.points.push_back(toMetres(pt, ppm));
        if (closed) {
            r.points.pop_back();
            r.closed = true;
        }
        r.height = params.railingHeight;
        r.doubleLine = chain.doubled;
        r.posts = !chain.doubled && postInk >= 0.1 * ppm;
        if (!chain.doubled) {
            int total = 0;
            int bare = 0;
            for (std::size_t i = 0; i + 1 < chain.points.size(); ++i) {
                const cv::Point2f a = chain.points[i];
                const cv::Point2f b = chain.points[i + 1];
                const int steps = std::max(1, static_cast<int>(std::hypot(b.x - a.x, b.y - a.y)));
                for (int k = 0; k <= steps; ++k) {
                    ++total;
                    if (!maskedAt(freeNear, a + (b - a) * (static_cast<float>(k) / steps))) ++bare;
                }
            }
            r.dashed = total > 0 && bare > 0.15 * total;
        }
        r.score = std::clamp(0.6 + 0.2 * explained + (closed ? 0.0 : 0.2), 0.0, 1.0);
        if (r.points.size() >= 2) out.push_back(std::move(r));
    }
    return out;
}

}
