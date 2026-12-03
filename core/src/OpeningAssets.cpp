#include "plynth/core/OpeningAssets.h"

#include "plynth/core/Facade.h"
#include "plynth/core/Materials.h"
#include "plynth/core/OpeningShapes.h"
#include "plynth/core/SeededChoice.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace plynth {

// How much an asset must be stretched to fill an opening.
double openingAssetStretch(const Opening& opening, const ItemSize& size)
{
    if (!(opening.width > 0.0 && opening.height > 0.0)) return std::numeric_limits<double>::infinity();
    return std::max(std::fabs(size.width / opening.width - 1.0), std::fabs(size.height / opening.height - 1.0));
}

// Picks the asset an opening gets.
std::optional<std::string> chooseOpeningAsset(const Opening& opening, bool autoPick,
                                              const std::vector<AssetChoice>& assets, std::uint32_t seed)
{
    if (opening.frame && !opening.frame->empty()) return opening.frame;
    if (!autoPick || opening.shape != kRectangleShapeId || openingFill(opening) || opening.corner) return std::nullopt;
    std::string_view category;
    if (opening.type == OpeningType::Door) category = kDoorCategory;
    else if (opening.type == OpeningType::Window) category = kWindowCategory;
    else return std::nullopt;

    struct Fit {
        std::string id;
        double stretch;
    };
    std::vector<Fit> fits;
    for (const AssetChoice& a : assets) {
        if (std::find(a.categories.begin(), a.categories.end(), category) == a.categories.end()) continue;
        const double stretch = openingAssetStretch(opening, a.size);
        if (stretch <= kMaxOpeningAssetStretch + 1e-9) fits.push_back({a.id, stretch});
    }
    if (fits.empty()) return std::nullopt;
    if (seed == 0) {
        const auto best = std::min_element(fits.begin(), fits.end(), [](const Fit& a, const Fit& b) {
            if (std::fabs(a.stretch - b.stretch) > 1e-12) return a.stretch < b.stretch;
            return a.id < b.id;
        });
        return best->id;
    }
    std::vector<std::string> ids;
    for (const Fit& f : fits) ids.push_back(f.id);
    const auto index = seededChoice(seed, opening.id + "/frame", ids);
    return ids[*index];
}

// Places an asset into an opening.
OpeningAssetBuild openingAssetBuild(const OpeningBuild& opening, double elevation, std::string_view asset,
                                    const ItemSize& size, bool outsideOnRight)
{
    OpeningAssetBuild out;
    out.asset = std::string(asset);
    out.location = {opening.centre.x, opening.centre.y, elevation + opening.sill};

    bool frontRight = outsideOnRight;
    if (opening.type == OpeningType::Door) frontRight = opening.swing == WallSide::Right;
    const Vec2 front = frontRight ? opening.right : Vec2{-opening.right.x, -opening.right.y};
    // The asset's front is its -Y, which a turn of t about Z carries to (sin t, -cos t).
    out.rotationZ = std::atan2(front.x, -front.y);

    double sx = size.width > 0.0 ? opening.width / size.width : 1.0;
    const double sz = size.height > 0.0 ? opening.height / size.height : 1.0;
    if (opening.type == OpeningType::Door) {
        // Seen from the front, the viewer looks along -front and their left is that direction turned a quarter
        // anticlockwise. The asset's leaf hangs there; a hinge on the other jamb mirrors it.
        const Vec2 look{-front.x, -front.y};
        const Vec2 viewerLeft{-look.y, look.x};
        const Vec2 hinge = opening.hinge == HingeEnd::Start ? Vec2{-opening.tangent.x, -opening.tangent.y} : opening.tangent;
        if (hinge.x * viewerLeft.x + hinge.y * viewerLeft.y < 0.0) sx = -sx;
    }
    out.scale = {sx, 1.0, sz};
    return out;
}

namespace {

// A number for a sentence, without trailing zeros.
std::string number(double v)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.3f", v);
    std::string out(text);
    while (!out.empty() && out.back() == '0') out.pop_back();
    if (!out.empty() && out.back() == '.') out.pop_back();
    return out;
}

// Says whether a text is a registry name: letters, digits, "_" and "-", at most 128 characters.
bool wellFormed(std::string_view name)
{
    if (name.empty() || name.size() > 128) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// Moves a copy along the opening's right direction by the opening's depth.
void applyDepth(OpeningAssetBuild& build, const OpeningBuild& opening)
{
    build.location.x += opening.right.x * opening.depth;
    build.location.y += opening.right.y * opening.depth;
}

}

// Places an asset into an opening by its fit, one entry per copy.
std::vector<OpeningAssetBuild> openingAssetBuilds(const OpeningBuild& opening, double elevation, std::string_view asset,
                                                  const ItemSize& size, bool outsideOnRight)
{
    const OpeningAssetBuild base = openingAssetBuild(opening, elevation, asset, size, outsideOnRight);
    std::vector<OpeningAssetBuild> out;
    const double sign = base.scale.x < 0.0 ? -1.0 : 1.0;
    switch (opening.fit) {
    case OpeningFit::Stretch:
        out.push_back(base);
        break;
    case OpeningFit::KeepProportions: {
        OpeningAssetBuild one = base;
        if (size.width > 0.0 && size.height > 0.0) {
            const double s = std::min(opening.width / size.width, opening.height / size.height);
            one.scale = {sign * s, s, s};
        }
        out.push_back(one);
        break;
    }
    case OpeningFit::Repeat: {
        if (opening.type != OpeningType::Window || !(size.width > 0.0)) {
            out.push_back(base);
            break;
        }
        const int n = std::max(1, static_cast<int>(std::lround(opening.width / size.width)));
        const double each = opening.width / n;
        for (int k = 0; k < n; ++k) {
            OpeningAssetBuild copy = base;
            const double along = -opening.width / 2.0 + (k + 0.5) * each;
            copy.location.x = opening.centre.x + opening.tangent.x * along;
            copy.location.y = opening.centre.y + opening.tangent.y * along;
            copy.scale.x = sign * each / size.width;
            out.push_back(copy);
        }
        break;
    }
    case OpeningFit::LeafOnly: {
        OpeningAssetBuild one = base;
        if (!opening.innerOutline.empty() && size.width > 0.0 && size.height > 0.0) {
            double minU = opening.innerOutline[0].x, maxU = minU;
            double minV = opening.innerOutline[0].y, maxV = minV;
            for (const Vec2& p : opening.innerOutline) {
                minU = std::min(minU, p.x);
                maxU = std::max(maxU, p.x);
                minV = std::min(minV, p.y);
                maxV = std::max(maxV, p.y);
            }
            const double along = (minU + maxU) / 2.0;
            one.location.x = opening.centre.x + opening.tangent.x * along;
            one.location.y = opening.centre.y + opening.tangent.y * along;
            one.location.z = elevation + opening.sill + minV;
            one.scale = {sign * (maxU - minU) / size.width, 1.0, (maxV - minV) / size.height};
        }
        out.push_back(one);
        break;
    }
    }
    for (OpeningAssetBuild& copy : out) applyDepth(copy, opening);
    return out;
}

// Says whether Plynth builds its frame round the asset of an opening.
bool plynthFrameOn(const Opening& opening)
{
    return opening.trim.frame.value_or(opening.fit == OpeningFit::LeafOnly);
}

// The depth that puts a fill flush with a face of the opening's wall.
double openingDepthAt(OpeningFace face, const Floor& floor, const Opening& opening, double fillDepth)
{
    if (face == OpeningFace::Centre) return 0.0;
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall) return 0.0;
    const double reach = std::max(0.0, wall->thickness / 2.0 - fillDepth / 2.0);
    const OpeningRooms sides = openingRooms(floor, opening);
    const bool outsideOnRight = !(sides.right && !sides.left);
    const bool toRight = (face == OpeningFace::Outside) == outsideOnRight;
    return toRight ? reach : -reach;
}

// The name of a face as the CLI spells it.
std::string_view openingFaceName(OpeningFace face)
{
    switch (face) {
    case OpeningFace::Centre: return "centre";
    case OpeningFace::Outside: return "outside";
    case OpeningFace::Inside: return "inside";
    }
    return "centre";
}

// The face for a name, or none.
std::optional<OpeningFace> openingFaceFromName(std::string_view name)
{
    if (name == "centre") return OpeningFace::Centre;
    if (name == "outside") return OpeningFace::Outside;
    if (name == "inside") return OpeningFace::Inside;
    return std::nullopt;
}

// Checks the fitting a command would set on an opening.
Status checkOpeningFitting(const Floor& floor, const Opening& opening, OpeningFit fit, const OpeningTrim& trim,
                           const std::optional<double>& depth)
{
    if (fit == OpeningFit::Repeat && opening.type != OpeningType::Window) {
        return fail(ErrorCode::InvalidValue, "Repeat fits windows only.");
    }
    if (trim.casingProfile && !wellFormed(*trim.casingProfile)) {
        return fail(ErrorCode::InvalidValue, "The casing profile \"" + *trim.casingProfile + "\" is not a valid name.");
    }
    if (depth) {
        if (!std::isfinite(*depth) || std::fabs(*depth) > kMaxOpeningDepth + 1e-9) {
            return fail(ErrorCode::InvalidValue, "The depth must be from -1 to 1 metre.");
        }
        if (const Wall* wall = findWall(floor, opening.wall)) {
            if (std::fabs(*depth) > wall->thickness / 2.0 + 1e-9) {
                return fail(ErrorCode::InvalidValue, "The depth " + number(std::fabs(*depth)) +
                                                         " m is more than half the wall's thickness (" +
                                                         number(wall->thickness) + " m).");
            }
        }
    }
    return {};
}

}
