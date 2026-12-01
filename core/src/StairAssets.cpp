#include "plynth/core/StairAssets.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/Items.h"

#include <algorithm>
#include <cmath>

namespace plynth {

// Says whether the stair has an asset.
bool isAssetStair(const Stair& stair)
{
    return stair.asset.has_value();
}

// The box and walk line in the stair's own frame.
StairAssetFrame stairAssetFrame(const Stair& stair)
{
    StairAssetFrame frame;
    if (!stair.asset || stair.type == kRampStairId) return frame;
    const double w = stair.asset->size.width;
    const double d = stair.asset->size.depth;
    const double s = stair.turn == StairTurn::Right ? 1.0 : -1.0;
    const Vec2 a{-w / 2, 0.0};
    const Vec2 b{w / 2, 0.0};
    const Vec2 c{w / 2, d};
    const Vec2 e{-w / 2, d};

    if (stair.type == kLShapeStairId) {
        const Vec2 extra{s * w / 2, d / 2};
        frame.footprint = s > 0.0 ? std::vector<Vec2>{a, b, extra, c, e} : std::vector<Vec2>{a, b, c, e, extra};
        frame.walkLine = {{-s * w / 4, 0.0}, {-s * w / 4, 3 * d / 4}, {s * w / 2, 3 * d / 4}};
    } else if (stair.type == kUShapeStairId) {
        frame.footprint = {a, {0.0, 0.0}, b, c, e};
        frame.walkLine = {{-s * w / 4, 0.0}, {-s * w / 4, 3 * d / 4}, {s * w / 4, 3 * d / 4}, {s * w / 4, 0.0}};
    } else {
        frame.footprint = {a, b, c, e};
        frame.walkLine = {{0.0, 0.0}, {0.0, d}};
    }
    return frame;
}

// How far the asset is stretched.
double stairAssetStretch(const Stair& stair, double rise)
{
    if (!stair.asset || !(stair.asset->top > 0.0)) return 0.0;
    return std::fabs(rise / stair.asset->top - 1.0);
}

// The height scale, kept within the limit.
double stairAssetScaleZ(const Stair& stair, double rise)
{
    if (!stair.asset || !(stair.asset->top > 0.0)) return 1.0;
    return std::clamp(rise / stair.asset->top, 1.0 - kMaxStairAssetStretch, 1.0 + kMaxStairAssetStretch);
}

// Where the asset goes in the world.
OpeningAssetBuild stairAssetBuild(const Stair& stair, const StairLayout& layout, double elevation)
{
    OpeningAssetBuild out;
    if (!stair.asset) return out;
    const double r = stair.rotation * 3.14159265358979323846 / 180.0;
    const double d = stair.asset->size.depth / 2;
    Item turned;
    turned.x = stair.x + d * -std::sin(r);
    turned.y = stair.y + d * std::cos(r);
    turned.rotation = std::fmod(stair.rotation + 180.0, 360.0);
    const ItemPlacement placement = itemPlacement(turned, elevation);
    out.asset = stair.asset->id;
    out.location = placement.location;
    out.rotationZ = placement.rotationZ;
    out.scale = {1.0, 1.0, stairAssetScaleZ(stair, layout.rise)};
    return out;
}

}
