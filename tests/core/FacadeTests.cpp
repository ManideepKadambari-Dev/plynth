#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Facade.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/OpeningAssets.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FacadeCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// The direction a ring of points in space faces, by Newell's rule.
Vec3 normalOf(const std::vector<Vec3>& ring)
{
    Vec3 n;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// The dot product of two vectors in space.
double dot3(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The smallest and largest world x of a ring.
std::pair<double, double> xRange(const std::vector<Vec3>& ring)
{
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const Vec3& p : ring) {
        low = std::min(low, p.x);
        high = std::max(high, p.x);
    }
    return {low, high};
}

// The faces of a cladding result that face out of the wall the way given, not up or down or along.
std::vector<const PartFace*> facesFacing(const CladdingFaces& made, const Vec3& way)
{
    std::vector<const PartFace*> out;
    for (const PartFace& face : made.faces) {
        const Vec3 n = normalOf(face.outline);
        const double size = std::sqrt(dot3(n, n));
        if (size > 0.0 && dot3(n, way) / size > 0.999) out.push_back(&face);
    }
    return out;
}

// A cladding zone on one side of a wall.
CladdingZone zoneOf(WallSide side, double start, double end, double bottom, double top, std::string material = "oak_planks")
{
    CladdingZone z;
    z.side = side;
    z.start = start;
    z.end = end;
    z.bottom = bottom;
    z.top = top;
    z.material = std::move(material);
    return z;
}

// A window on a wall.
Opening windowOn(const std::string& id, const std::string& wall, double offset, double width, double sill, double height)
{
    Opening o;
    o.id = id;
    o.wall = wall;
    o.type = OpeningType::Window;
    o.offset = offset;
    o.width = width;
    o.sill = sill;
    o.height = height;
    return o;
}

// The square with glass walls o1 at the end of w1 and o2 at the start of w2, which meet at corner p2.
Floor cornerGlassFloor()
{
    Floor f = squareFloorWithWalls();
    Opening a = windowOn("o1", "w1", 3.4, 1.0, 0.0, 3.0);
    Opening b = windowOn("o2", "w2", 0.6, 1.0, 0.0, 3.0);
    a.fill = "glass_wall";
    b.fill = "glass_wall";
    f.openings = {a, b};
    return f;
}

// The square project with room r1 and no material defaults.
Project facadeProject()
{
    Project p = squareProjectWithWalls();
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms = {r};
    clearMaterialDefaults(p);
    return p;
}

// Applies a command, checks the plan, undoes it and checks the project is as before, then applies it again.
void applyUndoRedo(Project& p, Command& c)
{
    const Project before = p;
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    const Project after = p;
    c.undo(p);
    CHECK(p == before);
    requireOk(c.apply(p));
    CHECK(p == after);
}

// Says that a command is refused and leaves the project as it was.
void refused(Project& p, Command& c, ErrorCode code)
{
    const Project before = p;
    CHECK(c.apply(p).code == code);
    CHECK(p == before);
}

// Says whether a list of problems has one with this code and object.
bool hasProblem(const std::vector<BuildProblem>& problems, const std::string& code, const std::string& object)
{
    return std::any_of(problems.begin(), problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

}

TEST_CASE("the built-in opening fills are registered with the types they fit", "[core][facade]")
{
    const OpeningFill* sliding = findOpeningFill("sliding_door");
    const OpeningFill* fixed = findOpeningFill("fixed_window");
    const OpeningFill* glass = findOpeningFill("glass_wall");
    REQUIRE(sliding);
    REQUIRE(fixed);
    REQUIRE(glass);
    CHECK(sliding->fits(OpeningType::Door));
    CHECK_FALSE(sliding->fits(OpeningType::Window));
    CHECK(fixed->fits(OpeningType::Window));
    CHECK_FALSE(fixed->fits(OpeningType::Plain));
    CHECK(glass->fits(OpeningType::Window));
    CHECK(glass->cornerGlass());
    CHECK_FALSE(sliding->cornerGlass());
    CHECK(findOpeningFill("spinning") == nullptr);

    const std::vector<const OpeningFill*> all = allOpeningFills();
    CHECK(std::is_sorted(all.begin(), all.end(), [](const OpeningFill* a, const OpeningFill* b) { return a->id() < b->id(); }));
    CHECK(std::find(all.begin(), all.end(), glass) != all.end());

    CHECK_FALSE(registerOpeningFill(nullptr));
    class Copy final : public OpeningFill {
    public:
        explicit Copy(std::string_view id) : id_(id) {}
        std::string_view id() const override { return id_; }
        std::string_view name() const override { return "Copy"; }
        bool fits(OpeningType) const override { return true; }

    private:
        std::string id_;
    };
    CHECK_FALSE(registerOpeningFill(std::make_unique<Copy>("glass_wall")));
    CHECK_FALSE(registerOpeningFill(std::make_unique<Copy>("Bad-Id")));
    CHECK(allOpeningFills().size() == all.size());
}

TEST_CASE("an opening is built with its fill only when that is registered and fits", "[core][facade]")
{
    Opening door = doorOn("w1", 2.0);
    CHECK_FALSE(openingFill(door));
    door.fill = "sliding_door";
    CHECK(openingFill(door) == std::optional<std::string>("sliding_door"));
    door.fill = "glass_wall";
    CHECK_FALSE(openingFill(door));
    door.fill = "spinning";
    CHECK_FALSE(openingFill(door));

    CHECK(checkOpeningFill(std::nullopt, OpeningType::Door).ok());
    CHECK(checkOpeningFill(std::string("sliding_door"), OpeningType::Door).ok());
    CHECK(checkOpeningFill(std::string("glass_wall"), OpeningType::Door).code == ErrorCode::InvalidValue);
    CHECK(checkOpeningFill(std::string("spinning"), OpeningType::Window).code == ErrorCode::NotFound);
}

TEST_CASE("a door or window with a fill gets no automatic catalog asset", "[core][facade]")
{
    AssetChoice door;
    door.id = "oak_door";
    door.categories = {std::string(kDoorCategory)};
    door.size = {0.9, 0.05, 2.1};
    Opening o = doorOn("w1", 2.0);
    CHECK(chooseOpeningAsset(o, true, {door}, 0) == std::optional<std::string>("oak_door"));
    o.fill = "sliding_door";
    CHECK_FALSE(chooseOpeningAsset(o, true, {door}, 0));
    o.frame = "oak_door";
    CHECK(chooseOpeningAsset(o, true, {door}, 0) == std::optional<std::string>("oak_door"));
    o.frame.reset();
    o.fill = "spinning";
    CHECK(chooseOpeningAsset(o, true, {door}, 0) == std::optional<std::string>("oak_door"));
}

TEST_CASE("checkCladding keeps the format rules, stays on the wall and refuses overlaps", "[core][facade]")
{
    Floor f = squareFloorWithWalls();
    Wall& w1 = f.walls[0];
    CladdingZone placed = zoneOf(WallSide::Left, 0.0, 2.0, 0.0, 1.0);
    placed.id = "cz1";
    w1.cladding = {placed};

    CHECK(checkCladding(zoneOf(WallSide::Left, 2.0, 4.0, 0.0, 1.0), f, w1).ok());
    CHECK(checkCladding(zoneOf(WallSide::Left, 0.0, 2.0, 1.0, 3.0), f, w1).ok());
    CHECK(checkCladding(zoneOf(WallSide::Right, 0.0, 2.0, 0.0, 1.0), f, w1).ok());
    CHECK(checkCladding(placed, f, w1).ok());
    CHECK(checkCladding(zoneOf(WallSide::Left, 1.0, 3.0, 0.5, 1.5), f, w1).code == ErrorCode::InvalidValue);

    CladdingZone bad = zoneOf(WallSide::Right, 0.0, 1.0, 0.0, 1.0);
    bad.depth = 0.5;
    CHECK(checkCladding(bad, f, w1).code == ErrorCode::InvalidValue);
    bad.depth = 0.001;
    CHECK(checkCladding(bad, f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 1.0, 1.0, 0.0, 1.0), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, -0.1, 1.0, 0.0, 1.0), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 0.0, 1.0, 1.0, 0.5), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 0.0, 1.0, 0.0, 1.0, ""), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 0.0, std::nan(""), 0.0, 1.0), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 4.0, 5.0, 0.0, 1.0), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 0.0, 1.0, 3.0, 4.0), f, w1).code == ErrorCode::InvalidValue);
    CHECK(checkCladding(zoneOf(WallSide::Right, 3.0, 6.0, 2.0, 5.0), f, w1).ok());
}

TEST_CASE("cladding on an outer face runs to the corners and stands out by its depth", "[core][facade]")
{
    const Floor f = squareFloorWithWalls();
    const CladdingFaces made = claddingFaces(f, f.walls[0], zoneOf(WallSide::Left, 0.0, 4.0, 0.0, 1.0), 0.0);
    CHECK_FALSE(made.cut);
    REQUIRE(made.faces.size() == 5);

    const std::vector<const PartFace*> fronts = facesFacing(made, {0.0, 1.0, 0.0});
    REQUIRE(fronts.size() == 1);
    const PartFace& front = *fronts[0];
    CHECK(front.holes.empty());
    for (const Vec3& p : front.outline) CHECK(p.y == Approx(0.12));
    CHECK(xRange(front.outline).first == Approx(-0.1));
    CHECK(xRange(front.outline).second == Approx(4.1));

    CHECK(facesFacing(made, {0.0, 0.0, 1.0}).size() == 1);
    CHECK(facesFacing(made, {0.0, 0.0, -1.0}).size() == 1);
    CHECK(facesFacing(made, {1.0, 0.0, 0.0}).size() == 1);
    CHECK(facesFacing(made, {-1.0, 0.0, 0.0}).size() == 1);
    for (const PartFace& face : made.faces) {
        for (const Vec3& p : face.outline) {
            CHECK(p.y >= 0.1 - 1e-9);
            CHECK(p.y <= 0.12 + 1e-9);
        }
    }
}

TEST_CASE("cladding on an inner face stops at the walls in the corners", "[core][facade]")
{
    const Floor f = squareFloorWithWalls();
    const CladdingFaces made = claddingFaces(f, f.walls[0], zoneOf(WallSide::Right, 0.0, 4.0, 0.0, 1.0), 0.0);
    const std::vector<const PartFace*> fronts = facesFacing(made, {0.0, -1.0, 0.0});
    REQUIRE(fronts.size() == 1);
    for (const Vec3& p : fronts[0]->outline) CHECK(p.y == Approx(-0.12));
    CHECK(xRange(fronts[0]->outline).first == Approx(0.1));
    CHECK(xRange(fronts[0]->outline).second == Approx(3.9));

    const CladdingFaces inCorner = claddingFaces(f, f.walls[0], zoneOf(WallSide::Right, 0.0, 0.05, 0.0, 1.0), 0.0);
    CHECK(inCorner.faces.empty());
    CHECK(inCorner.cut);
}

TEST_CASE("cladding is cut round an opening, with reveals", "[core][facade]")
{
    Floor f = squareFloorWithWalls();
    f.openings = {windowOn("o1", "w1", 1.0, 0.8, 1.0, 1.0)};
    const CladdingFaces made = claddingFaces(f, f.walls[0], zoneOf(WallSide::Left, 0.0, 4.0, 0.0, 3.0), 2.0);
    REQUIRE(made.faces.size() == 9);
    const std::vector<const PartFace*> fronts = facesFacing(made, {0.0, 1.0, 0.0});
    REQUIRE(fronts.size() == 1);
    REQUIRE(fronts[0]->holes.size() == 1);
    const std::vector<Vec3>& hole = fronts[0]->holes[0];
    CHECK(xRange(hole).first == Approx(0.6));
    CHECK(xRange(hole).second == Approx(1.4));
    for (const Vec3& p : hole) CHECK((p.z == Approx(3.0) || p.z == Approx(4.0)));
    CHECK(dot3(normalOf(hole), normalOf(fronts[0]->outline)) < 0.0);
    // The reveal over the window faces down into it, the one under it faces up.
    int down = 0;
    int up = 0;
    for (const PartFace* face : facesFacing(made, {0.0, 0.0, -1.0})) down += face->outline[0].z > 2.5 ? 1 : 0;
    for (const PartFace* face : facesFacing(made, {0.0, 0.0, 1.0})) up += face->outline[0].z < 4.5 ? 1 : 0;
    CHECK(down == 1);
    CHECK(up == 1);
}

TEST_CASE("cladding that reaches past its wall is cut to fit", "[core][facade]")
{
    const Floor f = squareFloorWithWalls();
    const CladdingFaces longer = claddingFaces(f, f.walls[0], zoneOf(WallSide::Left, 1.0, 5.0, 2.0, 4.0), 0.0);
    CHECK(longer.cut);
    const std::vector<const PartFace*> fronts = facesFacing(longer, {0.0, 1.0, 0.0});
    REQUIRE(fronts.size() == 1);
    CHECK(xRange(fronts[0]->outline).second == Approx(4.1));
    for (const Vec3& p : fronts[0]->outline) CHECK(p.z <= 3.0 + 1e-9);
    CHECK(claddingFaces(f, f.walls[0], zoneOf(WallSide::Left, 4.5, 5.0, 0.0, 1.0), 0.0).faces.empty());
}

TEST_CASE("cladding on a curved wall follows the wall's segments in planar strips", "[core][facade]")
{
    Floor f;
    f.id = "f1";
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 4.0, 0.0, 0.0}};
    Wall w;
    w.id = "w1";
    w.from = "p1";
    w.to = "p2";
    w.thickness = 0.2;
    w.bulge = 1.0;
    f.walls = {w};
    const WallCurve curve = wallCurve(f, w);
    REQUIRE(curve.curved);
    const int n = arcSegmentCount(curve.radius, std::fabs(curve.sweep));
    const CladdingFaces made = claddingFaces(f, w, zoneOf(WallSide::Right, 0.0, curve.length, 0.0, 1.0), 0.0);
    CHECK(made.faces.size() == static_cast<std::size_t>(3 * n + 2));

    const Vec2 centre = planToWorld(curve.centre);
    bool outer = true;
    bool inner = true;
    for (const PartFace& face : made.faces) {
        for (const Vec3& p : face.outline) {
            const double d = std::hypot(p.x - centre.x, p.y - centre.y);
            const bool atOuter = std::fabs(d - (curve.radius + 0.1)) < 1e-6 || std::fabs(d - (curve.radius + 0.12)) < 1e-6;
            const bool atInner = std::fabs(d - (curve.radius - 0.1)) < 1e-6 || std::fabs(d - (curve.radius - 0.12)) < 1e-6;
            outer = outer && atOuter;
            inner = inner && atInner;
        }
    }
    CHECK(outer != inner);
}

TEST_CASE("the cladding maker makes one part per zone with the cladding slot", "[core][facade]")
{
    Project project = facadeProject();
    CladdingZone zone = zoneOf(WallSide::Left, 0.0, 4.0, 0.0, 1.2);
    zone.id = "cz1";
    CladdingZone past = zoneOf(WallSide::Left, 1.0, 5.0, 1.2, 3.0);
    past.id = "cz2";
    project.plan.floors[0].walls[0].cladding = {zone, past};
    requirePlanValid(project.plan);

    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    REQUIRE(plan.floorParts.size() == 1);
    REQUIRE(plan.floorParts[0].size() == 2);
    const BuildPart& part = plan.floorParts[0][0];
    CHECK(part.object == "f1_cz1_Cladding");
    CHECK(part.kind == "cladding");
    CHECK(part.id == "cz1");
    CHECK_FALSE(part.bevel);
    CHECK(part.collision.empty());
    REQUIRE_FALSE(part.faces.empty());
    for (const PartFace& face : part.faces) CHECK(face.slot == "Cladding");
    CHECK(hasProblem(plan.problems, "cladding_outside_wall", "cz2"));
    CHECK_FALSE(hasProblem(plan.problems, "cladding_outside_wall", "cz1"));
    const auto slot = std::find_if(plan.materialSlots.begin(), plan.materialSlots.end(),
                                   [](const BuildSlot& s) { return s.name == "Cladding"; });
    REQUIRE(slot != plan.materialSlots.end());
    CHECK(slot->material == "oak_planks");
    CHECK(slot->surface == "Wall_Outside");

    TempDir tmp("facade-cladding");
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& parts = job["params"]["floors"][0]["parts"];
    REQUIRE(parts.size() == 2);
    CHECK(parts[0]["plynth_kind"] == "cladding");
    CHECK(parts[0]["bevel"] == false);
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("cladding over the roof of the floor below starts on top of that roof", "[core][facade]")
{
    // An 8 m square floor with the 4 m square on top: the upper walls stand on the lower floor's roof at x 4.
    Project project = facadeProject();
    Floor lower = squareFloorWithWalls();
    lower.id = "f0";
    lower.name = "Floor 0";
    for (Point& point : lower.points) {
        point.id = "f0" + point.id;
        point.x *= 2.0;
        point.y *= 2.0;
    }
    for (Wall& wall : lower.walls) {
        wall.id = "f0" + wall.id;
        wall.from = "f0" + wall.from;
        wall.to = "f0" + wall.to;
    }
    project.plan.floors.insert(project.plan.floors.begin(), lower);
    Floor& upper = project.plan.floors[1];
    CladdingZone outside = zoneOf(WallSide::Left, 0.0, 4.0, 0.0, 2.0);
    outside.id = "cz1";
    CladdingZone inside = zoneOf(WallSide::Right, 0.5, 3.5, 0.0, 2.0);
    inside.id = "cz2";
    upper.walls[1].cladding = {outside, inside};
    requirePlanValid(project.plan);

    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    const double level = floorElevations(project.plan)[1];
    REQUIRE(plan.floorParts.size() == 2);
    int lifted = 0, flat = 0;
    for (const BuildPart& part : plan.floorParts[1]) {
        if (part.kind != "cladding") continue;
        double low = std::numeric_limits<double>::infinity();
        for (const PartFace& face : part.faces) {
            for (const Vec3& q : face.outline) low = std::min(low, q.z);
        }
        if (std::fabs(low - (level + kRoofThickness)) < 1e-9) ++lifted;
        if (std::fabs(low - level) < 1e-9) ++flat;
    }
    CHECK(lifted == 1);
    CHECK(flat == 1);
}

TEST_CASE("fills go into the job and unknown fills are reported", "[core][facade]")
{
    Project project = facadeProject();
    Floor& f = project.plan.floors[0];
    Opening sliding = doorOn("w1", 2.0);
    sliding.id = "o1";
    sliding.fill = "sliding_door";
    Opening unknown = windowOn("o2", "w2", 2.0, 1.0, 1.0, 1.2);
    unknown.fill = "spinning";
    Opening wrong = doorOn("w3", 2.0);
    wrong.id = "o3";
    wrong.fill = "glass_wall";
    f.openings = {sliding, unknown, wrong};
    requirePlanValid(project.plan);

    const std::vector<BuildProblem> found = facadeProblems(f);
    REQUIRE(found.size() == 2);
    CHECK(found[0].code == "fill_unknown");
    CHECK(found[0].object == "o2");
    CHECK(found[0].severity == BuildSeverity::Warning);
    CHECK(found[1].object == "o3");

    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    CHECK(hasProblem(plan.problems, "fill_unknown", "o2"));
    CHECK(hasProblem(plan.problems, "fill_unknown", "o3"));
    REQUIRE(plan.floors[0].openings.size() == 3);
    CHECK(plan.floors[0].openings[0].fill == std::optional<std::string>("sliding_door"));
    CHECK_FALSE(plan.floors[0].openings[1].fill);

    TempDir tmp("facade-fills");
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& openings = job["params"]["floors"][0]["openings"];
    CHECK(openings[0]["fill"] == "sliding_door");
    CHECK_FALSE(openings[1].contains("fill"));
    CHECK_FALSE(openings[2].contains("fill"));
    CHECK_FALSE(openings[0].contains("corner"));
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("two glass walls meeting at a corner become corner glass", "[core][facade]")
{
    const Floor f = cornerGlassFloor();
    const std::optional<OpeningCorner> end = openingCorner(f, f.openings[0], HingeEnd::End);
    REQUIRE(end);
    CHECK(end->opening == "o2");
    CHECK(end->point == "p2");
    CHECK(end->u == Approx(0.6));
    CHECK(end->reach == Approx(0.1 + kBuildCutMargin));
    CHECK_FALSE(openingCorner(f, f.openings[0], HingeEnd::Start));

    const std::optional<OpeningCorner> start = openingCorner(f, f.openings[1], HingeEnd::Start);
    REQUIRE(start);
    CHECK(start->opening == "o1");
    CHECK(start->u == Approx(-0.6));
    CHECK(facadeProblems(f).empty());

    const OpeningBuildResult a = openingBuild(f, f.openings[0], 0.0);
    requireOk(a.status);
    REQUIRE(a.opening.cornerEnd);
    CHECK_FALSE(a.opening.cornerStart);
    CHECK(a.opening.fill == std::optional<std::string>("glass_wall"));
    double reachX = -1e9;
    for (const Vec3& p : a.opening.cutter.right) reachX = std::max(reachX, p.x);
    CHECK(reachX == Approx(4.15));
    CHECK(std::fabs(signedArea(a.opening.threshold)) == Approx(0.24));

    const OpeningBuildResult b = openingBuild(f, f.openings[1], 0.0);
    requireOk(b.status);
    double reachY = -1e9;
    for (const Vec3& p : b.opening.cutter.left) reachY = std::max(reachY, p.y);
    CHECK(reachY == Approx(0.15));
    CHECK(std::fabs(signedArea(b.opening.threshold)) == Approx(0.2));
}

TEST_CASE("corner glass needs matching glass walls close to the corner", "[core][facade]")
{
    SECTION("different heights leave the post and are reported once") {
        Floor f = cornerGlassFloor();
        f.openings[1].height = 2.9;
        CHECK_FALSE(openingCorner(f, f.openings[0], HingeEnd::End));
        const std::vector<BuildProblem> found = facadeProblems(f);
        REQUIRE(found.size() == 1);
        CHECK(found[0].code == "corner_glass_mismatch");
        CHECK(found[0].object == "o1");
    }
    SECTION("a jamb too far from the corner") {
        Floor f = cornerGlassFloor();
        f.openings[1].offset = 1.0;
        CHECK_FALSE(openingCorner(f, f.openings[0], HingeEnd::End));
        CHECK(facadeProblems(f).empty());
    }
    SECTION("a catalog frame") {
        Floor f = cornerGlassFloor();
        f.openings[0].frame = "big_window";
        CHECK_FALSE(openingCorner(f, f.openings[1], HingeEnd::Start));
    }
    SECTION("a fill without corner glass") {
        Floor f = cornerGlassFloor();
        f.openings[1].fill = "fixed_window";
        CHECK_FALSE(openingCorner(f, f.openings[0], HingeEnd::End));
    }
    SECTION("a third wall at the corner") {
        Floor f = cornerGlassFloor();
        f.points.push_back({"p5", 6.0, -2.0, 0.0});
        Wall extra;
        extra.id = "w5";
        extra.from = "p2";
        extra.to = "p5";
        f.walls.push_back(extra);
        CHECK_FALSE(openingCorner(f, f.openings[0], HingeEnd::End));
    }
}

TEST_CASE("corner glass reaches the job and clears the cladding at the corner", "[core][facade]")
{
    Project project = facadeProject();
    Floor& f = project.plan.floors[0];
    const Floor corner = cornerGlassFloor();
    f.openings = corner.openings;
    CladdingZone zone = zoneOf(WallSide::Left, 0.0, 4.0, 0.0, 3.0);
    zone.id = "cz1";
    f.walls[0].cladding = {zone};
    requirePlanValid(project.plan);

    const CladdingFaces made = claddingFaces(f, f.walls[0], zone, 0.0);
    const std::vector<const PartFace*> fronts = facesFacing(made, {0.0, 1.0, 0.0});
    REQUIRE(fronts.size() == 1);
    CHECK(xRange(fronts[0]->outline).first == Approx(-0.1));
    CHECK(xRange(fronts[0]->outline).second == Approx(2.9));

    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    TempDir tmp("facade-corner");
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& openings = job["params"]["floors"][0]["openings"];
    REQUIRE(openings.size() == 2);
    CHECK(openings[0]["fill"] == "glass_wall");
    REQUIRE(openings[0].contains("corner"));
    CHECK(openings[0]["corner"]["start"].is_null());
    CHECK(openings[0]["corner"]["end"]["opening"] == "o2");
    CHECK(openings[0]["corner"]["end"]["point"] == "p2");
    CHECK(openings[0]["corner"]["end"]["u"].get<double>() == Approx(0.6));
    CHECK(openings[1]["corner"]["start"]["opening"] == "o1");
    CHECK(openings[1]["corner"]["end"].is_null());
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("cladding commands add, change and remove zones with undo", "[commands][facade]")
{
    Project p = facadeProject();
    AddCladdingCommand add("w1", zoneOf(WallSide::Left, 0.0, 2.0, 0.0, 1.0));
    applyUndoRedo(p, add);
    CHECK(add.newCladdingId().rfind("cz", 0) == 0);
    CHECK(add.changes() == Change::Walls);
    CHECK(add.floorId() == "f1");
    REQUIRE(p.plan.floors[0].walls[0].cladding.size() == 1);
    const Id zoneId = add.newCladdingId();
    CHECK(p.plan.floors[0].walls[0].cladding[0].id == zoneId);

    AddCladdingCommand overlap("w1", zoneOf(WallSide::Left, 1.0, 3.0, 0.5, 1.5));
    refused(p, overlap, ErrorCode::InvalidValue);
    AddCladdingCommand nowhere("w9", zoneOf(WallSide::Left, 0.0, 1.0, 0.0, 1.0));
    refused(p, nowhere, ErrorCode::NotFound);
    AddCladdingCommand noMaterial("w1", zoneOf(WallSide::Left, 2.0, 3.0, 0.0, 1.0, ""));
    refused(p, noMaterial, ErrorCode::InvalidValue);
    AddCladdingCommand above("w1", zoneOf(WallSide::Left, 0.0, 2.0, 1.0, 3.0, "white_paint"));
    applyUndoRedo(p, above);

    CladdingZone taller = zoneOf(WallSide::Left, 0.0, 2.0, 0.0, 0.8, "concrete");
    SetCladdingCommand set(zoneId, taller, 7);
    applyUndoRedo(p, set);
    CHECK(set.changes() == Change::Walls);
    const CladdingZone* changed = findCladding(p.plan.floors[0], zoneId);
    REQUIRE(changed);
    CHECK(changed->top == 0.8);
    CHECK(changed->material == "concrete");
    CHECK(changed->id == zoneId);

    SetCladdingCommand later(zoneId, zoneOf(WallSide::Left, 0.0, 2.0, 0.0, 0.9, "concrete"), 7);
    CHECK(set.mergeWith(later));
    SetCladdingCommand other(zoneId, taller, 8);
    CHECK_FALSE(set.mergeWith(other));
    SetCladdingCommand once(zoneId, taller);
    CHECK_FALSE(once.mergeWith(SetCladdingCommand(zoneId, taller)));

    SetCladdingCommand clash(zoneId, zoneOf(WallSide::Left, 0.0, 2.0, 0.0, 1.5), 0);
    refused(p, clash, ErrorCode::InvalidValue);
    SetCladdingCommand missing("cz_missing", taller);
    refused(p, missing, ErrorCode::NotFound);

    RemoveCladdingCommand remove(zoneId);
    applyUndoRedo(p, remove);
    CHECK(remove.changes() == Change::Walls);
    CHECK_FALSE(findCladding(p.plan.floors[0], zoneId));
    remove.undo(p);
    REQUIRE(p.plan.floors[0].walls[0].cladding.size() == 2);
    CHECK(p.plan.floors[0].walls[0].cladding[0].id == zoneId);
    RemoveCladdingCommand gone("cz_missing");
    refused(p, gone, ErrorCode::NotFound);
}

TEST_CASE("the opening fill command sets a fill that fits, with undo", "[commands][facade]")
{
    Project p = facadeProject();
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    p.plan.floors[0].openings = {door};

    SetOpeningFillCommand set("o1", std::string("sliding_door"));
    applyUndoRedo(p, set);
    CHECK(set.changes() == Change::Openings);
    CHECK(set.floorId() == "f1");
    CHECK(p.plan.floors[0].openings[0].fill == std::optional<std::string>("sliding_door"));

    SetOpeningFillCommand clear("o1", std::nullopt);
    applyUndoRedo(p, clear);
    CHECK_FALSE(p.plan.floors[0].openings[0].fill);

    SetOpeningFillCommand wrong("o1", std::string("glass_wall"));
    refused(p, wrong, ErrorCode::InvalidValue);
    SetOpeningFillCommand unknown("o1", std::string("spinning"));
    refused(p, unknown, ErrorCode::NotFound);
    SetOpeningFillCommand nowhere("o9", std::string("sliding_door"));
    refused(p, nowhere, ErrorCode::NotFound);
}

TEST_CASE("splitting a wall splits its cladding zones", "[commands][facade]")
{
    Project p = facadeProject();
    CladdingZone across = zoneOf(WallSide::Left, 0.0, 4.0, 0.0, 1.0);
    across.id = "cz1";
    CladdingZone past = zoneOf(WallSide::Right, 3.0, 4.0, 0.0, 1.0);
    past.id = "cz2";
    p.plan.floors[0].walls[0].cladding = {across, past};
    requirePlanValid(p.plan);

    SplitWallCommand split("w1", 2.0);
    applyUndoRedo(p, split);
    const Floor& f = p.plan.floors[0];
    const Wall* first = findWall(f, "w1");
    const Wall* second = findWall(f, split.newWallId());
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(first->cladding.size() == 1);
    CHECK(first->cladding[0].id == "cz1");
    CHECK(first->cladding[0].end == Approx(2.0));
    REQUIRE(second->cladding.size() == 2);
    CHECK(second->cladding[0].id != "cz1");
    CHECK(second->cladding[0].id.rfind("cz", 0) == 0);
    CHECK(second->cladding[0].start == Approx(0.0));
    CHECK(second->cladding[0].end == Approx(2.0));
    CHECK(second->cladding[1].id == "cz2");
    CHECK(second->cladding[1].start == Approx(1.0));
    CHECK(second->cladding[1].end == Approx(2.0));
}

TEST_CASE("the delete command removes a cladding zone, or lets it go with its wall", "[commands][facade]")
{
    Project p = facadeProject();
    CladdingZone zone = zoneOf(WallSide::Left, 0.0, 2.0, 0.0, 1.0);
    zone.id = "cz1";
    p.plan.floors[0].walls[0].cladding = {zone};

    const std::vector<Id> one{"cz1"};
    DeleteBuild build = makeDeleteCommand(p.plan, one);
    requireOk(build.status);
    CHECK(build.removes.cladding == std::vector<Id>{"cz1"});
    CHECK(build.removes.walls.empty());
    applyUndoRedo(p, *build.command);
    CHECK_FALSE(findCladding(p.plan.floors[0], "cz1"));
    build.command->undo(p);

    const std::vector<Id> withWall{"cz1", "w1"};
    DeleteBuild both = makeDeleteCommand(p.plan, withWall);
    requireOk(both.status);
    CHECK(both.removes.cladding.empty());
    CHECK(both.removes.walls == std::vector<Id>{"w1"});
    applyUndoRedo(p, *both.command);

    const std::vector<Id> unknown{"cz9"};
    CHECK(makeDeleteCommand(p.plan, unknown).status.code == ErrorCode::NotFound);
}

TEST_CASE("a new cladding zone takes the widest free stretch of the face", "[core][facade]")
{
    Floor f = squareFloorWithWalls();
    Wall& w1 = f.walls[0];
    std::optional<CladdingZone> zone = freeCladdingZone(f, w1, WallSide::Left, "oak_planks");
    REQUIRE(zone);
    CHECK(zone->side == WallSide::Left);
    CHECK(zone->start == Approx(0.0));
    CHECK(zone->end == Approx(4.0));
    CHECK(zone->bottom == 0.0);
    CHECK(zone->top == Approx(3.0));
    CHECK(zone->material == "oak_planks");

    w1.cladding = {zoneOf(WallSide::Left, 0.0, 1.0, 0.0, 3.0), zoneOf(WallSide::Left, 2.5, 4.0, 0.0, 3.0)};
    zone = freeCladdingZone(f, w1, WallSide::Left, "oak_planks");
    REQUIRE(zone);
    CHECK(zone->start == Approx(1.0));
    CHECK(zone->end == Approx(2.5));
    zone = freeCladdingZone(f, w1, WallSide::Right, "oak_planks");
    REQUIRE(zone);
    CHECK(zone->end == Approx(4.0));

    w1.cladding = {zoneOf(WallSide::Left, 0.0, 1.97, 0.0, 3.0), zoneOf(WallSide::Left, 2.03, 4.0, 0.0, 3.0)};
    CHECK_FALSE(freeCladdingZone(f, w1, WallSide::Left, "oak_planks"));
}

TEST_CASE("a new cladding zone starts with the outside face's material", "[core][facade]")
{
    Project p = facadeProject();
    const Wall& w1 = p.plan.floors[0].walls[0];
    CHECK_FALSE(startingCladdingMaterial(p, w1, nullptr));
    p.plan.floors[0].walls[0].materialOutside = "red_brick";
    CHECK(startingCladdingMaterial(p, p.plan.floors[0].walls[0], nullptr) == std::optional<std::string>("red_brick"));
}
