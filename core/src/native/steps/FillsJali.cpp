#include "FillKit.h"

#include "plynth/core/ProjectFiles.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>

#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>

namespace plynth {

namespace {

using nativefill::Bounds;
using nativefill::FillInput;
using nativefill::UV;

constexpr double kCell = 0.16;
constexpr double kInset = 0.035;
constexpr double kFrameProud = 0.01;
constexpr double kEps = 1e-9;
constexpr double kPi = std::numbers::pi;

// ----- jali patterns: the holes of a screen as polygons of (u, v) points, anticlockwise -----

UV regular(double cu, double cv, double radius, int count, double start = 0.0) {
    UV out;
    for (int i = 0; i < count; ++i) {
        const double a = start + 2.0 * kPi * i / count;
        out.push_back({cu + radius * std::cos(a), cv + radius * std::sin(a)});
    }
    return out;
}

std::pair<int, double> repeats(double a, double b, double cell) {
    const int count = std::max(1, static_cast<int>(std::lround((b - a) / cell)));
    return {count, (b - a) / count};
}

std::vector<UV> lattice(const Bounds& box) {
    constexpr double bar = 0.34;
    const auto [nu, pu] = repeats(box.u0, box.u1, kCell);
    const auto [nv, pv] = repeats(box.v0, box.v1, kCell);
    const double hu = pu * (1.0 - bar) / 2.0;
    const double hv = pv * (1.0 - bar) / 2.0;
    std::vector<UV> found;
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < nv; ++j) {
            const double cu = box.u0 + (i + 0.5) * pu;
            const double cv = box.v0 + (j + 0.5) * pv;
            found.push_back({{cu - hu, cv - hv}, {cu + hu, cv - hv}, {cu + hu, cv + hv}, {cu - hu, cv + hv}});
        }
    }
    return found;
}

std::vector<UV> hexagonal(const Bounds& box) {
    constexpr double fill = 0.84;
    const double radius = kCell * 0.62;
    const double stepU = std::sqrt(3.0) * radius;
    const double stepV = 1.5 * radius;
    const int columns = std::max(1, static_cast<int>((box.u1 - box.u0 - stepU * 0.5) / stepU));
    const int rows = std::max(1, static_cast<int>((box.v1 - box.v0) / stepV));
    const double startU = (box.u0 + box.u1) / 2.0 - (columns - 1) * stepU / 2.0 - stepU / 4.0;
    const double startV = (box.v0 + box.v1) / 2.0 - (rows - 1) * stepV / 2.0;
    std::vector<UV> found;
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < columns; ++i) {
            const double cu = startU + i * stepU + (j % 2 ? stepU / 2.0 : 0.0);
            found.push_back(regular(cu, startV + j * stepV, radius * fill, 6, kPi / 6.0));
        }
    }
    return found;
}

std::vector<UV> perforated(const Bounds& box) {
    const double pitch = kCell * 0.75;
    const double radius = pitch * 0.31;
    const double stepV = pitch * std::sqrt(3.0) / 2.0;
    const int columns = std::max(1, static_cast<int>((box.u1 - box.u0 - pitch / 2.0) / pitch));
    const int rows = std::max(1, static_cast<int>((box.v1 - box.v0) / stepV));
    const double startU = (box.u0 + box.u1) / 2.0 - (columns - 1) * pitch / 2.0 - pitch / 4.0;
    const double startV = (box.v0 + box.v1) / 2.0 - (rows - 1) * stepV / 2.0;
    std::vector<UV> found;
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < columns; ++i) {
            const double cu = startU + i * pitch + (j % 2 ? pitch / 2.0 : 0.0);
            found.push_back(regular(cu, startV + j * stepV, radius, 16));
        }
    }
    return found;
}

UV starShape(double cu, double cv, double outer, double inner) {
    UV out;
    for (int i = 0; i < 16; ++i) {
        const double r = i % 2 == 0 ? outer : inner;
        const double a = kPi / 8.0 * i;
        out.push_back({cu + r * std::cos(a), cv + r * std::sin(a)});
    }
    return out;
}

std::vector<UV> star(const Bounds& box) {
    const auto [nu, pu] = repeats(box.u0, box.u1, kCell * 1.5);
    const auto [nv, pv] = repeats(box.v0, box.v1, kCell * 1.5);
    const double size = std::min(pu, pv);
    std::vector<UV> found;
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < nv; ++j) {
            found.push_back(starShape(box.u0 + (i + 0.5) * pu, box.v0 + (j + 0.5) * pv, size * 0.43, size * 0.2));
        }
    }
    for (int i = 1; i < nu; ++i) {
        for (int j = 1; j < nv; ++j) {
            const double cu = box.u0 + i * pu;
            const double cv = box.v0 + j * pv;
            const double d = size * 0.13;
            found.push_back({{cu, cv - d}, {cu + d, cv}, {cu, cv + d}, {cu - d, cv}});
        }
    }
    return found;
}

std::vector<UV> floral(const Bounds& box) {
    constexpr int petals = 6;
    constexpr int points = 72;
    const double pitch = kCell * 1.6;
    const auto [nu, pu] = repeats(box.u0, box.u1 - pitch / 2.0, pitch);
    const auto [nv, pv] = repeats(box.v0, box.v1, pitch * 0.9);
    std::vector<UV> found;
    for (int j = 0; j < nv; ++j) {
        for (int i = 0; i < nu; ++i) {
            const double cu = box.u0 + (i + 0.5) * pu + (j % 2 ? pu / 2.0 : 0.0);
            const double cv = box.v0 + (j + 0.5) * pv;
            const double radius = std::min(pu, pv) * 0.45;
            UV flower;
            for (int k = 0; k < points; ++k) {
                const double a = 2.0 * kPi * k / points;
                const double r = radius * (0.4 + 0.6 * std::pow(std::abs(std::cos(petals / 2.0 * a)), 0.8));
                flower.push_back({cu + r * std::cos(a), cv + r * std::sin(a)});
            }
            found.push_back(std::move(flower));
        }
    }
    return found;
}

// A picture as cut out cells: row 0 is the bottom row.
struct Mask {
    int rows = 0;
    int columns = 0;
    std::vector<bool> cut;
    bool at(int r, int c) const { return cut[static_cast<std::size_t>(r) * columns + c]; }
};

// Reads a picture as a mask: a pixel is cut out where it is both light and opaque, so white shapes on black or on a
// transparent ground are the openings.
std::optional<Mask> loadMask(const std::filesystem::path& file) {
    constexpr int mostCells = 96;
    std::vector<std::uint8_t> bytes;
    {
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            return std::nullopt;
        }
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    cv::Mat decoded;
    try {
        decoded = cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
        if (decoded.empty()) {
            return std::nullopt;
        }
        if (decoded.depth() != CV_8U) {
            cv::Mat eight;
            decoded.convertTo(eight, CV_8U, decoded.depth() == CV_16U ? 1.0 / 257.0 : 1.0);
            decoded = eight;
        }
    } catch (const cv::Exception&) {
        return std::nullopt;
    }
    const int width = decoded.cols;
    const int height = decoded.rows;
    const int channels = decoded.channels();
    if (width < 2 || height < 2) {
        return std::nullopt;
    }
    const auto light = [&](int x, int y) {
        const std::uint8_t* p = decoded.ptr<std::uint8_t>(y) + x * channels;
        if (channels == 1) {
            return p[0] / 255.0;
        }
        if (channels == 2) {
            return p[0] / 255.0 * (p[1] / 255.0);
        }
        const double grey = (0.2126 * p[2] + 0.7152 * p[1] + 0.0722 * p[0]) / 255.0;
        return channels >= 4 ? grey * (p[3] / 255.0) : grey;
    };
    const int step = std::max(1, static_cast<int>(std::ceil(std::max(width, height) / static_cast<double>(mostCells))));
    Mask mask;
    mask.rows = height / step;
    mask.columns = width / step;
    if (mask.rows < 2 || mask.columns < 2) {
        return std::nullopt;
    }
    mask.cut.assign(static_cast<std::size_t>(mask.rows) * mask.columns, false);
    for (int r = 0; r < mask.rows; ++r) {
        for (int c = 0; c < mask.columns; ++c) {
            double sum = 0.0;
            for (int y = 0; y < step; ++y) {
                for (int x = 0; x < step; ++x) {
                    sum += light(c * step + x, r * step + y);
                }
            }
            // Row 0 of the image is its top; the mask's row 0 is the bottom.
            mask.cut[static_cast<std::size_t>(mask.rows - 1 - r) * mask.columns + c] = sum / (step * step) >= 0.5;
        }
    }
    return mask;
}

using P = std::pair<int, int>;

std::vector<std::vector<P>> maskOutlines(const Mask& mask) {
    const int rows = mask.rows;
    const int columns = mask.columns;
    auto grid = [&](int r, int c) { return r >= 1 && c >= 1 && r <= rows && c <= columns && mask.at(r - 1, c - 1); };
    std::map<P, std::vector<P>> segments;
    for (int r = 0; r <= rows; ++r) {
        for (int c = 0; c <= columns; ++c) {
            const bool bl = grid(r, c);
            const bool br = grid(r, c + 1);
            const bool tl = grid(r + 1, c);
            const bool tr = grid(r + 1, c + 1);
            const int index = int(bl) | (int(br) << 1) | (int(tr) << 2) | (int(tl) << 3);
            if (index == 0 || index == 15) {
                continue;
            }
            const P bottom{2 * c + 1, 2 * r};
            const P right{2 * c + 2, 2 * r + 1};
            const P top{2 * c + 1, 2 * r + 2};
            const P left{2 * c, 2 * r + 1};
            std::vector<std::pair<P, P>> pairs;
            switch (index) {
            case 1: pairs = {{left, bottom}}; break;
            case 2: pairs = {{bottom, right}}; break;
            case 3: pairs = {{left, right}}; break;
            case 4: pairs = {{right, top}}; break;
            case 5: pairs = {{left, top}, {right, bottom}}; break;
            case 6: pairs = {{bottom, top}}; break;
            case 7: pairs = {{left, top}}; break;
            case 8: pairs = {{top, left}}; break;
            case 9: pairs = {{top, bottom}}; break;
            case 10: pairs = {{bottom, left}, {top, right}}; break;
            case 11: pairs = {{top, right}}; break;
            case 12: pairs = {{right, left}}; break;
            case 13: pairs = {{right, bottom}}; break;
            case 14: pairs = {{bottom, left}}; break;
            default: break;
            }
            for (const auto& [a, b] : pairs) {
                segments[a].push_back(b);
            }
        }
    }
    std::vector<std::vector<P>> loops;
    while (!segments.empty()) {
        const P start = segments.begin()->first;
        std::vector<P> loop{start};
        P here = start;
        while (true) {
            const auto it = segments.find(here);
            if (it == segments.end() || it->second.empty()) {
                break;
            }
            const P next = it->second.back();
            it->second.pop_back();
            if (it->second.empty()) {
                segments.erase(it);
            }
            if (next == start) {
                break;
            }
            loop.push_back(next);
            here = next;
        }
        if (loop.size() >= 3) {
            loops.push_back(std::move(loop));
        }
    }
    return loops;
}

std::vector<UV> imageHoles(const Bounds& box, const Mask& mask) {
    const double scale = std::min((box.u1 - box.u0) / mask.columns, (box.v1 - box.v0) / mask.rows);
    const double left = (box.u0 + box.u1) / 2.0 - mask.columns * scale / 2.0;
    const double bottom = (box.v0 + box.v1) / 2.0 - mask.rows * scale / 2.0;
    std::vector<UV> found;
    for (const auto& loop : maskOutlines(mask)) {
        UV pts;
        for (const P& p : loop) {
            pts.push_back({p.first / 2.0 - 1.0, p.second / 2.0 - 1.0});
        }
        if (nativekit::ringArea(pts) >= 0.0) {
            continue;
        }
        UV out;
        for (auto it = pts.rbegin(); it != pts.rend(); ++it) {
            out.push_back({left + it->x * scale, bottom + it->y * scale});
        }
        found.push_back(std::move(out));
    }
    return found;
}

// ----- the jali fill -----

bool inside(Vec2 point, const UV& polygon) {
    bool found = false;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec2 a = polygon[i];
        const Vec2 b = polygon[(i + 1) % polygon.size()];
        if ((a.y > point.y) != (b.y > point.y) && point.x < a.x + (b.x - a.x) * (point.y - a.y) / (b.y - a.y)) {
            found = !found;
        }
    }
    return found;
}

double edgeDistance(Vec2 p, const UV& polygon) {
    double best = 1e300;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec2 a = polygon[i];
        const Vec2 b = polygon[(i + 1) % polygon.size()];
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double len = dx * dx + dy * dy;
        const double t = len < kEps ? 0.0 : std::max(0.0, std::min(1.0, ((p.x - a.x) * dx + (p.y - a.y) * dy) / len));
        best = std::min(best, std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t)));
    }
    return best;
}

bool fits(const UV& hole, const UV& panel) {
    for (const Vec2& p : hole) {
        if (!inside(p, panel) || edgeDistance(p, panel) < kInset - kEps) {
            return false;
        }
    }
    return true;
}

bool buildJali(FillInput& in) {
    const OpeningBuild& o = *in.opening;
    in.suffix = "Window";
    in.kind = "window";
    if (in.partAssets != nullptr) {
        for (const PartAssetPlacement& a : *in.partAssets) {
            if (a.part == o.id && a.role == "jali") {
                return false;
            }
        }
    }
    const JaliFill given = o.jali ? *o.jali : JaliFill{};
    const double thickness = given.thickness > 0.0 ? given.thickness : 0.05;
    const double depth = std::min(thickness, given.depth > 0.0 ? given.depth : thickness);
    std::string pattern = given.pattern.empty() ? "lattice" : given.pattern;
    const UV& inner = o.innerOutline;
    const Bounds ib = nativefill::boundsOf(inner);
    const Bounds box{ib.u0 + kInset, ib.u1 - kInset, ib.v0 + kInset, ib.v1 - kInset};
    std::vector<UV> holes;
    if (box.u1 - box.u0 > kCell / 2.0 && box.v1 - box.v0 > kCell / 2.0) {
        std::vector<UV> all;
        const bool known = pattern == "lattice" || pattern == "hexagonal" || pattern == "perforated" ||
                           pattern == "star" || pattern == "floral" || pattern == "image";
        if (!known) {
            in.warnings.emplace_back("jali_pattern_unknown",
                                     "There is no jali pattern " + pattern + ", so lattice is used.");
            pattern = "lattice";
        }
        if (pattern == "image") {
            std::optional<Mask> mask;
            if (given.image) {
                mask = loadMask(pathFromUtf8(in.projectFolder) / pathFromUtf8(*given.image));
                if (!mask) {
                    in.warnings.emplace_back("jali_image_failed", "The picture " + *given.image +
                                                                      " of the jali screen could not be read.");
                }
            }
            all = mask ? imageHoles(box, *mask) : lattice(box);
        } else if (pattern == "hexagonal") {
            all = hexagonal(box);
        } else if (pattern == "perforated") {
            all = perforated(box);
        } else if (pattern == "star") {
            all = star(box);
        } else if (pattern == "floral") {
            all = floral(box);
        } else {
            all = lattice(box);
        }
        for (UV& h : all) {
            if (fits(h, inner)) {
                holes.push_back(std::move(h));
            }
        }
    }
    if (holes.empty()) {
        in.warnings.emplace_back("jali_no_holes", "The opening is too small for the pattern, so the panel is solid.");
    }
    auto band = nativefill::frameBand(o.outline, inner);
    const double frame = thickness / 2.0 + kFrameProud;
    nativefill::addPrism(in, band.first, band.second, -frame, frame, in.slots.frame);
    const double front = thickness / 2.0;
    if (depth >= thickness - kEps) {
        nativefill::addPrism(in, inner, holes, -front, front, in.slots.frame);
    } else {
        nativefill::addPrism(in, inner, {}, -front, front - depth, in.slots.frame);
        nativefill::addPrism(in, inner, holes, front - depth, front, in.slots.frame);
    }
    return true;
}

// ----- corner glass: what a window of a corner pair adds at each corner jamb -----

constexpr double kCornerFrameWidth = 0.05;
constexpr double kMinSpan = 1e-3;

double cornerFrameDepth(const OpeningBuild& o) {
    const std::string key = o.fill ? *o.fill : (o.type == OpeningType::Window ? "window" : "door");
    if (key == "shop_front") {
        return 0.1;
    }
    if (key == "glass_wall") {
        return 0.09;
    }
    return 0.07;
}

bool buildsPost(const Id& openingId, const Id& otherId, double post, const std::vector<PartAssetPlacement>* assets) {
    if (post <= 0.0) {
        return false;
    }
    if (assets != nullptr) {
        for (const PartAssetPlacement& a : *assets) {
            if (a.role == "corner_post" && (a.part == openingId || a.part == otherId)) {
                return false;
            }
        }
    }
    return otherId.empty() || openingId < otherId;
}

bool buildCorner(FillInput& in) {
    const OpeningBuild& o = *in.opening;
    in.suffix = "Corner";
    in.kind = o.type == OpeningType::Door ? "door" : "window";
    if ((!o.cornerStart && !o.cornerEnd) || o.innerOutline.empty()) {
        return false;
    }
    const Bounds ob = nativefill::boundsOf(o.outline);
    const double glassThickness = (o.fill && *o.fill == "glass_wall") ? 0.01 : 0.006;
    const double frameDepth = cornerFrameDepth(o);
    for (int s = 0; s < 2; ++s) {
        const bool start = s == 0;
        const std::optional<OpeningCorner>& corner = start ? o.cornerStart : o.cornerEnd;
        if (!corner) {
            continue;
        }
        const double sign = start ? -1.0 : 1.0;
        const OpeningBuild* other = nativefill::otherOpening(*in.floor, corner->opening);
        const double post = corner->post ? *corner->post : 0.0;
        if (!(o.fill && *o.fill == "glass_wall")) {
            const nativefill::Joint joint = nativefill::jointOf(o, corner, other, sign);
            const double jamb = start ? ob.u0 : ob.u1;
            const double gap = start ? jamb - corner->u : corner->u - jamb;
            if (gap > kMinSpan && !(post > 0.0 && gap - post / 2.0 <= kMinSpan)) {
                nativefill::Joint end = joint;
                if (post > 0.0) {
                    const double stop = start ? corner->u + post / 2.0 : corner->u - post / 2.0;
                    end = [stop](double) { return stop; };
                }
                const double low = ob.v0 + kCornerFrameWidth;
                const double high = ob.v1 - kCornerFrameWidth;
                const double frame = frameDepth / 2.0;
                const double pane = glassThickness / 2.0;
                struct Piece {
                    const std::string* slot;
                    double v0, v1, w0, w1;
                };
                const Piece pieces[3] = {{&in.slots.frame, ob.v1 - kCornerFrameWidth, ob.v1, -frame, frame},
                                         {&in.slots.frame, ob.v0, ob.v0 + kCornerFrameWidth, -frame, frame},
                                         {&in.slots.glass, low, high, -pane, pane}};
                for (const Piece& p : pieces) {
                    if (p.v1 - p.v0 <= 1e-6) {
                        continue;
                    }
                    if (start) {
                        nativefill::addBlock(in, end(0.0), jamb, p.v0, p.v1, p.w0, p.w1, *p.slot, end, {});
                    } else {
                        nativefill::addBlock(in, jamb, end(0.0), p.v0, p.v1, p.w0, p.w1, *p.slot, {}, end);
                    }
                }
            }
        }
        if (buildsPost(o.id, corner->opening, post, in.partAssets)) {
            const double h = post / 2.0;
            const double offset = o.depth;
            nativefill::addBlock(in, corner->u - h, corner->u + h, ob.v0, ob.v1, -h - offset, h - offset, in.slots.frame);
        }
    }
    return !in.soup.empty();
}

const nativefill::FillRegistrar kJali("jali", {}, buildJali);
const nativefill::FillRegistrar kCorner("corner", {}, buildCorner);

}

}
