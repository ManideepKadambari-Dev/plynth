#pragma once

#include "StepKit.h"

namespace plynth::nativekit {

// The corner points of the convex hull of a point set (Manifold QuickHull). Fewer than four points, or points on one plane, come back as
// they are (flat sets reduced to their outline corners are not worked out).
std::vector<Vec3> convexHullVertices(const std::vector<Vec3>& points);

// At most count points that spread over the shape: the first is the one farthest from the middle, each next one is
// the farthest from those already chosen.
std::vector<Vec3> spreadPoints(const std::vector<Vec3>& points, std::size_t count);

}
