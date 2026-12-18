#include "StepKit.h"

#include <algorithm>
#include <deque>
#include <limits>
#include <map>

namespace plynth::nativekit {

namespace {

// One corner of the ring being cut into triangles.
struct Node {
    std::uint32_t i = 0;
    double x = 0.0;
    double y = 0.0;
    Node* prev = nullptr;
    Node* next = nullptr;
    bool steiner = false;
};

// Owns the nodes of one triangulation.
struct Pool {
    std::deque<Node> nodes;
    std::vector<Tri> triangles;

    Node* make(std::uint32_t i, double x, double y) {
        nodes.push_back(Node{i, x, y, nullptr, nullptr, false});
        return &nodes.back();
    }
};

// Minus the turn of the corners p, q, r: negative for a corner that turns anticlockwise.
double area(const Node* p, const Node* q, const Node* r) {
    return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
}

bool equalNodes(const Node* a, const Node* b) { return a->x == b->x && a->y == b->y; }

int sign(double v) { return v > 0.0 ? 1 : (v < 0.0 ? -1 : 0); }

bool onSegment(const Node* p, const Node* q, const Node* r) {
    return q->x <= std::max(p->x, r->x) && q->x >= std::min(p->x, r->x) && q->y <= std::max(p->y, r->y) &&
           q->y >= std::min(p->y, r->y);
}

bool segmentsCross(const Node* p1, const Node* q1, const Node* p2, const Node* q2) {
    const int o1 = sign(area(p1, q1, p2));
    const int o2 = sign(area(p1, q1, q2));
    const int o3 = sign(area(p2, q2, p1));
    const int o4 = sign(area(p2, q2, q1));
    if (o1 != o2 && o3 != o4) {
        return true;
    }
    if (o1 == 0 && onSegment(p1, p2, q1)) {
        return true;
    }
    if (o2 == 0 && onSegment(p1, q2, q1)) {
        return true;
    }
    if (o3 == 0 && onSegment(p2, p1, q2)) {
        return true;
    }
    if (o4 == 0 && onSegment(p2, q1, q2)) {
        return true;
    }
    return false;
}

bool pointInTriangle(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
    return (cx - px) * (ay - py) >= (ax - px) * (cy - py) && (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
           (bx - px) * (cy - py) >= (cx - px) * (by - py);
}

bool locallyInside(const Node* a, const Node* b) {
    return area(a->prev, a, a->next) < 0 ? area(a, b, a->next) >= 0 && area(a, a->prev, b) >= 0
                                         : area(a, b, a->prev) < 0 || area(a, a->next, b) < 0;
}

bool middleInside(const Node* a, const Node* b) {
    const Node* p = a;
    bool inside = false;
    const double px = (a->x + b->x) / 2.0;
    const double py = (a->y + b->y) / 2.0;
    do {
        if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y &&
            (px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x)) {
            inside = !inside;
        }
        p = p->next;
    } while (p != a);
    return inside;
}

bool intersectsPolygon(const Node* a, const Node* b) {
    const Node* p = a;
    do {
        if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i &&
            segmentsCross(p, p->next, a, b)) {
            return true;
        }
        p = p->next;
    } while (p != a);
    return false;
}

bool validDiagonal(const Node* a, const Node* b) {
    return a->next->i != b->i && a->prev->i != b->i && !intersectsPolygon(a, b) &&
           ((locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b) &&
             (area(a->prev, a, b->prev) != 0.0 || area(a, b->prev, b) != 0.0)) ||
            (equalNodes(a, b) && area(a->prev, a, a->next) > 0 && area(b->prev, b, b->next) > 0));
}

Node* insertNode(Pool& pool, std::uint32_t i, double x, double y, Node* last) {
    Node* p = pool.make(i, x, y);
    if (last == nullptr) {
        p->prev = p;
        p->next = p;
    } else {
        p->next = last->next;
        p->prev = last;
        last->next->prev = p;
        last->next = p;
    }
    return p;
}

void removeNode(Node* p) {
    p->next->prev = p->prev;
    p->prev->next = p->next;
}

Node* splitPolygon(Pool& pool, Node* a, Node* b) {
    Node* a2 = pool.make(a->i, a->x, a->y);
    Node* b2 = pool.make(b->i, b->x, b->y);
    Node* an = a->next;
    Node* bp = b->prev;
    a->next = b;
    b->prev = a;
    a2->next = an;
    an->prev = a2;
    b2->next = a2;
    a2->prev = b2;
    bp->next = b2;
    b2->prev = bp;
    return b2;
}

Node* filterPoints(Node* start, Node* end = nullptr) {
    if (start == nullptr) {
        return nullptr;
    }
    if (end == nullptr) {
        end = start;
    }
    Node* p = start;
    bool again = false;
    do {
        again = false;
        if (!p->steiner && (equalNodes(p, p->next) || area(p->prev, p, p->next) == 0.0)) {
            removeNode(p);
            p = end = p->prev;
            if (p == p->next) {
                break;
            }
            again = true;
        } else {
            p = p->next;
        }
    } while (again || p != end);
    return end;
}

bool isEar(const Node* ear) {
    const Node* a = ear->prev;
    const Node* b = ear;
    const Node* c = ear->next;
    if (area(a, b, c) >= 0) {
        return false;
    }
    const Node* p = ear->next->next;
    while (p != ear->prev) {
        if (pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) && area(p->prev, p, p->next) >= 0) {
            return false;
        }
        p = p->next;
    }
    return true;
}

Node* cureLocalIntersections(Pool& pool, Node* start) {
    Node* p = start;
    do {
        Node* a = p->prev;
        Node* b = p->next->next;
        if (!equalNodes(a, b) && segmentsCross(a, p, p->next, b) && locallyInside(a, b) && locallyInside(b, a)) {
            pool.triangles.push_back({a->i, p->i, b->i});
            removeNode(p);
            removeNode(p->next);
            p = start = b;
        }
        p = p->next;
    } while (p != start);
    return filterPoints(p);
}

void earcutLinked(Pool& pool, Node* ear, int pass);

void splitEarcut(Pool& pool, Node* start) {
    Node* a = start;
    do {
        Node* b = a->next->next;
        while (b != a->prev) {
            if (a->i != b->i && validDiagonal(a, b)) {
                Node* c = splitPolygon(pool, a, b);
                a = filterPoints(a, a->next);
                c = filterPoints(c, c->next);
                earcutLinked(pool, a, 0);
                earcutLinked(pool, c, 0);
                return;
            }
            b = b->next;
        }
        a = a->next;
    } while (a != start);
}

void earcutLinked(Pool& pool, Node* ear, int pass) {
    if (ear == nullptr) {
        return;
    }
    Node* stop = ear;
    while (ear->prev != ear->next) {
        Node* prev = ear->prev;
        Node* next = ear->next;
        if (isEar(ear)) {
            pool.triangles.push_back({prev->i, ear->i, next->i});
            removeNode(ear);
            ear = next->next;
            stop = next->next;
            continue;
        }
        ear = next;
        if (ear == stop) {
            if (pass == 0) {
                earcutLinked(pool, filterPoints(ear), 1);
            } else if (pass == 1) {
                ear = cureLocalIntersections(pool, filterPoints(ear));
                earcutLinked(pool, ear, 2);
            } else if (pass == 2) {
                splitEarcut(pool, ear);
            }
            break;
        }
    }
}

bool sectorContainsSector(const Node* m, const Node* p) {
    return area(m->prev, m, p->prev) < 0 && area(p->next, p, m->next) < 0;
}

Node* findHoleBridge(Node* hole, Node* outerNode) {
    Node* p = outerNode;
    const double hx = hole->x;
    const double hy = hole->y;
    double qx = -std::numeric_limits<double>::infinity();
    Node* m = nullptr;
    do {
        if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
            const double x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
            if (x <= hx && x > qx) {
                qx = x;
                m = p->x < p->next->x ? p : p->next;
                if (x == hx) {
                    return m;
                }
            }
        }
        p = p->next;
    } while (p != outerNode);
    if (m == nullptr) {
        return nullptr;
    }
    const Node* stop = m;
    const double mx = m->x;
    const double my = m->y;
    double tanMin = std::numeric_limits<double>::infinity();
    p = m;
    do {
        if (hx >= p->x && p->x >= mx && hx != p->x &&
            pointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
            const double t = std::abs(hy - p->y) / (hx - p->x);
            if (locallyInside(p, hole) &&
                (t < tanMin || (t == tanMin && (p->x > m->x || (p->x == m->x && sectorContainsSector(m, p)))))) {
                m = p;
                tanMin = t;
            }
        }
        p = p->next;
    } while (p != stop);
    return m;
}

Node* getLeftmost(Node* start) {
    Node* p = start;
    Node* leftmost = start;
    do {
        if (p->x < leftmost->x || (p->x == leftmost->x && p->y < leftmost->y)) {
            leftmost = p;
        }
        p = p->next;
    } while (p != start);
    return leftmost;
}

Node* linkedList(Pool& pool, const std::vector<Vec2>& ring, std::uint32_t first, bool anticlockwise) {
    const double a = ringArea(ring);
    Node* last = nullptr;
    const auto count = static_cast<std::uint32_t>(ring.size());
    if ((a > 0.0) == anticlockwise) {
        for (std::uint32_t k = 0; k < count; ++k) {
            last = insertNode(pool, first + k, ring[k].x, ring[k].y, last);
        }
    } else {
        for (std::uint32_t k = count; k > 0; --k) {
            last = insertNode(pool, first + k - 1, ring[k - 1].x, ring[k - 1].y, last);
        }
    }
    if (last != nullptr && equalNodes(last, last->next)) {
        Node* gone = last;
        removeNode(gone);
        last = gone->next;
    }
    return last;
}

}

double ringArea(const std::vector<Vec2>& ring) {
    double total = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % ring.size()];
        total += a.x * b.y - b.x * a.y;
    }
    return total / 2.0;
}

std::vector<Tri> triangulate(const std::vector<std::vector<Vec2>>& rings) {
    if (rings.empty() || rings[0].size() < 3) {
        return {};
    }
    Pool pool;
    std::uint32_t first = 0;
    Node* outer = linkedList(pool, rings[0], first, true);
    first += static_cast<std::uint32_t>(rings[0].size());
    if (outer == nullptr || outer->next == outer->prev) {
        return {};
    }
    std::vector<Node*> queue;
    for (std::size_t k = 1; k < rings.size(); ++k) {
        if (rings[k].size() >= 3) {
            Node* list = linkedList(pool, rings[k], first, false);
            if (list != nullptr) {
                if (list == list->next) {
                    list->steiner = true;
                }
                queue.push_back(getLeftmost(list));
            }
        }
        first += static_cast<std::uint32_t>(rings[k].size());
    }
    std::sort(queue.begin(), queue.end(), [](const Node* a, const Node* b) { return a->x < b->x; });
    for (Node* hole : queue) {
        Node* bridge = findHoleBridge(hole, outer);
        if (bridge == nullptr) {
            continue;
        }
        Node* reverse = splitPolygon(pool, bridge, hole);
        filterPoints(reverse, reverse->next);
        outer = filterPoints(bridge, bridge->next);
    }
    earcutLinked(pool, outer, 0);
    return pool.triangles;
}

Vec3 triangleNormal(Vec3 a, Vec3 b, Vec3 c) { return normalized(cross(b - a, c - a)); }

void Soup::triangle(Vec3 a, Vec3 b, Vec3 c, std::string_view slot) {
    Run* run = nullptr;
    for (Run& r : runs_) {
        if (r.slot == slot) {
            run = &r;
            break;
        }
    }
    if (run == nullptr) {
        runs_.push_back(Run{std::string(slot), {}});
        run = &runs_.back();
    }
    run->points.push_back(a);
    run->points.push_back(b);
    run->points.push_back(c);
}

void Soup::quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, std::string_view slot) {
    triangle(a, b, c, slot);
    triangle(a, c, d, slot);
}

bool Soup::empty() const { return triangles() == 0; }

std::size_t Soup::triangles() const {
    std::size_t total = 0;
    for (const Run& r : runs_) {
        total += r.points.size() / 3;
    }
    return total;
}

NativeMesh Soup::take(std::string name) {
    NativeMesh mesh;
    mesh.name = std::move(name);
    for (const Run& run : runs_) {
        if (run.points.empty()) {
            continue;
        }
        NativeSubmesh sub;
        sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
        sub.slot = run.slot;
        for (std::size_t k = 0; k + 2 < run.points.size(); k += 3) {
            const Vec3 n = triangleNormal(run.points[k], run.points[k + 1], run.points[k + 2]);
            for (std::size_t c = 0; c < 3; ++c) {
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
                mesh.positions.push_back(toFloat(run.points[k + c]));
                mesh.normals.push_back(toFloat(n));
            }
        }
        sub.indexCount = static_cast<std::uint32_t>(mesh.indices.size()) - sub.firstIndex;
        mesh.submeshes.push_back(std::move(sub));
    }
    runs_.clear();
    computeBounds(mesh);
    return mesh;
}

void addPlanar(Soup& soup, const std::vector<Vec3>& outline, const std::vector<std::vector<Vec3>>& holes, Vec3 normalHint,
               std::string_view slot) {
    if (outline.size() < 3) {
        return;
    }
    // A basis on the plane from the outline's own normal (Newell), turned toward the hint.
    Vec3 n{};
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec3& a = outline[i];
        const Vec3& b = outline[(i + 1) % outline.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n = normalized(n);
    if (length(n) < 0.5) {
        return;
    }
    if (dot(n, normalHint) < 0.0) {
        n = n * -1.0;
    }
    const Vec3 helper = std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    const Vec3 ex = normalized(cross(helper, n));
    const Vec3 ey = cross(n, ex);
    std::vector<std::vector<Vec2>> rings;
    std::vector<Vec3> points;
    auto addRing = [&](const std::vector<Vec3>& ring) {
        std::vector<Vec2> flat;
        for (const Vec3& p : ring) {
            flat.push_back({dot(p, ex), dot(p, ey)});
            points.push_back(p);
        }
        rings.push_back(std::move(flat));
    };
    addRing(outline);
    for (const auto& hole : holes) {
        addRing(hole);
    }
    for (const Tri& t : triangulate(rings)) {
        soup.triangle(points[t[0]], points[t[1]], points[t[2]], slot);
    }
}

void appendMesh(Soup& soup, const NativeMesh& mesh) {
    for (const NativeSubmesh& sub : mesh.submeshes) {
        for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
            soup.triangle(toVec(mesh.positions[mesh.indices[k]]), toVec(mesh.positions[mesh.indices[k + 1]]),
                          toVec(mesh.positions[mesh.indices[k + 2]]), sub.slot);
        }
    }
}

int floorIndex(const BuildPlan& plan, const Id& floor) {
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        if (plan.floors[i].id == floor) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void report(NativeBuildContext& context, std::string_view step, std::string code, BuildSeverity severity,
            std::string message, const Id& floor, const Id& object) {
    BuildProblem problem;
    problem.code = std::move(code);
    problem.severity = severity;
    problem.message = std::move(message);
    problem.floor = floor;
    problem.object = object;
    problem.step = std::string(step);
    context.problems.push_back(std::move(problem));
}

NativeWorkObject* findObject(NativeBuildContext& context, std::string_view kind, const Id& id) {
    for (NativeWorkObject& o : context.objects) {
        if (o.kind == kind && o.id == id) {
            return &o;
        }
    }
    return nullptr;
}

std::vector<std::string> triangleSlots(const NativeMesh& mesh) {
    std::vector<std::string> out(mesh.indices.size() / 3);
    for (const NativeSubmesh& sub : mesh.submeshes) {
        for (std::uint32_t k = sub.firstIndex; k < sub.firstIndex + sub.indexCount; k += 3) {
            if (k / 3 < out.size()) {
                out[k / 3] = sub.slot;
            }
        }
    }
    return out;
}

void rebuildSubmeshes(NativeMesh& mesh, const std::vector<std::string>& slots) {
    std::vector<std::string> order;
    for (const std::string& s : slots) {
        if (std::find(order.begin(), order.end(), s) == order.end()) {
            order.push_back(s);
        }
    }
    std::vector<std::uint32_t> sorted;
    sorted.reserve(mesh.indices.size());
    mesh.submeshes.clear();
    for (const std::string& s : order) {
        NativeSubmesh sub;
        sub.slot = s;
        sub.firstIndex = static_cast<std::uint32_t>(sorted.size());
        for (std::size_t t = 0; t < slots.size(); ++t) {
            if (slots[t] == s) {
                sorted.push_back(mesh.indices[t * 3]);
                sorted.push_back(mesh.indices[t * 3 + 1]);
                sorted.push_back(mesh.indices[t * 3 + 2]);
            }
        }
        sub.indexCount = static_cast<std::uint32_t>(sorted.size()) - sub.firstIndex;
        mesh.submeshes.push_back(std::move(sub));
    }
    mesh.indices = std::move(sorted);
}

void computeBounds(NativeMesh& mesh) {
    if (mesh.positions.empty()) {
        mesh.boundsMin = {};
        mesh.boundsMax = {};
        return;
    }
    Float3 lo = mesh.positions[0];
    Float3 hi = mesh.positions[0];
    for (const Float3& p : mesh.positions) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    mesh.boundsMin = lo;
    mesh.boundsMax = hi;
}

}
