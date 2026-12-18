#include "Hull.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace plynth::nativekit {

namespace {

struct HullFace {
    int v[3] = {0, 0, 0};
    Vec3 n{};
    double d = 0.0;
    std::vector<int> outside;
    bool alive = true;
};

double distance(const HullFace& f, Vec3 p) { return dot(f.n, p) - f.d; }

HullFace makeFace(const std::vector<Vec3>& pts, int a, int b, int c, Vec3 inner) {
    HullFace f;
    f.v[0] = a;
    f.v[1] = b;
    f.v[2] = c;
    f.n = normalized(cross(pts[b] - pts[a], pts[c] - pts[a]));
    f.d = dot(f.n, pts[a]);
    if (dot(f.n, inner) - f.d > 0.0) {
        std::swap(f.v[1], f.v[2]);
        f.n = f.n * -1.0;
        f.d = -f.d;
    }
    return f;
}

}

std::vector<Vec3> convexHullVertices(const std::vector<Vec3>& pts) {
    if (pts.size() < 4) {
        return pts;
    }
    Vec3 lo = pts[0];
    Vec3 hi = pts[0];
    for (const Vec3& p : pts) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const double scale = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-12});
    const double eps = scale * 1e-9;
    // The first tetrahedron: the farthest pair along the longest axis, then the farthest from their line and plane.
    int i0 = 0;
    int i1 = 0;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (pts[i].x < pts[static_cast<std::size_t>(i0)].x) {
            i0 = static_cast<int>(i);
        }
        if (pts[i].x > pts[static_cast<std::size_t>(i1)].x) {
            i1 = static_cast<int>(i);
        }
    }
    if (length(pts[static_cast<std::size_t>(i1)] - pts[static_cast<std::size_t>(i0)]) < eps) {
        for (std::size_t i = 0; i < pts.size(); ++i) {
            if (length(pts[i] - pts[static_cast<std::size_t>(i0)]) > length(pts[static_cast<std::size_t>(i1)] - pts[static_cast<std::size_t>(i0)])) {
                i1 = static_cast<int>(i);
            }
        }
    }
    const Vec3 axis = normalized(pts[static_cast<std::size_t>(i1)] - pts[static_cast<std::size_t>(i0)]);
    int i2 = -1;
    double best = eps;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        const Vec3 rel = pts[i] - pts[static_cast<std::size_t>(i0)];
        const double off = length(rel - axis * dot(rel, axis));
        if (off > best) {
            best = off;
            i2 = static_cast<int>(i);
        }
    }
    if (i2 < 0) {
        return pts;
    }
    const Vec3 pn = normalized(cross(pts[static_cast<std::size_t>(i1)] - pts[static_cast<std::size_t>(i0)],
                                     pts[static_cast<std::size_t>(i2)] - pts[static_cast<std::size_t>(i0)]));
    int i3 = -1;
    best = eps;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        const double off = std::abs(dot(pts[i] - pts[static_cast<std::size_t>(i0)], pn));
        if (off > best) {
            best = off;
            i3 = static_cast<int>(i);
        }
    }
    if (i3 < 0) {
        return pts;
    }
    const Vec3 inner = (pts[static_cast<std::size_t>(i0)] + pts[static_cast<std::size_t>(i1)] + pts[static_cast<std::size_t>(i2)] +
                        pts[static_cast<std::size_t>(i3)]) * 0.25;
    std::vector<HullFace> faces;
    faces.push_back(makeFace(pts, i0, i1, i2, inner));
    faces.push_back(makeFace(pts, i0, i1, i3, inner));
    faces.push_back(makeFace(pts, i0, i2, i3, inner));
    faces.push_back(makeFace(pts, i1, i2, i3, inner));
    for (std::size_t i = 0; i < pts.size(); ++i) {
        const int idx = static_cast<int>(i);
        if (idx == i0 || idx == i1 || idx == i2 || idx == i3) {
            continue;
        }
        for (HullFace& f : faces) {
            if (distance(f, pts[i]) > eps) {
                f.outside.push_back(idx);
                break;
            }
        }
    }
    for (std::size_t guard = 0; guard < pts.size() * 4 + 16; ++guard) {
        int pick = -1;
        for (std::size_t k = 0; k < faces.size(); ++k) {
            if (faces[k].alive && !faces[k].outside.empty()) {
                pick = static_cast<int>(k);
                break;
            }
        }
        if (pick < 0) {
            break;
        }
        const HullFace& source = faces[static_cast<std::size_t>(pick)];
        int far = source.outside[0];
        double farDistance = distance(source, pts[static_cast<std::size_t>(far)]);
        for (int idx : source.outside) {
            const double dd = distance(source, pts[static_cast<std::size_t>(idx)]);
            if (dd > farDistance) {
                farDistance = dd;
                far = idx;
            }
        }
        const Vec3 p = pts[static_cast<std::size_t>(far)];
        std::vector<std::size_t> visible;
        for (std::size_t k = 0; k < faces.size(); ++k) {
            if (faces[k].alive && distance(faces[k], p) > eps) {
                visible.push_back(k);
            }
        }
        std::map<std::pair<int, int>, bool> edges;
        for (std::size_t k : visible) {
            for (int c = 0; c < 3; ++c) {
                edges[{faces[k].v[c], faces[k].v[(c + 1) % 3]}] = true;
            }
        }
        std::vector<int> orphans;
        for (std::size_t k : visible) {
            orphans.insert(orphans.end(), faces[k].outside.begin(), faces[k].outside.end());
            faces[k].alive = false;
            faces[k].outside.clear();
        }
        std::vector<HullFace> added;
        for (const auto& [edge, unused] : edges) {
            (void)unused;
            if (edges.count({edge.second, edge.first}) == 0) {
                added.push_back(makeFace(pts, edge.first, edge.second, far, inner));
            }
        }
        for (int idx : orphans) {
            if (idx == far) {
                continue;
            }
            for (HullFace& f : added) {
                if (distance(f, pts[static_cast<std::size_t>(idx)]) > eps) {
                    f.outside.push_back(idx);
                    break;
                }
            }
        }
        for (HullFace& f : added) {
            faces.push_back(std::move(f));
        }
    }
    std::vector<int> used;
    for (const HullFace& f : faces) {
        if (f.alive) {
            for (int c = 0; c < 3; ++c) {
                used.push_back(f.v[c]);
            }
        }
    }
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    std::vector<Vec3> out;
    for (int idx : used) {
        out.push_back(pts[static_cast<std::size_t>(idx)]);
    }
    return out;
}

std::vector<Vec3> spreadPoints(const std::vector<Vec3>& points, std::size_t count) {
    if (points.size() <= count) {
        return points;
    }
    Vec3 centre{};
    for (const Vec3& p : points) {
        centre = centre + p * (1.0 / static_cast<double>(points.size()));
    }
    std::size_t first = 0;
    double most = -1.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const double d = length(points[i] - centre);
        if (d > most) {
            most = d;
            first = i;
        }
    }
    std::vector<std::size_t> chosen{first};
    std::vector<double> nearest(points.size(), 1e300);
    while (chosen.size() < count) {
        std::size_t pick = 0;
        double far = -1.0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            nearest[i] = std::min(nearest[i], length(points[i] - points[chosen.back()]));
            if (nearest[i] > far) {
                far = nearest[i];
                pick = i;
            }
        }
        chosen.push_back(pick);
    }
    std::vector<Vec3> out;
    for (std::size_t i : chosen) {
        out.push_back(points[i]);
    }
    return out;
}

}
