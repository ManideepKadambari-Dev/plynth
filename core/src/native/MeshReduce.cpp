#include "MeshReduce.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <numeric>
#include <queue>
#include <thread>
#include <utility>

namespace plynth::meshreduce {

namespace {

using Index = std::uint32_t;

constexpr Index kNone = std::numeric_limits<Index>::max();
constexpr double kPi = 3.14159265358979323846;
// A collapse leaves this much of the distance unused, since it checks only a few places of each new triangle.
constexpr double kCollapseShare = 0.95;
constexpr double kColourLimit = 0.05;
constexpr double kLeastTangentDegrees = 10.0;
constexpr int kMostRounds = 12;

struct Vec {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vec operator-(const Vec& a, const Vec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator+(const Vec& a, const Vec& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator*(const Vec& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(const Vec& a, const Vec& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(const Vec& a) { return std::sqrt(dot(a, a)); }
Vec vecOf(const Float3& p) { return {p.x, p.y, p.z}; }

using Weights = std::array<double, 3>;
using Corners = std::array<Vec, 3>;

// The point of a triangle at the given weights.
Vec at(const Corners& c, const Weights& w)
{
    return c[0] * w[0] + c[1] * w[1] + c[2] * w[2];
}

// The weights of the point of a triangle nearest to p.
Weights nearestWeights(const Vec& p, const Corners& c)
{
    const Vec ab = c[1] - c[0];
    const Vec ac = c[2] - c[0];
    const Vec ap = p - c[0];
    const double d1 = dot(ab, ap);
    const double d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return {1, 0, 0};
    const Vec bp = p - c[1];
    const double d3 = dot(ab, bp);
    const double d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return {0, 1, 0};
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 / (d1 - d3);
        return {1 - v, v, 0};
    }
    const Vec cp = p - c[2];
    const double d5 = dot(ab, cp);
    const double d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return {0, 0, 1};
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double v = d2 / (d2 - d6);
        return {1 - v, 0, v};
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        const double v = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0, 1 - v, v};
    }
    const double s = 1.0 / (va + vb + vc);
    return {1 - vb * s - vc * s, vb * s, vc * s};
}

// The squared distance from a point to a triangle.
double distance2(const Vec& p, const Corners& c)
{
    const Vec r = at(c, nearestWeights(p, c)) - p;
    return dot(r, r);
}

// The distance from a point to a line between two points.
double distanceToLine(const Vec& p, const Vec& a, const Vec& b)
{
    const Vec e = b - a;
    const double l = dot(e, e);
    const double t = l > 0 ? std::clamp(dot(p - a, e) / l, 0.0, 1.0) : 0.0;
    return length(a + e * t - p);
}

// Finds the distance from any point to a set of triangles.
class TriangleTree {
public:
    TriangleTree(const std::vector<Vec>& points, std::vector<Index> corners) : points_(points), corners_(std::move(corners))
    {
        const std::size_t count = corners_.size() / 3;
        order_.resize(count);
        std::iota(order_.begin(), order_.end(), Index(0));
        centres_.resize(count);
        for (std::size_t t = 0; t < count; ++t) {
            const Corners c = cornersOf(static_cast<Index>(t));
            centres_[t] = {static_cast<float>((c[0].x + c[1].x + c[2].x) / 3), static_cast<float>((c[0].y + c[1].y + c[2].y) / 3),
                           static_cast<float>((c[0].z + c[1].z + c[2].z) / 3)};
        }
        nodes_.reserve(count / 2 + 1);
        if (count > 0) build(0, static_cast<Index>(count));
        centres_ = {};
    }

    double squared(const Vec& p) const
    {
        double best = std::numeric_limits<double>::max();
        if (nodes_.empty()) return best;
        std::array<std::pair<double, Index>, 64> stack;
        std::size_t top = 0;
        stack[top++] = {boxSquared(nodes_[0], p), 0};
        while (top > 0) {
            const auto [away, index] = stack[--top];
            if (away >= best) continue;
            const Node& node = nodes_[index];
            if (node.count > 0) {
                for (Index i = node.first; i < node.first + node.count; ++i) best = std::min(best, distance2(p, cornersOf(order_[i])));
                continue;
            }
            std::pair<double, Index> a{boxSquared(nodes_[index + 1], p), index + 1};
            std::pair<double, Index> b{boxSquared(nodes_[node.right], p), node.right};
            if (a.first < b.first) std::swap(a, b);
            stack[top++] = a;
            stack[top++] = b;
        }
        return best;
    }

private:
    struct Node {
        std::array<double, 3> lo;
        std::array<double, 3> hi;
        Index first = 0;
        Index count = 0; // 0: two nodes below, the next one and right
        Index right = 0;
    };

    Corners cornersOf(Index t) const
    {
        const std::size_t i = std::size_t(t) * 3;
        return {points_[corners_[i]], points_[corners_[i + 1]], points_[corners_[i + 2]]};
    }

    static double boxSquared(const Node& node, const Vec& p)
    {
        const std::array<double, 3> v{p.x, p.y, p.z};
        double sum = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            const double d = std::max({node.lo[k] - v[k], v[k] - node.hi[k], 0.0});
            sum += d * d;
        }
        return sum;
    }

    Index build(Index first, Index count)
    {
        const Index index = static_cast<Index>(nodes_.size());
        Node node;
        node.lo.fill(std::numeric_limits<double>::max());
        node.hi.fill(std::numeric_limits<double>::lowest());
        std::array<float, 3> lo;
        std::array<float, 3> hi;
        lo.fill(std::numeric_limits<float>::max());
        hi.fill(std::numeric_limits<float>::lowest());
        for (Index i = first; i < first + count; ++i) {
            for (const Vec& p : cornersOf(order_[i])) {
                const std::array<double, 3> v{p.x, p.y, p.z};
                for (std::size_t k = 0; k < 3; ++k) {
                    node.lo[k] = std::min(node.lo[k], v[k]);
                    node.hi[k] = std::max(node.hi[k], v[k]);
                }
            }
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], centres_[order_[i]][k]);
                hi[k] = std::max(hi[k], centres_[order_[i]][k]);
            }
        }
        node.first = first;
        node.count = count;
        nodes_.push_back(node);
        if (count <= 4) return index;
        std::size_t axis = 0;
        for (std::size_t k = 1; k < 3; ++k) {
            if (hi[k] - lo[k] > hi[axis] - lo[axis]) axis = k;
        }
        const Index half = count / 2;
        std::nth_element(order_.begin() + first, order_.begin() + first + half, order_.begin() + first + count, [&](Index a, Index b) {
            return centres_[a][axis] != centres_[b][axis] ? centres_[a][axis] < centres_[b][axis] : a < b;
        });
        build(first, half);
        const Index right = build(first + half, count - half);
        nodes_[index].count = 0;
        nodes_[index].right = right;
        return index;
    }

    const std::vector<Vec>& points_;
    std::vector<Index> corners_;
    std::vector<Index> order_;
    std::vector<std::array<float, 3>> centres_;
    std::vector<Node> nodes_;
};

// Calls visit with places spread evenly over a triangle, its corners left out. steps is how often each side is cut.
template <typename Visit>
void spreadOver(const Corners& c, int steps, const Visit& visit)
{
    for (int i = 0; i <= steps; ++i) {
        for (int j = 0; i + j <= steps; ++j) {
            const int k = steps - i - j;
            if (i == steps || j == steps || k == steps) continue;
            visit(at(c, {double(i) / steps, double(j) / steps, double(k) / steps}));
        }
    }
}

// How often to cut the sides of a triangle, so a large one is looked at in more places.
int stepsFor(const Corners& c, double usualSide)
{
    const double longest = std::max({length(c[1] - c[0]), length(c[2] - c[1]), length(c[0] - c[2])});
    return static_cast<int>(std::clamp(std::ceil(longest / std::max(2.0 * usualSide, 1e-9)), 3.0, 14.0));
}

// How far a place is from the planes of the triangles round a corner, summed up.
struct Quadric {
    std::array<double, 10> a{};
    double weight = 0.0;
};

// The mesh while it is reduced. A corner is one of the input's points after equal ones were made one, a place is all corners
// at one position. A step moves a place onto a neighbour and drops the triangles between them. Every corner that was dropped is
// remembered on the new triangle nearest to it, so each later step is checked against the original and nothing adds up.
class Reducer {
public:
    Reducer(const Input& input, const Limits& limits) : in_(input), limits_(limits)
    {
        normalCos_ = std::cos(limits.normalDegrees * kPi / 180.0);
        tangentCos_ = std::cos(std::max(kLeastTangentDegrees, 2.5 * limits.normalDegrees) * kPi / 180.0);
        join();
        prepare();
    }

    std::size_t places() const { return points_.size(); }
    std::size_t sourceFolds() const { return sourceFolds_; }

    // Reduces from the start again. Steps that touch a careful place are measured against the whole original in as many places
    // as check looks at, so they always pass it. False when it was stopped.
    bool run(const TriangleTree& original, const std::vector<char>& careful, const std::function<void(double)>& progress,
             const std::stop_token& stop)
    {
        original_ = &original;
        careful_ = &careful;
        tri_ = firstTri_;
        dead_ = firstDead_;
        changed_.assign(dead_.size(), 0);
        first_ = firstFirst_;
        count_ = firstCount_;
        pool_ = firstPool_;
        pool_.reserve(firstPool_.size() * 3);
        quadrics_ = firstQuadrics_;
        head_ = firstHead_;
        next_ = firstNext_;
        locked_ = firstLocked_;
        stamp_.assign(points_.size(), 0);
        heap_ = {};
        removed_ = 0;
        for (Index a = 0; a < points_.size(); ++a) push(a);

        std::vector<std::pair<double, Index>> targets;
        std::size_t turns = 0;
        while (!heap_.empty()) {
            if ((++turns & 1023) == 0) {
                if (stop.stop_requested()) return false;
                if (progress) progress(static_cast<double>(removed_) / static_cast<double>(std::max<std::size_t>(1, dead_.size())));
            }
            const Entry entry = heap_.top();
            heap_.pop();
            const Index a = entry.place;
            if (entry.stamp != stamp_[a] || count_[a] == 0) continue;
            ring(a, ringA_);
            bool open = false;
            targets.clear();
            eachRun(ringA_, [&](Index x, std::size_t times) {
                open = open || times == 1;
                targets.emplace_back(cost(a, x), x);
            });
            std::sort(targets.begin(), targets.end());
            if (targets.size() > 5) targets.resize(5);
            for (const auto& [price, b] : targets) {
                if (price > mostCost()) break;
                if (!collapse(a, b, open)) continue;
                ring(b, ringA_);
                ringA_.erase(std::unique(ringA_.begin(), ringA_.end()), ringA_.end());
                ++stamp_[a];
                ++stamp_[b];
                push(b);
                for (const Index x : ringA_) {
                    ++stamp_[x];
                    push(x);
                }
                break;
            }
        }
        return true;
    }

    // Looks at the new surface in many places against the original one. Where a triangle is too far off, every corner on and
    // round it becomes careful for the next run. The result does not depend on threads.
    struct Check {
        std::size_t tooFar = 0;
        double worst = 0.0;
        bool more = false; // a place became careful that was not
        bool stopped = false;
    };
    Check check(const TriangleTree& original, unsigned threads, std::vector<char>& careful, const std::stop_token& stop) const
    {
        constexpr std::size_t kBlock = 4096;
        const std::size_t workers = std::max(1u, threads);
        const double most = limits_.distance * (1.0 + 1e-6) + 1e-10;
        std::vector<Check> parts(workers);
        std::vector<std::vector<Index>> places(workers);
        std::vector<std::exception_ptr> problems(workers);
        std::atomic<std::size_t> next{0};
        const auto work = [&](std::size_t worker) {
            try {
                for (std::size_t from = next.fetch_add(kBlock); from < dead_.size(); from = next.fetch_add(kBlock)) {
                    if (stop.stop_requested()) {
                        parts[worker].stopped = true;
                        return;
                    }
                    const std::size_t to = std::min(dead_.size(), from + kBlock);
                    for (std::size_t t = from; t < to; ++t) checkTriangle(static_cast<Index>(t), original, most, parts[worker], places[worker]);
                }
            } catch (...) {
                problems[worker] = std::current_exception();
            }
        };
        {
            std::vector<std::jthread> helpers;
            for (std::size_t i = 1; i < workers; ++i) helpers.emplace_back(work, i);
            work(0);
        }
        Check out;
        for (std::size_t i = 0; i < workers; ++i) {
            if (problems[i]) std::rethrow_exception(problems[i]);
            out.tooFar += parts[i].tooFar;
            out.worst = std::max(out.worst, parts[i].worst);
            out.stopped = out.stopped || parts[i].stopped;
            for (const Index p : places[i]) {
                out.more = out.more || !careful[p];
                careful[p] = 1;
            }
        }
        return out;
    }

    // The triangles that are left.
    std::vector<Index> triangles() const
    {
        std::vector<Index> out;
        for (std::size_t t = 0; t < dead_.size(); ++t) {
            if (!dead_[t]) out.insert(out.end(), {tri_[t * 3], tri_[t * 3 + 1], tri_[t * 3 + 2]});
        }
        return out;
    }

    // How many of them face away from the shading of a corner.
    std::size_t folds() const
    {
        std::size_t out = 0;
        for (Index t = 0; t < dead_.size(); ++t) out += !dead_[t] && facing(t) < 0 ? 1 : 0;
        return out;
    }

    // A tree of the original triangles.
    TriangleTree originalTree() const
    {
        std::vector<Index> corners;
        corners.reserve(firstTri_.size());
        for (std::size_t t = 0; t < firstDead_.size(); ++t) {
            if (firstDead_[t]) continue;
            for (std::size_t k = 0; k < 3; ++k) corners.push_back(pointOf_[firstTri_[t * 3 + k]]);
        }
        return TriangleTree(points_, std::move(corners));
    }

private:
    struct Entry {
        double cost;
        Index place;
        Index stamp;
        bool operator<(const Entry& o) const { return cost != o.cost ? cost > o.cost : place > o.place; }
    };
    struct Fresh {
        std::array<Index, 3> w{};
        Corners p;
    };

    // Looks at one new triangle for check.
    void checkTriangle(Index t, const TriangleTree& original, double most, Check& out, std::vector<Index>& places) const
    {
        if (dead_[t] || !changed_[t]) return;
        const Corners c = cornersOf(t);
        for (Index s = head_[t]; s != kNone; s = next_[s]) out.worst = std::max(out.worst, std::sqrt(distance2(place(s), c)));
        bool missed = false;
        spreadOver(c, stepsFor(c, usualSide_), [&](const Vec& p) {
            const double d = std::sqrt(original.squared(p));
            out.worst = std::max(out.worst, d);
            if (d <= most) return;
            missed = true;
            ++out.tooFar;
        });
        if (!missed) return;
        for (Index s = head_[t]; s != kNone; s = next_[s]) places.push_back(pointOf_[s]);
        for (std::size_t k = 0; k < 3; ++k) {
            const Index p = pointAt(t, k);
            for (Index i = 0; i < firstCount_[p]; ++i) {
                const std::size_t from = std::size_t(firstPool_[firstFirst_[p] + i]) * 3;
                for (std::size_t j = 0; j < 3; ++j) places.push_back(pointOf_[firstTri_[from + j]]);
            }
        }
    }

    // Compares two points of the input in everything they carry. 0 when they are equal.
    int compare(Index a, Index b) const
    {
        const auto bytes = [&](const auto& list) { return list.empty() ? 0 : std::memcmp(&list[a], &list[b], sizeof(list[a])); };
        if (const int c = bytes(in_.positions)) return c;
        if (in_.parts[a] != in_.parts[b]) return in_.parts[a] < in_.parts[b] ? -1 : 1;
        if (const int c = bytes(in_.normals)) return c;
        for (const auto& set : in_.uvs) {
            if (const int c = bytes(set)) return c;
        }
        if (const int c = bytes(in_.tangents)) return c;
        for (const auto& layer : in_.colours) {
            if (const int c = bytes(layer)) return c;
        }
        return 0;
    }

    // Makes equal points one corner and finds the places.
    void join()
    {
        const std::size_t count = in_.positions.size();
        std::vector<Index> order(count);
        std::iota(order.begin(), order.end(), Index(0));
        std::sort(order.begin(), order.end(), [&](Index a, Index b) {
            const int c = compare(a, b);
            return c != 0 ? c < 0 : a < b;
        });
        std::vector<Index> same(count);
        pointOf_.assign(count, 0);
        for (std::size_t i = 0; i < count; ++i) {
            const Index v = order[i];
            const bool samePlace = i > 0 && std::memcmp(&in_.positions[v], &in_.positions[order[i - 1]], sizeof(Float3)) == 0;
            same[v] = i > 0 && compare(v, order[i - 1]) == 0 ? same[order[i - 1]] : v;
            if (!samePlace) points_.push_back(vecOf(in_.positions[v]));
            pointOf_[v] = static_cast<Index>(points_.size() - 1);
        }
        firstTri_.resize(in_.indices.size());
        for (std::size_t i = 0; i < in_.indices.size(); ++i) firstTri_[i] = same[in_.indices[i]];
        normals_.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const Vec n = vecOf(in_.normals[i]);
            const double l = length(n);
            normals_[i] = l > 1e-12 ? n * (1.0 / l) : Vec{};
        }
    }

    // Works out what every run starts from.
    void prepare()
    {
        const std::size_t count = in_.positions.size();
        const std::size_t triangles = firstTri_.size() / 3;
        const std::size_t sets = in_.uvs.size();
        tri_ = firstTri_;
        firstDead_.assign(triangles, 0);
        firstCount_.assign(points_.size(), 0);
        firstFirst_.assign(points_.size(), 0);
        firstQuadrics_.assign(points_.size(), {});
        firstHead_.assign(triangles, kNone);
        firstNext_.assign(count, kNone);
        firstLocked_.assign(points_.size(), 0);
        rim_.assign(points_.size(), 0);
        std::vector<double> area(count, 0.0);
        std::vector<double> sides(count, 0.0);
        std::vector<double> uvArea(count * sets, 0.0);
        std::vector<double> uvSides(count * sets, 0.0);
        double allSides = 0.0;
        std::size_t alive = 0;
        for (Index t = 0; t < triangles; ++t) {
            const Index a = pointAt(t, 0);
            const Index b = pointAt(t, 1);
            const Index c = pointAt(t, 2);
            if (a == b || b == c || a == c) {
                firstDead_[t] = 1;
                continue;
            }
            sourceFolds_ += facing(t) < 0 ? 1 : 0;
            ++alive;
            for (std::size_t k = 0; k < 3; ++k) ++firstCount_[pointAt(t, k)];
            const Vec f = cross(points_[b] - points_[a], points_[c] - points_[a]);
            const double l = length(f);
            const double round = length(points_[b] - points_[a]) + length(points_[c] - points_[b]) + length(points_[a] - points_[c]);
            allSides += round;
            const double half = l / 2;
            Quadric plane;
            if (l >= 1e-16) {
                const Vec n = f * (1.0 / l);
                const double d = -dot(n, points_[a]);
                plane.a = {n.x * n.x, n.x * n.y, n.x * n.z, n.x * d, n.y * n.y, n.y * n.z, n.y * d, n.z * n.z, n.z * d, d * d};
            }
            for (std::size_t k = 0; k < 3; ++k) {
                const Index w = tri_[std::size_t(t) * 3 + k];
                area[w] += half;
                sides[w] += round;
                for (std::size_t s = 0; s < sets; ++s) {
                    const std::array<Index, 3> corner{tri_[std::size_t(t) * 3], tri_[std::size_t(t) * 3 + 1], tri_[std::size_t(t) * 3 + 2]};
                    uvArea[w * sets + s] += std::abs(uvAreaOf(s, corner));
                    uvSides[w * sets + s] += uvRound(s, corner);
                }
                if (l < 1e-16) continue;
                Quadric& q = firstQuadrics_[pointOf_[w]];
                for (std::size_t i = 0; i < q.a.size(); ++i) q.a[i] += plane.a[i] * half;
                q.weight += half;
            }
        }
        usualSide_ = alive > 0 ? allSides / (3.0 * static_cast<double>(alive)) : 0.0;

        // How far a texture moves for one metre on the surface. A texture used along one line only has no area there.
        uvLimit_.assign(count * sets, 0.0);
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t s = 0; s < sets; ++s) {
                double scale = 0.0;
                if (area[i] > 0 && uvArea[i * sets + s] > 1e-14) scale = std::sqrt(uvArea[i * sets + s] / area[i]);
                else if (sides[i] > 0) scale = uvSides[i * sets + s] / sides[i];
                uvLimit_[i * sets + s] = limits_.uvShift * scale + 1e-6;
            }
        }

        Index total = 0;
        for (std::size_t i = 0; i < points_.size(); ++i) {
            firstFirst_[i] = total;
            total += firstCount_[i];
            firstCount_[i] = 0;
        }
        firstPool_.resize(total);
        std::vector<char> placed(count, 0);
        for (Index t = 0; t < triangles; ++t) {
            if (firstDead_[t]) continue;
            for (std::size_t k = 0; k < 3; ++k) {
                const Index a = pointAt(t, k);
                firstPool_[firstFirst_[a] + firstCount_[a]++] = t;
                const Index w = tri_[std::size_t(t) * 3 + k];
                if (placed[w]) continue;
                placed[w] = 1;
                firstNext_[w] = firstHead_[t];
                firstHead_[t] = w;
            }
        }
        // An edge with one triangle is open; one with more than two is left alone.
        first_ = firstFirst_;
        count_ = firstCount_;
        pool_ = firstPool_;
        for (Index a = 0; a < points_.size(); ++a) {
            ring(a, ringA_);
            eachRun(ringA_, [&](Index, std::size_t times) {
                if (times > 2) firstLocked_[a] = 1;
                if (times == 1) rim_[a] = 1;
            });
        }
    }

    Index pointAt(Index t, std::size_t k) const { return pointOf_[tri_[std::size_t(t) * 3 + k]]; }
    const Vec& place(Index corner) const { return points_[pointOf_[corner]]; }
    Corners cornersOf(Index t) const { return {points_[pointAt(t, 0)], points_[pointAt(t, 1)], points_[pointAt(t, 2)]}; }
    Corners originalCorners(Index t) const
    {
        const std::size_t i = std::size_t(t) * 3;
        return {place(firstTri_[i]), place(firstTri_[i + 1]), place(firstTri_[i + 2])};
    }
    double mostCost() const { return limits_.distance * limits_.distance * 4; }

    // The neighbours of a place, sorted, each as often as it shares a triangle with it.
    void ring(Index a, std::vector<Index>& out) const
    {
        out.clear();
        for (Index i = 0; i < count_[a]; ++i) {
            const Index t = pool_[first_[a] + i];
            for (std::size_t k = 0; k < 3; ++k) {
                if (pointAt(t, k) != a) out.push_back(pointAt(t, k));
            }
        }
        std::sort(out.begin(), out.end());
    }

    // Calls visit for each value of a sorted list with how often it is there.
    template <typename Visit>
    static void eachRun(const std::vector<Index>& list, const Visit& visit)
    {
        for (std::size_t i = 0; i < list.size();) {
            std::size_t j = i;
            while (j < list.size() && list[j] == list[i]) ++j;
            visit(list[i], j - i);
            i = j;
        }
    }

    double cost(Index a, Index b) const
    {
        const Vec& p = points_[b];
        const std::array<double, 10>& q = quadrics_[a].a;
        const double off = q[0] * p.x * p.x + 2 * q[1] * p.x * p.y + 2 * q[2] * p.x * p.z + 2 * q[3] * p.x + q[4] * p.y * p.y +
                           2 * q[5] * p.y * p.z + 2 * q[6] * p.y + q[7] * p.z * p.z + 2 * q[8] * p.z + q[9];
        const Vec e = points_[a] - p;
        return std::max(0.0, off) / std::max(quadrics_[a].weight, 1e-30) + 1e-5 * dot(e, e);
    }

    // Lists a place with the price of its cheapest step.
    void push(Index a)
    {
        if (locked_[a] || count_[a] == 0) return;
        double cheapest = std::numeric_limits<double>::max();
        for (Index i = 0; i < count_[a]; ++i) {
            const Index t = pool_[first_[a] + i];
            for (std::size_t k = 0; k < 3; ++k) {
                const Index b = pointAt(t, k);
                if (b != a) cheapest = std::min(cheapest, cost(a, b));
            }
        }
        if (cheapest < mostCost()) heap_.push({cheapest, a, stamp_[a]});
    }

    double least(const Vec& face, const std::array<Index, 3>& w) const
    {
        return std::min({dot(face, normals_[w[0]]), dot(face, normals_[w[1]]), dot(face, normals_[w[2]])});
    }

    // How well a triangle faces the way its corners are shaded: 1 fully, below 0 it is folded over.
    double facing(Index t) const
    {
        const Corners c = cornersOf(t);
        const Vec f = cross(c[1] - c[0], c[2] - c[0]);
        const double l = length(f);
        if (l < 1e-14) return 1;
        return least(f * (1.0 / l), {tri_[std::size_t(t) * 3], tri_[std::size_t(t) * 3 + 1], tri_[std::size_t(t) * 3 + 2]});
    }

    double uvAreaOf(std::size_t set, const std::array<Index, 3>& w) const
    {
        const Float2& a = in_.uvs[set][w[0]];
        const Float2& b = in_.uvs[set][w[1]];
        const Float2& c = in_.uvs[set][w[2]];
        return 0.5 * ((double(b.x) - a.x) * (double(c.y) - a.y) - (double(b.y) - a.y) * (double(c.x) - a.x));
    }

    double uvRound(std::size_t set, const std::array<Index, 3>& w) const
    {
        double sum = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            const Float2& a = in_.uvs[set][w[k]];
            const Float2& b = in_.uvs[set][w[(k + 1) % 3]];
            sum += std::hypot(double(b.x) - a.x, double(b.y) - a.y);
        }
        return sum;
    }

    // True when a triangle is a fair stand-in for a dropped corner: the same surface, near enough, and shaded, textured and
    // coloured alike there. squared is the most it may be away, and gets how far it is.
    bool standsFor(const Fresh& n, Index s, double& squared) const
    {
        if (in_.parts[n.w[0]] != in_.parts[s]) return false;
        const Vec& p = place(s);
        const Weights w = nearestWeights(p, n.p);
        const Vec r = at(n.p, w) - p;
        const double d = dot(r, r);
        if (d > limits_.distance * limits_.distance || d >= squared) return false;
        const Vec normal = normals_[n.w[0]] * w[0] + normals_[n.w[1]] * w[1] + normals_[n.w[2]] * w[2];
        const double l = length(normal);
        if (l < 1e-9 || dot(normal, normals_[s]) < normalCos_ * l) return false;
        const std::size_t sets = in_.uvs.size();
        for (std::size_t set = 0; set < sets; ++set) {
            const std::vector<Float2>& uv = in_.uvs[set];
            double du = -double(uv[s].x);
            double dv = -double(uv[s].y);
            for (std::size_t k = 0; k < 3; ++k) {
                du += w[k] * uv[n.w[k]].x;
                dv += w[k] * uv[n.w[k]].y;
            }
            const double most = uvLimit_[s * sets + set];
            if (du * du + dv * dv > most * most) return false;
        }
        if (!in_.tangents.empty() && !tangentFits(n, w, s)) return false;
        for (const std::vector<Float4>& layer : in_.colours) {
            std::array<double, 4> c{-double(layer[s].x), -double(layer[s].y), -double(layer[s].z), -double(layer[s].w)};
            for (std::size_t k = 0; k < 3; ++k) {
                const Float4& v = layer[n.w[k]];
                c[0] += w[k] * v.x;
                c[1] += w[k] * v.y;
                c[2] += w[k] * v.z;
                c[3] += w[k] * v.w;
            }
            if (std::any_of(c.begin(), c.end(), [](double v) { return std::abs(v) > kColourLimit; })) return false;
        }
        squared = d;
        return true;
    }

    bool tangentFits(const Fresh& n, const Weights& w, Index s) const
    {
        const Float4& own = in_.tangents[s];
        const Vec wanted{own.x, own.y, own.z};
        const double wantedLength = length(wanted);
        if (wantedLength < 1e-6) return true;
        Vec sum;
        for (std::size_t k = 0; k < 3; ++k) {
            const Float4& t = in_.tangents[n.w[k]];
            if ((t.w < 0) != (own.w < 0)) return false;
            sum = sum + Vec{t.x, t.y, t.z} * w[k];
        }
        const double l = length(sum);
        return l > 1e-6 && dot(sum, wanted) >= tangentCos_ * l * wantedLength;
    }

    // True when a new triangle lies on the original surface in its middle and at the middle of its sides, measured to the
    // original triangles round the nearest dropped corners.
    bool liesOnOriginal(const Fresh& n) const
    {
        const double most = limits_.distance * kCollapseShare;
        const double most2 = most * most;
        const std::array<Vec, 4> spots{at(n.p, {1.0 / 3, 1.0 / 3, 1.0 / 3}), at(n.p, {0.5, 0.5, 0}), at(n.p, {0, 0.5, 0.5}), at(n.p, {0.5, 0, 0.5})};
        for (const Vec& spot : spots) {
            std::array<std::pair<double, Index>, 3> closest;
            closest.fill({std::numeric_limits<double>::max(), kNone});
            const auto consider = [&](Index s) {
                const Vec e = spot - place(s);
                const std::pair<double, Index> here{dot(e, e), pointOf_[s]};
                if (here.first >= closest[2].first || here.second == closest[0].second || here.second == closest[1].second) return;
                closest[2] = here;
                if (closest[2].first < closest[1].first) std::swap(closest[1], closest[2]);
                if (closest[1].first < closest[0].first) std::swap(closest[0], closest[1]);
            };
            for (const Index s : samples_) consider(s);
            for (const Index w : n.w) consider(w);
            bool found = closest[0].first <= most2;
            for (std::size_t i = 0; i < closest.size() && !found; ++i) {
                const Index p = closest[i].second;
                if (p == kNone) break;
                for (Index j = 0; j < firstCount_[p] && !found; ++j) {
                    found = distance2(spot, originalCorners(firstPool_[firstFirst_[p] + j])) <= most2;
                }
            }
            if (!found) return false;
        }
        return true;
    }

    // True when a step that touches a careful place stays on the whole original, in all the places check looks at.
    bool staysClose(Index a) const
    {
        const std::vector<char>& careful = *careful_;
        const bool touches = careful[a] || std::any_of(samples_.begin(), samples_.end(), [&](Index s) { return careful[pointOf_[s]] != 0; }) ||
                             std::any_of(ringA_.begin(), ringA_.end(), [&](Index p) { return careful[p] != 0; });
        if (!touches) return true;
        const double most2 = limits_.distance * limits_.distance;
        return std::all_of(fresh_.begin(), fresh_.end(), [&](const Fresh& n) {
            bool close = true;
            spreadOver(n.p, stepsFor(n.p, usualSide_), [&](const Vec& p) { close = close && original_->squared(p) <= most2; });
            return close;
        });
    }

    // True when an open edge keeps its line. Otherwise a flat part would grow past its rim or shrink from it.
    bool keepsRim(Index a, Index b) const
    {
        Index other = kNone;
        bool plain = true;
        eachRun(ringA_, [&](Index x, std::size_t times) {
            if (times != 1 || x == b) return;
            if (other != kNone) plain = false;
            other = x;
        });
        if (!plain || other == kNone) return false;
        const double most = limits_.distance * 1.0001;
        const auto kept = [&](const Vec& p) {
            const bool onOldLine = distanceToLine(p, points_[a], points_[b]) <= most || distanceToLine(p, points_[a], points_[other]) <= most;
            return !onOldLine || distanceToLine(p, points_[b], points_[other]) <= limits_.distance;
        };
        if (!kept(points_[a])) return false;
        return std::all_of(samples_.begin(), samples_.end(), [&](Index s) { return !rim_[pointOf_[s]] || kept(place(s)); });
    }

    // Moves place a onto its neighbour b when the result passes every check. ringA_ holds the neighbours of a.
    bool collapse(Index a, Index b, bool open)
    {
        moved_.clear();
        gone_.clear();
        onto_.clear();
        for (Index i = 0; i < count_[a]; ++i) {
            const Index t = pool_[first_[a] + i];
            Index cornerA = kNone;
            Index cornerB = kNone;
            for (std::size_t k = 0; k < 3; ++k) {
                if (pointAt(t, k) == a) cornerA = tri_[std::size_t(t) * 3 + k];
                if (pointAt(t, k) == b) cornerB = tri_[std::size_t(t) * 3 + k];
            }
            if (cornerB == kNone) {
                moved_.push_back(t);
                continue;
            }
            gone_.push_back(t);
            bool known = false;
            for (const auto& [from, to] : onto_) {
                if (from != cornerA) continue;
                if (to != cornerB) return false;
                known = true;
            }
            if (!known) onto_.emplace_back(cornerA, cornerB);
        }
        if (gone_.size() != (open ? 1u : 2u) || moved_.empty()) return false;
        if (!sharesOnly(b, gone_.size())) return false;
        if (!makeFresh(a)) return false;

        // Every original corner that sat on these triangles must find itself on one of the new ones.
        samples_.clear();
        homes_.clear();
        for (const std::vector<Index>* list : {&moved_, &gone_}) {
            for (const Index t : *list) {
                for (Index s = head_[t]; s != kNone; s = next_[s]) samples_.push_back(s);
            }
        }
        for (const Index s : samples_) {
            double nearest = std::numeric_limits<double>::max();
            Index home = kNone;
            for (std::size_t i = 0; i < fresh_.size(); ++i) {
                if (standsFor(fresh_[i], s, nearest)) home = static_cast<Index>(i);
            }
            if (home == kNone) return false;
            homes_.push_back(home);
        }
        if (open && !keepsRim(a, b)) return false;
        if (!std::all_of(fresh_.begin(), fresh_.end(), [&](const Fresh& n) { return liesOnOriginal(n); })) return false;
        if (!staysClose(a)) return false;
        commit(a, b);
        return true;
    }

    // True when a and b have no neighbours in common but the ones of the triangles between them.
    bool sharesOnly(Index b, std::size_t wanted)
    {
        ring(b, ringB_);
        std::size_t shared = 0;
        std::size_t j = 0;
        eachRun(ringA_, [&](Index x, std::size_t) {
            while (j < ringB_.size() && ringB_[j] < x) ++j;
            if (j < ringB_.size() && ringB_[j] == x) ++shared;
        });
        return shared == wanted;
    }

    // Makes the triangles round a as they are after the step. False when one is folded, turned, thin or mirrored.
    bool makeFresh(Index a)
    {
        fresh_.clear();
        for (const Index t : moved_) {
            Fresh n;
            std::array<Index, 3> old{};
            for (std::size_t k = 0; k < 3; ++k) {
                Index w = tri_[std::size_t(t) * 3 + k];
                old[k] = w;
                if (pointOf_[w] == a) {
                    const auto to = std::find_if(onto_.begin(), onto_.end(), [&](const auto& m) { return m.first == w; });
                    if (to == onto_.end()) return false;
                    w = to->second;
                }
                n.w[k] = w;
                n.p[k] = place(w);
            }
            const Corners o = cornersOf(t);
            const Vec f = cross(n.p[1] - n.p[0], n.p[2] - n.p[0]);
            const Vec of = cross(o[1] - o[0], o[2] - o[0]);
            const double l = length(f);
            const double ol = length(of);
            if (l < 1e-11) return false;
            if (least(f * (1.0 / l), n.w) < std::min(0.3, facing(t))) return false;
            if (ol > 1e-14 && dot(f, of) < 0.2 * l * ol) return false;
            const double shape = shapeOf(l, n.p);
            if (shape < 0.04 && shape < 0.7 * shapeOf(ol, o)) return false;
            for (std::size_t set = 0; set < in_.uvs.size(); ++set) {
                const double was = uvAreaOf(set, old);
                if (std::abs(was) > 1e-13 && uvAreaOf(set, n.w) * was <= 0) return false;
            }
            fresh_.push_back(n);
        }
        return true;
    }

    // 1 for a triangle with equal sides, near 0 for a needle.
    static double shapeOf(double doubleArea, const Corners& c)
    {
        const Vec x = c[1] - c[0];
        const Vec y = c[2] - c[1];
        const Vec z = c[0] - c[2];
        const double sides = dot(x, x) + dot(y, y) + dot(z, z);
        return sides > 0 ? 2 * std::sqrt(3.0) * doubleArea / sides : 0.0;
    }

    void commit(Index a, Index b)
    {
        for (const Index t : moved_) {
            head_[t] = kNone;
            changed_[t] = 1;
        }
        for (const Index t : gone_) {
            head_[t] = kNone;
            dead_[t] = 1;
        }
        removed_ += gone_.size();
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const Index t = moved_[homes_[i]];
            next_[samples_[i]] = head_[t];
            head_[t] = samples_[i];
        }
        for (std::size_t i = 0; i < moved_.size(); ++i) {
            for (std::size_t k = 0; k < 3; ++k) tri_[std::size_t(moved_[i]) * 3 + k] = fresh_[i].w[k];
        }
        const Index start = static_cast<Index>(pool_.size());
        for (Index i = 0; i < count_[b]; ++i) {
            const Index t = pool_[first_[b] + i];
            if (!dead_[t]) pool_.push_back(t);
        }
        pool_.insert(pool_.end(), moved_.begin(), moved_.end());
        first_[b] = start;
        count_[b] = static_cast<Index>(pool_.size()) - start;
        count_[a] = 0;
        for (std::size_t i = 0; i < quadrics_[b].a.size(); ++i) quadrics_[b].a[i] += quadrics_[a].a[i];
        quadrics_[b].weight += quadrics_[a].weight;
        for (const Index x : ringA_) {
            if (x == b) continue;
            Index left = 0;
            for (Index i = 0; i < count_[x]; ++i) {
                const Index t = pool_[first_[x] + i];
                if (!dead_[t]) pool_[first_[x] + left++] = t;
            }
            count_[x] = left;
        }
    }

    const Input& in_;
    Limits limits_;
    double normalCos_ = 1.0;
    double tangentCos_ = 1.0;
    double usualSide_ = 0.0;
    const TriangleTree* original_ = nullptr;
    const std::vector<char>* careful_ = nullptr;
    std::size_t sourceFolds_ = 0;

    std::vector<Vec> points_;     // the places
    std::vector<Index> pointOf_;  // corner to place
    std::vector<Vec> normals_;
    std::vector<double> uvLimit_; // for each corner and UV set, how far the texture may slide there
    std::vector<char> rim_;       // places on an open edge of the original

    // What a run starts from: the original.
    std::vector<Index> firstTri_;
    std::vector<char> firstDead_;
    std::vector<Index> firstFirst_;
    std::vector<Index> firstCount_;
    std::vector<Index> firstPool_;
    std::vector<Quadric> firstQuadrics_;
    std::vector<Index> firstHead_;
    std::vector<Index> firstNext_;
    std::vector<char> firstLocked_;

    // The mesh as it is now.
    std::vector<Index> tri_;
    std::vector<char> dead_;
    std::vector<char> changed_;
    std::vector<Index> first_; // the triangles round a place: count_ entries of pool_ from first_
    std::vector<Index> count_;
    std::vector<Index> pool_;
    std::vector<Quadric> quadrics_;
    std::vector<Index> head_;  // the original corners that sit on a triangle, as a list through next_
    std::vector<Index> next_;
    std::vector<char> locked_;
    std::vector<Index> stamp_;
    std::priority_queue<Entry> heap_;
    std::size_t removed_ = 0;

    // Kept between steps so they are not made again each time.
    std::vector<Index> ringA_;
    std::vector<Index> ringB_;
    std::vector<Index> moved_;
    std::vector<Index> gone_;
    std::vector<Index> samples_;
    std::vector<Index> homes_;
    std::vector<std::pair<Index, Index>> onto_;
    std::vector<Fresh> fresh_;
};

// True when the lists of a mesh fit together and hold only real numbers.
bool usable(const Input& in)
{
    const std::size_t count = in.positions.size();
    if (count == 0 || count >= kNone / 4 || in.indices.size() < 3 || in.indices.size() % 3 != 0) return false;
    if (in.normals.size() != count || in.parts.size() != count) return false;
    if (!in.tangents.empty() && in.tangents.size() != count) return false;
    if (std::any_of(in.uvs.begin(), in.uvs.end(), [&](const auto& set) { return set.size() != count; })) return false;
    if (std::any_of(in.colours.begin(), in.colours.end(), [&](const auto& layer) { return layer.size() != count; })) return false;
    if (std::any_of(in.indices.begin(), in.indices.end(), [&](Index i) { return i >= count; })) return false;
    const auto real3 = [](const Float3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    const auto real2 = [](const Float2& v) { return std::isfinite(v.x) && std::isfinite(v.y); };
    const auto real4 = [](const Float4& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w); };
    return std::all_of(in.positions.begin(), in.positions.end(), real3) && std::all_of(in.normals.begin(), in.normals.end(), real3) &&
           std::all_of(in.tangents.begin(), in.tangents.end(), real4) &&
           std::all_of(in.uvs.begin(), in.uvs.end(), [&](const auto& set) { return std::all_of(set.begin(), set.end(), real2); }) &&
           std::all_of(in.colours.begin(), in.colours.end(), [&](const auto& layer) { return std::all_of(layer.begin(), layer.end(), real4); });
}

}

Output reduce(const Input& input, const Limits& limits, unsigned threads, const std::function<void(double)>& progress,
              const std::stop_token& stop)
{
    Output out;
    if (!usable(input)) return out;
    Reducer reducer(input, limits);
    out.sourceFolds = reducer.sourceFolds();
    const TriangleTree original = reducer.originalTree();
    std::vector<char> careful(reducer.places(), 0);
    double done = 0.0;
    for (int round = 0; round < kMostRounds; ++round) {
        const double share = (1.0 - done) * 0.8;
        const auto report = [&](double part) {
            if (progress) progress(done + share * std::clamp(part, 0.0, 1.0));
        };
        if (!reducer.run(original, careful, report, stop)) {
            out.stopped = true;
            return out;
        }
        const Reducer::Check check = reducer.check(original, threads, careful, stop);
        if (check.stopped) {
            out.stopped = true;
            return out;
        }
        done += share;
        if (check.tooFar == 0) {
            out.indices = reducer.triangles();
            out.folds = reducer.folds();
            out.worst = check.worst;
            out.reduced = !out.indices.empty() && out.indices.size() < input.indices.size();
            return out;
        }
        if (!check.more) break;
    }
    return out;
}

double farthestFrom(const std::vector<Float3>& points, const std::vector<std::uint32_t>& surface, const std::vector<std::uint32_t>& other)
{
    std::vector<Vec> places;
    places.reserve(points.size());
    for (const Float3& p : points) places.push_back(vecOf(p));
    const TriangleTree tree(places, other);
    double worst = 0.0;
    for (std::size_t i = 0; i + 2 < surface.size(); i += 3) {
        const Corners c{places[surface[i]], places[surface[i + 1]], places[surface[i + 2]]};
        for (const Vec& corner : c) worst = std::max(worst, tree.squared(corner));
        spreadOver(c, 6, [&](const Vec& p) { worst = std::max(worst, tree.squared(p)); });
    }
    return std::sqrt(worst);
}

}
