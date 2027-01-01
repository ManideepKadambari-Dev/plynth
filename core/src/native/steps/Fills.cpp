#include "FillKit.h"

#include <map>

namespace plynth {

namespace nativefill {

namespace {

struct FillEntry {
    std::vector<OpeningType> types;
    FillBuild build;
};

std::map<std::string, FillEntry>& fills() {
    static std::map<std::string, FillEntry> entries;
    return entries;
}

}

bool registerFill(std::string id, std::vector<OpeningType> types, FillBuild build) {
    return fills().emplace(std::move(id), FillEntry{std::move(types), std::move(build)}).second;
}

const FillBuild* findFill(std::string_view id) {
    const auto it = fills().find(std::string(id));
    return it == fills().end() ? nullptr : &it->second.build;
}

const FillBuild* fillForType(OpeningType type) {
    for (const auto& [id, entry] : fills()) {
        for (OpeningType t : entry.types) {
            if (t == type) {
                return &entry.build;
            }
        }
    }
    return nullptr;
}

}

namespace {

using nativefill::FillInput;

constexpr double kFrameProud = 0.005;
constexpr double kFrameDepth = 0.07;

// ----- hinged door and window -----

bool buildDoor(FillInput& in) {
    constexpr double leafThickness = 0.04;
    constexpr double handleLength = 0.12;
    constexpr double handleThickness = 0.03;
    constexpr double handleHeight = 0.03;
    constexpr double handleInset = 0.06;
    constexpr double handleV = 1.0;
    constexpr double handleBelowTop = 0.1;
    const OpeningBuild& o = *in.opening;
    const double half = o.thickness / 2.0 + kFrameProud;
    const auto& inner = o.innerOutline;
    auto band = nativefill::frameBand(o.outline, inner);
    nativefill::addPrism(in, band.first, band.second, -half, half, in.slots.frame);
    const double leaf = leafThickness / 2.0;
    nativefill::asMoving(in, [&] { nativefill::addPrism(in, inner, {}, -leaf, leaf, in.slots.door); });
    double top = inner[0].y;
    for (const Vec2& p : inner) {
        top = std::max(top, p.y);
    }
    const double height = std::min(handleV, top - handleBelowTop);
    const auto span = nativefill::spanAt(inner, height);
    if (span) {
        double u0 = 0.0;
        double u1 = 0.0;
        if (o.hinge == HingeEnd::Start) {
            const double far = span->second - handleInset;
            u0 = far - handleLength;
            u1 = far;
        } else {
            const double far = span->first + handleInset;
            u0 = far;
            u1 = far + handleLength;
        }
        const double v0 = height - handleHeight / 2.0;
        const double v1 = height + handleHeight / 2.0;
        nativefill::asMoving(in, [&] {
            nativefill::addBlock(in, u0, u1, v0, v1, leaf, leaf + handleThickness, in.slots.handle);
            nativefill::addBlock(in, u0, u1, v0, v1, -leaf - handleThickness, -leaf, in.slots.handle);
        });
    }
    in.openAngle = nativefill::openAngleOf(OpeningType::Door);
    in.suffix = "Door";
    in.kind = "door";
    return true;
}

bool buildWindow(FillInput& in) {
    constexpr double glassThickness = 0.006;
    const OpeningBuild& o = *in.opening;
    auto band = nativefill::frameBand(o.outline, o.innerOutline);
    nativefill::addPrism(in, band.first, band.second, -kFrameDepth / 2.0, kFrameDepth / 2.0, in.slots.frame);
    nativefill::asMoving(in, [&] {
        nativefill::addPrism(in, o.innerOutline, {}, -glassThickness / 2.0, glassThickness / 2.0, in.slots.glass);
    });
    in.openAngle = nativefill::openAngleOf(OpeningType::Window);
    in.suffix = "Window";
    in.kind = "window";
    return true;
}

bool buildFixedWindow(FillInput& in) {
    nativefill::MullionSizes sizes;
    nativefill::addMullioned(in, in.opening->outline, in.opening->innerOutline, in.slots.frame, in.slots.glass, sizes);
    in.suffix = "Window";
    in.kind = "window";
    return true;
}

bool buildGlassWall(FillInput& in) {
    constexpr double frameWidth = 0.04;
    constexpr double frameDepth = 0.09;
    constexpr double mullionWidth = 0.035;
    constexpr double glassThickness = 0.01;
    constexpr double spacing = 1.2;
    const OpeningBuild& o = *in.opening;
    in.suffix = "Window";
    in.kind = "window";
    if (!nativefill::isBox(o.outline)) {
        nativefill::MullionSizes sizes;
        sizes.frameDepth = frameDepth;
        sizes.mullionWidth = mullionWidth;
        sizes.mullionDepth = frameDepth;
        sizes.glass = glassThickness;
        sizes.most = spacing;
        nativefill::addMullioned(in, o.outline, o.innerOutline, in.slots.frame, in.slots.glass, sizes);
        return true;
    }
    const auto [start, end] = nativefill::cornerEnds(*in.floor, o);
    const nativefill::Bounds b = nativefill::boundsOf(o.outline);
    const double frame = frameDepth / 2.0;
    nativefill::addBlock(in, b.u0, b.u1, b.v1 - frameWidth, b.v1, -frame, frame, in.slots.frame, start, end);
    nativefill::addBlock(in, b.u0, b.u1, b.v0, b.v0 + frameWidth, -frame, frame, in.slots.frame, start, end);
    const double low = b.v0 + frameWidth;
    const double high = b.v1 - frameWidth;
    if (!start) {
        nativefill::addBlock(in, b.u0, b.u0 + frameWidth, low, high, -frame, frame, in.slots.frame);
    }
    if (!end) {
        nativefill::addBlock(in, b.u1 - frameWidth, b.u1, low, high, -frame, frame, in.slots.frame);
    }
    const double a = start ? start(0.0) : b.u0 + frameWidth;
    const double c = end ? end(0.0) : b.u1 - frameWidth;
    const std::vector<double> lines = nativefill::divisions(a, c, nativefill::partCount(c - a, spacing));
    const double bar = mullionWidth / 2.0;
    for (double u : lines) {
        nativefill::addBlock(in, u - bar, u + bar, low, high, -frame, frame, in.slots.frame);
    }
    std::vector<double> edges{a};
    edges.insert(edges.end(), lines.begin(), lines.end());
    edges.push_back(c);
    const double glass = glassThickness / 2.0;
    for (std::size_t k = 0; k + 1 < edges.size(); ++k) {
        const bool first = k == 0;
        const bool last = k + 2 == edges.size();
        const double left = edges[k] + (first ? 0.0 : bar);
        const double right = edges[k + 1] - (last ? 0.0 : bar);
        nativefill::addBlock(in, left, right, low, high, -glass, glass, in.slots.glass, first ? start : nativefill::Joint{},
                             last ? end : nativefill::Joint{});
    }
    return true;
}

bool buildBoarded(FillInput& in) {
    constexpr double thickness = 0.025;
    constexpr double gap = 0.03;
    constexpr double overlap = 0.05;
    constexpr double smallest = 0.04;
    constexpr double heights[6] = {0.12, 0.15, 0.18, 0.13, 0.16, 0.11};
    const OpeningBuild& o = *in.opening;
    auto band = nativefill::frameBand(o.outline, o.innerOutline);
    const double half = kFrameDepth / 2.0;
    nativefill::addPrism(in, band.first, band.second, -half, half, in.slots.frame);
    const nativefill::Bounds ib = nativefill::boundsOf(o.innerOutline);
    // The same board heights every build: a hash of the opening id (CRC32, as the Blender build seeds them).
    std::uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char ch : o.id) {
        crc ^= ch;
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    crc ^= 0xFFFFFFFFu;
    double v0 = ib.v0 + gap / 2.0;
    int k = 0;
    auto betweenSpan = [](const nativefill::UV& pts, double a, double b) -> std::optional<std::pair<double, double>> {
        const auto low = nativefill::spanAt(pts, a);
        const auto high = nativefill::spanAt(pts, b);
        if (!low || !high) {
            return std::nullopt;
        }
        const double s = std::max(low->first, high->first);
        const double e = std::min(low->second, high->second);
        if (e - s > nativefill::kEpsilon) {
            return std::make_pair(s, e);
        }
        return std::nullopt;
    };
    while (ib.v1 - v0 >= smallest) {
        const double v1 = std::min(v0 + heights[(crc + static_cast<std::uint32_t>(k)) % 6], ib.v1);
        const auto inside = betweenSpan(o.innerOutline, v0 + nativefill::kEpsilon, v1 - nativefill::kEpsilon);
        const auto limit = betweenSpan(o.outline, v0 + nativefill::kEpsilon, v1 - nativefill::kEpsilon);
        if (inside && limit) {
            const double u0 = std::max(inside->first - overlap, limit->first);
            const double u1 = std::min(inside->second + overlap, limit->second);
            nativefill::addBlock(in, u0, u1, v0, v1, half, half + thickness, in.slots.frame);
        }
        v0 = v1 + gap;
        ++k;
    }
    in.suffix = "Window";
    in.kind = "window";
    return true;
}

const nativefill::FillRegistrar kDoor("door", {OpeningType::Door}, buildDoor);
const nativefill::FillRegistrar kWindow("window", {OpeningType::Window}, buildWindow);
const nativefill::FillRegistrar kFixedWindow("fixed_window", {}, buildFixedWindow);
const nativefill::FillRegistrar kGlassWall("glass_wall", {}, buildGlassWall);
const nativefill::FillRegistrar kBoarded("boarded", {}, buildBoarded);

}

}
