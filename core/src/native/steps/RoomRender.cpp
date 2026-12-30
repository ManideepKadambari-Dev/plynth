#include "RoomPictures.h"

#include "FarBake.h"

#include "plynth/core/LightOutput.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/task_arena.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <semaphore>
#include <string_view>
#include <tuple>

namespace plynth::nativerooms {

namespace {

// Rays of each pixel. The pattern of the samples needs a power of two.
constexpr std::uint32_t kSamples = 32;
// Watts of the light that stands in for daylight through the window, per square metre of the window wall, and of the
// lamp under the ceiling, per square metre of floor, with the size of that lamp in metres.
constexpr double kFillPower = 18.0;
constexpr double kTopPower = 6.0;
constexpr float kTopRadius = 0.5f;
// How far past the room a lamp of the building still counts, in metres.
constexpr double kLampReach = 6.0;
// The brightness of a light strip or bulb that shows its built-in look.
constexpr float kGlowLook = 5.0f;
constexpr float kPi = 3.14159265358979f;
constexpr float kFar = 1e4f;
constexpr float kLift = 1e-3f;      // metres a ray starts off the surface it leaves
constexpr float kBrightest = 16.0f; // the most one sample adds, so no pixel sparkles
constexpr int kBins = 12;
constexpr std::uint32_t kLeafSize = 4;

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }

float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

float lengthOf(V3 a) { return std::sqrt(dot(a, a)); }

V3 unit(V3 a) {
    const float n = lengthOf(a);
    return n > 1e-20f ? a * (1.0f / n) : V3{};
}

// How bright a colour looks.
float luminance(V3 a) { return 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z; }

float axisOf(V3 a, int axis) { return axis == 0 ? a.x : (axis == 1 ? a.y : a.z); }

V3 toV3(Float3 p) { return {p.x, p.y, p.z}; }

V3 toV3(const std::array<double, 3>& p) { return {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])}; }

// Mixes the bits of a number, so near numbers give far apart ones.
std::uint32_t mixed(std::uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

// A number from 0 up to but not including 1.
float fraction(std::uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }

// The spread numbers of one sample of a pixel. Each pair covers the unit square evenly over the samples of the pixel, and
// every pixel and pair has a pattern of its own.
struct Spread {
    std::uint32_t pixel = 0;
    std::uint32_t sample = 0;

    std::array<float, 2> pair(std::uint32_t number) const {
        const std::uint32_t h = mixed(pixel ^ mixed(number * 0x9e3779b9u + 1u));
        const std::uint32_t at = ((sample * ((h >> 16) | 1u)) ^ h) & (kSamples - 1u);
        std::uint32_t reversed = 0;
        for (std::uint32_t bit = 1u; bit < kSamples; bit <<= 1) reversed = (reversed << 1) | ((at & bit) != 0u ? 1u : 0u);
        const float x = (static_cast<float>(at) + fraction(mixed(h + 1u))) / static_cast<float>(kSamples);
        const float y = (static_cast<float>(reversed) + fraction(mixed(h + 2u))) / static_cast<float>(kSamples);
        return {std::min(x, 0.999999f), std::min(y, 0.999999f)};
    }

    std::uint32_t seed(std::uint32_t number) const { return mixed(pixel + mixed(sample * 0x85ebca6bu + number * 0xc2b2ae35u)); }
};

struct Box {
    V3 lo{1e30f, 1e30f, 1e30f};
    V3 hi{-1e30f, -1e30f, -1e30f};

    void add(V3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }

    void add(const Box& b) {
        lo = {std::min(lo.x, b.lo.x), std::min(lo.y, b.lo.y), std::min(lo.z, b.lo.z)};
        hi = {std::max(hi.x, b.hi.x), std::max(hi.y, b.hi.y), std::max(hi.z, b.hi.z)};
    }

    V3 centre() const { return (lo + hi) * 0.5f; }

    float area() const {
        const V3 d = hi - lo;
        return d.x < 0.0f ? 0.0f : 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
    }
};

// A bounding volume tree over a list of boxes. A node with a count holds that many items of order from first on; one
// without has its two halves at first and first + 1.
struct Tree {
    struct Node {
        Box box;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };
    std::vector<Node> nodes;
    std::vector<std::uint32_t> order;
};

// Splits the items from begin to end under a node, and the halves in turn.
void splitNode(Tree& tree, const std::vector<Box>& boxes, std::uint32_t index, std::uint32_t begin, std::uint32_t end, int depth) {
    Box box;
    Box centres;
    for (std::uint32_t i = begin; i < end; ++i) {
        box.add(boxes[tree.order[i]]);
        centres.add(boxes[tree.order[i]].centre());
    }
    tree.nodes[index].box = box;
    const std::uint32_t count = end - begin;
    const V3 size = centres.hi - centres.lo;
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
    const float extent = axisOf(size, axis);
    if (count <= kLeafSize || extent < 1e-9f) {
        tree.nodes[index].first = begin;
        tree.nodes[index].count = count;
        return;
    }
    const float start = axisOf(centres.lo, axis);
    const float scale = static_cast<float>(kBins) / extent;
    const auto binOf = [&](std::uint32_t item) {
        return std::clamp(static_cast<int>((axisOf(boxes[item].centre(), axis) - start) * scale), 0, kBins - 1);
    };
    const auto from = tree.order.begin();
    std::uint32_t middle = begin;
    // The cut that leaves the least surface to visit. A tree that grows too deep is halved by count instead.
    if (depth < 48) {
        Box binBox[kBins];
        std::uint32_t binCount[kBins] = {};
        for (std::uint32_t i = begin; i < end; ++i) {
            const int b = binOf(tree.order[i]);
            binBox[b].add(boxes[tree.order[i]]);
            ++binCount[b];
        }
        float leftCost[kBins] = {};
        Box left;
        std::uint32_t leftCount = 0;
        for (int b = 0; b < kBins; ++b) {
            left.add(binBox[b]);
            leftCount += binCount[b];
            leftCost[b] = left.area() * static_cast<float>(leftCount);
        }
        float best = std::numeric_limits<float>::max();
        int cut = 0;
        Box right;
        std::uint32_t rightCount = 0;
        for (int b = kBins - 1; b >= 1; --b) {
            right.add(binBox[b]);
            rightCount += binCount[b];
            const float cost = leftCost[b - 1] + right.area() * static_cast<float>(rightCount);
            if (rightCount > 0 && rightCount < count && cost < best) {
                best = cost;
                cut = b;
            }
        }
        if (cut > 0) {
            middle = static_cast<std::uint32_t>(std::partition(from + begin, from + end, [&](std::uint32_t item) { return binOf(item) < cut; }) - from);
        }
    }
    if (middle == begin || middle == end) {
        middle = begin + count / 2;
        std::nth_element(from + begin, from + middle, from + end, [&](std::uint32_t a, std::uint32_t b) {
            return axisOf(boxes[a].centre(), axis) < axisOf(boxes[b].centre(), axis);
        });
    }
    const std::uint32_t half = static_cast<std::uint32_t>(tree.nodes.size());
    tree.nodes.emplace_back();
    tree.nodes.emplace_back();
    tree.nodes[index].first = half;
    tree.nodes[index].count = 0;
    splitNode(tree, boxes, half, begin, middle, depth + 1);
    splitNode(tree, boxes, half + 1, middle, end, depth + 1);
}

Tree makeTree(const std::vector<Box>& boxes) {
    Tree tree;
    if (boxes.empty()) return tree;
    tree.order.resize(boxes.size());
    for (std::size_t i = 0; i < boxes.size(); ++i) tree.order[i] = static_cast<std::uint32_t>(i);
    tree.nodes.reserve(boxes.size());
    tree.nodes.emplace_back();
    splitNode(tree, boxes, 0, 0, static_cast<std::uint32_t>(boxes.size()), 0);
    return tree;
}

// Calls leaf(item) for the items whose box the ray may meet before tmax, the near ones first. leaf may bring tmax nearer
// and ends the walk by returning true.
template <typename Leaf>
void walk(const Tree& tree, V3 origin, V3 direction, const float& tmax, Leaf&& leaf) {
    if (tree.nodes.empty()) return;
    const auto inverse = [](float d) { return 1.0f / (std::abs(d) > 1e-20f ? d : 1e-20f); };
    const V3 inv{inverse(direction.x), inverse(direction.y), inverse(direction.z)};
    constexpr float kMiss = std::numeric_limits<float>::infinity();
    const auto enter = [&](std::uint32_t index) {
        const Box& box = tree.nodes[index].box;
        float t0 = 0.0f;
        float t1 = tmax;
        for (int a = 0; a < 3; ++a) {
            float first = (axisOf(box.lo, a) - axisOf(origin, a)) * axisOf(inv, a);
            float last = (axisOf(box.hi, a) - axisOf(origin, a)) * axisOf(inv, a);
            if (first > last) std::swap(first, last);
            t0 = std::max(t0, first);
            t1 = std::min(t1, last * 1.000001f);
        }
        return t0 <= t1 ? t0 : kMiss;
    };
    struct Item {
        std::uint32_t node;
        float t;
    };
    Item stack[128];
    int waiting = 0;
    if (const float t = enter(0); t != kMiss) stack[waiting++] = Item{0u, t};
    while (waiting > 0) {
        const Item item = stack[--waiting];
        if (item.t > tmax) continue;
        const Tree::Node& node = tree.nodes[item.node];
        if (node.count > 0) {
            for (std::uint32_t k = node.first; k < node.first + node.count; ++k) {
                if (leaf(tree.order[k])) return;
            }
            continue;
        }
        Item halves[2] = {Item{node.first, enter(node.first)}, Item{node.first + 1u, enter(node.first + 1u)}};
        if (halves[0].t < halves[1].t) std::swap(halves[0], halves[1]);
        for (const Item& half : halves) {
            if (half.t != kMiss) stack[waiting++] = half;
        }
    }
}

// A picture of a material, read when a ray first needs it and kept no finer than the room pictures can show, since the
// full size pictures of a building would not fit in memory together.
class Map {
public:
    Map(std::filesystem::path file, bool srgb, float texels) : file_(std::move(file)), srgb_(srgb), texels_(texels) {}

    // Red, green, blue and alpha at (u, v), repeating, v down as glTF. footprint is the part of the picture one pixel
    // of the room picture covers. A picture that cannot be read is white.
    std::array<float, 4> sample(float u, float v, float footprint) {
        std::call_once(once_, [&] { load(); });
        if (levels_.empty() || !std::isfinite(u) || !std::isfinite(v)) return {1.0f, 1.0f, 1.0f, 1.0f};
        const float wide = footprint * static_cast<float>(levels_.front().cols);
        const int last = static_cast<int>(levels_.size()) - 1;
        const int level = wide > 1.0f ? std::min(static_cast<int>(std::lround(std::log2(wide))), last) : 0;
        const cv::Mat& image = levels_[static_cast<std::size_t>(level)];
        const float x = (u - std::floor(u)) * static_cast<float>(image.cols) - 0.5f;
        const float y = (v - std::floor(v)) * static_cast<float>(image.rows) - 0.5f;
        const float fx = std::floor(x);
        const float fy = std::floor(y);
        const float tx = x - fx;
        const float ty = y - fy;
        const auto wrap = [](int i, int n) { return ((i % n) + n) % n; };
        const int x0 = wrap(static_cast<int>(fx), image.cols);
        const int x1 = wrap(static_cast<int>(fx) + 1, image.cols);
        const int y0 = wrap(static_cast<int>(fy), image.rows);
        const int y1 = wrap(static_cast<int>(fy) + 1, image.rows);
        const std::array<float, 4> a = texel(image, x0, y0);
        const std::array<float, 4> b = texel(image, x1, y0);
        const std::array<float, 4> c = texel(image, x0, y1);
        const std::array<float, 4> d = texel(image, x1, y1);
        std::array<float, 4> out{};
        for (std::size_t k = 0; k < 4; ++k) {
            const float upper = a[k] + (b[k] - a[k]) * tx;
            const float lower = c[k] + (d[k] - c[k]) * tx;
            out[k] = upper + (lower - upper) * ty;
        }
        return out;
    }

private:
    std::array<float, 4> texel(const cv::Mat& image, int x, int y) const {
        const std::uint8_t* p = image.ptr<std::uint8_t>(y) + 4 * x;
        const auto part = [](std::uint8_t value) { return static_cast<float>(value) / 255.0f; };
        if (srgb_) return {nativefar::decodeSrgb(p[2]), nativefar::decodeSrgb(p[1]), nativefar::decodeSrgb(p[0]), part(p[3])};
        return {part(p[2]), part(p[1]), part(p[0]), part(p[3])};
    }

    // At most four pictures are opened at once, since they may be large. The scaling may use other cores, but never picks
    // up another piece of the render while it waits, which could need this same picture.
    void load() {
        static std::counting_semaphore<4> gate(4);
        gate.acquire();
        tbb::this_task_arena::isolate([&] {
            try {
                read();
            } catch (const std::exception&) {
                levels_.clear();
            }
        });
        gate.release();
    }

    void read() {
        std::ifstream in(file_, std::ios::binary);
        if (!in) return;
        std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.empty()) return;
        cv::Mat image = cv::imdecode(cv::Mat(1, static_cast<int>(bytes.size()), CV_8U, bytes.data()), cv::IMREAD_UNCHANGED);
        if (image.empty()) return;
        const double finer = static_cast<double>(std::min(image.cols, image.rows)) / std::max(static_cast<double>(texels_), 1.0);
        if (finer > 1.0) {
            cv::Mat shrunk;
            const cv::Size size(std::max(1, static_cast<int>(std::ceil(image.cols / finer))), std::max(1, static_cast<int>(std::ceil(image.rows / finer))));
            cv::resize(image, shrunk, size, 0.0, 0.0, cv::INTER_AREA);
            image = shrunk;
        }
        if (image.depth() == CV_16U) {
            image.convertTo(image, CV_8U, 1.0 / 257.0);
        } else if (image.depth() != CV_8U) {
            image.convertTo(image, CV_8U, 255.0);
        }
        cv::Mat base;
        if (image.channels() == 1) {
            cv::cvtColor(image, base, cv::COLOR_GRAY2BGRA);
        } else if (image.channels() == 3) {
            cv::cvtColor(image, base, cv::COLOR_BGR2BGRA);
        } else if (image.channels() == 4) {
            base = image;
        } else {
            return;
        }
        levels_.push_back(base);
        while (std::min(levels_.back().cols, levels_.back().rows) > 1) {
            const cv::Mat last = levels_.back();
            cv::Mat next;
            cv::resize(last, next, cv::Size(std::max(1, last.cols / 2), std::max(1, last.rows / 2)), 0.0, 0.0, cv::INTER_AREA);
            levels_.push_back(next);
        }
    }

    std::filesystem::path file_;
    bool srgb_ = false;
    float texels_ = 1024.0f;
    std::once_flag once_;
    std::vector<cv::Mat> levels_;
};

// How a material looks to the renderer. A map is its place in the list of maps, -1 for none.
struct Look {
    V3 colour{0.8f, 0.8f, 0.8f};
    float alpha = 1.0f;
    float rough = 0.5f;
    float metal = 0.0f;
    V3 emission;
    NativeAlpha mode = NativeAlpha::Opaque;
    float cutoff = 0.5f;
    bool through = false; // light and sight may pass
    int base = -1;
    int normal = -1;
    int roughMap = -1;
    int metalMap = -1;
    int pair = -1; // glTF metallic roughness, times the numbers
    int orm = -1;
    int opacity = -1;
    int transmission = -1;
    int emissionMap = -1;
    float density = 0.0f; // the fewest picture repeats per metre anything shows it at; 0 when nothing says
};

// One placement: its matrix and the way back as three rows of four numbers, and the look of each submesh.
struct Placed {
    std::uint32_t mesh = 0;
    std::array<float, 12> world{};
    std::array<float, 12> back{};
    std::vector<int> looks;
};

V3 movePoint(const std::array<float, 12>& m, V3 p) {
    return {m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7], m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
}

V3 turnBy(const std::array<float, 12>& m, V3 p) {
    return {m[0] * p.x + m[1] * p.y + m[2] * p.z, m[4] * p.x + m[5] * p.y + m[6] * p.z, m[8] * p.x + m[9] * p.y + m[10] * p.z};
}

// Turns a normal of a mesh to the world, from the way back of its placement.
V3 turnNormal(const std::array<float, 12>& back, V3 n) {
    return {back[0] * n.x + back[4] * n.y + back[8] * n.z, back[1] * n.x + back[5] * n.y + back[9] * n.z, back[2] * n.x + back[6] * n.y + back[10] * n.z};
}

// Fills the matrices of a placement. Returns how much it scales, or 0 when it flattens the mesh.
double fillMatrices(Placed& placed, const NativeMatrix& m) {
    const double a = m[0], b = m[4], c = m[8];
    const double d = m[1], e = m[5], f = m[9];
    const double g = m[2], h = m[6], i = m[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (std::abs(det) < 1e-12) return 0.0;
    const std::array<double, 9> inv{(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
                                    (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                                    (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
    for (std::size_t row = 0; row < 3; ++row) {
        double moved = 0.0;
        for (std::size_t column = 0; column < 3; ++column) {
            placed.world[row * 4 + column] = static_cast<float>(m[column * 4 + row]);
            placed.back[row * 4 + column] = static_cast<float>(inv[row * 3 + column]);
            moved -= inv[row * 3 + column] * m[12 + column];
        }
        placed.world[row * 4 + 3] = static_cast<float>(m[12 + row]);
        placed.back[row * 4 + 3] = static_cast<float>(moved);
    }
    return std::cbrt(std::abs(det));
}

// A lamp of the building, as bright as the build's own renders show it.
struct Lamp {
    AssemblyLightKind kind = AssemblyLightKind::Point;
    V3 at;
    V3 facing;
    V3 across;
    V3 up;
    V3 colour{1.0f, 1.0f, 1.0f};
    float watts = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float cosInner = 1.0f;
    float cosOuter = 0.0f;
    float size = 0.0f;
};

// The lights of one view.
struct Stage {
    V3 forward;
    V3 right;
    V3 fill; // the middle of the light at the window
    float fillWidth = 0.0f;
    float fillHeight = 0.0f;
    float fillWatts = 0.0f;
    V3 top; // the lamp under the ceiling
    float topWatts = 0.0f;
    std::vector<Lamp> lamps;
};

// The light one source would give a surface with nothing in the way, where it is and how far.
struct Given {
    V3 light;
    V3 to;
    float reach = 0.0f;
};

struct Hit {
    float t = 0.0f;
    int placed = -1; // -1 when the ray met nothing
    std::uint32_t tri = 0;
    float u = 0.0f;
    float v = 0.0f;
};

struct Surface {
    V3 at;
    V3 flat;   // the triangle's normal, toward the ray
    V3 normal; // smooth, with the normal map
    V3 colour;
    float rough = 0.5f;
    float metal = 0.0f;
    V3 emission;
};

// Two directions square to a normal and to each other.
void frameOf(V3 n, V3& a, V3& b) {
    a = unit(cross(std::abs(n.z) < 0.9f ? V3{0.0f, 0.0f, 1.0f} : V3{1.0f, 0.0f, 0.0f}, n));
    b = cross(n, a);
}

// The AgX view as Blender shows it with no look: bright light rolls off softly in place of burning out. Takes linear light
// and gives what the screen shows. The matrices and the curve are the published fit of AgX by Benjamin Wrensch.
V3 agx(V3 c) {
    const V3 in{std::max(c.x, 0.0f), std::max(c.y, 0.0f), std::max(c.z, 0.0f)};
    const V3 inset{0.842479062f * in.x + 0.0784336f * in.y + 0.0792237451f * in.z, 0.0423282422f * in.x + 0.878468636f * in.y + 0.0791661275f * in.z,
                   0.0423756549f * in.x + 0.0784336f * in.y + 0.879142974f * in.z};
    const auto curve = [](float v) {
        constexpr float kLow = -12.47393f;
        constexpr float kHigh = 4.026069f;
        const float x = (std::clamp(std::log2(std::max(v, 1e-10f)), kLow, kHigh) - kLow) / (kHigh - kLow);
        const float x2 = x * x;
        const float x4 = x2 * x2;
        return 15.5f * x4 * x2 - 40.14f * x4 * x + 31.96f * x4 - 6.868f * x2 * x + 0.4298f * x2 + 0.1191f * x - 0.00232f;
    };
    const V3 s{curve(inset.x), curve(inset.y), curve(inset.z)};
    const V3 out{1.196879005f * s.x - 0.0980208811f * s.y - 0.0990297441f * s.z, -0.0528968518f * s.x + 1.15190313f * s.y - 0.0989611768f * s.z,
                 -0.0529716355f * s.x - 0.0980434501f * s.y + 1.151073673f * s.z};
    return {std::clamp(out.x, 0.0f, 1.0f), std::clamp(out.y, 0.0f, 1.0f), std::clamp(out.z, 0.0f, 1.0f)};
}

}

struct RoomRenderer::Impl {
    struct MeshTree {
        std::once_flag once;
        Tree tree;
    };

    const NativeScene& scene;
    float pixel = 0.0f;
    std::vector<Look> looks;
    std::vector<std::unique_ptr<Map>> maps;
    std::vector<Placed> placed;
    std::unique_ptr<MeshTree[]> trees; // one for each mesh, made when a ray first comes near
    Tree top;
    std::vector<Lamp> lamps;
    V3 toSun;
    float sun = 0.0f;
    V3 skyTop{0.05f, 0.05f, 0.05f};
    V3 skyHorizon{0.05f, 0.05f, 0.05f};

    Impl(const NativeScene& source, double finest) : scene(source), pixel(static_cast<float>(finest)), trees(new MeshTree[source.meshes.size()]) {
        makeLooks();
        place();
        openMaps();
        findLights();
    }

    // The numbers of every material, and one plain grey look at the end for a slot without a material.
    void makeLooks() {
        for (const NativeMaterial& m : scene.materials) {
            const auto shows = [&](std::string_view role) {
                return std::any_of(m.textures.begin(), m.textures.end(), [&](const LibraryTexture& t) { return t.role == role; });
            };
            Look look;
            look.colour = {m.baseColour[0], m.baseColour[1], m.baseColour[2]};
            look.alpha = m.baseColour[3];
            look.rough = m.roughness;
            look.metal = m.metallic;
            look.mode = m.alpha;
            look.cutoff = m.alphaCutoff;
            V3 glow{m.emission[0], m.emission[1], m.emission[2]};
            if (shows("emission") && luminance(glow) <= 0.0f) glow = {1.0f, 1.0f, 1.0f};
            look.emission = glow * m.emissionStrength;
            if (m.emissionStrength <= 0.0f && (m.surface == "Light_Strip" || m.surface == "Light_Bulb")) look.emission = look.colour * kGlowLook;
            look.through = m.alpha != NativeAlpha::Opaque || shows("transmission");
            looks.push_back(look);
        }
        looks.push_back(Look{});
    }

    // How often the picture of each submesh repeats per metre, in the mesh's own frame. 0 when it has no usable UVs.
    static std::vector<double> repeatsOf(const NativeMesh& mesh) {
        std::vector<double> out(mesh.submeshes.size(), 0.0);
        if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) return out;
        for (std::size_t j = 0; j < out.size(); ++j) {
            double shown = 0.0;
            double used = 0.0;
            const NativeSubmesh& sub = mesh.submeshes[j];
            for (std::uint32_t i = sub.firstIndex; i + 2 < sub.firstIndex + sub.indexCount; i += 3) {
                const std::uint32_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
                const V3 p = toV3(mesh.positions[a]);
                shown += lengthOf(cross(toV3(mesh.positions[b]) - p, toV3(mesh.positions[c]) - p));
                const Float2 ua = mesh.uvs[0][a], ub = mesh.uvs[0][b], uc = mesh.uvs[0][c];
                const double area = std::abs(static_cast<double>(ub.x - ua.x) * (uc.y - ua.y) - static_cast<double>(uc.x - ua.x) * (ub.y - ua.y));
                if (std::isfinite(area)) used += area;
            }
            if (shown > 0.0 && used > 0.0) out[j] = std::sqrt(used / shown);
        }
        return out;
    }

    // Puts every object of the building in place and learns how finely each material is shown.
    void place() {
        std::map<std::string, int> byKey;
        std::map<std::string, int> bySlot;
        for (std::size_t i = 0; i < scene.materials.size(); ++i) {
            byKey.emplace(scene.materials[i].key, static_cast<int>(i));
            bySlot.emplace(scene.materials[i].slot, static_cast<int>(i));
        }
        const int plain = static_cast<int>(looks.size()) - 1;
        std::vector<std::vector<double>> repeats(scene.meshes.size());
        tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t k) { repeats[k] = repeatsOf(scene.meshes[k]); });

        std::vector<Box> boxes;
        for (const NativeInstance& instance : scene.instances) {
            if (instance.mesh >= scene.meshes.size() || instance.kind == "collision" || instance.kind == "far" || instance.minDistance > 0.0) continue;
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            if (mesh.indices.size() < 3) continue;
            Placed one;
            one.mesh = static_cast<std::uint32_t>(instance.mesh);
            const double scale = fillMatrices(one, instance.transform);
            if (scale <= 0.0) continue;
            for (std::size_t j = 0; j < mesh.submeshes.size(); ++j) {
                int look = plain;
                const auto own = j < instance.materials.size() ? byKey.find(instance.materials[j]) : byKey.end();
                if (own != byKey.end()) {
                    look = own->second;
                } else if (const auto found = bySlot.find(mesh.submeshes[j].slot); found != bySlot.end()) {
                    look = found->second;
                }
                one.looks.push_back(look);
                const float density = static_cast<float>(repeats[instance.mesh][j] / scale);
                float& least = looks[static_cast<std::size_t>(look)].density;
                if (density > 0.0f && (least <= 0.0f || density < least)) least = density;
            }
            Box local;
            for (const Float3& p : mesh.positions) local.add(toV3(p));
            Box box;
            for (int c = 0; c < 8; ++c) {
                const V3 corner{(c & 1) != 0 ? local.hi.x : local.lo.x, (c & 2) != 0 ? local.hi.y : local.lo.y, (c & 4) != 0 ? local.hi.z : local.lo.z};
                box.add(movePoint(one.world, corner));
            }
            boxes.push_back(box);
            placed.push_back(std::move(one));
        }
        top = makeTree(boxes);
    }

    // The map of a look a texture role fills, or null for a role the pictures do not show.
    static int* mapFor(Look& look, const std::string& role) {
        if (role == "base_color") return &look.base;
        if (role == "normal") return &look.normal;
        if (role == "roughness") return &look.roughMap;
        if (role == "metallic") return &look.metalMap;
        if (role == "metallic_roughness") return &look.pair;
        if (role == "orm") return &look.orm;
        if (role == "opacity") return &look.opacity;
        if (role == "transmission") return &look.transmission;
        if (role == "emission") return &look.emissionMap;
        return nullptr;
    }

    // Lists each picture once, as fine as any material shows it: two of its dots for each pixel.
    void openMaps() {
        struct Want {
            std::filesystem::path file;
            bool srgb = false;
            float texels = 0.0f;
        };
        std::vector<Want> wants;
        std::map<std::pair<std::string, bool>, int> known;
        for (std::size_t i = 0; i < scene.materials.size(); ++i) {
            Look& look = looks[i];
            const float texels = look.density > 0.0f ? std::clamp(2.0f / (look.density * std::max(pixel, 1e-4f)), 16.0f, 16384.0f) : 1024.0f;
            for (const LibraryTexture& t : scene.materials[i].textures) {
                int* target = mapFor(look, t.role);
                if (target == nullptr || t.file.empty()) continue;
                const bool srgb = t.role == "base_color" || t.role == "emission";
                const auto found = known.emplace(std::make_pair(t.file.generic_string(), srgb), static_cast<int>(wants.size()));
                if (found.second) wants.push_back(Want{t.file, srgb, texels});
                Want& want = wants[static_cast<std::size_t>(found.first->second)];
                want.texels = std::max(want.texels, texels);
                *target = found.first->second;
            }
        }
        for (const Want& want : wants) maps.push_back(std::make_unique<Map>(want.file, want.srgb, want.texels));
    }

    // The lamps, the sun and the sky of the building. A lamp shines along its own X axis; Y and Z are its width and height.
    void findLights() {
        for (const AssemblyComponent& c : scene.others) {
            if (c.kind != AssemblyComponentKind::Light || c.intensityLm <= 0.0) continue;
            const NativeMatrix m = nativeMatrix(c.transform);
            const auto column = [&](std::size_t k) {
                return V3{static_cast<float>(m[k * 4]), static_cast<float>(m[k * 4 + 1]), static_cast<float>(m[k * 4 + 2])};
            };
            Lamp lamp;
            lamp.kind = c.light;
            lamp.at = column(3);
            lamp.facing = unit(column(0));
            lamp.across = unit(column(1));
            lamp.up = unit(column(2));
            lamp.colour = toV3(c.color);
            lamp.watts = static_cast<float>(blenderWatts(c.intensityLm));
            lamp.width = static_cast<float>(c.rectSize[0]);
            lamp.height = static_cast<float>(c.rectSize[1]);
            lamp.cosInner = std::cos(static_cast<float>(c.coneAngles[0]) * kPi / 180.0f);
            lamp.cosOuter = std::cos(static_cast<float>(c.coneAngles[1]) * kPi / 180.0f);
            lamp.size = static_cast<float>(std::max(c.sourceRadius, 0.05));
            lamps.push_back(lamp);
        }
        if (!scene.lighting) return;
        if (scene.lighting->sun && scene.lighting->sun->direction[2] < 0.0) {
            toSun = unit(toV3(scene.lighting->sun->direction)) * -1.0f;
            sun = static_cast<float>(scene.lighting->sun->energy);
        }
        if (scene.lighting->sky) {
            const float strength = static_cast<float>(scene.lighting->sky->strength);
            skyTop = toV3(scene.lighting->sky->topColour) * strength;
            skyHorizon = toV3(scene.lighting->sky->horizonColour) * strength;
        }
    }

    // The colour of the sky, as the build makes it: the horizon's at and below the horizon, the top's well above it.
    V3 sky(V3 direction) const {
        const float t = std::clamp(direction.z / 0.6f, 0.0f, 1.0f);
        return skyHorizon * (1.0f - t) + skyTop * t;
    }

    const Tree& treeOf(std::uint32_t index) const {
        MeshTree& made = trees[index];
        std::call_once(made.once, [&] {
            const NativeMesh& mesh = scene.meshes[index];
            std::vector<Box> boxes(mesh.indices.size() / 3);
            for (std::size_t t = 0; t < boxes.size(); ++t) {
                for (std::size_t k = 0; k < 3; ++k) boxes[t].add(toV3(mesh.positions[mesh.indices[t * 3 + k]]));
            }
            made.tree = makeTree(boxes);
        });
        return made.tree;
    }

    const Look& lookOf(const Placed& one, const NativeMesh& mesh, std::uint32_t tri) const {
        const auto after = std::upper_bound(mesh.submeshes.begin(), mesh.submeshes.end(), tri * 3u,
                                            [](std::uint32_t value, const NativeSubmesh& sub) { return value < sub.firstIndex; });
        const std::size_t sub = after == mesh.submeshes.begin() ? 0 : static_cast<std::size_t>(after - mesh.submeshes.begin()) - 1;
        return sub < one.looks.size() ? looks[static_cast<std::size_t>(one.looks[sub])] : looks.back();
    }

    std::array<float, 4> read(int map, Float2 uv, float footprint) const { return maps[static_cast<std::size_t>(map)]->sample(uv.x, uv.y, footprint); }

    static bool hasUv(const NativeMesh& mesh) { return !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size(); }

    static Float2 uvAt(const NativeMesh& mesh, std::uint32_t tri, float u, float v) {
        if (!hasUv(mesh)) return {};
        const Float2 a = mesh.uvs[0][mesh.indices[tri * 3]];
        const Float2 b = mesh.uvs[0][mesh.indices[tri * 3 + 1]];
        const Float2 c = mesh.uvs[0][mesh.indices[tri * 3 + 2]];
        const float w = 1.0f - u - v;
        return {w * a.x + u * b.x + v * c.x, w * a.y + u * b.y + v * c.y};
    }

    // Says a ray goes on through a see-through surface at a place: a hole of a cut-out, or by chance as often as the
    // surface lets light through.
    bool passes(const Look& look, Float2 uv, std::uint32_t seed) const {
        float opacity = look.alpha;
        if (look.mode != NativeAlpha::Opaque) {
            if (look.opacity >= 0) opacity *= read(look.opacity, uv, 0.0f)[0];
            else if (look.base >= 0) opacity *= read(look.base, uv, 0.0f)[3];
        }
        if (look.mode == NativeAlpha::Mask) return opacity < look.cutoff;
        if (look.transmission >= 0) opacity *= 1.0f - 0.9f * read(look.transmission, uv, 0.0f)[0];
        return fraction(seed) >= opacity;
    }

    // The nearest thing a ray meets within tmax, or with any the first one found.
    Hit trace(V3 origin, V3 direction, float tmax, std::uint32_t seed, bool any) const {
        Hit hit;
        hit.t = tmax;
        walk(top, origin, direction, hit.t, [&](std::uint32_t index) {
            const Placed& one = placed[index];
            const NativeMesh& mesh = scene.meshes[one.mesh];
            const V3 o = movePoint(one.back, origin);
            const V3 d = turnBy(one.back, direction);
            bool done = false;
            walk(treeOf(one.mesh), o, d, hit.t, [&](std::uint32_t tri) {
                const V3 p0 = toV3(mesh.positions[mesh.indices[tri * 3]]);
                const V3 e1 = toV3(mesh.positions[mesh.indices[tri * 3 + 1]]) - p0;
                const V3 e2 = toV3(mesh.positions[mesh.indices[tri * 3 + 2]]) - p0;
                const V3 p = cross(d, e2);
                const float det = dot(e1, p);
                if (std::abs(det) < 1e-16f) return false;
                const float inv = 1.0f / det;
                const V3 s = o - p0;
                const float u = dot(s, p) * inv;
                if (!(u >= 0.0f && u <= 1.0f)) return false;
                const V3 q = cross(s, e1);
                const float v = dot(d, q) * inv;
                if (!(v >= 0.0f && u + v <= 1.0f)) return false;
                const float t = dot(e2, q) * inv;
                if (!(t > 0.0f && t < hit.t)) return false;
                const Look& look = lookOf(one, mesh, tri);
                if (look.through && passes(look, uvAt(mesh, tri, u, v), mixed(seed ^ mixed(tri + index * 0x9e3779b9u)))) return false;
                hit.t = t;
                hit.placed = static_cast<int>(index);
                hit.tri = tri;
                hit.u = u;
                hit.v = v;
                done = any;
                return any;
            });
            return done;
        });
        return hit;
    }

    // What a ray met. shown is the size in metres one pixel covers there. With detail it has the roughness, metal and
    // normal maps too.
    Surface surfaceAt(const Hit& hit, V3 origin, V3 direction, float shown, bool detail) const {
        const Placed& one = placed[static_cast<std::size_t>(hit.placed)];
        const NativeMesh& mesh = scene.meshes[one.mesh];
        const Look& look = lookOf(one, mesh, hit.tri);
        const std::uint32_t c0 = mesh.indices[hit.tri * 3];
        const std::uint32_t c1 = mesh.indices[hit.tri * 3 + 1];
        const std::uint32_t c2 = mesh.indices[hit.tri * 3 + 2];
        const V3 p0 = movePoint(one.world, toV3(mesh.positions[c0]));
        const V3 e1 = movePoint(one.world, toV3(mesh.positions[c1])) - p0;
        const V3 e2 = movePoint(one.world, toV3(mesh.positions[c2])) - p0;
        Surface s;
        s.at = origin + direction * hit.t;
        s.flat = unit(cross(e1, e2));
        if (dot(s.flat, direction) > 0.0f) s.flat = s.flat * -1.0f;
        s.normal = s.flat;
        if (mesh.normals.size() == mesh.positions.size()) {
            const float w = 1.0f - hit.u - hit.v;
            V3 smooth = unit(turnNormal(one.back, toV3(mesh.normals[c0]) * w + toV3(mesh.normals[c1]) * hit.u + toV3(mesh.normals[c2]) * hit.v));
            if (dot(smooth, s.flat) < 0.0f) smooth = smooth * -1.0f;
            if (dot(smooth, s.flat) > 0.05f) s.normal = smooth;
        }
        const Float2 uv = uvAt(mesh, hit.tri, hit.u, hit.v);
        const float footprint = shown * look.density;
        const auto colourOf = [&](int map) {
            const std::array<float, 4> c = read(map, uv, footprint);
            return V3{c[0], c[1], c[2]};
        };
        s.colour = look.base >= 0 ? look.colour * colourOf(look.base) : look.colour;
        s.emission = look.emissionMap >= 0 ? look.emission * colourOf(look.emissionMap) : look.emission;
        s.rough = look.rough;
        s.metal = look.metal;
        if (!detail) return s;
        if (look.orm >= 0) {
            const V3 packed = colourOf(look.orm);
            s.rough = packed.y;
            s.metal = packed.z;
        } else if (look.pair >= 0) {
            const V3 packed = colourOf(look.pair);
            s.rough *= packed.y;
            s.metal *= packed.z;
        }
        if (look.roughMap >= 0) s.rough = colourOf(look.roughMap).x;
        if (look.metalMap >= 0) s.metal = colourOf(look.metalMap).x;
        if (look.normal < 0 || !hasUv(mesh)) return s;
        const Float2 a = mesh.uvs[0][c0], b = mesh.uvs[0][c1], c = mesh.uvs[0][c2];
        const float du1 = b.x - a.x, dv1 = b.y - a.y, du2 = c.x - a.x, dv2 = c.y - a.y;
        const float det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) <= 1e-12f) return s;
        // Green points up the picture, against v, which runs down.
        V3 across = (e1 * dv2 - e2 * dv1) * (1.0f / det);
        V3 up = (e1 * du2 - e2 * du1) * (1.0f / det);
        across = unit(across - s.normal * dot(across, s.normal));
        up = unit(up - s.normal * dot(up, s.normal));
        const V3 n = colourOf(look.normal);
        const V3 bent = unit(across * (n.x * 2.0f - 1.0f) + up * (n.y * 2.0f - 1.0f) + s.normal * std::max(n.z * 2.0f - 1.0f, 0.05f));
        if (dot(bent, s.flat) > 0.02f) s.normal = bent;
        return s;
    }

    // The light at the window, as it reaches a place.
    static Given windowLight(V3 at, V3 normal, const Stage& stage, const std::array<float, 2>& r) {
        const V3 source = stage.fill + stage.right * ((r[0] - 0.5f) * stage.fillWidth) + V3{0.0f, 0.0f, (r[1] - 0.5f) * stage.fillHeight};
        const V3 to = source - at;
        const float away = lengthOf(to);
        const V3 way = unit(to);
        const float facing = dot(normal, way);
        const float leaving = -dot(stage.forward, way);
        if (facing <= 0.0f || leaving <= 0.0f) return {};
        const float e = stage.fillWatts / kPi * facing * leaving / std::max(away * away, 0.04f);
        return Given{V3{e, e, e}, way, away - 0.01f};
    }

    // The lamp under the ceiling. It is soft: a place on the lower half of a ball, since the upper half may stand in the
    // ceiling.
    static Given ceilingLight(V3 at, V3 normal, const Stage& stage, const std::array<float, 2>& r) {
        const float round = std::sqrt(std::max(0.0f, 1.0f - r[0] * r[0]));
        const float turn = 2.0f * kPi * r[1];
        const V3 source = stage.top + V3{round * std::cos(turn), round * std::sin(turn), -r[0]} * kTopRadius;
        const V3 to = source - at;
        const float away = lengthOf(to);
        const V3 way = unit(to);
        const float facing = dot(normal, way);
        if (facing <= 0.0f) return {};
        const float e = stage.topWatts / (4.0f * kPi) * facing / std::max(away * away, kTopRadius * kTopRadius);
        return Given{V3{e, e, e}, way, away - 0.01f};
    }

    // One lamp of the building, picked as often as it matters at the place.
    static Given lampLight(V3 at, V3 normal, const Stage& stage, float pick, const std::array<float, 2>& r) {
        const auto worth = [&](const Lamp& lamp) {
            const V3 to = lamp.at - at;
            if (lamp.kind != AssemblyLightKind::Point && dot(lamp.facing, to) >= 0.0f) return 0.0f;
            return lamp.watts / std::max(dot(to, to), 0.25f);
        };
        float sum = 0.0f;
        for (const Lamp& lamp : stage.lamps) sum += worth(lamp);
        float left = pick * sum;
        for (const Lamp& lamp : stage.lamps) {
            const float share = worth(lamp);
            if (share <= 0.0f) continue;
            if (left >= share) {
                left -= share;
                continue;
            }
            V3 source = lamp.at;
            if (lamp.kind == AssemblyLightKind::Rect) {
                source = source + lamp.across * ((r[0] - 0.5f) * lamp.width) + lamp.up * ((r[1] - 0.5f) * lamp.height);
            }
            const V3 to = source - at;
            const float away = lengthOf(to);
            const V3 way = unit(to);
            const float facing = dot(normal, way);
            const float leaving = -dot(lamp.facing, way);
            float strength = lamp.watts / (4.0f * kPi);
            if (lamp.kind == AssemblyLightKind::Rect) {
                strength = lamp.watts / kPi * std::max(leaving, 0.0f);
            } else if (lamp.kind == AssemblyLightKind::Spot) {
                const float edge = std::clamp((leaving - lamp.cosOuter) / std::max(lamp.cosInner - lamp.cosOuter, 1e-4f), 0.0f, 1.0f);
                strength *= edge * edge * (3.0f - 2.0f * edge);
            }
            const float e = strength * facing / std::max(away * away, 0.01f) * (sum / share);
            if (e <= 0.0f) return {};
            return Given{lamp.colour * e, way, away - lamp.size};
        }
        return {};
    }

    // The light the window, the ceiling lamp, one lamp of the building and the sun would give a place. Uses four pairs of
    // numbers from number on.
    std::array<Given, 4> lightsAt(V3 at, V3 normal, const Stage& stage, const Spread& spread, std::uint32_t number) const {
        std::array<Given, 4> out;
        out[0] = windowLight(at, normal, stage, spread.pair(number));
        out[1] = ceilingLight(at, normal, stage, spread.pair(number + 1));
        if (!stage.lamps.empty()) out[2] = lampLight(at, normal, stage, spread.pair(number + 2)[0], spread.pair(number + 3));
        const float facing = sun > 0.0f ? dot(normal, toSun) : 0.0f;
        if (facing > 0.0f) out[3] = Given{V3{sun, sun, sun} * facing, toSun, kFar};
        return out;
    }

    // Says light reaches a place from a source.
    bool reaches(V3 from, const Given& given, std::uint32_t seed) const {
        return given.reach <= 0.0f || trace(from, given.to, given.reach, seed, true).placed < 0;
    }

    // The light that comes to a place from a direction: what is there, lit by one of the lights picked as often as it
    // matters. A mirror sees the light at the window itself.
    V3 incoming(V3 from, V3 direction, const Stage& stage, const Spread& spread, bool mirror) const {
        const Hit hit = trace(from, direction, kFar, spread.seed(20), false);
        const float along = dot(direction, stage.forward);
        if (mirror && along < -1e-4f) {
            const float t = dot(stage.fill - from, stage.forward) / along;
            const V3 off = from + direction * t - stage.fill;
            if (t > 0.0f && t < hit.t && std::abs(dot(off, stage.right)) < stage.fillWidth * 0.5f && std::abs(off.z) < stage.fillHeight * 0.5f) {
                const float glow = stage.fillWatts / (kPi * stage.fillWidth * stage.fillHeight);
                return {glow, glow, glow};
            }
        }
        if (hit.placed < 0) return sky(direction);
        const Surface s = surfaceAt(hit, from, direction, 0.05f, false);
        const std::array<Given, 4> given = lightsAt(s.at, s.normal, stage, spread, 10);
        float sum = 0.0f;
        for (const Given& g : given) sum += luminance(g.light);
        V3 light;
        float left = spread.pair(14)[0] * sum;
        for (const Given& g : given) {
            const float share = luminance(g.light);
            if (share <= 0.0f) continue;
            if (left >= share) {
                left -= share;
                continue;
            }
            if (reaches(s.at + s.flat * kLift, g, spread.seed(21))) light = g.light * (sum / share);
            break;
        }
        return s.emission + s.colour * light * (1.0f / kPi);
    }

    // The light one ray of the camera brings back. start is how far from the camera it begins and perMetre the size of a
    // pixel for each metre from the camera.
    V3 radiance(V3 origin, V3 direction, float tmax, float start, float perMetre, const Stage& stage, const Spread& spread) const {
        const Hit hit = trace(origin, direction, tmax, spread.seed(0), false);
        if (hit.placed < 0) return sky(direction);
        const Surface s = surfaceAt(hit, origin, direction, (start + hit.t) * perMetre, true);
        const V3 from = s.at + s.flat * kLift;
        const V3 matt = s.colour * (1.0f - s.metal);
        V3 light;
        const std::array<Given, 4> given = lightsAt(s.at, s.normal, stage, spread, 1);
        for (std::uint32_t k = 0; k < 4; ++k) {
            if (luminance(given[k].light) > 0.0f && reaches(from, given[k], spread.seed(1 + k))) light = light + given[k].light;
        }
        V3 out = s.emission + matt * light * (1.0f / kPi);

        // One more ray: a reflection for metal, and now and then for a smooth surface, else the light the room throws back.
        const float mirrored = s.metal > 0.5f ? 0.8f : (s.rough < 0.6f ? 0.25f : 0.0f);
        const std::array<float, 2> r = spread.pair(7);
        const float turn = 2.0f * kPi * r[1];
        V3 a;
        V3 b;
        frameOf(s.normal, a, b);
        if (spread.pair(6)[0] < mirrored) {
            const float alpha = std::max(s.rough * s.rough, 1e-3f);
            const float slope = alpha * std::sqrt(r[0] / (1.0f - r[0]));
            const V3 half = unit(s.normal + a * (slope * std::cos(turn)) + b * (slope * std::sin(turn)));
            const V3 way = unit(direction - half * (2.0f * dot(direction, half)));
            if (dot(way, s.flat) > 0.0f) {
                const float smooth = 1.0f - s.rough;
                const float edge = std::pow(std::clamp(1.0f - std::abs(dot(direction, half)), 0.0f, 1.0f), 5.0f) * smooth * smooth;
                const V3 base = V3{0.04f, 0.04f, 0.04f} * (1.0f - s.metal) + s.colour * s.metal;
                const V3 shine = base * (1.0f - edge) + V3{edge, edge, edge};
                out = out + shine * incoming(from, way, stage, spread, true) * (1.0f / mirrored);
            }
        } else {
            const float side = std::sqrt(r[0]);
            const V3 way = unit(a * (side * std::cos(turn)) + b * (side * std::sin(turn)) + s.normal * std::sqrt(1.0f - r[0]));
            if (dot(way, s.flat) > 0.0f) out = out + matt * incoming(from, way, stage, spread, false) * (1.0f / (1.0f - mirrored));
        }
        return {std::min(out.x, kBrightest), std::min(out.y, kBrightest), std::min(out.z, kBrightest)};
    }

    // The lights of a view: the one just inside the window wall, the one under the ceiling, and the building's lamps near.
    Stage stageOf(const RoomView& view) const {
        Stage stage;
        stage.forward = toV3(view.direction);
        stage.right = cross(stage.forward, V3{0.0f, 0.0f, 1.0f});
        const V3 camera = toV3(view.camera);
        stage.fill = camera + stage.forward * static_cast<float>(view.distance + 0.3);
        stage.fillWidth = static_cast<float>(std::max(0.5, view.width * 0.8));
        stage.fillHeight = static_cast<float>(std::max(0.5, view.height * 0.8));
        stage.fillWatts = static_cast<float>(kFillPower * view.width * view.height);
        const V3 middle = camera + stage.forward * static_cast<float>(view.distance + view.depth / 2.0);
        stage.top = middle + V3{0.0f, 0.0f, static_cast<float>(view.height / 2.0 - 0.3)};
        stage.topWatts = static_cast<float>(kTopPower * view.width * view.depth);
        for (const Lamp& lamp : lamps) {
            const V3 off = lamp.at - middle;
            const bool level = std::abs(off.z) <= view.height / 2.0 + 0.5;
            if (level && std::abs(dot(off, stage.right)) <= view.width / 2.0 + kLampReach &&
                std::abs(dot(off, stage.forward)) <= view.depth / 2.0 + kLampReach) {
                stage.lamps.push_back(lamp);
            }
        }
        return stage;
    }
};

RoomRenderer::RoomRenderer(const NativeScene& scene, double pixel) : impl_(std::make_unique<Impl>(scene, pixel)) {}

RoomRenderer::~RoomRenderer() = default;

Picture RoomRenderer::render(const RoomView& view, int cell, std::stop_token stop) const {
    Picture out;
    std::tie(out.width, out.height) = renderSize(view, cell);
    out.rgb.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 3, 0.0f);
    const Stage stage = impl_->stageOf(view);
    const V3 camera = toV3(view.camera);
    const float across = static_cast<float>(view.width / 2.0 / view.distance);
    const float tall = static_cast<float>(view.height / 2.0 / view.distance);
    const float perMetre = 2.0f * across / static_cast<float>(out.width);
    // The camera sees nothing up to just behind the window wall, so the wall it looks through is left out.
    const float begin = static_cast<float>(view.distance) + 0.01f;
    const float end = static_cast<float>(view.distance + view.depth * 2.0) + 10.0f;
    std::atomic<bool> stopped{false};
    tbb::parallel_for(tbb::blocked_range<int>(0, out.height, 4), [&](const tbb::blocked_range<int>& rows) {
        for (int y = rows.begin(); y < rows.end(); ++y) {
            if (stopped.load() || stop.stop_requested()) {
                stopped.store(true);
                return;
            }
            for (int x = 0; x < out.width; ++x) {
                V3 sum;
                Spread spread;
                spread.pixel = mixed(static_cast<std::uint32_t>(y) * 65536u + static_cast<std::uint32_t>(x));
                for (std::uint32_t s = 0; s < kSamples; ++s) {
                    spread.sample = s;
                    const std::array<float, 2> r = spread.pair(0);
                    const float right = ((static_cast<float>(x) + r[0]) / static_cast<float>(out.width) * 2.0f - 1.0f) * across;
                    const float up = (1.0f - (static_cast<float>(y) + r[1]) / static_cast<float>(out.height) * 2.0f) * tall;
                    const V3 ray = stage.forward + stage.right * right + V3{0.0f, 0.0f, up};
                    const float stretch = lengthOf(ray);
                    const V3 direction = ray * (1.0f / stretch);
                    sum = sum + impl_->radiance(camera + direction * (begin * stretch), direction, (end - begin) * stretch, begin * stretch,
                                                perMetre, stage, spread);
                }
                const V3 shown = agx(sum * (1.0f / static_cast<float>(kSamples)));
                float* p = &out.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)) * 3];
                p[0] = shown.x;
                p[1] = shown.y;
                p[2] = shown.z;
            }
        }
    });
    return stopped.load() ? Picture{} : out;
}

}
