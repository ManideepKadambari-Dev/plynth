#include "plynth/core/Rooms.h"
#include "plynth/core/BuildJob.h"

#include "plynth/core/BayWindows.h"
#include "plynth/core/BelowGround.h"
#include "plynth/core/BuildPreview.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/Facade.h"
#include "plynth/core/Flats.h"
#include "plynth/core/Items.h"
#include "plynth/core/Materials.h"
#include "plynth/core/PartSlots.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/StairAssets.h"
#include "plynth/core/StairCores.h"
#include "plynth/core/SplitLevels.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/TrimProfiles.h"
#include "plynth/core/WallSlope.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "railings/RailingAssetUse.h"
#include "plynth/core/catalog/ItemOverrides.h"
#include "plynth/core/catalog/StairAssetInfo.h"

#include "PlanRingClean.h"
#include "catalog/MapExtras.h"
#include "parts/RoofCuts.h"
#include "details/TrimAssets.h"
#include "plynth/core/ArchDetails.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <variant>
#include "plynth/core/Columns.h"
#include "plynth/core/DoubleHeight.h"
#include "plynth/core/WallCap.h"
#include "plynth/core/FloorVoids.h"

namespace plynth {

namespace {

// A problem found while reading a result.
struct Problem {
    std::string where;
    std::string message;
};

const Json& field(const Json& object, const char* key, const std::string& where)
{
    if (!object.is_object() || !object.contains(key)) throw Problem{where + "/" + key, std::string("Missing field \"") + key + "\"."};
    return object[key];
}

// A whole number of at least zero.
long long count(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_number_integer() || v.get<long long>() < 0) throw Problem{where + "/" + key, "Must be a whole number of at least 0."};
    return v.get<long long>();
}

// Text, or null for an empty text.
std::string optionalText(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_null() && !v.is_string()) throw Problem{where + "/" + key, "Must be text or null."};
    return v.is_string() ? v.get<std::string>() : std::string();
}

// A required text.
std::string text(const Json& object, const char* key, const std::string& where)
{
    const Json& v = field(object, key, where);
    if (!v.is_string()) throw Problem{where + "/" + key, "Must be text."};
    return v.get<std::string>();
}

// Text, or null when empty.
Json textOrNull(const std::string& value)
{
    return value.empty() ? Json(nullptr) : Json(value);
}

// [x, y].
Json xy(Vec2 p)
{
    return Json::array({p.x, p.y});
}

// [x, y, z].
Json xyz(const Vec3& p)
{
    return Json::array({p.x, p.y, p.z});
}

// An absolute path in the file form: UTF-8 with forward slashes.
std::string absolutePath(const std::filesystem::path& path)
{
    std::error_code ec;
    const std::filesystem::path full = std::filesystem::absolute(path, ec);
    return pathToUtf8(ec ? path : full);
}

// A list of [x, y].
Json xyList(const std::vector<Vec2>& points)
{
    Json list = Json::array();
    for (const Vec2& p : points) list.push_back(xy(p));
    return list;
}

// A list of [x, y, z].
Json xyzList(const std::vector<Vec3>& points)
{
    Json list = Json::array();
    for (const Vec3& p : points) list.push_back(xyz(p));
    return list;
}

// The material of a ring edge: the wall's face material for a side face, the wall top material for an end face.
std::string edgeMaterial(const WallEdge& edge, const FloorMaterials* materials)
{
    if (!materials) return {};
    if (!edge.side) return materials->wallTop;
    for (const WallFaceMaterial& face : materials->wallFaces) {
        if (face.wall == edge.wall && face.room == edge.room) return face.material;
    }
    return {};
}

// The slot of a ring edge: the wall's face slot for a side face, the wall top slot for an end face.
std::string edgeSlot(const WallEdge& edge, const FloorMaterials* materials)
{
    if (!materials) return std::string(edge.side ? kExteriorWallSlot : kWallTopSlot);
    if (!edge.side) return materials->wallTopSlot;
    for (const WallFaceMaterial& face : materials->wallFaces) {
        if (face.wall == edge.wall && face.room == edge.room) return face.slot;
    }
    return std::string(kExteriorWallSlot);
}

// A wall solid ring.
Json ringJson(const WallRing& ring, const FloorMaterials* materials)
{
    Json edges = Json::array();
    for (const WallEdge& e : ring.edges) {
        Json edge = Json::object();
        edge["wall"] = e.wall;
        edge["side"] = e.side ? Json(std::string(wallSideName(*e.side))) : Json(nullptr);
        edge["room"] = textOrNull(e.room);
        edge["material"] = textOrNull(edgeMaterial(e, materials));
        edge["slot"] = edgeSlot(e, materials);
        edge["u"] = e.u;
        edges.push_back(std::move(edge));
    }
    Json json = Json::object();
    json["points"] = xyList(ring.points);
    json["edges"] = std::move(edges);
    if (!ring.slope.empty()) json["slope"] = xyList(ring.slope);
    return json;
}

// One opening as the worker reads it.
Json openingJson(const OpeningBuild& o, const OpeningMaterialIds& ids)
{
    Json json = Json::object();
    json["id"] = o.id;
    json["wall"] = o.wall;
    json["type"] = std::string(openingTypeName(o.type));
    json["shape"] = o.shape;
    json["width"] = o.width;
    json["height"] = o.height;
    json["sill"] = o.sill;
    json["hinge"] = std::string(hingeEndName(o.hinge));
    json["swing"] = std::string(wallSideName(o.swing));
    json["frame"] = o.frame ? Json(*o.frame) : Json(nullptr);
    json["centre"] = xy(o.centre);
    json["tangent"] = xy(o.tangent);
    json["right"] = xy(o.right);
    json["thickness"] = o.thickness;
    json["curved"] = o.curved;
    json["outline"] = xyList(o.outline);
    json["inner_outline"] = xyList(o.innerOutline);
    Json cutter = Json::object();
    cutter["right"] = xyzList(o.cutter.right);
    cutter["left"] = xyzList(o.cutter.left);
    json["cutter"] = std::move(cutter);
    json["threshold"] = xyList(o.threshold);
    Json materials = Json::object();
    materials["reveal"] = textOrNull(ids.reveal);
    materials["threshold"] = textOrNull(ids.threshold);
    materials["door"] = textOrNull(ids.door);
    materials["frame"] = textOrNull(ids.frame);
    materials["glass"] = textOrNull(ids.glass);
    materials["handle"] = textOrNull(ids.handle);
    json["materials"] = std::move(materials);
    const auto slot = [](const std::string& name, std::string_view fallback) {
        return name.empty() ? std::string(fallback) : name;
    };
    Json slots = Json::object();
    slots["reveal"] = slot(ids.revealSlot, kExteriorWallSlot);
    slots["threshold"] = slot(ids.thresholdSlot, kThresholdSlot);
    slots["door"] = slot(ids.doorSlot, kDoorSlot);
    slots["frame"] = slot(ids.frameSlot, kFrameSlot);
    slots["glass"] = slot(ids.glassSlot, kGlassSlot);
    slots["handle"] = slot(ids.handleSlot, kHandleSlot);
    json["slots"] = std::move(slots);
    if (o.fill) json["fill"] = *o.fill;
    if (o.jali) {
        Json jali = Json::object();
        jali["pattern"] = o.jali->pattern;
        jali["image"] = o.jali->image ? Json(*o.jali->image) : Json(nullptr);
        jali["thickness"] = o.jali->thickness;
        jali["depth"] = o.jali->depth;
        json["jali"] = std::move(jali);
    }
    if (o.depth != 0.0) json["depth"] = o.depth;
    if (o.curve) {
        Json curve = Json::object();
        curve["centre"] = xy(o.curve->centre);
        curve["radius"] = o.curve->radius;
        json["curve"] = std::move(curve);
    }
    if (o.ruined) json["ruined"] = true;
    if (o.uncut) json["uncut"] = true;
    if (o.shear != 0.0) json["shear"] = o.shear;
    if (o.cornerStart || o.cornerEnd) {
        const auto cornerJson = [](const std::optional<OpeningCorner>& c) {
            if (!c) return Json(nullptr);
            Json entry = Json::object();
            entry["opening"] = c->opening;
            entry["point"] = c->point;
            entry["u"] = c->u;
            if (c->post) entry["post"] = *c->post;
            return entry;
        };
        Json corner = Json::object();
        corner["start"] = cornerJson(o.cornerStart);
        corner["end"] = cornerJson(o.cornerEnd);
        json["corner"] = std::move(corner);
    }
    return json;
}

// One polygon with holes as the worker reads it.
Json polygonJson(const WorldPolygon& p)
{
    Json holes = Json::array();
    for (const std::vector<Vec2>& h : p.holes) holes.push_back(xyList(h));
    Json polygon = Json::object();
    polygon["outline"] = xyList(p.outline);
    polygon["holes"] = std::move(holes);
    return polygon;
}

// A list of polygons.
Json polygonsJson(const std::vector<WorldPolygon>& list)
{
    Json out = Json::array();
    for (const WorldPolygon& p : list) out.push_back(polygonJson(p));
    return out;
}

// One room as the worker reads it.
Json roomJson(const RoomBuild& r, const RoomMaterialIds& ids)
{
    Json json = Json::object();
    json["id"] = r.id;
    json["type"] = r.type ? Json(*r.type) : Json(nullptr);
    json["area"] = r.area;
    json["floor_z"] = r.floorZ;
    json["ceiling_z"] = r.ceilingZ;
    json["floor_material"] = textOrNull(ids.floor);
    json["ceiling_material"] = textOrNull(ids.ceiling);
    json["floor_slot"] = ids.floorSlot.empty() ? std::string(kNoRoomTypeLabel) + "_Floor" : ids.floorSlot;
    json["ceiling_slot"] = ids.ceilingSlot.empty() ? std::string(kNoRoomTypeLabel) + "_Ceiling" : ids.ceilingSlot;
    json["polygons"] = polygonsJson(r.polygons);
    json["ceiling_polygons"] = polygonsJson(r.ceilingPolygons);
    return json;
}

// How far apart two faces may lie across their line, how far their directions may differ, and how short an edge may
// be and still count as standing on a line, when faces of walls and slabs are matched.
constexpr double kSurfaceLineTolerance = 1e-4;
constexpr double kSurfaceTurnTolerance = 1e-5;
constexpr double kSurfaceShortEdge = 1e-4;

// How one side face of a slab meets the walls: the slot of a wall face that lies in its plane right below it (a wall
// of the slab's floor whose top is the slab's bottom) or right above it (a wall of the floor that stands on the slab).
// slot is empty when no wall face meets it.
struct SlabFaceJoin {
    double u = 0.0; // the texture u at the face's start (issue 159), as WallEdge::u
    std::string slot;
    bool flushBottom = false;
    bool flushTop = false;
};

// The joins of every ring edge of one slab polygon, in the order of SlabPolygonSides.
struct SlabPolygonJoins {
    std::vector<SlabFaceJoin> outline;
    std::vector<std::vector<SlabFaceJoin>> holes;
};

// The unit direction from a to b, or nothing when they are closer than kSurfaceShortEdge.
std::optional<Vec2> edgeDirection(Vec2 a, Vec2 b)
{
    const double length = distance(a, b);
    if (length < kSurfaceShortEdge) return std::nullopt;
    return Vec2{(b.x - a.x) / length, (b.y - a.y) / length};
}

// The straight lines wall and slab faces stand on, each facing one way, with the offset that gives the texture u of
// its points: u = along . p + offset (issue 159). Faces on one line share their u wherever they stand, on any floor.
class SurfaceLines {
public:
    // Returns the u at the start of every edge of a closed ring. An edge on a line that already has its offset takes
    // it; an edge on a new line, or too short for one, carries on the u of the edge before it, so u runs on round
    // corners. The walk starts at the first edge whose line is known, or at the ring's first point with u 0.
    std::vector<double> ringU(const std::vector<Vec2>& points)
    {
        const std::size_t n = points.size();
        std::vector<double> u(n, 0.0);
        std::vector<std::optional<std::size_t>> on(n);
        std::size_t start = n;
        for (std::size_t i = 0; i < n; ++i) {
            on[i] = lineOf(points[i], points[(i + 1) % n]);
            if (start == n && on[i] && lines_[*on[i]].known) start = i;
        }
        if (start == n) start = 0;
        double end = 0.0;
        for (std::size_t k = 0; k < n; ++k) {
            const std::size_t i = (start + k) % n;
            const Vec2 a = points[i];
            if (on[i]) {
                Line& line = lines_[*on[i]];
                const double along = line.along.x * a.x + line.along.y * a.y;
                if (!line.known) {
                    line.offset = end - along;
                    line.known = true;
                }
                u[i] = along + line.offset;
            } else {
                u[i] = end;
            }
            end = u[i] + distance(a, points[(i + 1) % n]);
        }
        return u;
    }

private:
    struct Line {
        Vec2 along;
        double across = 0.0;
        double offset = 0.0;
        bool known = false;
    };

    // The index of the line the edge a to b stands on, added when new, or nothing for an edge too short for one.
    std::optional<std::size_t> lineOf(Vec2 a, Vec2 b)
    {
        const std::optional<Vec2> along = edgeDirection(a, b);
        if (!along) return std::nullopt;
        const double across = along->y * a.x - along->x * a.y;
        for (std::size_t i = 0; i < lines_.size(); ++i) {
            const Line& line = lines_[i];
            if (std::hypot(line.along.x - along->x, line.along.y - along->y) <= kSurfaceTurnTolerance &&
                std::fabs(line.across - across) <= kSurfaceLineTolerance) {
                return i;
            }
        }
        lines_.push_back(Line{*along, across, 0.0, false});
        return lines_.size() - 1;
    }

    std::vector<Line> lines_;
};

// Walks every wall ring of the floors through lines in plan order (floors, solids, outline then holes) and returns
// the u of each ring's edges in that order.
std::vector<std::vector<double>> wallRingsU(SurfaceLines& lines, const std::vector<FloorBuild>& floors)
{
    std::vector<std::vector<double>> out;
    for (const FloorBuild& floor : floors) {
        for (const WallSolid& solid : floor.wallSolids) {
            out.push_back(lines.ringU(solid.outline.points));
            for (const WallRing& hole : solid.holes) out.push_back(lines.ringU(hole.points));
        }
    }
    return out;
}

// Gives every wall face of the floors its u (WallEdge::u), so faces on one line share it on every floor and a ring's
// faces carry it on round corners.
void assignWallU(std::vector<FloorBuild>& floors)
{
    SurfaceLines lines;
    const std::vector<std::vector<double>> found = wallRingsU(lines, floors);
    std::size_t next = 0;
    const auto set = [&](WallRing& ring) {
        const std::vector<double>& u = found[next++];
        for (std::size_t i = 0; i < ring.edges.size() && i < u.size(); ++i) ring.edges[i].u = u[i];
    };
    for (FloorBuild& floor : floors) {
        for (WallSolid& solid : floor.wallSolids) {
            set(solid.outline);
            for (WallRing& hole : solid.holes) set(hole);
        }
    }
}

// The wall face of a floor that lies in the plane of the edge a to b, looks the same way and holds the edge's middle,
// on a solid whose top (top true) or bottom is at z. End faces across a wall do not count. Null when there is none.
const WallEdge* flushWallEdge(const FloorBuild& floor, Vec2 a, Vec2 b, double z, bool top)
{
    const std::optional<Vec2> along = edgeDirection(a, b);
    if (!along) return nullptr;
    const Vec2 middle{(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
    const auto onRing = [&](const WallRing& ring) -> const WallEdge* {
        const std::size_t n = std::min(ring.points.size(), ring.edges.size());
        for (std::size_t i = 0; i < n; ++i) {
            if (!ring.edges[i].side) continue;
            const Vec2 p = ring.points[i];
            const Vec2 q = ring.points[(i + 1) % ring.points.size()];
            const std::optional<Vec2> dir = edgeDirection(p, q);
            if (!dir || std::hypot(dir->x - along->x, dir->y - along->y) > kSurfaceTurnTolerance) continue;
            const double across = (middle.x - p.x) * dir->y - (middle.y - p.y) * dir->x;
            const double t = (middle.x - p.x) * dir->x + (middle.y - p.y) * dir->y;
            if (std::fabs(across) > kSurfaceLineTolerance) continue;
            if (t < -kSurfaceLineTolerance || t > distance(p, q) + kSurfaceLineTolerance) continue;
            return &ring.edges[i];
        }
        return nullptr;
    };
    for (const WallSolid& solid : floor.wallSolids) {
        const double level = top ? floor.elevation + solid.height : floor.elevation + solid.bottom;
        if (std::fabs(level - z) > kSurfaceLineTolerance) continue;
        if (const WallEdge* found = onRing(solid.outline)) return found;
        for (const WallRing& hole : solid.holes) {
            if (const WallEdge* found = onRing(hole)) return found;
        }
    }
    return nullptr;
}

// The materials of a floor of the plan, or null.
const FloorMaterials* materialsOf(const BuildPlan& plan, const Id& floor)
{
    const auto it = std::find_if(plan.floorMaterials.begin(), plan.floorMaterials.end(),
                                 [&floor](const FloorMaterials& m) { return m.floor == floor; });
    return it == plan.floorMaterials.end() ? nullptr : &*it;
}

// Works out how the side faces of the slab above floor index meet the walls below and above it. Every face gets its u
// from lines, which already holds every wall's, so a face on a wall's line runs on from that wall. An edge face that
// lies in the plane of a wall face takes that wall's slot, the wall below first, so the outside reads as one wall
// across the floor line and the build leaves that join unrounded.
std::vector<SlabPolygonJoins> slabJoins(const BuildPlan& plan, std::size_t index, SurfaceLines& lines)
{
    const FloorBuild& floor = plan.floors[index];
    const SlabBuild& slab = floor.slab;
    const FloorBuild* above = nullptr;
    for (const FloorBuild& other : plan.floors) {
        if (&other != &floor && std::fabs(other.elevation - slab.top) <= kSurfaceLineTolerance) {
            above = &other;
            break;
        }
    }
    const FloorMaterials* belowMaterials = materialsOf(plan, floor.id);
    const FloorMaterials* aboveMaterials = above ? materialsOf(plan, above->id) : nullptr;
    const auto ringJoins = [&](const std::vector<Vec2>& ring, const std::vector<SlabSide>& sides) {
        std::vector<SlabFaceJoin> out(ring.size());
        const std::vector<double> u = lines.ringU(ring);
        for (std::size_t i = 0; i < ring.size(); ++i) out[i].u = u[i];
        for (std::size_t i = 0; i < ring.size() && i < sides.size(); ++i) {
            if (sides[i] != SlabSide::Edge) continue;
            const Vec2 a = ring[i];
            const Vec2 b = ring[(i + 1) % ring.size()];
            if (const WallEdge* wall = flushWallEdge(floor, a, b, slab.bottom, true)) {
                out[i].flushBottom = true;
                out[i].slot = edgeSlot(*wall, belowMaterials);
            }
            if (above) {
                if (const WallEdge* wall = flushWallEdge(*above, a, b, slab.top, false)) {
                    out[i].flushTop = true;
                    if (out[i].slot.empty()) out[i].slot = edgeSlot(*wall, aboveMaterials);
                }
            }
        }
        return out;
    };
    std::vector<SlabPolygonJoins> out;
    for (std::size_t p = 0; p < slab.polygons.size() && p < slab.sides.size(); ++p) {
        const WorldPolygon& polygon = slab.polygons[p];
        const SlabPolygonSides& sides = slab.sides[p];
        SlabPolygonJoins joins;
        joins.outline = ringJoins(polygon.outline, sides.outline);
        for (std::size_t h = 0; h < polygon.holes.size(); ++h) {
            joins.holes.push_back(ringJoins(polygon.holes[h], h < sides.holes.size() ? sides.holes[h] : std::vector<SlabSide>{}));
        }
        out.push_back(std::move(joins));
    }
    return out;
}

// The joins of a slab as the worker reads them: for each ring edge its u, the wall slot (null when no wall face meets it)
// and whether a wall face meets its bottom and its top.
Json slabJoinsJson(const std::vector<SlabPolygonJoins>& list)
{
    const auto ring = [](const std::vector<SlabFaceJoin>& joins) {
        Json out = Json::array();
        for (const SlabFaceJoin& join : joins) {
            Json face = Json::object();
            face["u"] = join.u;
            face["slot"] = textOrNull(join.slot);
            face["flush_bottom"] = join.flushBottom;
            face["flush_top"] = join.flushTop;
            out.push_back(std::move(face));
        }
        return out;
    };
    Json out = Json::array();
    for (const SlabPolygonJoins& joins : list) {
        Json holes = Json::array();
        for (const std::vector<SlabFaceJoin>& h : joins.holes) holes.push_back(ring(h));
        Json entry = Json::object();
        entry["outline"] = ring(joins.outline);
        entry["holes"] = std::move(holes);
        out.push_back(std::move(entry));
    }
    return out;
}

// The side names of the rings of every slab polygon.
Json slabSidesJson(const std::vector<SlabPolygonSides>& list)
{
    const auto names = [](const std::vector<SlabSide>& ring) {
        Json out = Json::array();
        for (SlabSide side : ring) out.push_back(std::string(slabSideName(side)));
        return out;
    };
    Json out = Json::array();
    for (const SlabPolygonSides& s : list) {
        Json holes = Json::array();
        for (const std::vector<SlabSide>& h : s.holes) holes.push_back(names(h));
        Json entry = Json::object();
        entry["outline"] = names(s.outline);
        entry["holes"] = std::move(holes);
        out.push_back(std::move(entry));
    }
    return out;
}

// A slab as the worker reads it, with the joins of its side faces when they were worked out.
Json slabJson(const SlabBuild& s, const SlabMaterialIds& ids, const std::vector<SlabPolygonJoins>* joins)
{
    Json materials = Json::object();
    materials["edge"] = textOrNull(ids.edge);
    materials["well"] = textOrNull(ids.well);
    materials["underside"] = textOrNull(ids.underside);
    Json slots = Json::object();
    slots["edge"] = ids.edgeSlot.empty() ? std::string(kExteriorWallSlot) : ids.edgeSlot;
    slots["well"] = ids.wellSlot.empty() ? std::string(kStairWellSlot) : ids.wellSlot;
    slots["underside"] = ids.undersideSlot.empty() ? std::string(kSoffitSlot) : ids.undersideSlot;
    Json json = Json::object();
    json["bottom"] = s.bottom;
    json["top"] = s.top;
    json["polygons"] = polygonsJson(s.polygons);
    json["undersides"] = polygonsJson(s.undersides);
    json["sides"] = slabSidesJson(s.sides);
    if (joins) json["side_faces"] = slabJoinsJson(*joins);
    json["tops"] = polygonsJson(s.tops);
    json["materials"] = std::move(materials);
    json["slots"] = std::move(slots);
    return json;
}

// A stair as the worker reads it.
Json stairJson(const StairBuild& s, const StairMaterialId* material)
{
    Json steps = Json::array();
    for (const StairStepBuild& step : s.steps) {
        Json js = Json::object();
        js["part"] = std::string(stairPartName(step.part));
        js["outline"] = xyList(step.outline);
        js["bottom"] = step.bottom;
        js["top"] = step.top;
        if (!step.slopedTop.empty()) {
            Json heights = Json::array();
            for (const double h : step.slopedTop) heights.push_back(h);
            js["sloped_top"] = std::move(heights);
        }
        steps.push_back(std::move(js));
    }
    Json json = Json::object();
    json["id"] = s.id;
    json["type"] = s.type;
    json["to_floor"] = s.toFloor.empty() ? Json(nullptr) : Json(s.toFloor);
    json["rise"] = s.rise;
    json["riser_count"] = s.riserCount;
    json["riser"] = s.riser;
    json["material"] = textOrNull(material ? material->material : std::string());
    json["slot"] = material && !material->slot.empty() ? material->slot : std::string(kStairSlot);
    json["steps"] = std::move(steps);
    json["hole"] = polygonJson(s.hole);
    if (s.asset) {
        const StairAssetBuild& a = *s.asset;
        Json asset = Json::object();
        asset["id"] = a.id;
        asset["location"] = xyz(a.location);
        asset["rotation_z"] = a.rotationZ;
        asset["scale"] = xyz(a.scale);
        if (!a.materials.empty()) {
            Json list = Json::array();
            for (const ItemMaterialBuild& m : a.materials) {
                Json entry = Json::object();
                entry["slot"] = m.slot;
                entry["material"] = textOrNull(m.material);
                entry["build_slot"] = m.buildSlot;
                list.push_back(std::move(entry));
            }
            asset["materials"] = std::move(list);
        }
        if (!a.hiddenParts.empty()) asset["hidden_parts"] = a.hiddenParts;
        json["asset"] = std::move(asset);
    }
    return json;
}

// The material of a roof part.
const std::string& roofPartMaterialId(const RoofMaterialIds& ids, RoofPart part)
{
    switch (part) {
    case RoofPart::Covering: return ids.covering;
    case RoofPart::Underside: return ids.underside;
    case RoofPart::Edge: return ids.edge;
    case RoofPart::Gable: return ids.gable;
    case RoofPart::Parapet: return ids.parapet;
    case RoofPart::Glazing: return ids.glazing;
    }
    return ids.covering;
}

// The slot of a roof part.
std::string roofPartSlotName(const RoofMaterialIds* ids, const std::string& type, RoofPart part)
{
    if (ids) {
        const std::string* slot = &ids->coveringSlot;
        switch (part) {
        case RoofPart::Covering: slot = &ids->coveringSlot; break;
        case RoofPart::Underside: slot = &ids->undersideSlot; break;
        case RoofPart::Edge: slot = &ids->edgeSlot; break;
        case RoofPart::Gable: slot = &ids->gableSlot; break;
        case RoofPart::Parapet: slot = &ids->parapetSlot; break;
        case RoofPart::Glazing: slot = &ids->glazingSlot; break;
        }
        if (!slot->empty()) return *slot;
    }
    switch (part) {
    case RoofPart::Covering: return std::string(type == "flat" ? kFlatRoofSlot : kRoofSlot);
    case RoofPart::Underside: return std::string(kSoffitSlot);
    case RoofPart::Edge: return std::string(kFasciaSlot);
    case RoofPart::Gable:
    case RoofPart::Parapet: return std::string(kExteriorWallSlot);
    case RoofPart::Glazing: return std::string(kGlassSlot);
    }
    return std::string(kRoofSlot);
}

// A roof section as the worker reads it.
Json roofJson(const RoofBuild& r, const RoofMaterialIds* ids)
{
    Json faces = Json::array();
    for (const RoofFace& f : r.faces) {
        Json holes = Json::array();
        for (const std::vector<Vec3>& h : f.holes) holes.push_back(xyzList(h));
        Json jf = Json::object();
        jf["part"] = std::string(roofPartName(f.part));
        jf["outline"] = xyzList(f.outline);
        jf["holes"] = std::move(holes);
        jf["material"] = textOrNull(ids ? roofPartMaterialId(*ids, f.part) : std::string());
        jf["slot"] = roofPartSlotName(ids, r.type, f.part);
        faces.push_back(std::move(jf));
    }
    Json json = Json::object();
    json["index"] = r.index;
    json["section"] = textOrNull(r.section);
    json["type"] = r.type;
    json["faces"] = std::move(faces);
    if (!r.covering.empty()) json["covering"] = r.covering;
    return json;
}

// A vector turned the way an asset is turned in the build: about its x, then y, then z (Blender Euler XYZ).
Vec3 turnedLikeAsset(Vec3 v, double rx, double ry, double rz)
{
    const double y1 = v.y * std::cos(rx) - v.z * std::sin(rx);
    const double z1 = v.y * std::sin(rx) + v.z * std::cos(rx);
    const double x2 = v.x * std::cos(ry) + z1 * std::sin(ry);
    const double z2 = -v.x * std::sin(ry) + z1 * std::cos(ry);
    return {x2 * std::cos(rz) - y1 * std::sin(rz), x2 * std::sin(rz) + y1 * std::cos(rz), z2};
}

// The light of an asset at a place: its bulb is where the asset's offset lands once the asset is placed, and a spot or rect
// shines the way the asset's facing turns to. The light belongs to the item.
SpotLight assetLightAt(const Id& id, const AssetLight& light, Vec3 location, double rotationX, double rotationY, double rotationZ,
                       Vec3 scale)
{
    const Vec3 offset = turnedLikeAsset({light.offset[0] * scale.x, light.offset[1] * scale.y, light.offset[2] * scale.z},
                                        rotationX, rotationY, rotationZ);
    Vec3 facing = turnedLikeAsset({light.facing[0], light.facing[1], light.facing[2]}, rotationX, rotationY, rotationZ);
    const double length = std::sqrt(facing.x * facing.x + facing.y * facing.y + facing.z * facing.z);
    if (length > 0.0) facing = {facing.x / length, facing.y / length, facing.z / length};
    SpotLight spot;
    spot.id = id;
    spot.position = {location.x + offset.x, location.y + offset.y, location.z + offset.z};
    spot.facing = facing;
    spot.power = blenderWatts(assetLightLumens(light.power));
    spot.angle = light.angle;
    spot.colour = {light.colour[0], light.colour[1], light.colour[2]};
    spot.type = light.type;
    spot.width = light.width;
    spot.height = light.height;
    spot.radius = light.radius;
    spot.length = light.length;
    spot.ies = light.ies.value_or(std::string());
    spot.iesBrightness = light.iesBrightness;
    return spot;
}

// One item as the worker reads it.
Json itemJson(const ItemBuild& i)
{
    Json size = Json::object();
    size["width"] = i.size.width;
    size["depth"] = i.size.depth;
    size["height"] = i.size.height;
    Json json = Json::object();
    json["id"] = i.id;
    json["asset"] = i.asset;
    json["location"] = xyz(i.location);
    json["rotation_z"] = i.rotationZ;
    if (i.rotationX != 0.0) json["rotation_x"] = i.rotationX;
    if (i.rotationY != 0.0) json["rotation_y"] = i.rotationY;
    json["size"] = std::move(size);
    if (i.scale.x != 1.0 || i.scale.y != 1.0 || i.scale.z != 1.0) json["scale"] = xyz(i.scale);
    json["wall"] = i.wall ? Json(*i.wall) : Json(nullptr);
    if (!i.materials.empty()) {
        Json list = Json::array();
        for (const ItemMaterialBuild& m : i.materials) {
            Json entry = Json::object();
            entry["slot"] = m.slot;
            entry["material"] = textOrNull(m.material);
            entry["build_slot"] = m.buildSlot;
            list.push_back(std::move(entry));
        }
        json["materials"] = std::move(list);
    }
    if (!i.hiddenParts.empty()) json["hidden_parts"] = i.hiddenParts;
    return json;
}

// The collision shapes of one floor.
Json collisionJson(const std::vector<CollisionShape>* shapes)
{
    Json list = Json::array();
    if (!shapes) return list;
    for (const CollisionShape& shape : *shapes) {
        Json pieces = Json::array();
        for (const CollisionPiece& piece : shape.pieces) {
            Json p = Json::object();
            p["outline"] = xyList(piece.outline);
            p["bottom"] = piece.bottom;
            p["top"] = piece.top;
            pieces.push_back(std::move(p));
        }
        Json target = Json::object();
        target["kind"] = std::string(collisionTargetKindName(shape.kind));
        target["id"] = shape.id;
        Json entry = Json::object();
        entry["target"] = std::move(target);
        entry["pieces"] = std::move(pieces);
        entry["index"] = shape.index;
        Json hulls = Json::array();
        for (const std::vector<Vec3>& hull : shape.hulls) hulls.push_back(xyzList(hull));
        entry["hulls"] = std::move(hulls);
        list.push_back(std::move(entry));
    }
    return list;
}

// The trim of a floor as the worker reads it, one entry per kind.
Json finishTrimJson(const FloorFinish& finish)
{
    Json list = Json::array();
    const auto sweepsJson = [](const std::vector<Sweep>& all) {
        Json sweeps = Json::array();
        for (const Sweep& s : all) {
            Json sections = Json::array();
            for (const auto& section : s.sections) sections.push_back(xyzList(section));
            sweeps.push_back(Json{{"closed", s.closed}, {"sections", std::move(sections)}});
        }
        return sweeps;
    };
    for (const TrimBuild& t : finish.trim) {
        Json sweeps = Json::array();
        for (const Sweep& s : t.sweeps) {
            Json sections = Json::array();
            for (const auto& section : s.sections) sections.push_back(xyzList(section));
            sweeps.push_back(Json{{"closed", s.closed}, {"sections", std::move(sections)}});
        }
        Json entry = Json::object();
        entry["kind"] = std::string(trimKindName(t.kind));
        entry["plan_id"] = finish.floor;
        entry["object"] = trimObjectName(finish.floor, t.kind);
        entry["plynth_kind"] = "trim";
        entry["slot"] = finish.trimSlot;
        entry["material"] = textOrNull(finish.trimMaterial);
        entry["sweeps"] = std::move(sweeps);
        list.push_back(std::move(entry));
    }
    for (const StairRailing& r : finish.railings) {
        Json entry = Json::object();
        entry["kind"] = r.kind;
        entry["plan_id"] = r.stair;
        entry["object"] = railingObjectName(r);
        entry["plynth_kind"] = r.kind;
        entry["slot"] = finish.railingSlot;
        entry["material"] = textOrNull(finish.railingMaterial);
        entry["sweeps"] = sweepsJson(r.sweeps);
        list.push_back(std::move(entry));
    }
    return list;
}

// The lights of a floor as the worker reads them.
Json finishLightsJson(const FloorFinish& finish)
{
    Json list = Json::array();
    for (const LightBuild& l : finish.lights) {
        Json entry = Json::object();
        entry["id"] = l.id;
        entry["kind"] = std::string(lightKindName(l.kind));
        entry["location"] = xyz(l.location);
        entry["power"] = l.power;
        entry["color"] = xyz(l.colour);
        list.push_back(std::move(entry));
    }
    return list;
}

Json railingAssetsJson(const std::vector<RailingAssetPlacement>& placements);
Json partAssetsJson(const std::vector<PartAssetPlacement>& placements);
Json wallBreaksJson(const std::vector<WallBreak>& breaks);
Json spotLightsJson(const std::vector<SpotLight>& spots);

// One floor as the worker reads it.
Json floorJson(const FloorBuild& f, const FloorMaterials* materials, const std::vector<CollisionShape>* collision,
               const GeneratorFloorBuild* generators, const MaterialUsable& usable, const FloorFinish* finish,
               const std::vector<BuildPart>* parts, const std::vector<StripLight>* lights,
               const std::vector<RailingAssetPlacement>* railingAssets, const std::vector<PartAssetPlacement>* partAssets,
               const std::vector<WallBreak>* wallBreaks, const std::vector<SlabPolygonJoins>* slabFaceJoins,
               const std::vector<SpotLight>* spots)
{
    Json solids = Json::array();
    for (const WallSolid& s : f.wallSolids) {
        Json holes = Json::array();
        for (const WallRing& h : s.holes) holes.push_back(ringJson(h, materials));
        Json solid = Json::object();
        solid["height"] = s.height;
        if (s.bottom != 0.0) solid["bottom"] = s.bottom;
        solid["top_material"] = textOrNull(materials ? materials->wallTop : std::string());
        solid["top_slot"] = materials ? materials->wallTopSlot : std::string(kWallTopSlot);
        solid["outline"] = ringJson(s.outline, materials);
        solid["holes"] = std::move(holes);
        solids.push_back(std::move(solid));
    }
    Json openings = Json::array();
    for (std::size_t i = 0; i < f.openings.size(); ++i) {
        const bool known = materials && i < materials->openings.size();
        Json opening = openingJson(f.openings[i], known ? materials->openings[i] : OpeningMaterialIds{});
        if (finish) {
            for (const OpeningAssetPlacement& a : finish->openingAssets) {
                if (a.opening != f.openings[i].id) continue;
                const auto assetJson = [](const OpeningAssetBuild& b) {
                    Json entry = Json::object();
                    entry["id"] = b.asset;
                    entry["location"] = xyz(b.location);
                    entry["rotation_z"] = b.rotationZ;
                    entry["scale"] = xyz(b.scale);
                    return entry;
                };
                opening["asset"] = assetJson(a.build);
                if (f.openings[i].plynthFrame) opening["plynth_frame"] = true;
                if (!a.repeats.empty()) {
                    Json repeats = Json::array();
                    for (const OpeningAssetBuild& r : a.repeats) repeats.push_back(assetJson(r));
                    opening["asset_repeats"] = std::move(repeats);
                }
            }
        }
        openings.push_back(std::move(opening));
    }
    Json rooms = Json::array();
    for (std::size_t i = 0; i < f.rooms.size(); ++i) {
        const bool known = materials && i < materials->rooms.size();
        rooms.push_back(roomJson(f.rooms[i], known ? materials->rooms[i] : RoomMaterialIds{}));
    }
    Json items = Json::array();
    for (const ItemBuild& i : f.items) items.push_back(itemJson(i));

    Json json = Json::object();
    json["id"] = f.id;
    json["elevation"] = f.elevation;
    json["ceiling_height"] = f.ceilingHeight;
    json["wall_solids"] = std::move(solids);
    json["openings"] = std::move(openings);
    json["rooms"] = std::move(rooms);
    json["items"] = std::move(items);
    json["slab"] = slabJson(f.slab, materials ? materials->slab : SlabMaterialIds{}, slabFaceJoins);
    Json stairs = Json::array();
    for (std::size_t i = 0; i < f.stairs.size(); ++i) {
        stairs.push_back(stairJson(f.stairs[i], materials && i < materials->stairs.size() ? &materials->stairs[i] : nullptr));
    }
    json["stairs"] = std::move(stairs);
    Json roofs = Json::array();
    for (std::size_t i = 0; i < f.roofs.size(); ++i) {
        roofs.push_back(roofJson(f.roofs[i], materials && i < materials->roofs.size() ? &materials->roofs[i] : nullptr));
    }
    json["roofs"] = std::move(roofs);
    json["collision"] = collisionJson(collision);
    json["generator_items"] = generators ? generatorJobItems(*generators, usable) : Json::array();
    if (finish && (!finish->trim.empty() || !finish->railings.empty())) json["trim"] = finishTrimJson(*finish);
    if (finish && !finish->lights.empty()) json["lights"] = finishLightsJson(*finish);
    if (parts && !parts->empty()) {
        Json list = Json::array();
        for (const BuildPart& part : *parts) list.push_back(buildPartToJson(part));
        json["parts"] = std::move(list);
    }
    if (lights && !lights->empty()) {
        Json list = Json::array();
        for (const StripLight& light : *lights) list.push_back(stripLightToJson(light));
        json["strip_lights"] = std::move(list);
    }
    if (railingAssets && !railingAssets->empty()) json["railing_assets"] = railingAssetsJson(*railingAssets);
    if (partAssets && !partAssets->empty()) json["part_assets"] = partAssetsJson(*partAssets);
    if (wallBreaks && !wallBreaks->empty()) json["wall_breaks"] = wallBreaksJson(*wallBreaks);
    if (spots && !spots->empty()) json["spot_lights"] = spotLightsJson(*spots);
    return json;
}

// Makes a problem found before Blender starts.
BuildProblem checkProblem(std::string code, BuildSeverity severity, std::string message, const Id& floor, const Id& object)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = severity;
    p.message = std::move(message);
    p.floor = floor;
    p.object = object;
    p.step = std::string(kCheckStep);
    return p;
}

// Checks the material of each built surface against the library, keeps the usable ones and the problems.
class MaterialChecker {
public:
    explicit MaterialChecker(const BuildMaterialSource& source) : source_(source) {}

    // The id to put in the job for a resolved material, or empty for the neutral look.
    std::string use(const ResolvedMaterial& resolved, const Id& floor)
    {
        if (!resolved.material) return {};
        std::string who;
        if (resolved.origin == MaterialOrigin::Wall) who = "Wall " + resolved.from;
        else if (resolved.origin == MaterialOrigin::Room) who = "Room " + resolved.from;
        else if (resolved.origin == MaterialOrigin::Stair) who = "Stair " + resolved.from;
        else if (resolved.origin == MaterialOrigin::Roof) who = "Roof section " + resolved.from;
        else if (resolved.origin == MaterialOrigin::Deck) who = "Deck " + resolved.from;
        else who = "The project default for " + std::string(surfaceName(resolved.surface));
        return check(*resolved.material, resolved.from, resolved.from.empty() ? Id() : floor, who);
    }

    // The id to put in the job for a material a generator item names, or empty for the neutral look.
    std::string useForItem(const std::string& id, const Id& item, const Id& floor)
    {
        if (id.empty()) return {};
        return check(id, item, floor, "Item " + item);
    }

    // The id to put in the job for a material a stair asset's look names, or empty for the asset's own material.
    std::string useForStair(const std::string& id, const Id& stair, const Id& floor)
    {
        if (id.empty()) return {};
        return check(id, stair, floor, "Stair " + stair);
    }

    // The id to put in the job for a material a build part names, or empty for the neutral look. object and floor
    // are empty for a project default.
    std::string usePart(const std::string& id, const Id& object, const Id& floor, const std::string& who)
    {
        if (id.empty()) return {};
        return check(id, object, floor, who);
    }

    // Puts the usable materials and the material problems into the plan.
    void finish(BuildPlan& plan, bool alreadyNoLibrary)
    {
        for (auto& [id, material] : usable_) plan.materials.push_back(std::move(material));
        for (auto& [key, problem] : problems_) plan.problems.push_back(std::move(problem));
        if (!source_ && planUsesMaterial_ && !alreadyNoLibrary) {
            plan.problems.push_back(checkProblem("no_library", BuildSeverity::Warning,
                                                 "No library is set, so every surface gets a plain look.", {}, {}));
        }
    }

private:
    // Looks a material up once, keeps it when usable and notes one problem per material and object otherwise.
    std::string check(const std::string& id, const Id& object, const Id& floor, const std::string& who)
    {
        planUsesMaterial_ = true;
        if (!source_) return {};

        auto found = cache_.find(id);
        if (found == cache_.end()) found = cache_.emplace(id, source_(id)).first;
        const std::optional<BuildMaterialState>& state = found->second;
        if (state && !state->broken) {
            BuildMaterial material = state->material;
            material.id = id;
            usable_.emplace(id, std::move(material));
            return id;
        }
        const auto key = std::make_pair(id, object);
        if (problems_.count(key) != 0) return {};
        BuildProblem p;
        p.severity = BuildSeverity::Warning;
        p.step = std::string(kCheckStep);
        p.object = object;
        p.floor = floor;
        if (!state) {
            p.code = "missing_material";
            p.message = who + " uses the material " + id + ", which is not in the library, so it gets a plain look.";
        } else {
            p.code = "material_broken";
            p.message = who + " uses the material " + id + ", which is broken";
            p.message += state->problem.empty() ? "." : ": " + state->problem;
            p.message += " It gets a plain look.";
        }
        problems_.emplace(key, std::move(p));
        return {};
    }

    const BuildMaterialSource& source_;
    std::map<std::string, std::optional<BuildMaterialState>> cache_;
    std::map<std::string, BuildMaterial> usable_;
    std::map<std::pair<std::string, Id>, BuildProblem> problems_;
    bool planUsesMaterial_ = false;
};

// Works out slot names. Every surface first registers its base name, material and neutral surface; a base name
// that shows more than one material then gets the material added to each use (MaterialSlots.h).
class SlotNamer {
public:
    // Registers a use and returns its base name for now.
    std::string use(std::string base, const std::string& material, std::string_view surface)
    {
        uses_[base].emplace(material, std::string(surface));
        return base;
    }

    // The final name of a base with its material. A base that was never registered (a part the opening does
    // not have) keeps its name.
    std::string name(const std::string& base, const std::string& material) const
    {
        const auto found = uses_.find(base);
        if (found == uses_.end() || found->second.size() < 2) return base;
        return slotNameWithMaterial(base, material);
    }

    // Every registered slot by final name.
    std::vector<BuildSlot> table() const
    {
        std::vector<BuildSlot> out;
        for (const auto& [base, materials] : uses_) {
            for (const auto& [material, surface] : materials) {
                out.push_back({materials.size() < 2 ? base : slotNameWithMaterial(base, material), material, surface});
            }
        }
        return out;
    }

    // Every name a registered base could have: the base itself and the base with each of its materials.
    std::vector<std::string> allNames() const
    {
        std::vector<std::string> out;
        for (const auto& [base, materials] : uses_) {
            out.push_back(base);
            for (const auto& [material, surface] : materials) out.push_back(slotNameWithMaterial(base, material));
        }
        return out;
    }

private:
    std::map<std::string, std::map<std::string, std::string>> uses_;
};

// The longest a generator or parameter id may be in a slot name, after PascalCase.
constexpr std::size_t kSlotPartLength = 24;

// A copy of a name in lower case, so names can be compared with case ignored.
std::string folded(std::string_view name)
{
    std::string out(name);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// A generator or parameter id as it stands in a slot name: PascalCase, cut to kSlotPartLength characters.
std::string slotPart(std::string_view id)
{
    std::string part = slotPascalCase(id, kGeneratorSlotLabel);
    if (part.size() > kSlotPartLength) part.resize(kSlotPartLength);
    return part;
}

// Says whether a generator's part of a slot name needs "Generator" added, so that it meets no surface's slot.
bool reservedSlotLabel(const std::string& generator, const std::string& param)
{
    static const std::set<std::string> generators{"Door", "Frame", "Glass",    "Handle", "Threshold", "Stair",    "Roof",
                                                  "Soffit", "Fascia", "Wall", "Exterior", "Flat",     "Generated"};
    return generators.count(generator) != 0 || param == "Wall" || param == "Floor" || param == "Ceiling";
}

// Names the slots of the built generator items after the surfaces have theirs (MaterialSlots.h): each
// (generator, parameter) pair in id order takes its name, or the first numbered one whose names are all free,
// and the names go into the slot table.
void nameGeneratorSlots(BuildPlan& plan, const SlotNamer& namer)
{
    using Pair = std::pair<std::string, std::string>;
    std::map<Pair, std::set<std::string>> pairs;
    bool plain = false;
    for (const GeneratorFloorBuild& floor : plan.generators.floors) {
        for (const GeneratorItemBuild& item : floor.items) {
            if (item.materialSlots.empty()) plain = true;
            for (const GeneratorMaterialSlot& slot : item.materialSlots) pairs[{item.generator, slot.param}].insert(slot.material);
        }
    }

    std::set<std::string> taken;
    for (const std::string& name : namer.allNames()) taken.insert(folded(name));
    for (const BuildSlot& slot : plan.materialSlots) taken.insert(folded(slot.name));
    taken.insert(folded(kGeneratedSlot));

    std::map<Pair, std::string> labels;
    for (const auto& [pair, materials] : pairs) {
        std::string generator = slotPart(pair.first);
        const std::string param = slotPart(pair.second);
        if (reservedSlotLabel(generator, param)) generator += kGeneratorSlotLabel;
        for (int number = 1;; ++number) {
            const std::string label = (number == 1 ? generator : generator + std::to_string(number)) + "_" + param;
            std::vector<std::string> names{label};
            for (const std::string& material : materials) names.push_back(slotNameWithMaterial(label, material));
            const bool isFree = std::none_of(names.begin(), names.end(),
                                           [&taken](const std::string& name) { return taken.count(folded(name)) != 0; });
            if (!isFree) continue;
            for (const std::string& name : names) taken.insert(folded(name));
            for (const std::string& material : materials) {
                const std::string name = materials.size() < 2 ? label : slotNameWithMaterial(label, material);
                plan.materialSlots.push_back({name, material, std::string(kGeneratedSurface)});
            }
            labels.emplace(pair, label);
            break;
        }
    }

    for (GeneratorFloorBuild& floor : plan.generators.floors) {
        for (GeneratorItemBuild& item : floor.items) {
            for (GeneratorMaterialSlot& slot : item.materialSlots) {
                const Pair pair{item.generator, slot.param};
                const std::string& label = labels.at(pair);
                slot.slot = pairs.at(pair).size() < 2 ? label : slotNameWithMaterial(label, slot.material);
            }
        }
    }
    if (plain) plan.materialSlots.push_back({std::string(kGeneratedSlot), std::string(), std::string(kGeneratedSurface)});
    std::sort(plan.materialSlots.begin(), plan.materialSlots.end(),
              [](const BuildSlot& a, const BuildSlot& b) { return a.name < b.name; });
}

// The base slot of the wall faces that look into a room, or into no room.
std::string wallFaceBase(const Room* room)
{
    return room ? roomSlotLabel(*room) + "_Wall" : std::string(kExteriorWallSlot);
}

// The neutral surface of those faces.
std::string_view wallFaceSurface(const Room* room)
{
    return room ? "Wall_Inside" : "Wall_Outside";
}

// The materials and slots of every built surface of one floor.
FloorMaterials floorMaterials(const Project& project, const Floor& floor, const FloorBuild& build, MaterialChecker& checker,
                              SlotNamer& namer)
{
    FloorMaterials out;
    out.floor = floor.id;
    out.wallTop = checker.use(surfaceDefaultMaterial(project, Surface::WallTop), floor.id);
    out.wallTopSlot = namer.use(std::string(kWallTopSlot), out.wallTop, "Wall_Top");

    std::set<std::pair<Id, Id>> faces;
    for (const WallSolid& solid : build.wallSolids) {
        const auto collect = [&faces](const WallRing& ring) {
            for (const WallEdge& e : ring.edges) {
                if (e.side) faces.emplace(e.wall, e.room);
            }
        };
        collect(solid.outline);
        for (const WallRing& hole : solid.holes) collect(hole);
    }
    for (const auto& [wallId, roomId] : faces) {
        const Wall* wall = findWall(floor, wallId);
        if (!wall) continue;
        const Room* room = roomId.empty() ? nullptr : findRoom(floor, roomId);
        std::string material = checker.use(wallFaceMaterial(project, *wall, room), floor.id);
        std::string slot = namer.use(wallFaceBase(room), material, wallFaceSurface(room));
        out.wallFaces.push_back({wallId, roomId, std::move(material), std::move(slot)});
    }

    for (const OpeningBuild& built : build.openings) {
        const Opening* opening = findOpening(floor, built.id);
        OpeningMaterialIds ids;
        ids.opening = built.id;
        if (opening) {
            const OpeningMaterials m = openingMaterials(project, floor, *opening);
            const OpeningRooms sides = openingRooms(floor, *opening);
            const Room* left = sides.left ? findRoom(floor, *sides.left) : nullptr;
            const Room* right = sides.right ? findRoom(floor, *sides.right) : nullptr;
            const Room* revealRoom = right ? right : left;
            ids.reveal = checker.use(m.reveal, floor.id);
            ids.revealSlot = namer.use(wallFaceBase(revealRoom), ids.reveal, wallFaceSurface(revealRoom));
            if (built.sill == 0.0) {
                ids.threshold = checker.use(m.threshold, floor.id);
                const Room* swingInto = opening->swing == WallSide::Right ? right : left;
                const Room* other = opening->swing == WallSide::Right ? left : right;
                const Room* follows = swingInto ? swingInto : other;
                if (follows) ids.thresholdSlot = namer.use(roomSlotLabel(*follows) + "_Floor", ids.threshold, "Floor");
                else ids.thresholdSlot = namer.use(std::string(kThresholdSlot), ids.threshold, "Threshold");
            }
            if (built.type == OpeningType::Door) {
                ids.door = checker.use(m.door, floor.id);
                ids.handle = checker.use(m.handle, floor.id);
                ids.doorSlot = namer.use(std::string(kDoorSlot), ids.door, "Door");
                ids.handleSlot = namer.use(std::string(kHandleSlot), ids.handle, "Handle");
            }
            if (built.type == OpeningType::Window) {
                ids.glass = checker.use(m.glass, floor.id);
                ids.glassSlot = namer.use(std::string(kGlassSlot), ids.glass, "Glass");
            }
            if (built.type != OpeningType::Plain) {
                ids.frame = checker.use(m.frame, floor.id);
                ids.frameSlot = namer.use(std::string(kFrameSlot), ids.frame, "Frame");
            }
        }
        out.openings.push_back(std::move(ids));
    }

    for (const RoomBuild& built : build.rooms) {
        const Room* room = findRoom(floor, built.id);
        RoomMaterialIds ids;
        ids.room = built.id;
        if (room) {
            ids.floor = checker.use(roomFloorMaterial(project, *room), floor.id);
            ids.ceiling = checker.use(roomCeilingMaterial(project, *room), floor.id);
            ids.floorSlot = namer.use(roomSlotLabel(*room) + "_Floor", ids.floor, "Floor");
            ids.ceilingSlot = namer.use(roomSlotLabel(*room) + "_Ceiling", ids.ceiling, "Ceiling");
        }
        out.rooms.push_back(std::move(ids));
    }

    const SlabMaterials slab = slabMaterials(project);
    bool hasEdge = !build.slab.tops.empty();
    bool hasWell = false;
    for (const SlabPolygonSides& sides : build.slab.sides) {
        const auto look = [&](const std::vector<SlabSide>& ring) {
            for (SlabSide side : ring) (side == SlabSide::Well ? hasWell : hasEdge) = true;
        };
        look(sides.outline);
        for (const std::vector<SlabSide>& hole : sides.holes) look(hole);
    }
    if (hasEdge) {
        out.slab.edge = checker.use(slab.edge, floor.id);
        out.slab.edgeSlot = namer.use(std::string(kExteriorWallSlot), out.slab.edge, "Wall_Outside");
    }
    if (hasWell) {
        out.slab.well = checker.use(slab.well, floor.id);
        out.slab.wellSlot = namer.use(std::string(kStairWellSlot), out.slab.well, "Wall_Inside");
    }
    if (!build.slab.undersides.empty()) {
        out.slab.underside = checker.use(slab.underside, floor.id);
        out.slab.undersideSlot = namer.use(std::string(kSoffitSlot), out.slab.underside, "Soffit");
    }

    for (const StairBuild& built : build.stairs) {
        const Stair* stair = findStair(floor, built.id);
        StairMaterialId ids;
        ids.stair = built.id;
        if (stair) {
            ids.material = checker.use(stairMaterial(project, *stair), floor.id);
            ids.slot = namer.use(std::string(kStairSlot), ids.material, "Stair");
        }
        out.stairs.push_back(std::move(ids));
    }

    const std::vector<RoofArea> areas = roofAreasOf(project.plan, floor.id);
    for (const RoofBuild& built : build.roofs) {
        RoofMaterialIds ids;
        ids.index = built.index;
        const auto area = std::find_if(areas.begin(), areas.end(), [&](const RoofArea& a) { return a.index == built.index; });
        if (area != areas.end()) {
            RoofArea resolved = *area;
            resolved.settings.type = built.type;
            const auto has = [&](RoofPart part) {
                return std::any_of(built.faces.begin(), built.faces.end(), [&](const RoofFace& f) { return f.part == part; });
            };
            const std::string covering = built.type == "flat" ? std::string(kFlatRoofSlot) : std::string(kRoofSlot);
            const auto add = [&](RoofPart part, std::string& material, std::string& slot, const std::string& base,
                                 std::string_view surface) {
                if (!has(part)) return;
                material = checker.use(roofPartMaterial(project, resolved, part), floor.id);
                slot = namer.use(base, material, surface);
            };
            add(RoofPart::Covering, ids.covering, ids.coveringSlot, covering, covering);
            add(RoofPart::Underside, ids.underside, ids.undersideSlot, std::string(kSoffitSlot), "Soffit");
            add(RoofPart::Edge, ids.edge, ids.edgeSlot, std::string(kFasciaSlot), "Fascia");
            add(RoofPart::Gable, ids.gable, ids.gableSlot, std::string(kExteriorWallSlot), "Wall_Outside");
            add(RoofPart::Parapet, ids.parapet, ids.parapetSlot, std::string(kExteriorWallSlot), "Wall_Outside");
            add(RoofPart::Glazing, ids.glazing, ids.glazingSlot, std::string(kGlassSlot), "Glass");
        }
        out.roofs.push_back(std::move(ids));
    }
    return out;
}

// Gives every slot field its final name and fills the plan's slot table. A part an opening or room does not
// have gets a fixed name and a neutral entry of its own.
void finishSlots(BuildPlan& plan, const SlotNamer& namer)
{
    std::vector<BuildSlot> table = namer.table();
    std::set<std::string> known;
    for (const BuildSlot& slot : table) known.insert(slot.name);
    const auto fix = [&](std::string& slot, std::string_view fallback, const std::string& material, std::string_view surface) {
        if (slot.empty()) slot = std::string(fallback);
        slot = namer.name(slot, material);
        if (known.insert(slot).second) table.push_back({slot, std::string(), std::string(surface)});
    };
    for (FloorMaterials& floor : plan.floorMaterials) {
        fix(floor.wallTopSlot, kWallTopSlot, floor.wallTop, "Wall_Top");
        for (WallFaceMaterial& face : floor.wallFaces) fix(face.slot, kExteriorWallSlot, face.material, "Wall_Inside");
        for (OpeningMaterialIds& o : floor.openings) {
            fix(o.revealSlot, kExteriorWallSlot, o.reveal, "Wall_Inside");
            fix(o.thresholdSlot, kThresholdSlot, o.threshold, "Threshold");
            fix(o.doorSlot, kDoorSlot, o.door, "Door");
            fix(o.frameSlot, kFrameSlot, o.frame, "Frame");
            fix(o.glassSlot, kGlassSlot, o.glass, "Glass");
            fix(o.handleSlot, kHandleSlot, o.handle, "Handle");
        }
        for (RoomMaterialIds& r : floor.rooms) {
            fix(r.floorSlot, "Room_Floor", r.floor, "Floor");
            fix(r.ceilingSlot, "Room_Ceiling", r.ceiling, "Ceiling");
        }
        fix(floor.slab.edgeSlot, kExteriorWallSlot, floor.slab.edge, "Wall_Outside");
        fix(floor.slab.wellSlot, kStairWellSlot, floor.slab.well, "Wall_Inside");
        fix(floor.slab.undersideSlot, kSoffitSlot, floor.slab.underside, "Soffit");
        for (StairMaterialId& stair : floor.stairs) fix(stair.slot, kStairSlot, stair.material, "Stair");
        for (RoofMaterialIds& roof : floor.roofs) {
            fix(roof.coveringSlot, kRoofSlot, roof.covering, "Roof");
            fix(roof.undersideSlot, kSoffitSlot, roof.underside, "Soffit");
            fix(roof.edgeSlot, kFasciaSlot, roof.edge, "Fascia");
            fix(roof.gableSlot, kExteriorWallSlot, roof.gable, "Wall_Outside");
            fix(roof.parapetSlot, kExteriorWallSlot, roof.parapet, "Wall_Outside");
            fix(roof.glazingSlot, kGlassSlot, roof.glazing, "Glass");
        }
    }
    for (FloorFinish& finish : plan.finish) {
        if (!finish.trim.empty()) fix(finish.trimSlot, kTrimSlot, finish.trimMaterial, "Trim");
        if (!finish.railings.empty()) fix(finish.railingSlot, kRailingSlot, finish.railingMaterial, "Railing");
    }
    std::sort(table.begin(), table.end(), [](const BuildSlot& a, const BuildSlot& b) { return a.name < b.name; });
    plan.materialSlots = std::move(table);
}

// The longest an object name of a build part may be.
constexpr std::size_t kMaxPartObjectName = 128;

// Says whether a name is plain: 1 to 128 letters, digits and "_".
bool isPlainObjectName(std::string_view name)
{
    if (name.empty() || name.size() > kMaxPartObjectName) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

// Says whether a kind is a lower case name: a letter, then letters, digits or "_".
bool isKindName(std::string_view kind)
{
    if (kind.empty() || !(kind[0] >= 'a' && kind[0] <= 'z')) return false;
    return std::all_of(kind.begin(), kind.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Says whether every number of the points is a real number.
bool finite(const std::vector<Vec2>& ring)
{
    return std::all_of(ring.begin(), ring.end(), [](const Vec2& p) { return std::isfinite(p.x) && std::isfinite(p.y); });
}

// The same for points in space.
bool finite(const std::vector<Vec3>& ring)
{
    return std::all_of(ring.begin(), ring.end(),
                       [](const Vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); });
}

// Why a ring of a part cannot be built, or empty when it can.
template <typename Point>
std::string ringFault(const std::vector<Point>& ring, const char* what)
{
    if (ring.size() < 3) return std::string(what) + " has fewer than 3 points";
    if (!finite(ring)) return std::string(what) + " has a point that is not a number";
    return {};
}

// Why a part breaks the rules of the job, or empty when it keeps them.
std::string partFault(const BuildPart& part, const std::vector<std::string>& kinds)
{
    if (!isPlainObjectName(part.object)) return "its object name is not plain letters, digits and _";
    if (!isKindName(part.kind)) return "its kind " + part.kind + " is not a lower case name";
    if (std::find(kinds.begin(), kinds.end(), part.kind) == kinds.end()) return "its maker does not list the kind " + part.kind;
    if (!isValidId(part.id)) return "its plan id is not a valid id";
    if (part.prisms.empty() && part.faces.empty() && part.sweeps.empty() && !part.shell) return "it has nothing to make";
    if (part.shell) {
        const PartShell& shell = *part.shell;
        if (shell.type.empty() || shell.outline.size() < 3) return "its shell has no type or fewer than 3 outline points";
        if (!(shell.rise > 0.0) || !(shell.thickness > 0.0) || !std::isfinite(shell.base)) return "its shell has no size";
        if (shell.slotSet.outer.empty() || shell.slotSet.inner.empty() || shell.slotSet.edge.empty()) return "its shell has no slot";
        for (const PartShellOpening& o : shell.openings) {
            if (!isValidId(o.id) || o.outline.size() < 3) return "a shell opening has no id or outline";
            if (!shell.openings.empty() && shell.slotSet.frame.empty()) return "a shell with openings has no frame slot";
            if (o.kind == "window" && shell.slotSet.glass.empty()) return "a shell with a window has no glass slot";
        }
    }
    for (const PartPrism& prism : part.prisms) {
        if (std::string fault = ringFault(prism.outline, "a prism outline"); !fault.empty()) return fault;
        for (const auto& hole : prism.holes) {
            if (std::string fault = ringFault(hole, "a prism hole"); !fault.empty()) return fault;
        }
        if (!std::isfinite(prism.bottom) || !std::isfinite(prism.top) || prism.top <= prism.bottom) {
            return "a prism's top is not above its bottom";
        }
        if (prism.slot.empty()) return "a prism has no slot";
    }
    for (const PartFace& face : part.faces) {
        if (std::string fault = ringFault(face.outline, "a face outline"); !fault.empty()) return fault;
        for (const auto& hole : face.holes) {
            if (std::string fault = ringFault(hole, "a face hole"); !fault.empty()) return fault;
        }
        if (face.slot.empty()) return "a face has no slot";
    }
    for (const PartSweep& sweep : part.sweeps) {
        if (sweep.sweep.sections.size() < 2) return "a sweep has fewer than 2 sections";
        for (const auto& section : sweep.sweep.sections) {
            if (std::string fault = ringFault(section, "a sweep section"); !fault.empty()) return fault;
        }
        if (sweep.slot.empty()) return "a sweep has no slot";
    }
    for (const CollisionPiece& piece : part.collision) {
        if (std::string fault = ringFault(piece.outline, "a collision outline"); !fault.empty()) return fault;
        if (!std::isfinite(piece.bottom) || !std::isfinite(piece.top) || piece.top <= piece.bottom) {
            return "a collision piece's top is not above its bottom";
        }
    }
    for (const auto& hull : part.hulls) {
        if (hull.size() < 4) return "a collision hull has fewer than 4 points";
        if (!finite(hull)) return "a collision hull has a point that is not a number";
    }
    return {};
}

// Why a strip light cannot be built, or empty when it can. Its facing is made one metre long.
std::string lightFault(StripLight& light)
{
    if (!isValidId(light.id)) return "its id is not a valid id";
    if (!finite(std::vector<Vec3>{light.start, light.end, light.facing, light.colour})) return "a value is not a number";
    if (!std::isfinite(light.width) || light.width <= 0.0) return "its width is not above 0";
    if (!std::isfinite(light.power) || light.power < 0.0) return "its power is below 0";
    const double length = std::sqrt(light.facing.x * light.facing.x + light.facing.y * light.facing.y +
                                    light.facing.z * light.facing.z);
    if (length < 1e-9) return "it faces no way";
    light.facing = {light.facing.x / length, light.facing.y / length, light.facing.z / length};
    return {};
}

// Why a spot light cannot be built, or empty when it can. Its facing is made one metre long.
std::string spotFault(SpotLight& spot)
{
    if (!isValidId(spot.id)) return "its id is not a valid id";
    if (!finite(std::vector<Vec3>{spot.position, spot.facing, spot.colour})) return "a value is not a number";
    if (!std::isfinite(spot.power) || spot.power < 0.0) return "its power is below 0";
    if (!std::isfinite(spot.angle) || spot.angle <= 0.0 || spot.angle > 180.0) return "its angle is not above 0 and at most 180";
    const double length = std::sqrt(spot.facing.x * spot.facing.x + spot.facing.y * spot.facing.y + spot.facing.z * spot.facing.z);
    if (length < 1e-9) return "it faces no way";
    spot.facing = {spot.facing.x / length, spot.facing.y / length, spot.facing.z / length};
    return {};
}

// Where the build parts of a floor or the site go while the plan is made.
struct PartSink {
    std::vector<BuildPart>* parts = nullptr;
    std::vector<StripLight>* lights = nullptr; // null when there is no floor to take them
    Id floor;                                  // empty for the site
    std::vector<PartAssetPlacement>* assets = nullptr; // null when there is no floor to take them
    std::vector<SpotLight>* spots = nullptr;   // null when there is no floor to take them
};

// Keeps the parts and lights of one maker call that keep the job's rules, puts the others and the maker's own
// problems into problems, and returns the roof cuts it asks for.
std::vector<RoofCut> takeMakerOutput(PartOutput made, const PartMaker& maker, const PartSink& sink,
                                     std::set<std::string>& objects, std::vector<BuildProblem>& problems)
{
    const std::vector<std::string> kinds = maker.kinds();
    const std::string from(maker.id());
    for (BuildProblem& problem : made.problems) {
        if (problem.step.empty()) problem.step = std::string(kCheckStep);
        if (problem.floor.empty()) problem.floor = sink.floor;
        problems.push_back(std::move(problem));
    }
    for (BuildPart& part : made.parts) {
        std::string fault = partFault(part, kinds);
        if (fault.empty() && objects.count(part.object) != 0) fault = "its object name is taken";
        if (!fault.empty()) {
            problems.push_back(checkProblem("part_invalid", BuildSeverity::Error,
                                            "The part " + part.object + " from " + from + " is left out: " + fault + ".",
                                            sink.floor, isValidId(part.id) ? part.id : Id()));
            continue;
        }
        objects.insert(part.object);
        sink.parts->push_back(std::move(part));
    }
    for (StripLight& light : made.lights) {
        const std::string fault = lightFault(light);
        if (!fault.empty()) {
            problems.push_back(checkProblem("part_invalid", BuildSeverity::Error,
                                            "A strip light from " + from + " is left out: " + fault + ".", sink.floor,
                                            isValidId(light.id) ? light.id : Id()));
            continue;
        }
        if (sink.lights) sink.lights->push_back(std::move(light));
    }
    for (PartAssetPlacement& asset : made.assets) {
        std::string fault;
        if (!sink.assets) fault = "there is no floor to take it";
        else if (!isValidId(asset.part)) fault = "its part id is not valid";
        else if (asset.object.empty() || objects.count(asset.object) != 0) fault = "its object name is empty or taken";
        else if (!(asset.build.scale.x > 0.0 && asset.build.scale.y > 0.0 && asset.build.scale.z > 0.0)) {
            fault = "its scale is not above 0";
        }
        if (!fault.empty()) {
            problems.push_back(checkProblem("part_invalid", BuildSeverity::Error,
                                            "The asset " + asset.object + " from " + from + " is left out: " + fault + ".",
                                            sink.floor, isValidId(asset.part) ? asset.part : Id()));
            continue;
        }
        objects.insert(asset.object);
        sink.assets->push_back(std::move(asset));
    }
    for (SpotLight& spot : made.spots) {
        const std::string fault = spotFault(spot);
        if (!fault.empty()) {
            problems.push_back(checkProblem("part_invalid", BuildSeverity::Error,
                                            "A spot light from " + from + " is left out: " + fault + ".", sink.floor,
                                            isValidId(spot.id) ? spot.id : Id()));
            continue;
        }
        if (sink.spots) sink.spots->push_back(std::move(spot));
    }
    return std::move(made.roofCuts);
}

// Makes the roof cuts of a floor's sections in its roof faces. Says whether any face changed.
bool applyRoofCuts(FloorBuild& build, const std::vector<RoofCut>& cuts)
{
    bool changed = false;
    for (const RoofCut& cut : cuts) {
        if (cut.floor != build.id) continue;
        for (RoofBuild& roof : build.roofs) {
            if (roof.index != cut.index) continue;
            const std::vector<RoofFace> before = roof.faces;
            cutRoofFaces(roof.faces, cut.cutter);
            changed = changed || roof.faces != before;
        }
    }
    return changed;
}

// A slot field of a build part whose final name is known once every surface has its slot.
struct PartSlotUse {
    std::string* field = nullptr;
    std::string name;
    std::string material;
};

// Reads a part slot key (BuildParts.h, partSlot) into its plain name, neutral surface and material. A field
// that is no key is a plain name with no material, and its own neutral surface.
void readPartSlotKey(const std::string& key, std::string& name, std::string& look, std::string& material)
{
    const std::size_t first = key.find('|');
    const std::size_t second = first == std::string::npos ? std::string::npos : key.find('|', first + 1);
    if (second == std::string::npos) {
        name = key;
        look = key;
        material.clear();
        return;
    }
    name = key.substr(0, first);
    look = key.substr(first + 1, second - first - 1);
    material = key.substr(second + 1);
}

// The project surface whose look a neutral surface name is, such as Deck for "deck". Empty for one that is no
// project surface (Soffit, Light_Strip).
std::optional<Surface> surfaceOfLook(const std::string& look)
{
    std::string name;
    for (const char c : look) name.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    return surfaceFromName(name);
}

// Checks the material of every slot field of the parts and registers its slot, so the field can be named once
// every surface has its slot.
void registerPartSlots(const Project& project, std::vector<BuildPart>& parts, const Id& floor, MaterialChecker& checker,
                       SlotNamer& namer, std::vector<PartSlotUse>& uses)
{
    for (BuildPart& part : parts) {
        const auto take = [&](std::string& field) {
            if (field.empty()) return;
            std::string name;
            std::string look;
            std::string material;
            readPartSlotKey(field, name, look, material);
            const std::optional<Surface> surface = surfaceOfLook(look);
            const bool isDefault = surface && surfaceDefaultMaterial(project, *surface).material == material;
            const std::string who = isDefault ? "The project default for " + std::string(surfaceName(*surface))
                                              : "Part " + part.object;
            const std::string checked =
                checker.usePart(material, isDefault ? Id() : part.id, isDefault ? Id() : floor, who);
            namer.use(name, checked, look);
            uses.push_back({&field, name, checked});
        };
        for (PartPrism& prism : part.prisms) {
            take(prism.slot);
            take(prism.sideSlot);
        }
        for (PartFace& face : part.faces) take(face.slot);
        for (PartSweep& sweep : part.sweeps) take(sweep.slot);
        if (part.shell) {
            take(part.shell->slotSet.outer);
            take(part.shell->slotSet.inner);
            take(part.shell->slotSet.edge);
            take(part.shell->slotSet.frame);
            take(part.shell->slotSet.glass);
        }
    }
}

// The plain slot name of a library material put on an asset's slot.
constexpr std::string_view kItemSlotName = "Furniture";

// Checks the library material of every slot an item puts a material on and registers its build slot, so the slot
// can be named once every surface has its slot.
void registerItemSlots(FloorBuild& floor, MaterialChecker& checker, SlotNamer& namer, std::vector<PartSlotUse>& uses)
{
    for (ItemBuild& item : floor.items) {
        for (ItemMaterialBuild& m : item.materials) {
            m.material = checker.useForItem(m.material, item.id, floor.id);
            m.buildSlot = partSlot(kItemSlotName, kGeneratedSurface, m.material.empty() ? std::nullopt : std::optional<std::string>(m.material)).slot;
            namer.use(std::string(kItemSlotName), m.material, kGeneratedSurface);
            uses.push_back({&m.buildSlot, std::string(kItemSlotName), m.material});
        }
    }
}

// The same for the look of every stair built from an asset.
void registerStairSlots(FloorBuild& floor, MaterialChecker& checker, SlotNamer& namer, std::vector<PartSlotUse>& uses)
{
    for (StairBuild& stair : floor.stairs) {
        if (!stair.asset) continue;
        for (ItemMaterialBuild& m : stair.asset->materials) {
            m.material = checker.useForStair(m.material, stair.id, floor.id);
            m.buildSlot = partSlot(kItemSlotName, kGeneratedSurface, m.material.empty() ? std::nullopt : std::optional<std::string>(m.material)).slot;
            namer.use(std::string(kItemSlotName), m.material, kGeneratedSurface);
            uses.push_back({&m.buildSlot, std::string(kItemSlotName), m.material});
        }
    }
}

// The same for the look of every part asset copy.
void registerPartAssetSlots(std::vector<PartAssetPlacement>& placements, const Id& floor, MaterialChecker& checker,
                            SlotNamer& namer, std::vector<PartSlotUse>& uses)
{
    for (PartAssetPlacement& placement : placements) {
        for (ItemMaterialBuild& m : placement.materials) {
            m.material = checker.usePart(m.material, placement.part, floor, "The " + placement.role + " of " + placement.part);
            m.buildSlot = partSlot(kItemSlotName, kGeneratedSurface, m.material.empty() ? std::nullopt : std::optional<std::string>(m.material)).slot;
            namer.use(std::string(kItemSlotName), m.material, kGeneratedSurface);
            uses.push_back({&m.buildSlot, std::string(kItemSlotName), m.material});
        }
    }
}

// Reads one problem of a result.
BuildProblem readProblem(const Json& json, const std::string& where)
{
    BuildProblem p;
    p.code = text(json, "code", where);
    const std::string severity = text(json, "severity", where);
    const auto parsed = buildSeverityFromName(severity);
    if (!parsed) throw Problem{where + "/severity", "Must be \"error\" or \"warning\"."};
    p.severity = *parsed;
    p.message = text(json, "message", where);
    p.floor = optionalText(json, "floor", where);
    p.object = optionalText(json, "object", where);
    p.step = text(json, "step", where);
    return p;
}

}

// The problems of how a floor stands: a floor below ground without walls, and the flat problems (Flats.h).
std::vector<BuildProblem> floorProblems(const Plan& plan, const Floor& floor)
{
    std::vector<BuildProblem> out;
    if (plan.floors.empty()) return out;
    const std::optional<std::size_t> here = floorIndex(plan, floor.id);
    const std::optional<std::size_t> ground = floorIndex(plan, groundLevelFloor(plan).id);
    if (here && ground && *here < *ground && floor.walls.empty()) {
        out.push_back(checkProblem("below_ground_no_walls", BuildSeverity::Warning,
                                   floor.name + " is below ground level but has no walls, so nothing holds back the "
                                                "ground round it.",
                                   floor.id, {}));
    }
    for (const BelowGroundProblem& problem : belowGroundOpeningProblems(plan, floor)) {
        out.push_back(checkProblem(problem.code, BuildSeverity::Warning, problem.message, floor.id, problem.object));
    }
    for (BuildProblem& problem : flatProblems(plan, floor)) out.push_back(std::move(problem));
    for (BuildProblem& problem : slopedWallProblems(floor)) out.push_back(std::move(problem));
    return out;
}

// "error" or "warning".
std::string_view buildSeverityName(BuildSeverity severity)
{
    return severity == BuildSeverity::Error ? "error" : "warning";
}

// The severity for a name used in files.
std::optional<BuildSeverity> buildSeverityFromName(std::string_view name)
{
    if (name == "error") return BuildSeverity::Error;
    if (name == "warning") return BuildSeverity::Warning;
    return std::nullopt;
}

// Works out the build plan of a project without generators.
namespace {

// What the part makers may ask of the library about an asset: whether it is broken and how big it is.
PartAssetLookup partAssetLookup(const BuildAssetSource& assets)
{
    if (!assets) return {};
    return [&assets](std::string_view id) -> std::optional<PartAssetState> {
        const std::optional<BuildAssetState> state = assets(id);
        if (!state) return std::nullopt;
        return PartAssetState{state->broken, state->problem, state->size, state->lights};
    };
}

// The stairs whose asset the library does not have or has broken, with the error of each, and the project to build:
// a copy of the plan with those stairs' assets taken off, so the hole, guard and railings follow the stair's type.
struct StairAssetScan {
    Project stripped;
    bool any = false;
    std::map<Id, BuildProblem> errors;
};

// Looks at the asset of every asset stair.
StairAssetScan scanStairAssets(const Project& project, const BuildAssetSource& assets)
{
    StairAssetScan scan;
    for (const Floor& floor : project.plan.floors) {
        for (const Stair& stair : floor.stairs) {
            if (!stair.asset) continue;
            const std::optional<BuildAssetState> state = assets ? assets(stair.asset->id) : std::nullopt;
            if (state && !state->broken) continue;
            std::string message = "Stair " + stair.id + " uses the asset " + stair.asset->id;
            if (!state) {
                message += ", which is not in the library, so it is built from its type.";
            } else {
                message += ", which is broken";
                message += state->problem.empty() ? "." : ": " + state->problem;
                message += " It is built from its type.";
            }
            scan.errors.emplace(stair.id, checkProblem(state ? "asset_broken" : "missing_asset", BuildSeverity::Error,
                                                       std::move(message), floor.id, stair.id));
            scan.any = true;
        }
    }
    if (!scan.any) return scan;
    scan.stripped = project;
    for (Floor& floor : scan.stripped.plan.floors) {
        for (Stair& stair : floor.stairs) {
            if (scan.errors.count(stair.id) != 0) stair.asset.reset();
        }
    }
    return scan;
}

// The collision hull of a straight asset stair: its box's front edge at the bottom, its back edge at the bottom and
// at the height its top step reaches (world points).
std::vector<Vec3> straightStairHull(const Stair& stair, double rise, double elevation)
{
    if (stair.type != kStraightStairId || !stair.asset) return {};
    const double r = stair.rotation * 3.14159265358979323846 / 180.0;
    const Vec2 climb{-std::sin(r), std::cos(r)};
    const Vec2 right = rightOf(climb);
    const double reach = stair.asset->top * stairAssetScaleZ(stair, rise);
    const auto world = [&](double u, double v, double z) {
        const Vec2 w = planToWorld({stair.x + v * climb.x + u * right.x, stair.y + v * climb.y + u * right.y});
        return Vec3{w.x, w.y, z};
    };
    const double half = stair.asset->size.width / 2;
    const double depth = stair.asset->size.depth;
    return {world(-half, 0.0, elevation),   world(half, 0.0, elevation),   world(-half, depth, elevation),
            world(half, depth, elevation), world(-half, depth, elevation + reach), world(half, depth, elevation + reach)};
}

// The catalog posts and panels of the railings of one floor, and their assets added to the job's list.
std::vector<RailingAssetPlacement> floorRailingAssets(const Project& project, const Floor& floor, const std::vector<double>& levels,
                                                      const BuildAssetSource& assets, std::map<std::string, BuildAsset>& used)
{
    std::vector<RailingAssetPlacement> out;
    const PartAssetLookup lookup = partAssetLookup(assets);
    if (!lookup) return out;
    for (const Railing& railing : floor.railings) {
        if (!railing.postAsset && !railing.panelAsset) continue;
        const railing::RailingAssetUse use = railing::railingAssetUse(floor, railing, lookup);
        for (RailingAssetPlacement& placement :
             railingAssetPlacements(project.plan, floor, railing, levels, use.postSize, use.panelSize)) {
            const std::optional<BuildAssetState> state = assets(placement.build.asset);
            if (!state) continue;
            used.emplace(placement.build.asset, BuildAsset{placement.build.asset, state->blendFile, state->materials});
            out.push_back(std::move(placement));
        }
    }
    return out;
}

// The "part_assets" of a floor in the job (schema/blender-job-part-assets.schema.json).
Json partAssetsJson(const std::vector<PartAssetPlacement>& placements)
{
    Json list = Json::array();
    for (const PartAssetPlacement& p : placements) {
        Json entry = Json::object();
        entry["part"] = p.part;
        entry["kind"] = p.kind;
        entry["role"] = p.role;
        entry["object"] = p.object;
        entry["asset"] = p.build.asset;
        entry["location"] = xyz(p.build.location);
        entry["rotation_z"] = p.build.rotationZ;
        if (p.rotationX != 0.0) entry["rotation_x"] = p.rotationX;
        entry["scale"] = xyz(p.build.scale);
        Json materials = Json::array();
        for (const ItemMaterialBuild& m : p.materials) {
            Json look = Json::object();
            look["slot"] = m.slot;
            look["material"] = textOrNull(m.material);
            look["build_slot"] = m.buildSlot;
            materials.push_back(std::move(look));
        }
        entry["materials"] = std::move(materials);
        Json hidden = Json::array();
        for (const std::string& part : p.hiddenParts) hidden.push_back(part);
        entry["hidden_parts"] = std::move(hidden);
        list.push_back(std::move(entry));
    }
    return list;
}

// The "wall_breaks" of a floor in the job: cutters shaped like an opening cutter.
Json wallBreaksJson(const std::vector<WallBreak>& breaks)
{
    Json list = Json::array();
    for (const WallBreak& b : breaks) {
        Json entry = Json::object();
        entry["wall"] = b.wall;
        entry["right"] = xyzList(b.right);
        entry["left"] = xyzList(b.left);
        if (!b.outline.empty()) entry["outline"] = xyList(b.outline);
        if (b.thickness > 0.0) entry["thickness"] = b.thickness;
        list.push_back(std::move(entry));
    }
    return list;
}

// The "spot_lights" of a floor in the job.
Json spotLightsJson(const std::vector<SpotLight>& spots)
{
    Json list = Json::array();
    for (const SpotLight& spot : spots) {
        Json entry = Json::object();
        entry["id"] = spot.id;
        entry["position"] = xyz(spot.position);
        entry["facing"] = xyz(spot.facing);
        entry["power"] = spot.power;
        entry["angle"] = spot.angle;
        entry["colour"] = xyz(spot.colour);
        if (spot.type != "spot") entry["type"] = spot.type;
        if (spot.type == "rect") {
            entry["width"] = spot.width;
            entry["height"] = spot.height;
        }
        list.push_back(std::move(entry));
    }
    return list;
}

// The "railing_assets" of a floor in the job (schema/blender-job-railing-assets.schema.json).
Json railingAssetsJson(const std::vector<RailingAssetPlacement>& placements)
{
    Json list = Json::array();
    for (const RailingAssetPlacement& p : placements) {
        Json entry = Json::object();
        entry["railing"] = p.railing;
        entry["role"] = std::string(railingAssetRoleName(p.role));
        entry["object"] = p.object;
        entry["asset"] = p.build.asset;
        entry["location"] = xyz(p.build.location);
        entry["rotation_z"] = p.build.rotationZ;
        entry["scale"] = xyz(p.build.scale);
        list.push_back(std::move(entry));
    }
    return list;
}

}

BuildPlan makeBuildPlan(const Project& project, const BuildAssetSource& assets, const BuildMaterialSource& materials)
{
    return makeBuildPlan(project, assets, materials, nullptr, std::nullopt);
}

// Works out the build plan of a project with the library's generators.
BuildPlan makeBuildPlan(const Project& given, const BuildAssetSource& assets, const BuildMaterialSource& materials,
                        const GeneratorLibrary* generators, const std::optional<AddonCache>& addons,
                        const BuildChoices* choices)
{
    // Stairs that reach over several floors get their extra flights written into a copy, so everything below treats
    // them as ordinary stairs. A plan with none is used as it is.
    Project flights;
    const bool hasFlights = hasStairFlights(given.plan);
    if (hasFlights) {
        flights = given;
        flights.plan = withStairFlights(given.plan);
    }
    const Project& original = hasFlights ? flights : given;
    const StairAssetScan stairScan = scanStairAssets(original, assets);
    const Project& scanned = stairScan.any ? stairScan.stripped : original;
    // Stair cores add their walls, doors and rooms to the floors of their range; a plan without cores is not copied.
    std::optional<Project> cored;
    if (!scanned.plan.stairCores.empty()) cored = withStairCores(scanned);
    const Project& afterCores = cored ? *cored : scanned;
    // Bay windows add their openings to the walls they stand on, then a ruin breaks the finished building. A plan
    // with neither is not copied.
    std::optional<Project> bayed;
    if (std::any_of(afterCores.plan.floors.begin(), afterCores.plan.floors.end(),
                    [](const Floor& f) { return !f.bayWindows.empty(); })) {
        bayed = withBayWindows(afterCores);
    }
    const Project& afterBays = bayed ? *bayed : afterCores;
    // Split levels (SplitLevels.h): rooms are held to levels that can be built. A plan that needs no change is not copied.
    std::optional<Project> levelled;
    if (std::optional<Plan> limitedPlan = limitedLevels(afterBays.plan)) {
        levelled = afterBays;
        levelled->plan = std::move(*limitedPlan);
    }
    const Project& afterLevelsRaw = levelled ? *levelled : afterBays;
    // Walls set taller than their storey under a floor above are held to it (WallCap.h).
    std::optional<Project> capped;
    if (std::optional<Plan> cappedPlan = withCappedWalls(afterLevelsRaw.plan)) {
        capped = afterLevelsRaw;
        capped->plan = std::move(*cappedPlan);
    }
    const Project& afterLevels = capped ? *capped : afterLevelsRaw;
    // Double height rooms (DoubleHeight.h): the floor above is opened over them and their walls rise to their ceiling.
    std::optional<Project> tall;
    if (std::optional<Plan> tallPlan = withDoubleHeight(afterLevels.plan)) {
        tall = afterLevels;
        tall->plan = std::move(*tallPlan);
    }
    const Project& afterTall = tall ? *tall : afterLevels;
    std::optional<Project> ruined;
    if (afterTall.plan.ruin) ruined = withRuins(afterTall);
    const Project& project = ruined ? *ruined : afterTall;
    const std::uint32_t seed = project.settings.variation.seed;
    static const std::vector<AssetChoice> noChoices;
    BuildPlan plan;
    MaterialChecker checker(materials);
    SlotNamer namer;
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<const PartMaker*> makers = allPartMakers();
    std::set<std::string> partObjects;

    // Without an assets source there is no library at all; a null library of generators is an empty one.
    const GeneratorLibrary none{};
    const GeneratorLibrary* library = assets ? (generators ? generators : &none) : nullptr;
    GeneratorBuildPlan made = makeGeneratorBuildPlan(project.plan, library, addons);
    std::size_t nextProblem = 0;
    for (const StairCoreProblem& problem : stairCoreProblems(project.plan)) {
        plan.problems.push_back(checkProblem(problem.code, problem.error ? BuildSeverity::Error : BuildSeverity::Warning,
                                             problem.message, {}, problem.core));
    }

    for (BuildProblem& problem : levelProblems(afterBays.plan)) plan.problems.push_back(std::move(problem));
    for (BuildProblem& problem : doubleHeightProblems(afterBays.plan)) plan.problems.push_back(std::move(problem));
    for (BuildProblem& problem : cappedWallProblems(afterLevelsRaw.plan)) plan.problems.push_back(std::move(problem));

    bool anyItems = false;
    for (const Floor& floor : project.plan.floors) anyItems = anyItems || !floor.items.empty();
    if (!assets && anyItems) {
        plan.problems.push_back(checkProblem("no_library", BuildSeverity::Error,
                                             "No library is set, so the furniture is left out of the build.", {}, {}));
    }

    std::map<std::string, BuildAsset> used;
    // A ruin's slab holes of the floor below (cut from this floor's floors) and the gaps of every floor so far,
    // kept for when a floor's collision is worked out again. Both stay empty without a ruin.
    std::vector<WorldPolygon> ruinHolesBelow;
    std::vector<std::vector<RuinGap>> ruinGaps;
    for (std::size_t index = 0; index < project.plan.floors.size(); ++index) {
        const Floor& floor = project.plan.floors[index];
        const double level = levels[index];
        // A ruin works on the floor's roofs before any cut, so they are worked out early for it.
        std::optional<FloorRoofs> earlyRoofs;
        RuinFloor ruinHere;
        if (project.plan.ruin) {
            earlyRoofs = floorRoofs(project.plan, index, levels);
            ruinHere = ruinFloor(project, index, levels, earlyRoofs->roofs);
        }
        // Everything worked out for this floor below, up to its collision, is watched for broken outlines.
        RingFaultScope ringFaults;
        RoomShapeScope roomShapes(floor);
        FloorBuild build;
        build.id = floor.id;
        build.elevation = level;
        build.ceilingHeight = floor.ceilingHeight;
        build.wallSolids = wallSolids(floor);
        for (BuildProblem& problem : floorProblems(project.plan, floor)) plan.problems.push_back(std::move(problem));

        std::vector<BuildProblem> stairProblemList;
        {
            for (const Stair& stair : floor.stairs) {
                if (const auto error = stairScan.errors.find(stair.id); error != stairScan.errors.end()) {
                    stairProblemList.push_back(error->second);
                    continue;
                }
                if (!stair.asset || !assets) continue;
                const std::optional<BuildAssetState> state = assets(stair.asset->id);
                if (!state) continue;
                AssetInfo info;
                info.id = stair.asset->id;
                info.size = state->size ? AssetSize{state->size->width, state->size->depth, state->size->height}
                                        : AssetSize{stair.asset->size.width, stair.asset->size.depth, stair.asset->size.height};
                info.materials = state->materialNames;
                info.parts = state->parts;
                for (BuildProblem& problem : stairAssetProblems(floor, stair, info)) stairProblemList.push_back(std::move(problem));
            }
            std::set<Id> refused;
            for (const StairProblem& problem : stairProblems(project.plan, floor)) {
                if (problem.error) refused.insert(problem.stair);
                stairProblemList.push_back(checkProblem(problem.code, problem.error ? BuildSeverity::Error : BuildSeverity::Warning,
                                                        problem.message, floor.id, problem.stair));
            }
            if (const Floor* sourceFloor = findFloor(given.plan, floor.id)) {
                for (const StairProblem& problem : stairLineUpProblems(given.plan, *sourceFloor)) {
                    stairProblemList.push_back(
                        checkProblem(problem.code, BuildSeverity::Warning, problem.message, floor.id, problem.stair));
                }
                for (const StairProblem& problem : stairDownProblems(given.plan, *sourceFloor)) {
                    stairProblemList.push_back(
                        checkProblem(problem.code, BuildSeverity::Error, problem.message, floor.id, problem.stair));
                }
            }
            for (const Stair& stair : floor.stairs) {
                if (refused.count(stair.id)) continue;
                const StairLayout layout = stairLayout(project.plan, floor, stair);
                if (!layout.status.ok()) continue;
                StairBuild built = stairBuild(layout, level);
                built.type = stair.type;
                if (stair.asset) {
                    const std::optional<BuildAssetState> state = assets(stair.asset->id);
                    if (state) {
                        used.emplace(stair.asset->id, BuildAsset{stair.asset->id, state->blendFile, state->materials});
                        const OpeningAssetBuild place = stairAssetBuild(stair, layout, level + layout.startLevel);
                        StairAssetBuild asset;
                        asset.id = place.asset;
                        asset.location = place.location;
                        asset.rotationZ = place.rotationZ;
                        asset.scale = place.scale;
                        AssetInfo info;
                        info.id = stair.asset->id;
                        info.materials = state->materialNames;
                        info.parts = state->parts;
                        for (const ItemMaterial& m : stair.asset->materials) {
                            if (!checkItemSlot(info, m.slot).ok()) continue;
                            asset.materials.push_back({m.slot, m.material, std::string()});
                        }
                        for (const std::string& part : stair.asset->hiddenParts) {
                            if (state->parts && !checkItemPart(info, part).ok()) continue;
                            asset.hiddenParts.push_back(part);
                        }
                        asset.hull = straightStairHull(stair, layout.rise, level + layout.startLevel);
                        built.asset = std::move(asset);
                    }
                }
                build.stairs.push_back(std::move(built));
            }
        }
        std::vector<WorldPolygon> floorHoles;
        if (!plan.floors.empty()) {
            for (const StairBuild& below : plan.floors.back().stairs) {
                if (below.toFloor == floor.id) floorHoles.push_back(below.hole);
            }
            for (WorldPolygon& shaft : stairCoreShaftHoles(project.plan, index - 1)) floorHoles.push_back(std::move(shaft));
        }
        floorHoles.insert(floorHoles.end(), ruinHolesBelow.begin(), ruinHolesBelow.end());
        std::vector<WorldPolygon> ceilingHoles = stairCoreShaftHoles(project.plan, index);
        ceilingHoles.insert(ceilingHoles.end(), ruinHere.slabHoles.begin(), ruinHere.slabHoles.end());
        // Outside steps arrive on no floor, so they cut nothing.
        for (const StairBuild& own : build.stairs) {
            if (!own.toFloor.empty()) ceilingHoles.push_back(own.hole);
        }
        FloorVoidHoles voidHoles = floorVoidHoles(project.plan, index, levels);
        floorHoles.insert(floorHoles.end(), voidHoles.floorHoles.begin(), voidHoles.floorHoles.end());
        ceilingHoles.insert(ceilingHoles.end(), voidHoles.ceilingHoles.begin(), voidHoles.ceilingHoles.end());

        for (const Opening& opening : floor.openings) {
            const Wall* host = findWall(floor, opening.wall);
            const bool curtain = host && wallBuildsOwnOpenings(*host);
            if (host && !isSolidWall(*host) && !curtain) continue;
            OpeningBuildResult made = openingBuild(floor, opening, level);
            if (!made.status.ok()) {
                plan.problems.push_back(
                    checkProblem("opening_does_not_fit", BuildSeverity::Error, made.status.message, floor.id, opening.id));
                continue;
            }
            made.opening.uncut = curtain;
            made.opening.ruined = std::binary_search(ruinHere.ruinedOpenings.begin(), ruinHere.ruinedOpenings.end(), opening.id);
            build.openings.push_back(std::move(made.opening));
        }
        for (BuildProblem& problem : facadeProblems(floor)) plan.problems.push_back(std::move(problem));

        for (const Room& room : floor.rooms) {
            std::optional<RoomBuild> made = roomBuild(floor, room, level, floorHoles, ceilingHoles);
            if (!made) {
                plan.problems.push_back(checkProblem("room_not_closed", BuildSeverity::Error,
                                                     "Room " + room.id + " is not closed by its walls, so it has no floor or ceiling.",
                                                     floor.id, room.id));
                continue;
            }
            if (floorHasSlopedWalls(floor)) followWallTops(*made, build.wallSolids, floor.ceilingHeight);
            build.rooms.push_back(std::move(*made));
        }

        std::vector<SpotLight> assetLights;
        std::map<Id, std::vector<ItemProblem>> itemWarnings;
        if (assets) {
            for (ItemProblem& problem : itemProblems(floor)) itemWarnings[problem.item].push_back(std::move(problem));
        }
        // Adds the item's problems about its look and puts the look the asset still has into the build.
        const auto addLook = [&](const Item& item, const Floor& onFloor, const BuildAssetState& state, ItemBuild& built) {
            AssetInfo info;
            info.id = item.asset;
            info.materials = state.materialNames;
            info.parts = state.parts;
            for (BuildProblem& problem : itemLookProblems(onFloor, item, info)) plan.problems.push_back(std::move(problem));
            for (const ItemMaterial& m : item.materials) {
                if (!checkItemSlot(info, m.slot).ok()) continue;
                built.materials.push_back({m.slot, m.material, std::string()});
            }
            for (const std::string& part : item.hiddenParts) {
                if (state.parts && !checkItemPart(info, part).ok()) continue;
                built.hiddenParts.push_back(part);
            }
        };
        const auto addWarnings = [&](const Item& item) {
            for (const ItemProblem& problem : itemWarnings[item.id]) {
                plan.problems.push_back(checkProblem(std::string(itemProblemName(problem.kind)), BuildSeverity::Warning,
                                                     problem.message, floor.id, item.id));
            }
        };
        GeneratorFloorBuild* generatorFloor = index < made.floors.size() ? &made.floors[index] : nullptr;
        std::size_t nextBuilt = 0;
        // A light marker with a lamp asset puts the asset where the marker is, its first bulb at the marker's place. A lamp
        // that carries lights gives its own lights in place of the marker's (issue 291); one with none keeps the marker's.
        std::vector<Item> placedItems = floor.items;
        std::set<Id> markerItems;
        std::set<Id> lampMarkers;
        if (assets) {
            for (const LightMarker& marker : floor.lights) {
                if (!marker.asset) continue;
                const std::optional<BuildAssetState> lamp = assets(*marker.asset);
                Item stand;
                stand.id = marker.id;
                stand.asset = *marker.asset;
                stand.room = marker.room;
                stand.size = lamp && lamp->size ? *lamp->size : ItemSize{0.3, 0.3, 0.3};
                const bool carries = lamp && !lamp->broken && !lamp->lights.empty();
                const std::array<double, 3> bulb = carries ? lamp->lights.front().offset : std::array<double, 3>{0.0, 0.0, 0.0};
                stand.x = marker.x - bulb[0];
                stand.y = marker.y + bulb[1];
                stand.z = std::max(0.0, marker.z - bulb[2]);
                stand.rotation = marker.rotation;
                placedItems.push_back(std::move(stand));
                if (carries) lampMarkers.insert(marker.id);
                else markerItems.insert(marker.id);
            }
        }
        for (const Item& item : placedItems) {
            if (!assets) continue;
            if (isGeneratorItem(item)) {
                while (nextProblem < made.problems.size() && made.problems[nextProblem].floor == floor.id &&
                       made.problems[nextProblem].object == item.id) {
                    plan.problems.push_back(made.problems[nextProblem++]);
                }
                const bool built = generatorFloor && nextBuilt < generatorFloor->items.size() &&
                                   generatorFloor->items[nextBuilt].id == item.id;
                if (!built) continue;
                ++nextBuilt;
                addWarnings(item);
                continue;
            }
            const std::optional<BuildAssetState> state = assets(item.asset);
            if (!state) {
                plan.problems.push_back(checkProblem("missing_asset", BuildSeverity::Error,
                                                     "Item " + item.id + " uses the asset " + item.asset +
                                                         ", which is not in the library, so it is left out.",
                                                     floor.id, item.id));
                continue;
            }
            if (state->broken) {
                std::string message = "Item " + item.id + " uses the asset " + item.asset + ", which is broken";
                if (!state->problem.empty()) message += ": " + state->problem;
                else message += ".";
                message += " It is left out.";
                plan.problems.push_back(checkProblem("asset_broken", BuildSeverity::Error, message, floor.id, item.id));
                continue;
            }
            used.emplace(item.asset, BuildAsset{item.asset, state->blendFile, state->materials, state->glows});
            const ItemPlacement placement = itemPlacement(item, level + levelAt(floor, {item.x, item.y}));
            ItemBuild built;
            built.id = item.id;
            built.asset = item.asset;
            built.location = placement.location;
            built.rotationZ = placement.rotationZ;
            built.rotationX = placement.rotationX;
            built.rotationY = placement.rotationY;
            built.size = item.size;
            {
                const ItemSize factor = itemSizeScale(item);
                built.scale = {factor.width, factor.depth, factor.height};
            }
            built.wall = item.wall;
            addWarnings(item);
            addLook(item, floor, *state, built);
            if (!markerItems.count(item.id)) {
                for (const AssetLight& light : state->lights) {
                    assetLights.push_back(assetLightAt(item.id, light, built.location, built.rotationX, built.rotationY,
                                                       built.rotationZ, built.scale));
                }
            }
            build.items.push_back(std::move(built));
        }
        while (nextProblem < made.problems.size() && made.problems[nextProblem].floor == floor.id) {
            plan.problems.push_back(made.problems[nextProblem++]);
        }
        if (generatorFloor) {
            for (GeneratorItemBuild& item : generatorFloor->items) {
                for (const std::string& param : item.materialParams) {
                    const GeneratorValue* value = findGeneratorValue(item.params, param);
                    const std::string* text = value ? std::get_if<std::string>(value) : nullptr;
                    const std::string material = text ? checker.useForItem(*text, item.id, floor.id) : std::string();
                    item.materialSlots.push_back({param, material, std::string()});
                }
            }
        }
        for (BuildProblem& problem : stairProblemList) plan.problems.push_back(std::move(problem));

        if (index > 0) build.slabBelow = project.plan.floors[index - 1].slabThickness;
        build.slab = ruinHere.slabHoles.empty() ? slabBuild(project.plan, index, levels)
                                                : slabBuild(project.plan, index, levels, ruinHere.slabHoles);
        FloorRoofs roofs = earlyRoofs ? std::move(*earlyRoofs) : floorRoofs(project.plan, index, levels);
        build.roofs = std::move(roofs.roofs);
        applyRuinToRoofs(build.roofs, ruinHere);
        for (const RoofProblem& problem : roofs.problems) {
            plan.problems.push_back(checkProblem(problem.code, BuildSeverity::Warning, problem.message, floor.id, problem.object));
        }
        // The floor goes into the plan here, so the part makers see it with its roofs.
        plan.floors.push_back(std::move(build));
        FloorBuild& current = plan.floors.back();
        plan.floorParts.emplace_back();
        plan.stripLights.emplace_back();
        plan.partAssets.emplace_back();
        plan.spotLights.emplace_back();
        plan.spotLights.back() = std::move(assetLights);
        applyRoofCuts(current, plan.roofCuts);
        openSlabTopsUnderGlazing(current);
        for (const RoofCut& cut : plan.roofCuts) {
            if (cut.floor == current.id) openSlabTopsUnderCut(current, cut.index, {cut.cutter.outline, cut.cutter.holes});
        }
        {
            std::vector<std::size_t> recut;
            for (const PartMaker* maker : makers) {
                PartInput input;
                input.project = &project;
                input.floor = &floor;
                input.floorIndex = index;
                input.levels = &levels;
                input.floors = &plan.floors;
                input.asset = partAssetLookup(assets);
                const PartSink sink{&plan.floorParts.back(), &plan.stripLights.back(), floor.id, &plan.partAssets.back(),
                                    &plan.spotLights.back()};
                for (RoofCut& cut : takeMakerOutput(maker->floorParts(input), *maker, sink, partObjects, plan.problems)) {
                    for (std::size_t k = 0; k < plan.floors.size(); ++k) {
                        if (plan.floors[k].id != cut.floor || !applyRoofCuts(plan.floors[k], {cut})) continue;
                        openSlabTopsUnderCut(plan.floors[k], cut.index, {cut.cutter.outline, cut.cutter.holes});
                        if (k < index) recut.push_back(k);
                    }
                    plan.roofCuts.push_back(std::move(cut));
                }
            }
            for (const std::size_t k : recut) {
                plan.collision[k] = floorCollision(project.plan.floors[k], plan.floors[k]);
                cutRuinCollision(plan.collision[k], ruinGaps[k]);
            }
        }
        plan.railingAssets.push_back(floorRailingAssets(project, floor, levels, assets, used));
        plan.wallBreaks.push_back(ruinHere.breaks);
        FloorFinish finish;
        finish.floor = floor.id;
        {
            std::vector<WorldPolygon> atFloor = floorHoles;
            atFloor.insert(atFloor.end(), ceilingHoles.begin(), ceilingHoles.end());
            TrimOptions trimOptions;
            trimOptions.details = &project.plan.details;
            trimOptions.bevel = trimBevel(surfaceDefaultMaterial(project, Surface::Trim).material.value_or(std::string()));
            finish.trim = trimBuild(floor, current, project.settings.trim, atFloor, ceilingHoles, trimOptions);
            dropRuinedTrim(finish.trim, ruinHere.gaps);
            // The catalog assets the plan's details put on the trim (issue 298) join the floor's part assets.
            {
                PartInput input;
                input.project = &project;
                input.floor = &floor;
                input.floorIndex = index;
                input.levels = &levels;
                input.floors = &plan.floors;
                input.asset = partAssetLookup(assets);
                detailassets::TrimAssetSwap swapped = detailassets::swapTrimAssets(input, project.plan.details, finish.trim);
                for (BuildProblem& problem : swapped.problems) plan.problems.push_back(std::move(problem));
                for (PartAssetPlacement& placement : swapped.placements) {
                    if (!partObjects.insert(placement.object).second) continue;
                    plan.partAssets.back().push_back(std::move(placement));
                }
            }
            for (const TrimBuild& t : finish.trim) {
                if (!t.profileMissing) continue;
                const std::string kind(trimKindName(t.kind));
                const std::string& projectProfile = trimStyle(project.settings.trim, t.kind).profile;
                const bool own = t.kind == TrimKind::Casing && findTrimProfile(projectProfile);
                plan.problems.push_back(checkProblem("trim_profile_missing", BuildSeverity::Warning,
                                                     own ? "A casing profile chosen for an opening is not installed, so the square profile is used."
                                                         : "The " + kind + " profile " + projectProfile +
                                                               " is not installed, so the square profile is used.",
                                                     floor.id, floor.id));
            }
            if (!finish.trim.empty()) {
                finish.trimMaterial = checker.use(surfaceDefaultMaterial(project, Surface::Trim), floor.id);
                finish.trimSlot = namer.use(std::string(kTrimSlot), finish.trimMaterial, "Trim");
            }
        }
        for (const OpeningBuild& built : current.openings) {
            const Opening* opening = findOpening(floor, built.id);
            if (!opening || built.ruined) continue;
            const std::vector<AssetChoice>& offered = choices ? choices->assets : noChoices;
            const std::optional<std::string> chosen =
                assets ? chooseOpeningAsset(*opening, opening->autoFrame && choices, offered, seed) : std::nullopt;
            if (!chosen) {
                if (opening->fit != OpeningFit::Stretch) {
                    plan.problems.push_back(checkProblem("opening_fit_ignored", BuildSeverity::Warning,
                                                         "Opening " + opening->id + " has the fit " +
                                                             std::string(openingFitName(opening->fit)) +
                                                             " but gets no catalog door or window, so the fit does nothing.",
                                                         floor.id, opening->id));
                }
                continue;
            }
            const std::optional<BuildAssetState> state = assets(*chosen);
            if (!state || state->broken) {
                std::string message = "Opening " + opening->id + " names the asset " + *chosen;
                if (!state) message += ", which is not in the library";
                else message += ", which is broken" + (state->problem.empty() ? std::string() : ": " + state->problem);
                message += ", so it gets the fill Plynth builds.";
                plan.problems.push_back(checkProblem(state ? "asset_broken" : "missing_asset", BuildSeverity::Error, message,
                                                     floor.id, opening->id));
                continue;
            }
            ItemSize size{built.width, kOpeningFrameWidth, built.height};
            if (state->size) {
                size = *state->size;
            } else {
                for (const AssetChoice& c : offered) {
                    if (c.id == *chosen) size = c.size;
                }
            }
            if (opening->frame && openingAssetStretch(*opening, size) > kMaxOpeningAssetStretch + 1e-9) {
                plan.problems.push_back(checkProblem("stretched_frame", BuildSeverity::Warning,
                                                     "The asset " + *chosen + " is stretched more than 10 percent to fill opening " +
                                                         opening->id + ".",
                                                     floor.id, opening->id));
            }
            const OpeningRooms sides = openingRooms(floor, *opening);
            const bool outsideOnRight = !(sides.right && !sides.left);
            std::vector<OpeningAssetBuild> copies = openingAssetBuilds(built, level, *chosen, size, outsideOnRight);
            OpeningAssetPlacement placement;
            placement.opening = built.id;
            placement.build = copies.front();
            placement.repeats.assign(copies.begin() + 1, copies.end());
            finish.openingAssets.push_back(std::move(placement));
            used.emplace(*chosen, BuildAsset{*chosen, state->blendFile, state->materials});
        }
        finish.lights = floorLights(floor, level, project.plan.lightScene);
        std::erase_if(finish.lights, [&](const LightBuild& light) { return lampMarkers.count(light.id) > 0; });
        plan.finish.push_back(std::move(finish));
        plan.floorMaterials.push_back(floorMaterials(project, floor, current, checker, namer));
        plan.collision.push_back(floorCollision(floor, current));
        cutRuinCollision(plan.collision.back(), ruinHere.gaps);
        ruinGaps.push_back(std::move(ruinHere.gaps));
        ruinHolesBelow = std::move(ruinHere.slabHoles);
        if (ringFaults.any()) {
            plan.problems.push_back(checkProblem("outline_failed", BuildSeverity::Error,
                                                 "An outline of floor " + floor.id +
                                                     " could not be worked out, so its slab or roof would be wrong. Report this plan.",
                                                 floor.id, {}));
        }
    }
    while (nextProblem < made.problems.size()) plan.problems.push_back(made.problems[nextProblem++]);
    assignWallU(plan.floors);

    // The site's parts come once every floor is made.
    for (const PartMaker* maker : makers) {
        PartInput input;
        input.project = &project;
        input.levels = &levels;
        input.floors = &plan.floors;
        input.asset = partAssetLookup(assets);
        const PartSink sink{&plan.siteParts, plan.stripLights.empty() ? nullptr : &plan.stripLights.front(), Id(),
                            plan.partAssets.empty() ? nullptr : &plan.partAssets.front(),
                            plan.spotLights.empty() ? nullptr : &plan.spotLights.front()};
        for (RoofCut& cut : takeMakerOutput(maker->siteParts(input), *maker, sink, partObjects, plan.problems)) {
            for (std::size_t k = 0; k < plan.floors.size(); ++k) {
                if (plan.floors[k].id == cut.floor && applyRoofCuts(plan.floors[k], {cut})) {
                    plan.collision[k] = floorCollision(project.plan.floors[k], plan.floors[k]);
                    if (k < ruinGaps.size()) cutRuinCollision(plan.collision[k], ruinGaps[k]);
                }
            }
            plan.roofCuts.push_back(std::move(cut));
        }
    }

    // Railings and guards need every floor, so they come once all floors are worked out.
    for (StairRailing& railing : stairRailings(project.plan, project.settings.trim, levels)) {
        const auto index = floorIndex(project.plan, railing.floor);
        if (!index || *index >= plan.finish.size()) continue;
        FloorFinish& finish = plan.finish[*index];
        if (railing.profileMissing) {
            plan.problems.push_back(checkProblem("trim_profile_missing", BuildSeverity::Warning,
                                                 "The railing profile " + project.settings.trim.railing.profile +
                                                     " is not installed, so the square profile is used.",
                                                 railing.floor, railing.stair));
        }
        if (finish.railings.empty()) {
            finish.railingMaterial = checker.use(surfaceDefaultMaterial(project, Surface::Railing), railing.floor);
            finish.railingSlot = namer.use(std::string(kRailingSlot), finish.railingMaterial, "Railing");
        }
        CollisionShape shape;
        shape.kind = railing.kind == "guard" ? CollisionTargetKind::Guard : CollisionTargetKind::Railing;
        shape.id = railing.stair;
        shape.pieces = railing.collision;
        if (!shape.pieces.empty() && *index < plan.collision.size()) plan.collision[*index].push_back(std::move(shape));
        finish.railings.push_back(std::move(railing));
    }
    plan.generators = std::move(made);
    // The assets of the part asset copies join the job's list; a copy whose asset the library does not have is
    // dropped (fitPartAsset only places assets it found, so this only guards a maker that places its own).
    for (std::vector<PartAssetPlacement>& list : plan.partAssets) {
        std::vector<PartAssetPlacement> kept;
        for (PartAssetPlacement& placement : list) {
            const std::optional<BuildAssetState> state = assets ? assets(placement.build.asset) : std::nullopt;
            if (!state || state->broken) continue;
            used.emplace(placement.build.asset, BuildAsset{placement.build.asset, state->blendFile, state->materials});
            kept.push_back(std::move(placement));
        }
        list = std::move(kept);
    }
    for (auto& [id, asset] : used) plan.assets.push_back(std::move(asset));
    const bool noLibrary = std::any_of(plan.problems.begin(), plan.problems.end(),
                                       [](const BuildProblem& p) { return p.code == "no_library"; });
    std::vector<PartSlotUse> partSlotUses;
    for (std::size_t i = 0; i < plan.floorParts.size() && i < plan.floors.size(); ++i) {
        registerPartSlots(project, plan.floorParts[i], plan.floors[i].id, checker, namer, partSlotUses);
    }
    registerPartSlots(project, plan.siteParts, Id(), checker, namer, partSlotUses);
    std::vector<PartSlotUse> itemSlotUses;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        registerItemSlots(plan.floors[i], checker, namer, itemSlotUses);
        registerStairSlots(plan.floors[i], checker, namer, itemSlotUses);
        if (i < plan.partAssets.size()) registerPartAssetSlots(plan.partAssets[i], plan.floors[i].id, checker, namer, itemSlotUses);
    }
    // A caller that gives an assets source has a library; the materials source then speaks for itself.
    checker.finish(plan, noLibrary || static_cast<bool>(assets));
    finishSlots(plan, namer);
    for (const PartSlotUse& use : partSlotUses) *use.field = namer.name(use.name, use.material);
    for (const PartSlotUse& use : itemSlotUses) *use.field = namer.name(use.name, use.material);
    nameGeneratorSlots(plan, namer);
    return plan;
}

// A problem in its file form.
Json buildProblemToJson(const BuildProblem& problem)
{
    Json json = Json::object();
    json["code"] = problem.code;
    json["severity"] = std::string(buildSeverityName(problem.severity));
    json["message"] = problem.message;
    json["floor"] = textOrNull(problem.floor);
    json["object"] = textOrNull(problem.object);
    json["step"] = problem.step;
    return json;
}

// Says whether a plan has anything to build.
Status checkBuildable(const Plan& plan)
{
    for (const Floor& floor : plan.floors) {
        if (!floor.walls.empty() || !floor.columns.empty() || !floor.shells.empty()) return {};
    }
    return fail(ErrorCode::InvalidValue, "The plan has no walls to build.");
}

namespace {

// Rounds a number to six places so the job text is the same on every machine.
double sixPlaces(double value)
{
    return std::round(value * 1e6) / 1e6 + 0.0;
}

// The "lighting" field of a build job: the project's sun and sky as resolveLighting works them out.
Json lightingJson(const Lighting& lighting)
{
    const ResolvedLighting resolved = resolveLighting(lighting);
    Json out = Json::object();
    if (resolved.sun) {
        out["sun"] = {{"direction", Json::array({sixPlaces(resolved.direction[0]), sixPlaces(resolved.direction[1]),
                                                 sixPlaces(resolved.direction[2])})},
                      {"energy", sixPlaces(resolved.sunEnergy)},
                      {"azimuth", sixPlaces(resolved.position.azimuth)},
                      {"elevation", sixPlaces(resolved.position.elevation)}};
    } else {
        out["sun"] = nullptr;
    }
    if (resolved.sky) {
        out["sky"] = {{"strength", sixPlaces(resolved.skyStrength)},
                      {"top_colour", Json::array({kSkyTopColour[0], kSkyTopColour[1], kSkyTopColour[2]})},
                      {"horizon_colour", Json::array({kSkyHorizonColour[0], kSkyHorizonColour[1], kSkyHorizonColour[2]})}};
    } else {
        out["sky"] = nullptr;
    }
    return out;
}

// The "look" field of a build job (LookSettings.h): weathering or null, bevel in metres or null, weighted normals.
// Tiling breakup is left out: it only changes the export's materials file.
Json lookJson(const LookSettings& look)
{
    Json out = Json::object();
    if (look.weathering) {
        Json w = Json::object();
        w["amount"] = look.weathering->amount;
        w["dirt_height"] = look.weathering->dirtHeight;
        w["streaks"] = look.weathering->streaks;
        w["edge_wear"] = look.weathering->edgeWear;
        w["seed"] = look.weathering->seed;
        out["weathering"] = std::move(w);
    } else {
        out["weathering"] = nullptr;
    }
    out["bevel"] = look.bevel ? Json(*look.bevel) : Json(nullptr);
    out["weighted_normals"] = look.weightedNormals;
    return out;
}

// The "surface_uvs" field of a build job: the plan's texture placements, each with the object and the faces its
// part slot takes when the slot is known (buildPartSlots).
Json surfaceUvsJson(const Plan& plan, const std::filesystem::path& projectFolder)
{
    std::map<std::string, const PartSlot*> byName;
    const std::vector<PartSlot> slots = buildPartSlots(plan, projectFolder);
    for (const PartSlot& slot : slots) byName.emplace(slot.name, &slot);
    Json out = Json::array();
    for (const SurfaceUv& uv : plan.surfaceUvs) {
        Json entry = Json::object();
        entry["slot"] = uv.slot;
        entry["offset"] = Json::array({uv.offsetU, uv.offsetV});
        entry["rotation"] = uv.rotation;
        entry["tile_size"] = uv.tileSize ? Json(*uv.tileSize) : Json(nullptr);
        if (const auto found = byName.find(uv.slot); found != byName.end()) {
            entry["object"] = found->second->object;
            entry["match"] = partMatchToJob(found->second->match);
        }
        out.push_back(std::move(entry));
    }
    return out;
}

// Adds the extra maps of an asset or library material to its job entry: their keys in maps, and the entry's
// "surface". Writes nothing when there are none.
void addExtraMaps(Json& maps, Json& entry, const std::map<MapChannel, std::filesystem::path>& extra,
                  const MaterialSurface& surface)
{
    if (extra.empty()) return;
    for (const MapChannel channel : extraMapChannels()) {
        const auto found = extra.find(channel);
        if (found != extra.end() && !found->second.empty()) maps[std::string(mapChannelName(channel))] = absolutePath(found->second);
    }
    Json numbers = mapextras::surfaceToJson(surface, [&](MapChannel channel) {
        const auto found = extra.find(channel);
        return found != extra.end() && !found->second.empty();
    });
    if (!numbers.is_null()) entry["surface"] = std::move(numbers);
}

}

// Makes the build job.
Json makeBuildJob(const Project& project, const BuildPlan& plan, const BuildSettings& settings,
                  const std::filesystem::path& projectFolder, std::string_view jobId,
                  const std::filesystem::path& resultFile)
{
    Json params = Json::object();
    Json info = Json::object();
    info["name"] = project.settings.name;
    info["folder"] = pathToUtf8(projectFolder);
    params["project"] = std::move(info);
    params["output_folder"] = pathToUtf8(projectFolder / pathFromUtf8(kBuildFolderName));
    params["blend_file"] = std::string(kBuildBlendFileName);
    params["fbx_file"] = settings.writeFbx ? Json(std::string(kBuildFbxFileName)) : Json(nullptr);
    params["materials_file"] = settings.writeFbx ? Json(std::string(kBuildMaterialsFileName)) : Json(nullptr);
    params["textures_folder"] = std::string(kBuildTexturesFolder);
    params["preview_folder"] = settings.writeFbx ? Json(std::string(kBuildPreviewFolder)) : Json(nullptr);
    params["preview_textures_folder"] = std::string(kBuildPreviewTexturesFolder);
    params["preview_texture_size"] = kPreviewTextureSize;
    params["plan"] = planToJson(project.plan);
    Json set = Json::object();
    set["bevel_width"] = settings.bevelWidth;
    set["bevel_segments"] = settings.bevelSegments;
    set["fill_openings"] = settings.fillOpenings;
    params["settings"] = std::move(set);
    Json assetList = Json::array();
    for (const BuildAsset& a : plan.assets) {
        Json asset = Json::object();
        asset["id"] = a.id;
        asset["blend_file"] = pathToUtf8(a.blendFile);
        asset["collection"] = a.id;
        Json assetMaterials = Json::array();
        for (const BuildAssetMaterial& m : a.materials) {
            Json maps = Json::object();
            maps["base_color"] = absolutePath(m.baseColor);
            maps["normal"] = absolutePath(m.normal);
            maps["roughness"] = absolutePath(m.roughness);
            maps["metallic"] = absolutePath(m.metallic);
            maps["opacity"] = m.opacity.empty() ? Json(nullptr) : Json(absolutePath(m.opacity));
            maps["occlusion"] = m.occlusion.empty() ? Json(nullptr) : Json(absolutePath(m.occlusion));
            Json material = Json::object();
            material["name"] = m.name;
            addExtraMaps(maps, material, m.extraMaps, m.surface);
            material["maps"] = std::move(maps);
            if (!m.uvMap.empty()) material["uv_map"] = m.uvMap;
            mapextras::addSourceSurface(material, m.source);
            assetMaterials.push_back(std::move(material));
        }
        asset["materials"] = std::move(assetMaterials);
        if (!a.glows.empty()) {
            Json glows = Json::array();
            for (const AssetGlowLook& look : a.glows) {
                glows.push_back(Json{{"slot", look.slot},
                                     {"colour", Json::array({look.colour[0], look.colour[1], look.colour[2]})},
                                     {"strength", glowBlenderStrength(look.nits)}});
            }
            asset["glows"] = std::move(glows);
        }
        assetList.push_back(std::move(asset));
    }
    params["assets"] = std::move(assetList);
    Json materialList = Json::array();
    for (const BuildMaterial& m : plan.materials) {
        Json tile = Json::object();
        tile["width"] = m.tileSize.width;
        tile["height"] = m.tileSize.height;
        Json maps = Json::object();
        maps["base_color"] = absolutePath(m.baseColor);
        maps["normal"] = absolutePath(m.normal);
        maps["roughness"] = absolutePath(m.roughness);
        maps["metallic"] = absolutePath(m.metallic);
        maps["opacity"] = m.opacity.empty() ? Json(nullptr) : Json(absolutePath(m.opacity));
        maps["occlusion"] = m.occlusion.empty() ? Json(nullptr) : Json(absolutePath(m.occlusion));
        Json material = Json::object();
        material["id"] = m.id;
        material["tile_size"] = std::move(tile);
        if (m.uvOffset) material["uv_offset"] = Json::array({(*m.uvOffset)[0], (*m.uvOffset)[1]});
        if (m.uvRotation) material["uv_rotation"] = *m.uvRotation;
        addExtraMaps(maps, material, m.extraMaps, m.surface);
        material["maps"] = std::move(maps);
        materialList.push_back(std::move(material));
    }
    params["materials"] = std::move(materialList);
    Json slotList = Json::array();
    for (const BuildSlot& slot : plan.materialSlots) {
        slotList.push_back(Json{{"name", slot.name}, {"material", textOrNull(slot.material)}, {"surface", slot.surface}});
    }
    params["slots"] = std::move(slotList);
    params["generators"] = generatorJobList(plan.generators);
    std::set<std::string> listed;
    for (const BuildMaterial& m : plan.materials) listed.insert(m.id);
    const MaterialUsable usable = [&listed](std::string_view id) { return listed.count(std::string(id)) != 0; };
    Json floors = Json::array();
    // The slabs' u runs on from the walls' lines, so every wall ring is walked first, as makeBuildPlan did.
    SurfaceLines lines;
    wallRingsU(lines, plan.floors);
    for (std::size_t index = 0; index < plan.floors.size(); ++index) {
        const FloorBuild& f = plan.floors[index];
        const auto it = std::find_if(plan.floorMaterials.begin(), plan.floorMaterials.end(),
                                     [&f](const FloorMaterials& m) { return m.floor == f.id; });
        const std::vector<CollisionShape>* collision = index < plan.collision.size() ? &plan.collision[index] : nullptr;
        const auto generators = std::find_if(plan.generators.floors.begin(), plan.generators.floors.end(),
                                             [&f](const GeneratorFloorBuild& g) { return g.floor == f.id; });
        const auto finish = std::find_if(plan.finish.begin(), plan.finish.end(), [&f](const FloorFinish& x) { return x.floor == f.id; });
        const std::vector<SlabPolygonJoins> joins = slabJoins(plan, index, lines);
        floors.push_back(floorJson(f, it == plan.floorMaterials.end() ? nullptr : &*it, collision,
                                   generators == plan.generators.floors.end() ? nullptr : &*generators, usable,
                                   finish == plan.finish.end() ? nullptr : &*finish,
                                   index < plan.floorParts.size() ? &plan.floorParts[index] : nullptr,
                                   index < plan.stripLights.size() ? &plan.stripLights[index] : nullptr,
                                   index < plan.railingAssets.size() ? &plan.railingAssets[index] : nullptr,
                                   index < plan.partAssets.size() ? &plan.partAssets[index] : nullptr,
                                   index < plan.wallBreaks.size() ? &plan.wallBreaks[index] : nullptr, &joins,
                                   index < plan.spotLights.size() ? &plan.spotLights[index] : nullptr));
    }
    params["floors"] = std::move(floors);
    if (!plan.siteParts.empty()) {
        Json site = Json::array();
        for (const BuildPart& part : plan.siteParts) site.push_back(buildPartToJson(part));
        params["site_parts"] = std::move(site);
    }
    params["lighting"] = lightingJson(project.settings.lighting);
    if (lookChangesBuild(project.settings.look)) params["look"] = lookJson(project.settings.look);
    if (!project.plan.surfaceUvs.empty()) params["surface_uvs"] = surfaceUvsJson(project.plan, projectFolder);
    return makeBlenderJob(kBuildTask, jobId, resultFile, std::move(params));
}

// The side face joins of every slab of the plan.
std::vector<std::vector<SlabPolygonJoinInfo>> slabFaceJoins(const BuildPlan& plan)
{
    SurfaceLines lines;
    wallRingsU(lines, plan.floors);
    const auto convert = [](const std::vector<SlabFaceJoin>& in) {
        std::vector<SlabFaceJoinInfo> out;
        for (const SlabFaceJoin& j : in) out.push_back({j.u, j.slot, j.flushBottom, j.flushTop});
        return out;
    };
    std::vector<std::vector<SlabPolygonJoinInfo>> all;
    for (std::size_t index = 0; index < plan.floors.size(); ++index) {
        std::vector<SlabPolygonJoinInfo> floor;
        for (const SlabPolygonJoins& joins : slabJoins(plan, index, lines)) {
            SlabPolygonJoinInfo info;
            info.outline = convert(joins.outline);
            for (const auto& hole : joins.holes) info.holes.push_back(convert(hole));
            floor.push_back(std::move(info));
        }
        all.push_back(std::move(floor));
    }
    return all;
}

// Reads the result of a build job.
BuildWorkerOutput readBuildResult(const Json& result, std::string_view jobId)
{
    BuildWorkerOutput out;
    out.header = readBlenderResultHeader(result, kBuildTask, jobId);
    if (!out.header.status.ok()) return out;
    try {
        const Json& output = result["output"];
        out.blendFile = text(output, "blend_file", "/output");
        out.fbxFile = optionalText(output, "fbx_file", "/output");
        out.materialsFile = optionalText(output, "materials_file", "/output");
        out.objects = count(output, "objects", "/output");
        out.triangles = count(output, "triangles", "/output");
        const Json& counts = field(output, "counts", "/output");
        if (!counts.is_object()) throw Problem{"/output/counts", "Must be an object."};
        out.counts.wallSolids = static_cast<int>(count(counts, "wall_solids", "/output/counts"));
        out.counts.openingsCut = static_cast<int>(count(counts, "openings_cut", "/output/counts"));
        out.counts.fills = static_cast<int>(count(counts, "fills", "/output/counts"));
        out.counts.rooms = static_cast<int>(count(counts, "rooms", "/output/counts"));
        out.counts.items = static_cast<int>(count(counts, "items", "/output/counts"));
        out.counts.materials = static_cast<int>(count(counts, "materials", "/output/counts"));
        out.counts.slabs = static_cast<int>(count(counts, "slabs", "/output/counts"));
        out.counts.stairs = static_cast<int>(count(counts, "stairs", "/output/counts"));
        out.counts.roofs = static_cast<int>(count(counts, "roofs", "/output/counts"));
        out.counts.collision = static_cast<int>(count(counts, "collision", "/output/counts"));
        if (counts.contains("generators")) out.counts.generators = static_cast<int>(count(counts, "generators", "/output/counts"));
        const Json& steps = field(output, "steps", "/output");
        if (!steps.is_array()) throw Problem{"/output/steps", "Must be a list."};
        for (std::size_t i = 0; i < steps.size(); ++i) {
            const std::string where = "/output/steps/" + std::to_string(i);
            out.steps.push_back({text(steps[i], "step", where), count(steps[i], "ms", where)});
        }
        const Json& problems = field(output, "problems", "/output");
        if (!problems.is_array()) throw Problem{"/output/problems", "Must be a list."};
        for (std::size_t i = 0; i < problems.size(); ++i) {
            out.problems.push_back(readProblem(problems[i], "/output/problems/" + std::to_string(i)));
        }
    } catch (const Problem& p) {
        out.header.status = fail(ErrorCode::BadFile, "The Blender result is not valid: " + p.message, p.where);
    }
    return out;
}

}
