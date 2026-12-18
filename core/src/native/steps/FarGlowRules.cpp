#include "FarBake.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace plynth::nativefar {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kHashOffset = 65536;
constexpr std::uint32_t kPrimes[3] = {73856093u, 19349663u, 83492791u};
constexpr std::uint32_t kHashMix = 1540483477u;
constexpr int kHashBits = 24;

struct Box {
    P3 low;
    P3 high;
};

P3 negateY(P3 p) { return {p.x, -p.y, p.z}; }

// Returns the normal turned to point away from the middle of the building, looking only at the sideways part.
P3 outward(P3 normal, P3 position, P3 middle) {
    const double away = (position.x - middle.x) * normal.x + (position.y - middle.y) * normal.y;
    return away >= 0.0 ? normal : P3{-normal.x, -normal.y, -normal.z};
}

bool insideOutline(double x, double y, const std::array<std::array<double, 2>, 3>& t) {
    bool found = false;
    for (int i = 0; i < 3; ++i) {
        const double x1 = t[i][0];
        const double y1 = t[i][1];
        const double x2 = t[(i + 1) % 3][0];
        const double y2 = t[(i + 1) % 3][1];
        if ((y1 > y) != (y2 > y)) {
            const double cross = x1 + (y - y1) * (x2 - x1) / (y2 - y1);
            if (x < cross) found = !found;
        }
    }
    return found;
}

// The id of the room whose floor lies under a point at a height, the highest floor up to the storey reach below it.
int roomAt(const RoomTable& table, double x, double y, double height) {
    int best = -1;
    double bestZ = 0.0;
    for (std::size_t r = 0; r < table.rooms.size(); ++r) {
        const Room& room = table.rooms[r];
        if (room.z > height + 0.01 || height - room.z > kStoreyReach) continue;
        bool in = false;
        for (const auto& t : room.triangles) {
            if (insideOutline(x, y, t)) {
                in = true;
                break;
            }
        }
        if (!in) continue;
        if (best < 0 || room.z > bestZ) {
            best = static_cast<int>(r);
            bestZ = room.z;
        }
    }
    if (best < 0) return -1;
    const auto found = std::find(table.order.begin(), table.order.end(), table.rooms[static_cast<std::size_t>(best)].id);
    return found == table.order.end() ? -1 : static_cast<int>(found - table.order.begin()) + 1;
}

}

int sideOf(P3 normal) {
    const P3 n = negateY(normal);
    const double length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    if (length == 0.0 || std::hypot(n.x, n.y) < kMinSideways * length) return -1;
    const int turn = static_cast<int>(std::floor(std::atan2(n.y, n.x) * kDirections / (2.0 * kPi) + 0.5));
    return ((turn + kDirections) % kDirections + kDirections) % kDirections;
}

double cellHash(int cellX, int cellY, int side) {
    std::uint32_t value = (static_cast<std::uint32_t>(cellX) + kHashOffset) * kPrimes[0];
    value ^= (static_cast<std::uint32_t>(cellY) + kHashOffset) * kPrimes[1];
    value ^= static_cast<std::uint32_t>(side) * kPrimes[2];
    value ^= value >> 13;
    value *= kHashMix;
    value ^= value >> 15;
    return static_cast<double>(value & ((1u << kHashBits) - 1)) / static_cast<double>(1u << kHashBits);
}

double windowValue(P3 position, P3 normal) {
    const int side = sideOf(normal);
    if (side < 0) return -1.0;
    const double angle = side * 2.0 * kPi / kDirections;
    const double px = position.x;
    const double py = -position.y;
    const double pz = position.z;
    const int cellX = static_cast<int>(std::floor((px * std::sin(angle) - py * std::cos(angle)) / kRoomWidth));
    const int cellY = static_cast<int>(std::floor(pz / kRoomHeight));
    return cellHash(cellX, cellY, side);
}

RoomTable makeRoomTable(std::vector<Room> rooms) {
    RoomTable table;
    std::set<std::string> ids;
    for (const Room& r : rooms) {
        if (!r.id.empty()) ids.insert(r.id);
    }
    for (const std::string& id : ids) {
        if (static_cast<int>(table.order.size()) < kMaxRooms) table.order.push_back(id);
    }
    table.rooms = std::move(rooms);
    return table;
}

int roomIndex(const RoomTable& table, P3 centre, P3 normal) {
    const double length = std::sqrt(normal.x * normal.x + normal.y * normal.y);
    std::vector<std::array<double, 2>> points;
    if (length > 0.0) points.push_back({centre.x - normal.x / length * kInsideStep, centre.y - normal.y / length * kInsideStep});
    points.push_back({centre.x, centre.y});
    static const int dirs[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    for (const double reach : {kInsideStep, 2.0 * kInsideStep}) {
        for (const auto& d : dirs) {
            const double scale = reach / std::sqrt(static_cast<double>(d[0] * d[0] + d[1] * d[1]));
            points.push_back({centre.x + d[0] * scale, centre.y + d[1] * scale});
        }
    }
    for (const auto& p : points) {
        const int found = roomAt(table, p[0], p[1], centre.z);
        if (found > 0) return found;
    }
    return 0;
}

std::vector<WindowMark> windowMarks(const std::vector<Pane>& panes, P3 middle, const RoomTable* rooms) {
    const std::size_t count = panes.size();
    std::vector<Box> boxes(count);
    std::vector<P3> normals(count);
    std::vector<int> sides(count, -1);
    for (std::size_t i = 0; i < count; ++i) {
        Box box{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
        for (const P3& p : panes[i].points) {
            box.low = {std::min(box.low.x, p.x), std::min(box.low.y, p.y), std::min(box.low.z, p.z)};
            box.high = {std::max(box.high.x, p.x), std::max(box.high.y, p.y), std::max(box.high.z, p.z)};
        }
        const P3 centre{(box.low.x + box.high.x) / 2.0, (box.low.y + box.high.y) / 2.0, (box.low.z + box.high.z) / 2.0};
        boxes[i] = box;
        normals[i] = outward(panes[i].normal, centre, middle);
        sides[i] = sideOf(normals[i]);
    }
    std::vector<std::size_t> parent(count);
    for (std::size_t i = 0; i < count; ++i) parent[i] = i;
    const auto find = [&](std::size_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    const auto near = [](double alow, double ahigh, double blow, double bhigh) {
        return alow - kWindowGap <= bhigh && blow - kWindowGap <= ahigh;
    };
    for (std::size_t i = 0; i < count; ++i) {
        if (sides[i] < 0) continue;
        for (std::size_t j = i + 1; j < count; ++j) {
            if (sides[j] != sides[i]) continue;
            if (near(boxes[i].low.x, boxes[i].high.x, boxes[j].low.x, boxes[j].high.x) &&
                near(boxes[i].low.y, boxes[i].high.y, boxes[j].low.y, boxes[j].high.y) &&
                near(boxes[i].low.z, boxes[i].high.z, boxes[j].low.z, boxes[j].high.z)) {
                const std::size_t a = find(i);
                const std::size_t b = find(j);
                if (a != b) parent[a] = b;
            }
        }
    }
    std::map<std::size_t, std::vector<std::size_t>> windows;
    for (std::size_t i = 0; i < count; ++i) windows[find(i)].push_back(i);
    std::vector<WindowMark> marks(count);
    for (const auto& entry : windows) {
        const std::vector<std::size_t>& members = entry.second;
        if (sides[members[0]] < 0) continue;
        P3 low{1e300, 1e300, 1e300};
        P3 high{-1e300, -1e300, -1e300};
        for (const std::size_t i : members) {
            low = {std::min(low.x, boxes[i].low.x), std::min(low.y, boxes[i].low.y), std::min(low.z, boxes[i].low.z)};
            high = {std::max(high.x, boxes[i].high.x), std::max(high.y, boxes[i].high.y), std::max(high.z, boxes[i].high.z)};
        }
        const P3 centre{(low.x + high.x) / 2.0, (low.y + high.y) / 2.0, (low.z + high.z) / 2.0};
        WindowMark mark;
        mark.window = true;
        mark.value = windowValue(centre, normals[members[0]]);
        mark.room = rooms != nullptr ? roomIndex(*rooms, centre, normals[members[0]]) : 0;
        for (const std::size_t i : members) marks[i] = mark;
    }
    return marks;
}

std::vector<std::vector<std::size_t>> faceGroups(const std::vector<std::array<std::uint32_t, 3>>& faceCorners) {
    std::vector<std::size_t> parent(faceCorners.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    const auto find = [&](std::size_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    std::map<std::uint32_t, std::size_t> owner;
    for (std::size_t i = 0; i < faceCorners.size(); ++i) {
        for (const std::uint32_t corner : faceCorners[i]) {
            const auto found = owner.emplace(corner, i);
            if (!found.second) {
                const std::size_t a = find(i);
                const std::size_t b = find(found.first->second);
                if (a != b) parent[a] = b;
            }
        }
    }
    std::map<std::size_t, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < faceCorners.size(); ++i) groups[find(i)].push_back(i);
    std::vector<std::vector<std::size_t>> out;
    for (auto& entry : groups) out.push_back(std::move(entry.second));
    std::sort(out.begin(), out.end());
    return out;
}

}
