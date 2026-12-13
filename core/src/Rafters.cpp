#include "plynth/core/Rafters.h"

#include "roofs/EaveField.h"
#include "roofs/RoofParts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace plynth {

namespace {

constexpr double kMinSpacing = 0.2;
constexpr double kMaxSpacing = 3.0;
constexpr double kMinSize = 0.02;
constexpr double kMaxWidth = 0.5;
constexpr double kMaxDepth = 1.0;
constexpr double kMaxTail = 1.0;
// How far from the wall face and from the eaves the underside is read, in metres.
constexpr double kInset = 0.01;
// Below this many metres of overhang there is nothing for a rafter to show under.
constexpr double kMinOverhang = 0.05;
// How far a point of the underside under a rafter may be off one flat slope, in metres.
constexpr double kOffSlope = 5e-4;
// How far, in metres, the underside may stand off a straight rafter under lifted eaves.
constexpr double kBend = 0.03;

// Says whether a value is a finite number from low to high.
bool within(double value, double low, double high)
{
    return std::isfinite(value) && value >= low - 1e-9 && value <= high + 1e-9;
}

// A rafter as seen from above: the middle of its foot, the way it runs out, its length and half its width.
struct Footprint {
    Vec2 foot;
    Vec2 out;
    double length = 0.0;
    double half = 0.0;
};

// Says whether two rafters seen from above overlap, by their sides and ends.
bool overlap(const Footprint& a, const Footprint& b)
{
    const auto corners = [](const Footprint& f) {
        const Vec2 across{-f.out.y * f.half, f.out.x * f.half};
        const Vec2 end{f.foot.x + f.out.x * f.length, f.foot.y + f.out.y * f.length};
        return std::array<Vec2, 4>{Vec2{f.foot.x - across.x, f.foot.y - across.y}, Vec2{end.x - across.x, end.y - across.y},
                                   Vec2{end.x + across.x, end.y + across.y}, Vec2{f.foot.x + across.x, f.foot.y + across.y}};
    };
    const std::array<Vec2, 4> ca = corners(a);
    const std::array<Vec2, 4> cb = corners(b);
    for (const Vec2 axis : {a.out, Vec2{-a.out.y, a.out.x}, b.out, Vec2{-b.out.y, b.out.x}}) {
        double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
        for (const Vec2& p : ca) {
            const double s = p.x * axis.x + p.y * axis.y;
            a0 = std::min(a0, s);
            a1 = std::max(a1, s);
        }
        for (const Vec2& p : cb) {
            const double s = p.x * axis.x + p.y * axis.y;
            b0 = std::min(b0, s);
            b1 = std::max(b1, s);
        }
        if (a1 <= b0 + 1e-6 || b1 <= a0 + 1e-6) return false;
    }
    return true;
}

// The faces of the section as its type builds them before the eaves are lifted, so the slope under a rafter is read
// off flat planes. The faces given when the lift does nothing.
std::vector<RoofFace> unliftedFaces(const RoofInput& input, const std::vector<RoofFace>& faces, const eaves::EaveField& field)
{
    if (field.empty()) return faces;
    const RoofType* type = findRoofType(input.settings.type);
    if (type && !type->fits(input).ok()) type = findRoofType(type->fallback());
    if (!type) return faces;
    return type->build(input);
}

}

// Checks the rafter values.
Status checkExposedRaftersValues(const ExposedRafters& rafters, const std::string& path)
{
    const auto where = [&path](const char* key) { return path.empty() ? std::string() : path + "/" + key; };
    if (!within(rafters.spacing, kMinSpacing, kMaxSpacing)) {
        return fail(ErrorCode::InvalidValue, "The rafter spacing must be from 0.2 to 3 metres.", where("spacing"));
    }
    if (!within(rafters.width, kMinSize, kMaxWidth)) {
        return fail(ErrorCode::InvalidValue, "The rafter width must be from 0.02 to 0.5 metres.", where("width"));
    }
    if (rafters.width >= rafters.spacing) {
        return fail(ErrorCode::InvalidValue, "The rafter width must be less than the rafter spacing.", where("width"));
    }
    if (!within(rafters.depth, kMinSize, kMaxDepth)) {
        return fail(ErrorCode::InvalidValue, "The rafter depth must be from 0.02 to 1 metre.", where("depth"));
    }
    if (!within(rafters.tail, 0.0, kMaxTail)) {
        return fail(ErrorCode::InvalidValue, "The rafter tail must be from 0 to 1 metre.", where("tail"));
    }
    if (rafters.material && rafters.material->empty()) {
        return fail(ErrorCode::InvalidValue, "The rafter material must not be empty.", where("material"));
    }
    return {};
}

// Places rafters along every free edge of the section's outline where the underside over the overhang is one flat
// slope falling outward (or level): spacing apart, centred on the edge, from the wall face to the eaves plus tail.
// A rafter whose width would cross a hip or valley line, or that would overlap one already placed, is left out.
std::vector<RafterPlace> rafterLayout(const RoofInput& input, const std::vector<RoofFace>& faces,
                                      const ExposedRafters& rafters)
{
    std::vector<RafterPlace> out;
    const double overhang = input.settings.overhang;
    if (!(overhang >= kMinOverhang) || !(rafters.spacing > 0.0) || !(rafters.width > 0.0)) return out;
    const eaves::EaveField field(input, faces);
    const std::vector<eaves::FacePlane> lifted = eaves::planesOf(faces, RoofPart::Underside);
    const std::vector<eaves::FacePlane> plain = eaves::planesOf(unliftedFaces(input, faces, field), RoofPart::Underside);
    if (lifted.empty() || plain.empty()) return out;
    const auto liftedHeight = [&lifted](Vec2 p) -> std::optional<double> {
        const eaves::FacePlane* plane = eaves::planeAt(lifted, p);
        if (!plane) return std::nullopt;
        return plane->height(p);
    };
    const auto plainHeight = [&plain](Vec2 p) -> std::optional<double> {
        const eaves::FacePlane* plane = eaves::planeAt(plain, p);
        if (!plane) return std::nullopt;
        return plane->height(p);
    };

    const double half = rafters.width / 2.0;
    std::vector<Footprint> placed;
    std::vector<const std::vector<Vec2>*> rings{&input.section.outline};
    for (const std::vector<Vec2>& hole : input.section.holes) rings.push_back(&hole);
    for (std::size_t r = 0; r < rings.size(); ++r) {
        const std::vector<Vec2>& ring = *rings[r];
        const std::size_t n = ring.size();
        if (n < 3) continue;
        const double side = (signedArea(ring) > 0.0) == (r == 0) ? 1.0 : -1.0;
        for (std::size_t i = 0; i < n; ++i) {
            for (const auto& [p, q] : roofparts::freeParts(ring[i], ring[(i + 1) % n], input.above)) {
                const double length = std::hypot(q.x - p.x, q.y - p.y);
                if (length < rafters.width) continue;
                const Vec2 along{(q.x - p.x) / length, (q.y - p.y) / length};
                const Vec2 out2{along.y * side, -along.x * side};
                const int count = static_cast<int>(std::floor((length - rafters.width) / rafters.spacing + 1e-9)) + 1;
                const double first = (length - (count - 1) * rafters.spacing) / 2.0;
                for (int k = 0; k < count; ++k) {
                    const double s = first + k * rafters.spacing;
                    const Vec2 foot{p.x + along.x * s, p.y + along.y * s};
                    const auto at = [&](double t, double u) {
                        return Vec2{foot.x + out2.x * t + along.x * u, foot.y + out2.y * t + along.y * u};
                    };
                    const std::array<double, 3> ts{kInset, overhang / 2.0, overhang - kInset};
                    const std::optional<double> inner = plainHeight(at(ts[0], 0.0));
                    const std::optional<double> outer = plainHeight(at(ts[2], 0.0));
                    if (!inner || !outer) continue;
                    const double fall = (*inner - *outer) / (ts[2] - ts[0]);
                    if (fall < -1e-6) continue;
                    bool flat = true;
                    for (const double t : ts) {
                        for (const double u : {-half, 0.0, half}) {
                            const std::optional<double> h = plainHeight(at(t, u));
                            if (!h || std::fabs(*h - (*inner - fall * (t - ts[0]))) > kOffSlope) flat = false;
                        }
                    }
                    if (!flat) continue;
                    const std::optional<double> top = liftedHeight(at(kInset, 0.0));
                    const std::optional<double> end = liftedHeight(at(overhang - kInset, 0.0));
                    if (!top || !end) continue;
                    const double drop = (*top - *end) / (overhang - 2.0 * kInset);
                    // A rafter is straight, so where lifted eaves curve the underside under it, it would float off it
                    // or run into it: it is left out there.
                    bool bent = false;
                    for (const double t : ts) {
                        for (const double u : {-half, 0.0, half}) {
                            const std::optional<double> h = liftedHeight(at(t, u));
                            if (!h || std::fabs(*h - (*top - drop * (t - kInset))) > kBend) bent = true;
                        }
                    }
                    if (bent) continue;
                    const double reach = overhang + rafters.tail;
                    Footprint print{foot, out2, reach, half};
                    if (std::any_of(placed.begin(), placed.end(), [&](const Footprint& f) { return overlap(f, print); })) {
                        continue;
                    }
                    placed.push_back(print);
                    const Vec2 tip = at(reach, 0.0);
                    out.push_back({{foot.x, foot.y, *top + drop * kInset}, {tip.x, tip.y, *top - drop * (reach - kInset)}});
                }
            }
        }
    }
    return out;
}

}
