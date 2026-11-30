#include "TestSupport.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>
#include <plynth/core/detection/Detector.h>
#include <plynth/core/detection/GrayImage.h>

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;

namespace {

// One expected wall or opening of a plan in the detection test set, in metres.
struct ExpectedWall {
    Vec2 from;
    Vec2 to;
    double thickness = 0.0;
};

struct ExpectedOpening {
    OpeningType type = OpeningType::Plain;
    Vec2 at;
    double width = 0.0;
    std::string fill;
    bool hasHinge = false;
    Vec2 hinge;
    Vec2 swingPoint;
};

struct ExpectedPlan {
    std::string image;
    double pixelsPerMetre = 0.0;
    std::vector<ExpectedWall> walls;
    std::vector<ExpectedOpening> openings;
};

// Reads one expected file of the test set. Pixels in the file become metres here.
ExpectedPlan readExpected(const std::filesystem::path& file)
{
    std::ifstream in(file);
    REQUIRE(in.good());
    const nlohmann::json j = nlohmann::json::parse(in);
    ExpectedPlan e;
    e.image = j.at("image").get<std::string>();
    e.pixelsPerMetre = j.at("pixels_per_metre").get<double>();
    const double ppm = e.pixelsPerMetre;
    const auto vec = [&](const nlohmann::json& a) { return Vec2{a.at(0).get<double>() / ppm, a.at(1).get<double>() / ppm}; };
    for (const auto& w : j.at("walls")) e.walls.push_back({vec(w.at("from")), vec(w.at("to")), w.at("thickness").get<double>() / ppm});
    for (const auto& o : j.at("openings")) {
        ExpectedOpening eo;
        const auto type = openingTypeFromName(o.at("type").get<std::string>());
        REQUIRE(type.has_value());
        eo.type = *type;
        eo.at = {o.at("x").get<double>() / ppm, o.at("y").get<double>() / ppm};
        eo.width = o.at("width").get<double>() / ppm;
        if (o.contains("fill")) eo.fill = o.at("fill").get<std::string>();
        if (o.contains("hinge")) {
            eo.hasHinge = true;
            eo.hinge = vec(o.at("hinge"));
            eo.swingPoint = vec(o.at("swing_point"));
        }
        e.openings.push_back(eo);
    }
    return e;
}

struct Seg {
    Vec2 a;
    Vec2 b;
    double thickness = 0.0;
};

// Says whether a point on a wall lies on one of the other walls: along the same line within 4 cm, running
// the same way within 5 degrees, with a thickness within 15 percent or 3 cm.
bool onWall(Vec2 p, const Seg& like, const std::vector<Seg>& others)
{
    const double lx = like.b.x - like.a.x;
    const double ly = like.b.y - like.a.y;
    const double ll = std::hypot(lx, ly);
    for (const Seg& s : others) {
        const double dx = s.b.x - s.a.x;
        const double dy = s.b.y - s.a.y;
        const double len = std::hypot(dx, dy);
        if (len <= 0.0 || ll <= 0.0) continue;
        if (std::abs(dx * lx + dy * ly) / (len * ll) < std::cos(5.0 * 3.14159265358979 / 180.0)) continue;
        const double along = ((p.x - s.a.x) * dx + (p.y - s.a.y) * dy) / len;
        const double across = std::abs((p.x - s.a.x) * dy - (p.y - s.a.y) * dx) / len;
        if (across > 0.04 || along < -0.04 || along > len + 0.04) continue;
        if (std::abs(s.thickness - like.thickness) > std::max(0.03, 0.15 * like.thickness)) continue;
        return true;
    }
    return false;
}

// The share of a set of walls (sampled every 5 cm) that lies on the other set.
double coverage(const std::vector<Seg>& of, const std::vector<Seg>& on)
{
    int total = 0;
    int covered = 0;
    for (const Seg& s : of) {
        const double len = distance(s.a, s.b);
        const int n = std::max(1, static_cast<int>(len / 0.05));
        for (int i = 0; i < n; ++i) {
            const double t = (i + 0.5) / n;
            const Vec2 p{s.a.x + (s.b.x - s.a.x) * t, s.a.y + (s.b.y - s.a.y) * t};
            ++total;
            if (onWall(p, s, on)) ++covered;
        }
    }
    return total > 0 ? static_cast<double>(covered) / total : 1.0;
}

double f1(double precision, double recall)
{
    return precision + recall > 0.0 ? 2.0 * precision * recall / (precision + recall) : 0.0;
}

// What one detector scored on one plan: F1 of wall length (walls found on expected walls and the other way
// round), F1 of openings that have the right place, width, type and fill, and the share of expected doors
// whose hinge end and swing side are right too.
struct Score {
    double walls = 0.0;
    double openings = 0.0;
    double doors = 1.0;
    int wallCount = 0;
    int openingCount = 0;
};

Score score(const ExpectedPlan& expected, const DetectionResult& found)
{
    Score s;
    std::vector<Seg> want;
    for (const ExpectedWall& w : expected.walls) want.push_back({w.from, w.to, w.thickness});
    std::vector<Seg> got;
    for (const ProposedWall& w : found.walls) got.push_back({found.points[w.from], found.points[w.to], w.thickness});
    s.walls = f1(coverage(got, want), coverage(want, got));
    s.wallCount = static_cast<int>(found.walls.size());
    s.openingCount = static_cast<int>(found.openings.size());

    std::vector<bool> used(found.openings.size(), false);
    int typed = 0;
    int doorsWanted = 0;
    int doorsRight = 0;
    for (const ExpectedOpening& e : expected.openings) {
        if (e.hasHinge) ++doorsWanted;
        for (std::size_t i = 0; i < found.openings.size(); ++i) {
            if (used[i]) continue;
            const ProposedOpening& o = found.openings[i];
            const ProposedWall& w = found.walls[o.wall];
            const Vec2 a = found.points[w.from];
            const Vec2 b = found.points[w.to];
            const double len = distance(a, b);
            const Vec2 dir{(b.x - a.x) / len, (b.y - a.y) / len};
            const Vec2 centre{a.x + dir.x * o.offset, a.y + dir.y * o.offset};
            if (distance(centre, e.at) > 0.12 || std::abs(o.width - e.width) > 0.12) continue;
            if (o.type != e.type || o.fill.value_or("") != e.fill) continue;
            used[i] = true;
            ++typed;
            if (e.hasHinge) {
                const Vec2 jamb{centre.x + dir.x * (o.hinge == HingeEnd::Start ? -o.width / 2.0 : o.width / 2.0),
                                centre.y + dir.y * (o.hinge == HingeEnd::Start ? -o.width / 2.0 : o.width / 2.0)};
                const Vec2 right = rightOf(dir);
                const double toward = (e.swingPoint.x - centre.x) * right.x + (e.swingPoint.y - centre.y) * right.y;
                const bool swingRight = toward > 0.0;
                if (distance(jamb, e.hinge) <= 0.12 && swingRight == (o.swing == WallSide::Right)) ++doorsRight;
            }
            break;
        }
    }
    const double wanted = static_cast<double>(expected.openings.size());
    const double gotCount = static_cast<double>(found.openings.size());
    s.openings = wanted + gotCount > 0.0 ? 2.0 * typed / (wanted + gotCount) : 1.0;
    s.doors = doorsWanted > 0 ? static_cast<double>(doorsRight) / doorsWanted : 1.0;
    return s;
}

// The lowest score each detector may get on each plan. They sit a little under what the detectors reach now,
// so a change that makes detection worse fails the test and a change that makes it better is visible in the
// printed table and lets the floor be raised.
struct ScoreFloor {
    double walls;
    double openings;
    double doors;
};

const std::map<std::pair<std::string, std::string>, ScoreFloor>& floors()
{
    static const std::map<std::pair<std::string, std::string>, ScoreFloor> table = {
        {{"orthogonal", "thick-walls"}, {0.95, 1.0, 1.0}},
        {{"area", "thick-walls"}, {0.95, 1.0, 1.0}},
        {{"orthogonal", "outline-walls"}, {0.0, 1.0, 1.0}},
        {{"area", "outline-walls"}, {0.95, 1.0, 1.0}},
        {{"orthogonal", "doors"}, {0.95, 0.95, 0.95}},
        {{"area", "doors"}, {0.9, 0.75, 0.75}},
        {{"orthogonal", "windows"}, {0.95, 0.95, 0.95}},
        {{"area", "windows"}, {0.95, 0.95, 0.95}},
        {{"orthogonal", "sliding-doors"}, {0.95, 0.95, 0.95}},
        {{"area", "sliding-doors"}, {0.9, 0.2, 0.95}},
        {{"orthogonal", "mixed"}, {0.95, 0.95, 0.95}},
        {{"area", "mixed"}, {0.9, 0.8, 0.95}},
    };
    return table;
}

}

TEST_CASE("detectors score on the drawn test set", "[core][detection][score]") {
    const std::filesystem::path dir = PLYNTH_DETECTION_SET_DIR;
    const std::vector<std::string> plans = {"thick-walls", "outline-walls", "doors", "windows", "sliding-doors", "mixed"};
    std::printf("\n%-12s %-14s %6s %9s %6s  walls found, openings found\n", "detector", "plan", "walls", "openings", "doors");
    for (const std::string& detector : {std::string("orthogonal"), std::string("area")}) {
        for (const std::string& plan : plans) {
            const ExpectedPlan expected = readExpected(dir / (plan + ".expected.json"));
            const GrayImageLoad load = loadGrayImage(dir / expected.image);
            REQUIRE(load.status.ok());
            const DetectionResult found = runDetection(detector, *load.image, expected.pixelsPerMetre, DetectionParams{});
            test::requireOk(found.status);
            const Score s = score(expected, found);
            std::printf("%-12s %-14s %6.3f %9.3f %6.3f  %d of %zu, %d of %zu\n", detector.c_str(), plan.c_str(), s.walls,
                        s.openings, s.doors, s.wallCount, expected.walls.size(), s.openingCount, expected.openings.size());
            const ScoreFloor& floor = floors().at({detector, plan});
            INFO(detector << " on " << plan);
            CHECK(s.walls >= floor.walls);
            CHECK(s.openings >= floor.openings);
            CHECK(s.doors >= floor.doors);
        }
    }
    std::fflush(stdout);
}

TEST_CASE("the area detector registers itself", "[core][detection][registry]") {
    const Detector* d = findDetector("area");
    REQUIRE(d);
    REQUIRE(d->name() == "Wall area");
    REQUIRE_FALSE(d->description().empty());
    REQUIRE(findDetector(kDefaultDetectorId)->id() == "orthogonal");
}

TEST_CASE("a wall drawn as two thin outlines is one wall for the area detector", "[core][detection][area]") {
    const std::filesystem::path dir = PLYNTH_DETECTION_SET_DIR;
    const GrayImageLoad load = loadGrayImage(dir / "outline-walls.png");
    REQUIRE(load.status.ok());
    const DetectionResult found = runDetection("area", *load.image, 100.0, DetectionParams{});
    test::requireOk(found.status);
    REQUIRE(found.walls.size() == 7);
    for (const ProposedWall& w : found.walls) REQUIRE(std::abs(w.thickness - 0.2) <= 0.02);
}

TEST_CASE("a thick wall line is one wall for both detectors", "[core][detection][area]") {
    const std::filesystem::path dir = PLYNTH_DETECTION_SET_DIR;
    const GrayImageLoad load = loadGrayImage(dir / "thick-walls.png");
    REQUIRE(load.status.ok());
    for (const char* detector : {"orthogonal", "area"}) {
        const DetectionResult found = runDetection(detector, *load.image, 100.0, DetectionParams{});
        test::requireOk(found.status);
        INFO(detector);
        REQUIRE(found.walls.size() == 7);
        int thick = 0;
        for (const ProposedWall& w : found.walls) {
            if (std::abs(w.thickness - 0.45) <= 0.01) ++thick;
        }
        REQUIRE(thick == 1);
    }
}

TEST_CASE("the area detector keeps windows in solid walls as openings", "[core][detection][area]") {
    const std::filesystem::path dir = PLYNTH_DETECTION_SET_DIR;
    const GrayImageLoad load = loadGrayImage(dir / "windows.png");
    REQUIRE(load.status.ok());
    const DetectionResult found = runDetection("area", *load.image, 100.0, DetectionParams{});
    test::requireOk(found.status);
    int windows = 0;
    for (const ProposedOpening& o : found.openings) {
        if (o.type == OpeningType::Window) ++windows;
    }
    REQUIRE(windows == 3);
}
