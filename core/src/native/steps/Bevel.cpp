#include "Bevel.h"

#include "StepKit.h"
#include "StepSupport.h"
#include "Topology.h"
#include "UvProject.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <tuple>
#include <cmath>
#include <map>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace plynth {

namespace nativekit {

namespace {

constexpr double kBevelAngleCos = 0.8660254037844387; // 30 degrees
constexpr double kSame = 1e-9;

struct HalfEdge {
    std::uint32_t region = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    int partner = -1;
    int prev = -1;
    int next = -1;
    Vec3 dir{};
    double length = 0.0;
    Vec3 inward{};
    bool bevel = false;
};

struct PairHash {
    std::size_t operator()(const std::pair<std::uint32_t, std::uint32_t>& p) const {
        return (static_cast<std::size_t>(p.first) << 32) ^ p.second;
    }
};

using DirectedMap = std::unordered_map<std::pair<std::uint32_t, std::uint32_t>, int, PairHash>;

struct Output {
    struct Run {
        std::string slot;
        std::vector<Float3> positions;
        std::vector<Float2> uvs;
    };
    std::vector<Run> runs;
    bool hasUv = false;

    Run& run(const std::string& slot) {
        for (Run& r : runs) {
            if (r.slot == slot) {
                return r;
            }
        }
        runs.push_back(Run{slot, {}, {}});
        return runs.back();
    }
};

bool same(Vec3 a, Vec3 b) { return length(a - b) < kSame; }

}

bool bevelMesh(NativeMesh& mesh, const BevelParams& params, SlotLooks& looks) {
    const double w = params.width;
    const int segments = std::max(1, params.segments);
    if (w <= 0.0 || mesh.indices.size() < 12) {
        return false;
    }
    const Topology topo = makeTopology(mesh);
    const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    const std::vector<std::uint32_t> region = planarRegions(topo, hasUv ? &mesh : nullptr);
    const std::size_t triCount = topo.tris.size();
    const std::size_t regionCount = region.empty() ? 0 : *std::max_element(region.begin(), region.end()) + 1;

    std::vector<Vec3> regionNormal(regionCount);
    std::vector<std::size_t> regionFirst(regionCount, triCount);
    for (std::size_t k = triCount; k > 0; --k) {
        if (length(topo.normals[k - 1]) > 0.5) {
            regionNormal[region[k - 1]] = topo.normals[k - 1];
        }
        regionFirst[region[k - 1]] = k - 1;
    }

    std::unordered_map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>, PairHash> edgeTris;
    for (std::size_t k = 0; k < triCount; ++k) {
        for (int c = 0; c < 3; ++c) {
            const std::uint32_t a = topo.tris[k][c];
            const std::uint32_t b = topo.tris[k][(c + 1) % 3];
            if (a != b) {
                edgeTris[{std::min(a, b), std::max(a, b)}].push_back(static_cast<std::uint32_t>(k));
            }
        }
    }
    std::unordered_set<std::uint32_t> complex;
    std::vector<HalfEdge> hes;
    DirectedMap directed;
    for (std::size_t k = 0; k < triCount; ++k) {
        for (int c = 0; c < 3; ++c) {
            const std::uint32_t a = topo.tris[k][c];
            const std::uint32_t b = topo.tris[k][(c + 1) % 3];
            if (a == b) {
                continue;
            }
            const auto& list = edgeTris[{std::min(a, b), std::max(a, b)}];
            if (list.size() != 2) {
                complex.insert(a);
                complex.insert(b);
            }
            bool boundary = list.size() != 2;
            if (!boundary) {
                const std::uint32_t other = list[0] == k ? list[1] : list[0];
                boundary = region[other] != region[k];
            }
            if (!boundary) {
                continue;
            }
            HalfEdge h;
            h.region = region[k];
            h.a = a;
            h.b = b;
            const Vec3 d = topo.points[b] - topo.points[a];
            h.length = length(d);
            h.dir = h.length > 0.0 ? d * (1.0 / h.length) : Vec3{};
            h.inward = normalized(cross(regionNormal[h.region], h.dir));
            const auto added = directed.emplace(std::make_pair(a, b), static_cast<int>(hes.size()));
            if (!added.second) {
                // Two faces run the same way along this edge, as where boxes touch. Both corners stay sharp. A copy
                // from another region is kept so that region's outline stays closed.
                complex.insert(a);
                complex.insert(b);
                if (hes[static_cast<std::size_t>(added.first->second)].region == h.region) {
                    continue;
                }
            }
            hes.push_back(h);
        }
    }
    if (hes.empty()) {
        return false;
    }
    for (std::size_t i = 0; i < hes.size(); ++i) {
        const auto it = directed.find({hes[i].b, hes[i].a});
        if (it != directed.end()) {
            hes[i].partner = it->second;
        }
    }
    // Loops: the next half edge of a region leaves the end of this one.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<int>> leaving;
    for (std::size_t i = 0; i < hes.size(); ++i) {
        leaving[{hes[i].region, hes[i].a}].push_back(static_cast<int>(i));
    }
    for (std::size_t i = 0; i < hes.size(); ++i) {
        const auto it = leaving.find({hes[i].region, hes[i].b});
        if (it == leaving.end()) {
            return false;
        }
        if (it->second.size() > 1) {
            complex.insert(hes[i].b);
        }
        // With several leaving, take the one that turns most to the left of the incoming direction.
        int pick = it->second[0];
        double best = -1e300;
        for (int cand : it->second) {
            const double turn = dot(hes[cand].dir, hes[i].inward);
            if (turn > best) {
                best = turn;
                pick = cand;
            }
        }
        hes[i].next = pick;
        hes[static_cast<std::size_t>(pick)].prev = static_cast<int>(i);
    }
    {
        std::vector<int> arrivals(hes.size(), 0);
        for (const HalfEdge& h : hes) {
            if (h.next < 0) {
                return false;
            }
            ++arrivals[static_cast<std::size_t>(h.next)];
        }
        for (int n : arrivals) {
            if (n != 1) {
                return false;
            }
        }
    }
    // Which boundary edges are rounded.
    const std::size_t count = hes.size();
    for (std::size_t i = 0; i < count; ++i) {
        HalfEdge& h = hes[i];
        h.bevel = false;
        if (h.partner < 0 || complex.count(h.a) || complex.count(h.b) || h.length < 2.0 * w) {
            continue;
        }
        if (params.keepEdge && !params.keepEdge(h.dir)) {
            continue;
        }
        const HalfEdge& p = hes[static_cast<std::size_t>(h.partner)];
        if (p.region == h.region) {
            continue;
        }
        if (dot(regionNormal[h.region], regionNormal[p.region]) > kBevelAngleCos) {
            continue;
        }
        if (params.skipRegion && (params.skipRegion(regionNormal[h.region], topo.slots[regionFirst[h.region]]) ||
                                  params.skipRegion(regionNormal[p.region], topo.slots[regionFirst[p.region]]))) {
            continue;
        }
        h.bevel = true;
    }
    bool any = false;
    for (std::size_t i = 0; i < count; ++i) {
        if (hes[i].bevel && !hes[static_cast<std::size_t>(hes[i].partner)].bevel) {
            hes[i].bevel = false;
        }
        any = any || hes[i].bevel;
    }
    if (!any) {
        // No edge here needs rounding, which is not a failure.
        return true;
    }

    // Corner points. Repeats until every rounded edge fits its neighbours.
    std::vector<Vec3> startPoint(count);
    std::vector<Vec3> endPoint(count);
    for (int pass = 0; pass < 6; ++pass) {
        bool trouble = false;
        std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, double> need;
        auto needKey = [&](const HalfEdge& h, std::uint32_t at) {
            return std::make_tuple(std::min(h.a, h.b), std::max(h.a, h.b), at);
        };
        for (std::size_t i = 0; i < count && !trouble; ++i) {
            const HalfEdge& hn = hes[i];
            const HalfEdge& hp = hes[static_cast<std::size_t>(hn.prev)];
            const std::uint32_t v = hn.a;
            if (hp.bevel == hn.bevel) {
                if (hp.bevel && 1.0 + dot(hp.inward, hn.inward) < 0.05) {
                    hes[static_cast<std::size_t>(hp.partner)].bevel = false;
                    hes[static_cast<std::size_t>(hn.prev)].bevel = false;
                    trouble = true;
                }
                continue;
            }
            double s = 0.0;
            if (hp.bevel) {
                const double c = dot(hn.dir, hp.inward);
                s = std::abs(c) > 1e-3 ? w / c : -1.0;
                if (!(s > 0.0 && s <= 0.5 * hn.length)) {
                    const std::size_t bad = static_cast<std::size_t>(hn.prev);
                    hes[bad].bevel = false;
                    hes[static_cast<std::size_t>(hes[bad].partner)].bevel = false;
                    trouble = true;
                    continue;
                }
                double& slot = need[needKey(hn, v)];
                slot = std::max(slot, s);
            } else {
                const double c = dot(hp.dir, hn.inward);
                s = std::abs(c) > 1e-3 ? -w / c : -1.0;
                if (!(s > 0.0 && s <= 0.5 * hp.length)) {
                    hes[i].bevel = false;
                    hes[static_cast<std::size_t>(hn.partner)].bevel = false;
                    trouble = true;
                    continue;
                }
                double& slot = need[needKey(hp, v)];
                slot = std::max(slot, s);
            }
        }
        if (trouble) {
            continue;
        }
        auto slidePoint = [&](const HalfEdge& edge, std::uint32_t at) {
            const auto it = need.find(needKey(edge, at));
            const Vec3 v = topo.points[at];
            if (it == need.end()) {
                return v;
            }
            const std::uint32_t other = edge.a == at ? edge.b : edge.a;
            const Vec3 toward = normalized(topo.points[other] - v);
            return v + toward * it->second;
        };
        for (std::size_t i = 0; i < count; ++i) {
            const HalfEdge& hn = hes[i];
            const std::size_t pi = static_cast<std::size_t>(hn.prev);
            const HalfEdge& hp = hes[pi];
            const std::uint32_t v = hn.a;
            const Vec3 pv = topo.points[v];
            if (hp.bevel && hn.bevel) {
                const Vec3 q = (hp.inward + hn.inward) * (w / (1.0 + dot(hp.inward, hn.inward)));
                endPoint[pi] = pv + q;
                startPoint[i] = pv + q;
            } else if (hp.bevel) {
                const Vec3 u = slidePoint(hn, v);
                endPoint[pi] = u;
                startPoint[i] = u;
            } else if (hn.bevel) {
                const Vec3 u = slidePoint(hp, v);
                endPoint[pi] = u;
                startPoint[i] = u;
            } else {
                endPoint[pi] = slidePoint(hp, v);
                startPoint[i] = slidePoint(hn, v);
            }
        }
        // A region the rounding would turn inside out keeps its edges sharp.
        std::vector<bool> seen(count, false);
        for (std::size_t i = 0; i < count; ++i) {
            if (seen[i]) {
                continue;
            }
            double oldArea = 0.0;
            double newArea = 0.0;
            Vec3 oldSum{};
            Vec3 newSum{};
            std::size_t at = i;
            std::vector<std::size_t> loop;
            do {
                seen[at] = true;
                loop.push_back(at);
                at = static_cast<std::size_t>(hes[at].next);
            } while (at != i);
            std::vector<Vec3> np;
            std::vector<Vec3> op;
            for (std::size_t h : loop) {
                op.push_back(topo.points[hes[h].a]);
                np.push_back(startPoint[h]);
                np.push_back(endPoint[h]);
            }
            for (std::size_t k = 0; k < op.size(); ++k) {
                oldSum = oldSum + cross(op[k], op[(k + 1) % op.size()]);
            }
            for (std::size_t k = 0; k < np.size(); ++k) {
                newSum = newSum + cross(np[k], np[(k + 1) % np.size()]);
            }
            const Vec3 n = regionNormal[hes[i].region];
            oldArea = dot(oldSum, n) / 2.0;
            newArea = dot(newSum, n) / 2.0;
            const double outer = oldArea;
            if (outer > 0.0 && newArea < 0.05 * outer) {
                for (std::size_t h : loop) {
                    if (hes[h].bevel) {
                        hes[h].bevel = false;
                        hes[static_cast<std::size_t>(hes[h].partner)].bevel = false;
                        trouble = true;
                    }
                }
            }
        }
        if (!trouble) {
            break;
        }
        if (pass == 5) {
            return false;
        }
    }

    // Profile points between the two sides of a rounded edge at one end.
    std::vector<std::vector<Vec3>> midStart(count);
    std::vector<std::vector<Vec3>> midEnd(count);
    auto profile = [&](const Vec3& from, const Vec3& to, const Vec3& at, double turn) {
        std::vector<Vec3> mids;
        const Vec3 chord = to - from;
        const double c = length(chord);
        if (c < kSame || turn < 1e-6 || segments < 2) {
            return mids;
        }
        const Vec3 u = chord * (1.0 / c);
        const Vec3 middle = (from + to) * 0.5;
        Vec3 bulge = at - middle;
        bulge = bulge - u * dot(bulge, u);
        bulge = normalized(bulge);
        const double radius = c / (2.0 * std::sin(turn / 2.0));
        for (int k = 1; k < segments; ++k) {
            const double theta = -turn / 2.0 + turn * k / segments;
            const double x = c / 2.0 + radius * std::sin(theta);
            const double y = radius * (std::cos(theta) - std::cos(turn / 2.0));
            mids.push_back(from + u * x + bulge * y);
        }
        return mids;
    };
    for (std::size_t i = 0; i < count; ++i) {
        if (!hes[i].bevel || static_cast<int>(i) > hes[i].partner) {
            continue;
        }
        const std::size_t p = static_cast<std::size_t>(hes[i].partner);
        const double turn = std::acos(std::max(-1.0, std::min(1.0, dot(regionNormal[hes[i].region], regionNormal[hes[p].region]))));
        midStart[i] = profile(startPoint[i], endPoint[p], topo.points[hes[i].a], turn);
        midEnd[i] = profile(endPoint[i], startPoint[p], topo.points[hes[i].b], turn);
        midStart[p] = midEnd[i];
        std::reverse(midStart[p].begin(), midStart[p].end());
        midEnd[p] = midStart[i];
        std::reverse(midEnd[p].begin(), midEnd[p].end());
    }

    Output out;
    out.hasUv = hasUv;
    auto addTri = [&](const std::string& slot, Vec3 a, Vec3 b, Vec3 c, const UvPlane* plane, Vec3 wantNormal) {
        if (length(cross(b - a, c - a)) < 1e-14) {
            return;
        }
        if (dot(cross(b - a, c - a), wantNormal) < 0.0) {
            std::swap(b, c);
        }
        Output::Run& run = out.run(slot);
        for (const Vec3* p : {&a, &b, &c}) {
            run.positions.push_back(toFloat(*p));
            if (hasUv) {
                if (plane != nullptr) {
                    run.uvs.push_back(uvAt(*plane, *p));
                } else {
                    const Vec3 n = wantNormal;
                    run.uvs.push_back(metresToTile(looks.of(slot), projectUv(*p, n, std::nullopt)));
                }
            }
        }
    };

    // Each region again, from its new loops, or as it was when nothing moved.
    std::vector<std::vector<std::size_t>> loopsOfRegion(regionCount);
    {
        std::vector<bool> seen(count, false);
        for (std::size_t i = 0; i < count; ++i) {
            if (seen[i]) {
                continue;
            }
            std::size_t at = i;
            std::vector<std::size_t> loop;
            do {
                seen[at] = true;
                loop.push_back(at);
                at = static_cast<std::size_t>(hes[at].next);
            } while (at != i);
            loopsOfRegion[hes[i].region].push_back(loop.front());
        }
    }
    std::vector<bool> regionMoved(regionCount, false);
    for (std::size_t i = 0; i < count; ++i) {
        if (!same(startPoint[i], topo.points[hes[i].a]) || !same(endPoint[i], topo.points[hes[i].b])) {
            regionMoved[hes[i].region] = true;
        }
    }
    for (std::size_t r = 0; r < regionCount; ++r) {
        if (regionFirst[r] >= triCount) {
            continue;
        }
        if (!regionMoved[r]) {
            for (std::size_t k = 0; k < triCount; ++k) {
                if (region[k] != r) {
                    continue;
                }
                Output::Run& run = out.run(topo.slots[k]);
                for (int c = 0; c < 3; ++c) {
                    run.positions.push_back(mesh.positions[mesh.indices[k * 3 + c]]);
                    if (hasUv) {
                        run.uvs.push_back(mesh.uvs[0][mesh.indices[k * 3 + c]]);
                    }
                }
            }
            continue;
        }
        const Vec3 n = regionNormal[r];
        std::vector<std::vector<Vec3>> outers;
        std::vector<std::vector<Vec3>> holes;
        for (std::size_t first : loopsOfRegion[r]) {
            std::vector<Vec3> ring;
            std::size_t at = first;
            do {
                const Vec3 s = startPoint[at];
                const Vec3 e = endPoint[hes[at].prev == -1 ? at : static_cast<std::size_t>(hes[at].prev)];
                if (ring.empty() || !same(ring.back(), e)) {
                    ring.push_back(e);
                }
                if (!same(ring.back(), s)) {
                    ring.push_back(s);
                }
                at = static_cast<std::size_t>(hes[at].next);
            } while (at != first);
            while (ring.size() > 1 && same(ring.front(), ring.back())) {
                ring.pop_back();
            }
            Vec3 sum{};
            for (std::size_t k = 0; k < ring.size(); ++k) {
                sum = sum + cross(ring[k], ring[(k + 1) % ring.size()]);
            }
            if (ring.size() < 3) {
                continue;
            }
            (dot(sum, n) >= 0.0 ? outers : holes).push_back(std::move(ring));
        }
        const std::size_t tri0 = regionFirst[r];
        UvPlane plane;
        UvPlane* planePtr = nullptr;
        if (hasUv) {
            plane = uvPlaneOf(topo.points[topo.tris[tri0][0]], topo.points[topo.tris[tri0][1]], topo.points[topo.tris[tri0][2]],
                              mesh.uvs[0][mesh.indices[tri0 * 3]], mesh.uvs[0][mesh.indices[tri0 * 3 + 1]],
                              mesh.uvs[0][mesh.indices[tri0 * 3 + 2]]);
            planePtr = &plane;
        }
        for (const auto& outer : outers) {
            std::vector<std::vector<Vec3>> mine;
            for (const auto& hole : holes) {
                // A hole belongs to the outline that holds its first point (tested on the region's plane).
                const Vec3 helper = std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
                const Vec3 ex = normalized(cross(helper, n));
                const Vec3 ey = cross(n, ex);
                std::vector<Vec2> flat;
                for (const Vec3& p : outer) {
                    flat.push_back({dot(p, ex), dot(p, ey)});
                }
                const Vec2 q{dot(hole[0], ex), dot(hole[0], ey)};
                bool inside = false;
                for (std::size_t k = 0; k < flat.size(); ++k) {
                    const Vec2 a = flat[k];
                    const Vec2 b = flat[(k + 1) % flat.size()];
                    if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (b.x - a.x) * (q.y - a.y) / (b.y - a.y)) {
                        inside = !inside;
                    }
                }
                if (inside || outers.size() == 1) {
                    mine.push_back(hole);
                }
            }
            Soup soup;
            addPlanar(soup, outer, mine, n, topo.slots[tri0]);
            for (const Soup::Run& run : soup.runs()) {
                for (std::size_t k = 0; k + 2 < run.points.size(); k += 3) {
                    addTri(run.slot, run.points[k], run.points[k + 1], run.points[k + 2], planePtr, n);
                }
            }
        }
    }

    // The rounded strips.
    for (std::size_t i = 0; i < count; ++i) {
        if (!hes[i].bevel || static_cast<int>(i) > hes[i].partner) {
            continue;
        }
        const std::size_t p = static_cast<std::size_t>(hes[i].partner);
        std::vector<Vec3> rowA{startPoint[i]};
        rowA.insert(rowA.end(), midStart[i].begin(), midStart[i].end());
        rowA.push_back(endPoint[p]);
        std::vector<Vec3> rowB{endPoint[i]};
        rowB.insert(rowB.end(), midEnd[i].begin(), midEnd[i].end());
        rowB.push_back(startPoint[p]);
        const std::string& slot = topo.slots[regionFirst[hes[i].region]];
        const Vec3 want = normalized(regionNormal[hes[i].region] + regionNormal[hes[p].region]);
        for (std::size_t k = 0; k + 1 < rowA.size(); ++k) {
            addTri(slot, rowA[k], rowA[k + 1], rowB[k + 1], nullptr, want);
            addTri(slot, rowA[k], rowB[k + 1], rowB[k], nullptr, want);
        }
    }

    // The corners where rounded edges, or edges that slid for them, meet.
    std::map<std::uint32_t, std::vector<std::size_t>> startsAt;
    for (std::size_t i = 0; i < count; ++i) {
        startsAt[hes[i].a].push_back(i);
    }
    for (const auto& [v, list] : startsAt) {
        bool involved = false;
        for (std::size_t i : list) {
            const HalfEdge& hn = hes[i];
            const HalfEdge& hp = hes[static_cast<std::size_t>(hn.prev)];
            if (hn.bevel || hp.bevel || !same(startPoint[i], topo.points[v]) ||
                !same(endPoint[static_cast<std::size_t>(hn.prev)], topo.points[v])) {
                involved = true;
            }
        }
        if (!involved || complex.count(v)) {
            continue;
        }
        // Walk the regions around the vertex.
        std::vector<Vec3> ring;
        Vec3 normalSum{};
        std::size_t start = list[0];
        std::size_t at = start;
        std::size_t guard = 0;
        bool closed = false;
        while (guard++ < list.size() + 1) {
            const HalfEdge& hn = hes[at];
            const std::size_t pi = static_cast<std::size_t>(hn.prev);
            normalSum = normalSum + regionNormal[hn.region];
            for (const Vec3& p : {endPoint[pi], startPoint[at]}) {
                if (ring.empty() || !same(ring.back(), p)) {
                    ring.push_back(p);
                }
            }
            if (hn.bevel) {
                for (const Vec3& m : midStart[at]) {
                    ring.push_back(m);
                }
            }
            if (hn.partner < 0) {
                break;
            }
            at = static_cast<std::size_t>(hn.partner);
            // The partner arrives here; the region across continues with the half edge that leaves here.
            const HalfEdge& arriving = hes[at];
            std::size_t nextLeaving = static_cast<std::size_t>(arriving.next);
            at = nextLeaving;
            if (at == start) {
                closed = true;
                break;
            }
        }
        if (!closed) {
            continue;
        }
        while (ring.size() > 1 && same(ring.front(), ring.back())) {
            ring.pop_back();
        }
        if (ring.size() < 3) {
            continue;
        }
        const std::string& slot = topo.slots[regionFirst[hes[start].region]];
        const Vec3 want = normalized(normalSum);
        if (ring.size() == 3) {
            addTri(slot, ring[0], ring[1], ring[2], nullptr, want);
        } else {
            Vec3 centre{};
            for (const Vec3& p : ring) {
                centre = centre + p * (1.0 / static_cast<double>(ring.size()));
            }
            for (std::size_t k = 0; k < ring.size(); ++k) {
                addTri(slot, ring[k], ring[(k + 1) % ring.size()], centre, nullptr, want);
            }
        }
    }

    NativeMesh result;
    result.name = mesh.name;
    result.collision = mesh.collision;
    result.hulls = mesh.hulls;
    result.translucent = mesh.translucent;
    if (hasUv) {
        result.uvs.emplace_back();
    }
    for (const Output::Run& run : out.runs) {
        if (run.positions.empty()) {
            continue;
        }
        NativeSubmesh sub;
        sub.slot = run.slot;
        sub.firstIndex = static_cast<std::uint32_t>(result.indices.size());
        for (std::size_t k = 0; k + 2 < run.positions.size(); k += 3) {
            const Vec3 n = triangleNormal(toVec(run.positions[k]), toVec(run.positions[k + 1]), toVec(run.positions[k + 2]));
            for (int c = 0; c < 3; ++c) {
                result.indices.push_back(static_cast<std::uint32_t>(result.positions.size()));
                result.positions.push_back(run.positions[k + c]);
                result.normals.push_back(toFloat(n));
                if (hasUv) {
                    result.uvs[0].push_back(run.uvs[k + c]);
                }
            }
        }
        sub.indexCount = static_cast<std::uint32_t>(result.indices.size()) - sub.firstIndex;
        result.submeshes.push_back(std::move(sub));
    }
    if (result.indices.empty()) {
        // A thin part where the rounding collapsed every face: try again with a narrower rounding, as a bevel that
        // clamps to the size of the part would.
        if (params.width > 0.0004) {
            BevelParams narrower = params;
            narrower.width = params.width * 0.5;
            return bevelMesh(mesh, narrower, looks);
        }
        // Still nothing: the mesh keeps its sharp edges instead of vanishing.
        return false;
    }
    computeBounds(result);
    mesh = std::move(result);
    return true;
}

}

namespace {

constexpr int kBevelOrder = 410;

bool isBevelled(const NativeWorkObject& o) {
    static const char* const skipped[] = {"floor", "ceiling", "thresholds", "stair", "collision", "item", "light"};
    if (!o.bevel) {
        return false;
    }
    for (const char* k : skipped) {
        if (o.kind == k) {
            return false;
        }
    }
    return true;
}

class BevelStep final : public NativeStep {
public:
    std::string_view id() const override { return "bevel"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kBevelOrder; }

    Status run(NativeBuildContext& context) const override {
        const BuildSettings& settings = context.input->settings;
        if (settings.bevelWidth <= 0.0) {
            return {};
        }
        const BuildPlan& plan = *context.input->plan;
        std::vector<std::size_t> todo;
        for (std::size_t i = 0; i < context.objects.size(); ++i) {
            if (isBevelled(context.objects[i]) && !context.objects[i].mesh.positions.empty()) {
                todo.push_back(i);
            }
        }
        std::vector<char> failed(todo.size(), 0);
        unsigned threads = context.input->threads != 0 ? context.input->threads : std::max(1u, std::thread::hardware_concurrency());
        threads = std::max(1u, std::min<unsigned>(threads, static_cast<unsigned>(todo.size())));
        std::atomic<std::size_t> next{0};
        auto work = [&]() {
            nativekit::SlotLooks looks(plan);
            while (true) {
                const std::size_t k = next.fetch_add(1);
                if (k >= todo.size() || nativekit::stopped(context)) {
                    return;
                }
                NativeWorkObject& object = context.objects[todo[k]];
                nativekit::BevelParams params;
                params.width = object.bevelWidth ? *object.bevelWidth : settings.bevelWidth;
                params.segments = settings.bevelSegments;
                if (object.kind == "walls") {
                    std::string top;
                    const int f = nativekit::floorIndex(plan, object.id);
                    if (f >= 0 && static_cast<std::size_t>(f) < plan.floorMaterials.size()) {
                        top = plan.floorMaterials[static_cast<std::size_t>(f)].wallTopSlot;
                    }
                    params.skipRegion = [top](Vec3 normal, const std::string& slot) {
                        return std::abs(normal.z) > 0.999 && slot == top;
                    };
                }
                if (object.kind == "roof") {
                    // Only the upright corners of the faces that lie flat on the outside wall round, so an eave stands
                    // as it is.
                    std::set<std::string> flush;
                    const int f = nativekit::floorIndex(plan, object.floor);
                    if (f >= 0) {
                        const FloorMaterials* materials = nativesteps::materialsOf(plan, object.floor);
                        for (const WallSolid& solid : plan.floors[static_cast<std::size_t>(f)].wallSolids) {
                            std::vector<const WallRing*> rings{&solid.outline};
                            for (const WallRing& hole : solid.holes) rings.push_back(&hole);
                            for (const WallRing* ring : rings) {
                                for (const WallEdge& edge : ring->edges) {
                                    if (edge.side) flush.insert(nativesteps::edgeSlotOf(edge, materials));
                                }
                            }
                        }
                    }
                    params.skipRegion = [flush](Vec3 normal, const std::string& slot) {
                        return std::abs(normal.z) > 1e-3 || flush.count(slot) == 0;
                    };
                    params.keepEdge = [](Vec3 direction) { return std::abs(direction.z) >= 0.99; };
                    nativekit::bevelMesh(object.mesh, params, looks);
                    continue;
                }
                if (!nativekit::bevelMesh(object.mesh, params, looks)) {
                    failed[k] = 1;
                }
            }
        };
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < threads; ++t) {
            pool.emplace_back(work);
        }
        work();
        for (std::thread& t : pool) {
            t.join();
        }
        for (std::size_t k = 0; k < todo.size(); ++k) {
            if (failed[k]) {
                const NativeWorkObject& o = context.objects[todo[k]];
                nativekit::report(context, "bevel", "bevel_failed", BuildSeverity::Warning,
                                  "The edges of " + o.object + " could not be rounded, so they stay sharp.", o.floor, o.id);
            }
        }
        if (nativekit::stopped(context)) {
            return fail(ErrorCode::Cancelled, "The build was cancelled.");
        }
        return {};
    }
};

const NativeStepRegistrar kBevelRegistrar(std::make_unique<BevelStep>());

}

}
