#include "FarBake.h"

#include <plynth/core/ProjectFiles.h>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <xatlas.h>

#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_invoke.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

namespace plynth::nativefar {

namespace {

constexpr int kLeafSize = 4;
constexpr int kBins = 12;
constexpr int kMaxLevels = 14;
constexpr std::size_t kParallelBuild = 8192;
constexpr std::size_t kSharedTriangles = 1000;

double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 cross3(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 fromFloat3(Float3 f) { return {f.x, f.y, f.z}; }

struct SrgbTables {
    std::array<float, 256> decode;
    std::array<std::uint8_t, 4096> encode;
    SrgbTables() {
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            decode[static_cast<std::size_t>(i)] = static_cast<float>(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
        for (int i = 0; i < 4096; ++i) {
            const double l = i / 4095.0;
            const double s = l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1.0 / 2.4) - 0.055;
            encode[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(s * 255.0)), 0, 255));
        }
    }
};

const SrgbTables& tables() {
    static const SrgbTables t;
    return t;
}

// A picture of a material, decoded once and read at the mip level the footprint of a pixel asks for.
class Texture {
public:
    explicit Texture(std::filesystem::path file) : file_(std::move(file)) {}

    // Reads the colour at (u, v), glTF style (v down, repeating), linear, from the mip level.
    std::array<float, 3> sample(float u, float v, int level) {
        std::call_once(loaded_, [&] { load(); });
        if (!ok_) return {1.0f, 1.0f, 1.0f};
        level = std::clamp(level, 0, levels_ - 1);
        const cv::Mat& image = mip(level);
        const int w = image.cols;
        const int h = image.rows;
        const float x = u * static_cast<float>(w) - 0.5f;
        const float y = v * static_cast<float>(h) - 0.5f;
        const float fx = std::floor(x);
        const float fy = std::floor(y);
        const float tx = x - fx;
        const float ty = y - fy;
        const int x0 = wrap(static_cast<int>(fx), w);
        const int x1 = wrap(static_cast<int>(fx) + 1, w);
        const int y0 = wrap(static_cast<int>(fy), h);
        const int y1 = wrap(static_cast<int>(fy) + 1, h);
        const std::array<float, 3> a = texel(image, x0, y0);
        const std::array<float, 3> b = texel(image, x1, y0);
        const std::array<float, 3> c = texel(image, x0, y1);
        const std::array<float, 3> d = texel(image, x1, y1);
        std::array<float, 3> out{};
        for (std::size_t k = 0; k < 3; ++k) {
            const float top = a[k] + (b[k] - a[k]) * tx;
            const float bottom = c[k] + (d[k] - c[k]) * tx;
            out[k] = top + (bottom - top) * ty;
        }
        return out;
    }

    int width() {
        std::call_once(loaded_, [&] { load(); });
        return ok_ ? base_.cols : 1;
    }

    // Reads the picture now instead of at its first use.
    void ready() {
        std::call_once(loaded_, [&] { load(); });
    }

private:
    static int wrap(int i, int n) {
        i %= n;
        return i < 0 ? i + n : i;
    }

    static std::array<float, 3> texel(const cv::Mat& image, int x, int y) {
        const std::uint8_t* p = image.ptr<std::uint8_t>(y) + 3 * x;
        const SrgbTables& t = tables();
        return {t.decode[p[2]], t.decode[p[1]], t.decode[p[0]]};
    }

    void load() {
        std::ifstream in(file_, std::ios::binary);
        if (!in) return;
        in.seekg(0, std::ios::end);
        const std::streamoff length = in.tellg();
        if (length <= 0) return;
        std::vector<char> bytes(static_cast<std::size_t>(length));
        in.seekg(0);
        if (!in.read(bytes.data(), static_cast<std::streamsize>(length))) return;
        cv::Mat decoded = cv::imdecode(cv::Mat(1, static_cast<int>(bytes.size()), CV_8U, bytes.data()), cv::IMREAD_UNCHANGED);
        if (decoded.empty()) return;
        if (decoded.depth() == CV_16U) {
            decoded.convertTo(decoded, CV_8U, 1.0 / 257.0);
        } else if (decoded.depth() != CV_8U) {
            decoded.convertTo(decoded, CV_8U, 255.0);
        }
        if (decoded.channels() == 1) {
            cv::cvtColor(decoded, base_, cv::COLOR_GRAY2BGR);
        } else if (decoded.channels() == 4) {
            cv::cvtColor(decoded, base_, cv::COLOR_BGRA2BGR);
        } else {
            base_ = decoded;
        }
        int levels = 1;
        for (int s = std::min(base_.cols, base_.rows); s > 1 && levels < kMaxLevels; s /= 2) ++levels;
        levels_ = levels;
        ok_ = true;
    }

    const cv::Mat& mip(int level) {
        if (level == 0) return base_;
        std::call_once(once_[static_cast<std::size_t>(level)], [&] {
            cv::resize(base_, mips_[static_cast<std::size_t>(level)],
                       cv::Size(std::max(1, base_.cols >> level), std::max(1, base_.rows >> level)), 0.0, 0.0, cv::INTER_AREA);
        });
        return mips_[static_cast<std::size_t>(level)];
    }

    std::filesystem::path file_;
    std::once_flag loaded_;
    std::array<std::once_flag, kMaxLevels> once_;
    std::array<cv::Mat, kMaxLevels> mips_;
    cv::Mat base_;
    int levels_ = 1;
    bool ok_ = false;
};

// A bounding volume tree over the source triangles, built on all cores.
class Bvh {
public:
    struct Hit {
        float t = 0.0f;
        float u = 0.0f;
        float v = 0.0f;
        std::uint32_t tri = 0xffffffffu;
    };

    explicit Bvh(const std::vector<SourceTri>& sources) {
        const std::size_t n = sources.size();
        std::vector<Ref> refs(n);
        tbb::parallel_for(tbb::blocked_range<std::size_t>(0, n, 4096), [&](const tbb::blocked_range<std::size_t>& r) {
            for (std::size_t i = r.begin(); i < r.end(); ++i) {
                Ref& ref = refs[i];
                ref.id = static_cast<std::uint32_t>(i);
                const SourceTri& s = sources[i];
                for (int a = 0; a < 3; ++a) {
                    ref.lo[a] = std::min({at(s.p[0], a), at(s.p[1], a), at(s.p[2], a)});
                    ref.hi[a] = std::max({at(s.p[0], a), at(s.p[1], a), at(s.p[2], a)});
                    ref.c[a] = 0.5f * (ref.lo[a] + ref.hi[a]);
                }
            }
        });
        nodes_.resize(2 * n + 2);
        next_.store(1);
        if (n > 0) build(0, refs, 0, n);
        tris_.resize(n);
        tbb::parallel_for(tbb::blocked_range<std::size_t>(0, n, 4096), [&](const tbb::blocked_range<std::size_t>& r) {
            for (std::size_t i = r.begin(); i < r.end(); ++i) {
                const SourceTri& s = sources[refs[i].id];
                Tri& t = tris_[i];
                t.p0 = fromFloat3(s.p[0]);
                t.e1 = sub(fromFloat3(s.p[1]), t.p0);
                t.e2 = sub(fromFloat3(s.p[2]), t.p0);
                t.id = refs[i].id;
            }
        });
    }

    // The nearest triangle along the ray from origin in dir within tmax. Both faces count.
    Hit closest(V3 origin, V3 dir, float tmax) const {
        Hit hit;
        hit.t = tmax;
        walk(origin, dir, hit, [](const Hit&) { return false; });
        return hit;
    }

    // Whether the ray meets a triangle that blocks, asked by its number.
    template <typename Blocks>
    bool meets(V3 origin, V3 dir, float tmax, const Blocks& blocks) const {
        bool met = false;
        Hit hit;
        hit.t = tmax;
        const float whole = tmax;
        walk(origin, dir, hit, [&](Hit& found) {
            met = blocks(found.tri);
            if (!met) found.t = whole;
            return met;
        });
        return met;
    }

private:
    // Follows a ray through the tree, nearer and nearer, until done says to stop.
    template <typename Done>
    void walk(V3 origin, V3 dir, Hit& hit, const Done& done) const {
        if (tris_.empty()) return;
        const V3 inv{1.0f / (std::abs(dir.x) > 1e-20f ? dir.x : 1e-20f), 1.0f / (std::abs(dir.y) > 1e-20f ? dir.y : 1e-20f),
                     1.0f / (std::abs(dir.z) > 1e-20f ? dir.z : 1e-20f)};
        std::uint32_t stack[128];
        int top = 0;
        stack[top++] = 0;
        while (top > 0) {
            const Node& node = nodes_[stack[--top]];
            float t0 = 0.0f;
            float t1 = hit.t;
            const float o[3] = {origin.x, origin.y, origin.z};
            const float iv[3] = {inv.x, inv.y, inv.z};
            bool miss = false;
            for (int a = 0; a < 3; ++a) {
                float near = (node.lo[a] - o[a]) * iv[a];
                float far = (node.hi[a] - o[a]) * iv[a];
                if (near > far) std::swap(near, far);
                t0 = std::max(t0, near);
                t1 = std::min(t1, far);
                if (t0 > t1) {
                    miss = true;
                    break;
                }
            }
            if (miss) continue;
            if (node.count == 0) {
                stack[top++] = node.first + 1;
                stack[top++] = node.first;
                continue;
            }
            for (std::uint32_t k = node.first; k < node.first + node.count; ++k) {
                const Tri& t = tris_[k];
                const V3 p = cross3(dir, t.e2);
                const float det = dot3(t.e1, p);
                if (std::abs(det) < 1e-14f) continue;
                const float invDet = 1.0f / det;
                const V3 s = sub(origin, t.p0);
                const float u = dot3(s, p) * invDet;
                if (u < 0.0f || u > 1.0f) continue;
                const V3 q = cross3(s, t.e1);
                const float v = dot3(dir, q) * invDet;
                if (v < 0.0f || u + v > 1.0f) continue;
                const float dist = dot3(t.e2, q) * invDet;
                if (dist > 0.0f && dist < hit.t) {
                    hit.t = dist;
                    hit.u = u;
                    hit.v = v;
                    hit.tri = t.id;
                    if (done(hit)) return;
                }
            }
        }
    }

    struct Ref {
        float lo[3];
        float hi[3];
        float c[3];
        std::uint32_t id;
    };
    struct Node {
        float lo[3];
        float hi[3];
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };
    struct Tri {
        V3 p0;
        V3 e1;
        V3 e2;
        std::uint32_t id = 0;
    };

    static float at(const Float3& p, int a) { return a == 0 ? p.x : (a == 1 ? p.y : p.z); }

    void build(std::uint32_t index, std::vector<Ref>& refs, std::size_t begin, std::size_t end) {
        Node& node = nodes_[index];
        float clo[3] = {1e30f, 1e30f, 1e30f};
        float chi[3] = {-1e30f, -1e30f, -1e30f};
        for (int a = 0; a < 3; ++a) {
            node.lo[a] = 1e30f;
            node.hi[a] = -1e30f;
        }
        for (std::size_t i = begin; i < end; ++i) {
            for (int a = 0; a < 3; ++a) {
                node.lo[a] = std::min(node.lo[a], refs[i].lo[a]);
                node.hi[a] = std::max(node.hi[a], refs[i].hi[a]);
                clo[a] = std::min(clo[a], refs[i].c[a]);
                chi[a] = std::max(chi[a], refs[i].c[a]);
            }
        }
        const std::size_t count = end - begin;
        int axis = 0;
        for (int a = 1; a < 3; ++a) {
            if (chi[a] - clo[a] > chi[axis] - clo[axis]) axis = a;
        }
        const auto leaf = [&] {
            node.first = static_cast<std::uint32_t>(begin);
            node.count = static_cast<std::uint32_t>(count);
        };
        if (count <= kLeafSize || chi[axis] - clo[axis] < 1e-9f) {
            leaf();
            return;
        }
        // Binned surface area split along the widest axis of the centres.
        struct Bin {
            float lo[3] = {1e30f, 1e30f, 1e30f};
            float hi[3] = {-1e30f, -1e30f, -1e30f};
            std::size_t n = 0;
        };
        Bin bins[kBins];
        const float scale = static_cast<float>(kBins) / (chi[axis] - clo[axis]);
        const auto binOf = [&](const Ref& r) { return std::min(kBins - 1, static_cast<int>((r.c[axis] - clo[axis]) * scale)); };
        for (std::size_t i = begin; i < end; ++i) {
            Bin& b = bins[binOf(refs[i])];
            ++b.n;
            for (int a = 0; a < 3; ++a) {
                b.lo[a] = std::min(b.lo[a], refs[i].lo[a]);
                b.hi[a] = std::max(b.hi[a], refs[i].hi[a]);
            }
        }
        const auto area = [](const float* lo, const float* hi) {
            const float dx = hi[0] - lo[0];
            const float dy = hi[1] - lo[1];
            const float dz = hi[2] - lo[2];
            return dx < 0.0f ? 0.0f : 2.0f * (dx * dy + dy * dz + dz * dx);
        };
        float leftArea[kBins];
        std::size_t leftCount[kBins];
        {
            float lo[3] = {1e30f, 1e30f, 1e30f};
            float hi[3] = {-1e30f, -1e30f, -1e30f};
            std::size_t n = 0;
            for (int i = 0; i < kBins; ++i) {
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], bins[i].lo[a]);
                    hi[a] = std::max(hi[a], bins[i].hi[a]);
                }
                n += bins[i].n;
                leftArea[i] = area(lo, hi);
                leftCount[i] = n;
            }
        }
        float best = 1e30f;
        int split = -1;
        {
            float lo[3] = {1e30f, 1e30f, 1e30f};
            float hi[3] = {-1e30f, -1e30f, -1e30f};
            std::size_t n = 0;
            for (int i = kBins - 1; i >= 1; --i) {
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], bins[i].lo[a]);
                    hi[a] = std::max(hi[a], bins[i].hi[a]);
                }
                n += bins[i].n;
                const float cost = leftArea[i - 1] * static_cast<float>(leftCount[i - 1]) + area(lo, hi) * static_cast<float>(n);
                if (leftCount[i - 1] > 0 && n > 0 && cost < best) {
                    best = cost;
                    split = i;
                }
            }
        }
        std::size_t middle = begin;
        if (split > 0) {
            const auto mid = std::partition(refs.begin() + static_cast<std::ptrdiff_t>(begin), refs.begin() + static_cast<std::ptrdiff_t>(end),
                                            [&](const Ref& r) { return binOf(r) < split; });
            middle = static_cast<std::size_t>(mid - refs.begin());
        }
        if (middle == begin || middle == end) {
            middle = begin + count / 2;
            std::nth_element(refs.begin() + static_cast<std::ptrdiff_t>(begin), refs.begin() + static_cast<std::ptrdiff_t>(middle),
                             refs.begin() + static_cast<std::ptrdiff_t>(end), [&](const Ref& a, const Ref& b) { return a.c[axis] < b.c[axis]; });
        }
        const std::uint32_t left = next_.fetch_add(2);
        node.first = left;
        node.count = 0;
        if (count >= kParallelBuild) {
            tbb::parallel_invoke([&] { build(left, refs, begin, middle); }, [&] { build(left + 1, refs, middle, end); });
        } else {
            build(left, refs, begin, middle);
            build(left + 1, refs, middle, end);
        }
    }

    std::vector<Node> nodes_;
    std::vector<Tri> tris_;
    std::atomic<std::uint32_t> next_{1};
};

// Spreads the picture past the edge of the shapes, a pixel at a time, from the average of the neighbours that have
// colour.
void spread(std::vector<std::uint8_t>& rgb, std::vector<std::uint8_t>& covered, int size, int passes, bool average) {
    std::vector<std::uint8_t> nextRgb;
    std::vector<std::uint8_t> nextCovered;
    for (int pass = 0; pass < passes; ++pass) {
        nextRgb = rgb;
        nextCovered = covered;
        tbb::parallel_for(tbb::blocked_range<int>(0, size, 8), [&](const tbb::blocked_range<int>& rows) {
            for (int y = rows.begin(); y < rows.end(); ++y) {
                for (int x = 0; x < size; ++x) {
                    const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x);
                    if (covered[at]) continue;
                    int sum[3] = {0, 0, 0};
                    int n = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx;
                            const int ny = y + dy;
                            if (nx < 0 || ny < 0 || nx >= size || ny >= size) continue;
                            const std::size_t other = static_cast<std::size_t>(ny) * static_cast<std::size_t>(size) + static_cast<std::size_t>(nx);
                            if (!covered[other]) continue;
                            for (int k = 0; k < 3; ++k) sum[k] += rgb[3 * other + static_cast<std::size_t>(k)];
                            ++n;
                            if (!average) dy = dx = 2;
                        }
                    }
                    if (n == 0) continue;
                    for (int k = 0; k < 3; ++k) nextRgb[3 * at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((sum[k] + n / 2) / n);
                    nextCovered[at] = 1;
                }
            }
        });
        rgb.swap(nextRgb);
        covered.swap(nextCovered);
    }
}

}

struct ColourSampler::Impl {
    std::vector<BakeMaterial> materials;
    std::vector<std::unique_ptr<Texture>> textures;
    std::vector<int> textureOf;
};

ColourSampler::ColourSampler(std::vector<BakeMaterial> materials) : impl_(std::make_unique<Impl>()) {
    impl_->materials = std::move(materials);
    impl_->textureOf.assign(impl_->materials.size(), -1);
    std::map<std::string, int> byFile;
    for (std::size_t m = 0; m < impl_->materials.size(); ++m) {
        if (impl_->materials[m].texture.empty()) continue;
        const auto found = byFile.emplace(pathToUtf8(impl_->materials[m].texture), static_cast<int>(impl_->textures.size()));
        if (found.second) impl_->textures.push_back(std::make_unique<Texture>(impl_->materials[m].texture));
        impl_->textureOf[m] = found.first->second;
    }
}

ColourSampler::~ColourSampler() = default;

std::array<float, 3> ColourSampler::colour(std::int32_t material, float u, float v, float metresPerPixel, float uvPerMetre) const {
    const BakeMaterial& m = impl_->materials[static_cast<std::size_t>(material)];
    std::array<float, 3> rgb{1.0f, 1.0f, 1.0f};
    const int tex = impl_->textureOf[static_cast<std::size_t>(material)];
    if (tex >= 0) {
        Texture& texture = *impl_->textures[static_cast<std::size_t>(tex)];
        const float footprint = metresPerPixel * uvPerMetre * static_cast<float>(texture.width());
        const int level = footprint > 1.0f ? static_cast<int>(std::lround(std::log2(footprint))) : 0;
        rgb = texture.sample(u, v, level);
    }
    return {rgb[0] * m.colour[0], rgb[1] * m.colour[1], rgb[2] * m.colour[2]};
}

std::uint8_t encodeSrgb(float linear) {
    const float c = std::clamp(linear, 0.0f, 1.0f);
    return tables().encode[static_cast<std::size_t>(c * 4095.0f + 0.5f)];
}

float decodeSrgb(std::uint8_t value) { return tables().decode[value]; }

namespace {

// Four points spread over a triangle, each looking straight out along the normal. A slanted ray would get out of a narrow
// reveal, which is no outside face.
template <typename Blocked>
bool looksOut(Float3 p0, Float3 p1, Float3 p2, const Blocked& blocked) {
    const V3 a = fromFloat3(p0);
    const V3 b = fromFloat3(p1);
    const V3 c = fromFloat3(p2);
    const V3 cr = cross3(sub(b, a), sub(c, a));
    const float length = std::sqrt(dot3(cr, cr));
    if (length < 1e-12f) return false;
    const V3 n{cr.x / length, cr.y / length, cr.z / length};
    const float weights[4][3] = {{1.0f / 3, 1.0f / 3, 1.0f / 3}, {0.6f, 0.2f, 0.2f}, {0.2f, 0.6f, 0.2f}, {0.2f, 0.2f, 0.6f}};
    for (const auto& w : weights) {
        const V3 origin{w[0] * a.x + w[1] * b.x + w[2] * c.x + n.x * 1e-3f, w[0] * a.y + w[1] * b.y + w[2] * c.y + n.y * 1e-3f,
                        w[0] * a.z + w[1] * b.z + w[2] * c.z + n.z * 1e-3f};
        if (!blocked(origin, n)) return true;
    }
    return false;
}

}

std::vector<char> visibleFromOutside(const std::vector<SourceTri>& tris) {
    std::vector<char> visible(tris.size(), 0);
    if (tris.empty()) return visible;
    const Bvh bvh(tris);
    const auto blocked = [&](V3 origin, V3 dir) { return bvh.meets(origin, dir, 1e5f, [](std::uint32_t) { return true; }); };
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, tris.size(), 256), [&](const tbb::blocked_range<std::size_t>& range) {
        for (std::size_t i = range.begin(); i < range.end(); ++i) visible[i] = looksOut(tris[i].p[0], tris[i].p[1], tris[i].p[2], blocked) ? 1 : 0;
    });
    return visible;
}

namespace {

struct Box {
    float lo[3] = {1e30f, 1e30f, 1e30f};
    float hi[3] = {-1e30f, -1e30f, -1e30f};

    void add(const Float3& p) {
        const float v[3] = {p.x, p.y, p.z};
        for (int a = 0; a < 3; ++a) {
            lo[a] = std::min(lo[a], v[a]);
            hi[a] = std::max(hi[a], v[a]);
        }
    }

    bool meets(V3 o, V3 d) const {
        const float from[3] = {o.x, o.y, o.z};
        const float along[3] = {d.x, d.y, d.z};
        float t0 = 0.0f;
        float t1 = 1e5f;
        for (int a = 0; a < 3; ++a) {
            const float inv = 1.0f / (std::abs(along[a]) > 1e-20f ? along[a] : 1e-20f);
            float near = (lo[a] - from[a]) * inv;
            float far = (hi[a] - from[a]) * inv;
            if (near > far) std::swap(near, far);
            t0 = std::max(t0, near);
            t1 = std::min(t1, far);
            if (t0 > t1) return false;
        }
        return true;
    }
};

V3 turned(const std::array<double, 12>& m, V3 v, bool point) {
    const double w = point ? 1.0 : 0.0;
    return {static_cast<float>(m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3] * w), static_cast<float>(m[4] * v.x + m[5] * v.y + m[6] * v.z + m[7] * w),
            static_cast<float>(m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11] * w)};
}

// The way back from the world into a mesh, by rows. False when the place squashes the mesh flat.
bool wayBack(const NativeMatrix& m, std::array<double, 12>& out) {
    const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (std::abs(det) < 1e-9) return false;
    const double r[9] = {(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det, (f * g - d * i) / det, (a * i - c * g) / det,
                         (c * d - a * f) / det, (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
    for (int row = 0; row < 3; ++row) {
        const double* k = r + 3 * row;
        for (int col = 0; col < 3; ++col) out[static_cast<std::size_t>(4 * row + col)] = k[col];
        out[static_cast<std::size_t>(4 * row + 3)] = -(k[0] * m[12] + k[1] * m[13] + k[2] * m[14]);
    }
    return true;
}

}

struct OpenView::Impl {
    struct Shared {
        const NativeMesh* mesh = nullptr;
        std::unique_ptr<Bvh> tree;
        Box box;
    };
    struct Copy {
        std::size_t shared = 0;
        NativeMatrix toWorld{};
        std::array<double, 12> toMesh{};
        Box box;
    };
    std::unique_ptr<Bvh> loose;
    std::vector<Shared> shared;
    std::vector<Copy> copies;
    Ignored ignored;
    // A tree over the boxes of the copies, so a ray looks only at those near its way. A node without children holds the
    // copies from first up to last.
    struct Node {
        Box box;
        std::size_t first = 0;
        std::size_t last = 0;
        std::size_t children = 0; // the first of two, 0 for none
    };
    std::vector<Node> nodes;

    // Splits a node's copies at the middle of its longest side until few are left.
    void split(std::size_t at) {
        const std::size_t first = nodes[at].first;
        const std::size_t last = nodes[at].last;
        for (std::size_t i = first; i < last; ++i) {
            nodes[at].box.add({copies[i].box.lo[0], copies[i].box.lo[1], copies[i].box.lo[2]});
            nodes[at].box.add({copies[i].box.hi[0], copies[i].box.hi[1], copies[i].box.hi[2]});
        }
        if (last - first <= 4) return;
        int axis = 0;
        const Box box = nodes[at].box;
        for (int a = 1; a < 3; ++a) {
            if (box.hi[a] - box.lo[a] > box.hi[axis] - box.lo[axis]) axis = a;
        }
        const std::size_t middle = first + (last - first) / 2;
        std::nth_element(copies.begin() + static_cast<std::ptrdiff_t>(first), copies.begin() + static_cast<std::ptrdiff_t>(middle), copies.begin() + static_cast<std::ptrdiff_t>(last),
                         [axis](const Copy& a, const Copy& b) { return a.box.lo[axis] + a.box.hi[axis] < b.box.lo[axis] + b.box.hi[axis]; });
        const std::size_t children = nodes.size();
        nodes[at].children = children;
        nodes.push_back({Box{}, first, middle, 0});
        nodes.push_back({Box{}, middle, last, 0});
        split(children);
        split(children + 1);
    }

    // Says whether a copy in or under a node is in the way of a ray of a length.
    bool blocked(std::size_t at, V3 origin, V3 dir, float length = 1e5f) const {
        const Node& node = nodes[at];
        if (!node.box.meets(origin, dir)) return false;
        if (node.children != 0) return blocked(node.children, origin, dir, length) || blocked(node.children + 1, origin, dir, length);
        for (std::size_t i = node.first; i < node.last; ++i) {
            const Copy& copy = copies[i];
            if (!copy.box.meets(origin, dir)) continue;
            const Shared& own = shared[copy.shared];
            const auto blocks = [&](std::uint32_t t) { return !ignored || !ignored(placed(*own.mesh, copy.toWorld, t)); };
            if (own.tree->meets(turned(copy.toMesh, origin, true), turned(copy.toMesh, dir, false), length, blocks)) return true;
        }
        return false;
    }
};

std::array<Float3, 3> OpenView::placed(const NativeMesh& mesh, const NativeMatrix& m, std::size_t triangle) {
    std::array<Float3, 3> out;
    // A mirrored place turns the triangle inside out, so two of its corners change places.
    const bool mirrored = m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]) < 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        const Float3& p = mesh.positions[mesh.indices[triangle * 3 + (mirrored && c != 0 ? 3 - c : c)]];
        out[c] = {static_cast<float>(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]), static_cast<float>(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]),
                  static_cast<float>(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])};
    }
    return out;
}

OpenView::OpenView(const std::vector<Place>& places, const std::vector<std::array<Float3, 3>>& extra, Ignored ignored) : impl_(std::make_unique<Impl>()) {
    impl_->ignored = std::move(ignored);
    std::map<const NativeMesh*, std::size_t> uses;
    for (const Place& place : places) ++uses[place.mesh];
    std::map<const NativeMesh*, std::size_t> known;
    std::vector<SourceTri> loose;
    const auto add = [&](const std::array<Float3, 3>& p) {
        SourceTri t;
        for (std::size_t c = 0; c < 3; ++c) t.p[c] = p[c];
        loose.push_back(t);
    };
    for (const Place& place : places) {
        const std::size_t count = place.mesh->indices.size() / 3;
        Impl::Copy copy;
        if (uses[place.mesh] < 2 || count < kSharedTriangles || !wayBack(place.transform, copy.toMesh)) {
            for (std::size_t t = 0; t < count; ++t) {
                const std::array<Float3, 3> p = placed(*place.mesh, place.transform, t);
                if (!impl_->ignored || !impl_->ignored(p)) add(p);
            }
            continue;
        }
        const auto [found, fresh] = known.emplace(place.mesh, impl_->shared.size());
        if (fresh) {
            std::vector<SourceTri> own(count);
            Box box;
            for (std::size_t t = 0; t < count; ++t) {
                for (std::size_t c = 0; c < 3; ++c) {
                    own[t].p[c] = place.mesh->positions[place.mesh->indices[t * 3 + c]];
                    box.add(own[t].p[c]);
                }
            }
            impl_->shared.push_back({place.mesh, std::make_unique<Bvh>(own), box});
        }
        copy.shared = found->second;
        copy.toWorld = place.transform;
        const Box& own = impl_->shared[copy.shared].box;
        const NativeMatrix& m = place.transform;
        for (int corner = 0; corner < 8; ++corner) {
            const double x = (corner & 1) != 0 ? own.hi[0] : own.lo[0];
            const double y = (corner & 2) != 0 ? own.hi[1] : own.lo[1];
            const double z = (corner & 4) != 0 ? own.hi[2] : own.lo[2];
            copy.box.add({static_cast<float>(m[0] * x + m[4] * y + m[8] * z + m[12]), static_cast<float>(m[1] * x + m[5] * y + m[9] * z + m[13]),
                          static_cast<float>(m[2] * x + m[6] * y + m[10] * z + m[14])});
        }
        // A flat part still has a box a ray can meet.
        for (int a = 0; a < 3; ++a) {
            copy.box.lo[a] -= 1e-3f;
            copy.box.hi[a] += 1e-3f;
        }
        impl_->copies.push_back(copy);
    }
    for (const std::array<Float3, 3>& p : extra) add(p);
    impl_->loose = std::make_unique<Bvh>(loose);
    if (!impl_->copies.empty()) {
        impl_->nodes.push_back({Box{}, 0, impl_->copies.size(), 0});
        impl_->split(0);
    }
}

OpenView::~OpenView() = default;

bool OpenView::open(const std::array<double, 3>& from, const std::array<double, 3>& way, double length) const {
    const V3 origin{static_cast<float>(from[0]), static_cast<float>(from[1]), static_cast<float>(from[2])};
    const V3 dir{static_cast<float>(way[0]), static_cast<float>(way[1]), static_cast<float>(way[2])};
    const float most = static_cast<float>(length);
    if (impl_->loose->meets(origin, dir, most, [](std::uint32_t) { return true; })) return false;
    return impl_->nodes.empty() || !impl_->blocked(0, origin, dir, most);
}

bool OpenView::sees(const std::array<Float3, 3>& p) const {
    return looksOut(p[0], p[1], p[2], [&](V3 origin, V3 dir) {
        if (impl_->loose->meets(origin, dir, 1e5f, [](std::uint32_t) { return true; })) return true;
        return !impl_->nodes.empty() && impl_->blocked(0, origin, dir);
    });
}

namespace {

constexpr int kViewDirections = 32;
constexpr double kViewSampleSpacing = 0.75; // metres between the points looked from
constexpr int kViewMostSteps = 8;

// Directions spread evenly over the half sphere round the z axis, the straight one first.
std::array<V3, kViewDirections> halfSphere() {
    std::array<V3, kViewDirections> out{};
    const double golden = 3.14159265358979323846 * (3.0 - std::sqrt(5.0));
    for (int i = 0; i < kViewDirections; ++i) {
        const double z = 1.0 - 0.95 * i / (kViewDirections - 1);
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        out[static_cast<std::size_t>(i)] = {static_cast<float>(r * std::cos(golden * i)), static_cast<float>(r * std::sin(golden * i)), static_cast<float>(z)};
    }
    return out;
}

}

bool OpenView::seesFromAnywhere(const std::array<Float3, 3>& p, const Stops& alsoBlocked) const {
    static const std::array<V3, kViewDirections> directions = halfSphere();
    const V3 a = fromFloat3(p[0]);
    const V3 b = fromFloat3(p[1]);
    const V3 c = fromFloat3(p[2]);
    const V3 ab = sub(b, a);
    const V3 ac = sub(c, a);
    const V3 bc = sub(c, b);
    const V3 cr = cross3(ab, ac);
    const float length = std::sqrt(dot3(cr, cr));
    if (length < 1e-12f) return false;
    const V3 n{cr.x / length, cr.y / length, cr.z / length};
    // Two directions along the triangle, whichever axis the normal is farthest from.
    const V3 helper = std::abs(n.z) < 0.9f ? V3{0.0f, 0.0f, 1.0f} : V3{1.0f, 0.0f, 0.0f};
    V3 t = cross3(helper, n);
    const float size = std::sqrt(dot3(t, t));
    t = {t.x / size, t.y / size, t.z / size};
    const V3 s = cross3(n, t);
    const double side = std::sqrt(static_cast<double>(std::max({dot3(ab, ab), dot3(ac, ac), dot3(bc, bc)})));
    const int steps = std::clamp(static_cast<int>(std::ceil(side / kViewSampleSpacing)), 2, kViewMostSteps);
    const auto looks = [&](float u, float v) {
        const V3 origin{a.x + ab.x * u + ac.x * v + n.x * 1e-3f, a.y + ab.y * u + ac.y * v + n.y * 1e-3f, a.z + ab.z * u + ac.z * v + n.z * 1e-3f};
        for (const V3& d : directions) {
            const V3 dir{t.x * d.x + s.x * d.y + n.x * d.z, t.y * d.x + s.y * d.y + n.y * d.z, t.z * d.x + s.z * d.y + n.z * d.z};
            const bool blocked = impl_->loose->meets(origin, dir, 1e5f, [](std::uint32_t) { return true; }) ||
                                 (!impl_->nodes.empty() && impl_->blocked(0, origin, dir));
            if (!blocked && !(alsoBlocked && alsoBlocked({origin.x, origin.y, origin.z}, {dir.x, dir.y, dir.z}))) return true;
        }
        return false;
    };
    // The points run close to the edges, where a narrow strip beside a window frame shows.
    for (int i = 0; i <= steps; ++i) {
        for (int j = 0; i + j <= steps; ++j) {
            const float u = 0.02f + 0.94f * static_cast<float>(i) / static_cast<float>(steps);
            const float v = 0.02f + 0.94f * static_cast<float>(j) / static_cast<float>(steps);
            if (looks(u, v)) return true;
        }
    }
    return false;
}

BakeResult bakeFar(const BakeRequest& request) {
    BakeResult result;
    if (request.sources == nullptr || request.sources->empty() || request.indices.size() < 3) {
        result.warning = "the far version has nothing to bake";
        return result;
    }
    const int size = request.size;
    const double unwrapStart = nowMs();

    // The far corners joined by place alone, for the unwrap.
    std::vector<Float3> places;
    std::vector<std::uint32_t> indices;
    {
        std::map<std::tuple<float, float, float>, std::uint32_t> known;
        indices.reserve(request.indices.size());
        for (const std::uint32_t i : request.indices) {
            const Float3 p = request.positions[i];
            const auto found = known.emplace(std::make_tuple(p.x, p.y, p.z), static_cast<std::uint32_t>(places.size()));
            if (found.second) places.push_back(p);
            indices.push_back(found.first->second);
        }
    }
    xatlas::Atlas* atlas = xatlas::Create();
    xatlas::MeshDecl decl;
    decl.vertexCount = static_cast<std::uint32_t>(places.size());
    decl.vertexPositionData = places.data();
    decl.vertexPositionStride = sizeof(Float3);
    decl.indexCount = static_cast<std::uint32_t>(indices.size());
    decl.indexData = indices.data();
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    if (xatlas::AddMesh(atlas, decl) != xatlas::AddMeshError::Success) {
        xatlas::Destroy(atlas);
        result.warning = "the far version could not be unwrapped";
        return result;
    }
    // The charts are made once; the packing is tried at a texel density that should fill about two thirds of the
    // picture and made a little coarser until everything fits, which is much faster than letting xatlas search.
    xatlas::ChartOptions chart;
    xatlas::ComputeCharts(atlas, chart);
    double area = 0.0;
    for (std::size_t k = 0; k + 2 < indices.size(); k += 3) {
        const V3 a = fromFloat3(places[indices[k]]);
        const V3 b = fromFloat3(places[indices[k + 1]]);
        const V3 c = fromFloat3(places[indices[k + 2]]);
        const V3 n = cross3(sub(b, a), sub(c, a));
        area += 0.5 * std::sqrt(static_cast<double>(dot3(n, n)));
    }
    double density = std::sqrt(0.6 * static_cast<double>(size) * static_cast<double>(size) / std::max(area, 1e-6));
    bool packed = false;
    for (int attempt = 0; attempt < 12 && !packed; ++attempt) {
        xatlas::PackOptions pack;
        pack.resolution = static_cast<std::uint32_t>(size);
        pack.texelsPerUnit = static_cast<float>(density);
        pack.padding = request.margin + 1;
        xatlas::PackCharts(atlas, pack);
        packed = atlas->meshCount == 1 && atlas->atlasCount == 1 && atlas->width > 0 && atlas->height > 0;
        density *= 0.85;
    }
    if (!packed || atlas->meshes[0].indexCount != indices.size()) {
        xatlas::Destroy(atlas);
        result.warning = "the far version did not fit one picture";
        return result;
    }
    const xatlas::Mesh& out = atlas->meshes[0];
    const float width = static_cast<float>(atlas->width);
    const float height = static_cast<float>(atlas->height);
    // The unwrap's mesh belongs to the atlas, which is destroyed below, so its count is kept first.
    const std::uint32_t vertexCount = out.vertexCount;
    std::vector<Float2> pixelUv(vertexCount);
    result.positions.resize(vertexCount);
    result.uvs.resize(vertexCount);
    for (std::uint32_t i = 0; i < vertexCount; ++i) {
        const xatlas::Vertex& v = out.vertexArray[i];
        result.positions[i] = places[v.xref];
        pixelUv[i] = {v.uv[0], v.uv[1]};
        result.uvs[i] = {v.uv[0] / width, v.uv[1] / height};
    }
    result.indices.assign(out.indexArray, out.indexArray + out.indexCount);
    xatlas::Destroy(atlas);
    result.normals.assign(vertexCount, Float3{});
    for (std::size_t k = 0; k + 2 < result.indices.size(); k += 3) {
        const V3 a = fromFloat3(result.positions[result.indices[k]]);
        const V3 b = fromFloat3(result.positions[result.indices[k + 1]]);
        const V3 c = fromFloat3(result.positions[result.indices[k + 2]]);
        const V3 n = cross3(sub(b, a), sub(c, a));
        for (int j = 0; j < 3; ++j) {
            Float3& target = result.normals[result.indices[k + static_cast<std::size_t>(j)]];
            target.x += n.x;
            target.y += n.y;
            target.z += n.z;
        }
    }
    for (Float3& n : result.normals) {
        const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = length > 0.0f ? Float3{n.x / length, n.y / length, n.z / length} : Float3{0.0f, 0.0f, 1.0f};
    }
    result.unwrapMs = nowMs() - unwrapStart;

    const double bakeStart = nowMs();
    const std::vector<SourceTri>& sources = *request.sources;
    const Bvh bvh(sources);
    std::vector<float> uvScale(sources.size(), 0.0f);
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, sources.size(), 4096), [&](const tbb::blocked_range<std::size_t>& r) {
        for (std::size_t i = r.begin(); i < r.end(); ++i) {
            const SourceTri& s = sources[i];
            const V3 world = cross3(sub(fromFloat3(s.p[1]), fromFloat3(s.p[0])), sub(fromFloat3(s.p[2]), fromFloat3(s.p[0])));
            const float worldArea = 0.5f * std::sqrt(dot3(world, world));
            const float uvArea = 0.5f * std::abs((s.uv[1].x - s.uv[0].x) * (s.uv[2].y - s.uv[0].y) -
                                                 (s.uv[2].x - s.uv[0].x) * (s.uv[1].y - s.uv[0].y));
            uvScale[i] = worldArea > 1e-12f ? std::sqrt(uvArea / worldArea) : 0.0f;
        }
    });
    std::vector<std::unique_ptr<Texture>> textures;
    std::vector<int> textureOf(request.materials.size(), -1);
    {
        std::map<std::string, int> byFile;
        for (std::size_t m = 0; m < request.materials.size(); ++m) {
            if (request.materials[m].texture.empty()) continue;
            const std::string key = pathToUtf8(request.materials[m].texture);
            const auto found = byFile.emplace(key, static_cast<int>(textures.size()));
            if (found.second) textures.push_back(std::make_unique<Texture>(request.materials[m].texture));
            textureOf[m] = found.first->second;
        }
        // The pictures the sources show are read side by side, or every thread would wait for one after the other.
        std::vector<char> shown(textures.size(), 0);
        for (const SourceTri& s : sources) {
            if (const int t = textureOf[static_cast<std::size_t>(s.material)]; t >= 0) shown[static_cast<std::size_t>(t)] = 1;
        }
        tbb::parallel_for(std::size_t(0), textures.size(), [&](std::size_t t) {
            if (shown[t]) textures[t]->ready();
        });
    }

    const std::size_t pixels = static_cast<std::size_t>(size) * static_cast<std::size_t>(size);
    std::vector<std::uint8_t> colour(pixels * 3, 0);
    std::vector<std::uint8_t> glow(request.wantGlow ? pixels * 3 : 0, 0);
    std::vector<std::uint8_t> covered(pixels, 0);
    const float reach = static_cast<float>(request.reach);
    const float cage = static_cast<float>(request.cage);
    const std::size_t triangles = result.indices.size() / 3;

    // Triangles that share an edge paint the same pixels, so each thread takes whole rows and goes through the triangles
    // in their order. The last one always wins and the picture is the same every time.
    tbb::parallel_for(tbb::blocked_range<int>(0, size, 8), [&](const tbb::blocked_range<int>& rows) {
        for (std::size_t k = 0; k < triangles; ++k) {
            const std::uint32_t i0 = result.indices[3 * k];
            const std::uint32_t i1 = result.indices[3 * k + 1];
            const std::uint32_t i2 = result.indices[3 * k + 2];
            const V3 p0 = fromFloat3(result.positions[i0]);
            const V3 p1 = fromFloat3(result.positions[i1]);
            const V3 p2 = fromFloat3(result.positions[i2]);
            const V3 faceCross = cross3(sub(p1, p0), sub(p2, p0));
            const float faceLength = std::sqrt(dot3(faceCross, faceCross));
            if (faceLength < 1e-12f) continue;
            const V3 normal{faceCross.x / faceLength, faceCross.y / faceLength, faceCross.z / faceLength};
            const Float2 a = pixelUv[i0];
            const Float2 b = pixelUv[i1];
            const Float2 c = pixelUv[i2];
            const double denom = static_cast<double>(b.x - a.x) * (c.y - a.y) - static_cast<double>(c.x - a.x) * (b.y - a.y);
            if (std::abs(denom) < 1e-9) continue;
            const float uvArea = static_cast<float>(0.5 * std::abs(denom));
            const float texelWorld = std::sqrt(std::max(0.5f * faceLength / uvArea, 1e-12f));
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
            const int x1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
            const int y0 = std::max(rows.begin(), static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
            const int y1 = std::min(rows.end() - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const double px = x + 0.5;
                    const double py = y + 0.5;
                    const double w1 = ((px - a.x) * (c.y - a.y) - (c.x - a.x) * (py - a.y)) / denom;
                    const double w2 = ((b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y)) / denom;
                    const double w0 = 1.0 - w1 - w2;
                    constexpr double kSlack = -1e-6;
                    if (w0 < kSlack || w1 < kSlack || w2 < kSlack) continue;
                    const V3 point{static_cast<float>(w0 * p0.x + w1 * p1.x + w2 * p2.x), static_cast<float>(w0 * p0.y + w1 * p1.y + w2 * p2.y),
                                   static_cast<float>(w0 * p0.z + w1 * p1.z + w2 * p2.z)};
                    const V3 start{point.x + normal.x * cage, point.y + normal.y * cage, point.z + normal.z * cage};
                    Bvh::Hit hit = bvh.closest(start, V3{-normal.x, -normal.y, -normal.z}, cage + reach);
                    if (hit.tri == 0xffffffffu) {
                        const V3 inside{point.x - normal.x * reach, point.y - normal.y * reach, point.z - normal.z * reach};
                        hit = bvh.closest(inside, normal, reach + cage);
                        if (hit.tri == 0xffffffffu) continue;
                    }
                    if (request.backMaterial >= 0 && sources[hit.tri].material == request.backMaterial) {
                        const float farCage = static_cast<float>(request.farCage);
                        const V3 high{point.x + normal.x * farCage, point.y + normal.y * farCage, point.z + normal.z * farCage};
                        const Bvh::Hit front = bvh.closest(high, V3{-normal.x, -normal.y, -normal.z}, farCage + cage + reach);
                        if (front.tri != 0xffffffffu && sources[front.tri].material != request.backMaterial) hit = front;
                    }
                    const SourceTri& s = sources[hit.tri];
                    const float w = 1.0f - hit.u - hit.v;
                    std::array<float, 3> rgb{1.0f, 1.0f, 1.0f};
                    const BakeMaterial& material = request.materials[static_cast<std::size_t>(s.material)];
                    const int tex = textureOf[static_cast<std::size_t>(s.material)];
                    if (tex >= 0) {
                        const float u = w * s.uv[0].x + hit.u * s.uv[1].x + hit.v * s.uv[2].x;
                        const float v = w * s.uv[0].y + hit.u * s.uv[1].y + hit.v * s.uv[2].y;
                        Texture& texture = *textures[static_cast<std::size_t>(tex)];
                        const float footprint = texelWorld * uvScale[hit.tri] * static_cast<float>(texture.width());
                        const int level = footprint > 1.0f ? static_cast<int>(std::lround(std::log2(footprint))) : 0;
                        rgb = texture.sample(u, v, level);
                    }
                    const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x);
                    for (std::size_t j = 0; j < 3; ++j) colour[3 * at + j] = encodeSrgb(rgb[j] * material.colour[j]);
                    covered[at] = 1;
                    if (request.wantGlow && s.mark >= 0) {
                        const WindowMark& mark = request.marks[static_cast<std::size_t>(s.mark)];
                        if (mark.window) {
                            glow[3 * at] = static_cast<std::uint8_t>(std::lround(std::clamp(mark.value, 0.0, 1.0) * 255.0));
                            glow[3 * at + 1] = 255;
                            glow[3 * at + 2] = static_cast<std::uint8_t>(std::clamp(mark.room, 0, 255));
                        }
                    }
                }
            }
        }
    });

    // The colour is spread margin pixels past each shape, the glow the same, then the part nothing uses takes the
    // average colour so smaller copies of the picture never blend black into the edges of the shapes.
    std::vector<std::uint8_t> glowCovered;
    if (request.wantGlow) glowCovered = covered;
    std::uint64_t sum[3] = {0, 0, 0};
    std::uint64_t count = 0;
    for (std::size_t p = 0; p < pixels; ++p) {
        if (!covered[p]) continue;
        for (std::size_t j = 0; j < 3; ++j) sum[j] += colour[3 * p + j];
        ++count;
    }
    spread(colour, covered, size, request.margin, true);
    if (request.wantGlow) spread(glow, glowCovered, size, request.margin, false);
    if (count > 0) {
        const std::uint8_t fill[3] = {static_cast<std::uint8_t>((sum[0] + count / 2) / count), static_cast<std::uint8_t>((sum[1] + count / 2) / count),
                                      static_cast<std::uint8_t>((sum[2] + count / 2) / count)};
        tbb::parallel_for(tbb::blocked_range<std::size_t>(0, pixels, 65536), [&](const tbb::blocked_range<std::size_t>& r) {
            for (std::size_t p = r.begin(); p < r.end(); ++p) {
                if (covered[p]) continue;
                for (std::size_t j = 0; j < 3; ++j) colour[3 * p + j] = fill[j];
            }
        });
    }
    result.colour.size = size;
    result.colour.rgb = std::move(colour);
    if (request.wantGlow) {
        result.hasGlow = true;
        result.glow.size = size;
        result.glow.rgb = std::move(glow);
    }
    result.bakeMs = nowMs() - bakeStart;
    result.ok = true;
    return result;
}

}
