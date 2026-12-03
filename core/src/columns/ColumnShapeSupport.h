#pragma once

#include "plynth/core/Columns.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <vector>

namespace plynth::columnshapes {

// A regular ring of n corners, the first at angle start, whose widest reach from the centre is radius.
inline std::vector<Vec2> regularRing(int n, double radius, double start)
{
    std::vector<Vec2> out;
    out.reserve(static_cast<std::size_t>(n));
    for (int k = 0; k < n; ++k) {
        const double a = start + 2.0 * std::numbers::pi * k / n;
        out.push_back({radius * std::cos(a), radius * std::sin(a)});
    }
    return out;
}

// The number of corners of a round section: from the larger of the two widths, a multiple of four, at least
// kMinColumnSides. The same for every t of one column, so a loft lines up.
inline int roundCorners(double width, double topWidth)
{
    const int n = arcSegmentCount(std::max(width, topWidth) / 2.0, 2.0 * std::numbers::pi);
    return std::max(kMinColumnSides, (n + 3) / 4 * 4);
}

// The width at fraction t of the height, from the foot width to the top width.
inline double widthAt(double width, double topWidth, double t)
{
    return width + (topWidth - width) * t;
}

// The common part of the built-in shapes: a fixed id, name and sort key.
class BuiltInShape : public ColumnShape {
public:
    BuiltInShape(std::string_view id, std::string_view name, int key) : id_(id), name_(name), key_(key) {}

    std::string_view id() const override { return id_; }
    std::string_view name() const override { return name_; }
    int sortKey() const override { return key_; }

private:
    std::string_view id_;
    std::string_view name_;
    int key_;
};

}
