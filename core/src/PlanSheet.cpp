#include "plynth/core/PlanSheet.h"

#include "plynth/core/Openings.h"
#include "plynth/core/RoomTypes.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>

namespace plynth {

namespace {

constexpr double kMargin = 10.0;        // paper edge to the frame, millimetres
constexpr double kDimSpace = 24.0;      // room kept round the drawing for the dimension lines
constexpr double kStripLeft = 90.0;     // width of the title block's own part
constexpr double kColumnWidth = 60.0;   // width of one column of the room list
constexpr double kRowHeight = 4.5;
constexpr int kArcSteps = 12;
constexpr double kSameCoordinate = 0.02; // metres: two outline coordinates this close are one dimension stop
constexpr std::size_t kMaxChainStops = 9;

constexpr std::array<int, 14> kScales = {10, 20, 25, 50, 75, 100, 125, 150, 200, 250, 500, 1000, 2000, 5000};

// Helvetica widths per 1000 for the ASCII characters from space (32) to tilde (126).
constexpr std::array<int, 95> kWidths = {
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556,
    556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667, 611, 778,
    722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278,
    278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556,
    556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};

struct PaperSize {
    double width = 0.0;
    double height = 0.0;
};

// The size of a named paper in millimetres, landscape. Zero for a name that is not known.
PaperSize paperSize(std::string_view name)
{
    if (name == "a4") return {297.0, 210.0};
    if (name == "a3") return {420.0, 297.0};
    return {};
}

// Says how long a number of metres reads on the sheet, for example "4.20 m".
std::string metres(double value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.2f m", value);
    return buffer;
}

// Says an area the way the sheet shows it, for example "12.34 m²".
std::string squareMetres(double value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.2f m\xC2\xB2", value);
    return buffer;
}

struct Box {
    double minX = std::numeric_limits<double>::max();
    double minY = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = std::numeric_limits<double>::lowest();

    bool empty() const { return minX > maxX; }

    void add(Vec2 p)
    {
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
        maxX = std::max(maxX, p.x);
        maxY = std::max(maxY, p.y);
    }
};

// Where the walls, rooms and stairs of a floor are, worked out once and used for the bounds and the drawing.
struct FloorParts {
    std::vector<std::vector<Vec2>> walls;       // wall outlines
    std::vector<OpeningPlacement> openings;
    std::vector<const Opening*> openingOf;
    struct Room {
        const ::plynth::Room* room = nullptr;
        RoomShape shape;
    };
    std::vector<Room> rooms;
    std::vector<StairLayout> stairs;
    Box box;
};

// Collects the pieces of one floor that the sheet draws.
FloorParts collect(const Plan& plan, const Floor& floor)
{
    FloorParts parts;
    for (const Wall& wall : floor.walls) {
        for (std::vector<Vec2>& ring : wallOutline(floor, wall)) {
            for (const Vec2 p : ring) parts.box.add(p);
            parts.walls.push_back(std::move(ring));
        }
    }
    for (const Opening& opening : floor.openings) {
        OpeningPlacement place = openingPlacement(floor, opening);
        if (!place.valid) continue;
        parts.openings.push_back(std::move(place));
        parts.openingOf.push_back(&opening);
    }
    for (const Room& room : floor.rooms) {
        parts.rooms.push_back({&room, roomShape(floor, room)});
    }
    for (const Stair& stair : floor.stairs) {
        StairLayout layout = stairLayout(plan, floor, stair);
        if (layout.status.ok()) parts.stairs.push_back(std::move(layout));
    }
    for (StairLayout& arriving : stairsArrivingAt(plan, floor.id)) parts.stairs.push_back(std::move(arriving));
    for (const StairLayout& layout : parts.stairs) {
        for (const Vec2 p : layout.footprint) parts.box.add(p);
    }
    return parts;
}

// The distinct values of one coordinate of the footprint's outer corners, ascending.
std::vector<double> stops(const std::vector<PlanArea>& footprint, bool horizontal)
{
    std::vector<double> values;
    for (const PlanArea& area : footprint) {
        for (const Vec2 p : area.outline) values.push_back(horizontal ? p.x : p.y);
    }
    std::ranges::sort(values);
    std::vector<double> distinct;
    for (const double v : values) {
        if (distinct.empty() || v - distinct.back() > kSameCoordinate) distinct.push_back(v);
    }
    return distinct;
}

// The place of the drawing on the paper: millimetres of paper for a plan position.
struct Mapping {
    double minX = 0.0;
    double minY = 0.0;
    double originX = 0.0;
    double originY = 0.0;
    double perMetre = 0.0;

    Vec2 operator()(Vec2 p) const { return {originX + (p.x - minX) * perMetre, originY + (p.y - minY) * perMetre}; }
};

// Builds the drawing on the paper in one pass.
class Painter {
public:
    PlanSheet& sheet;
    const Mapping& map;

    Painter(PlanSheet& s, const Mapping& m) : sheet(s), map(m) {}

    // Adds a shape of plan positions.
    void shape(const std::vector<std::vector<Vec2>>& rings, bool closed, SheetFill fill, SheetLine line)
    {
        SheetShape out;
        out.closed = closed;
        out.fill = fill;
        out.line = line;
        for (const std::vector<Vec2>& ring : rings) {
            std::vector<Vec2> mapped;
            mapped.reserve(ring.size());
            for (const Vec2 p : ring) mapped.push_back(map(p));
            out.rings.push_back(std::move(mapped));
        }
        sheet.shapes.push_back(std::move(out));
    }

    // Adds a shape already in paper millimetres.
    void paper(std::vector<std::vector<Vec2>> rings, bool closed, SheetFill fill, SheetLine line)
    {
        SheetShape out;
        out.rings = std::move(rings);
        out.closed = closed;
        out.fill = fill;
        out.line = line;
        sheet.shapes.push_back(std::move(out));
    }

    // Adds one text in paper millimetres.
    void text(Vec2 at, std::string value, double size, SheetAnchor anchor, bool bold = false, double rotation = 0.0)
    {
        SheetText out;
        out.at = at;
        out.text = std::move(value);
        out.size = size;
        out.anchor = anchor;
        out.bold = bold;
        out.rotation = rotation;
        sheet.texts.push_back(std::move(out));
    }
};

// The walls and the floor under them.
void drawWalls(Painter& painter, const FloorParts& parts)
{
    for (const FloorParts::Room& entry : parts.rooms) {
        if (!entry.shape.closed || entry.shape.floorArea.empty()) continue;
        painter.shape(entry.shape.floorArea, true, SheetFill::Room, SheetLine::None);
    }
    for (const std::vector<Vec2>& ring : parts.walls) {
        painter.shape({ring}, true, SheetFill::Wall, SheetLine::None);
    }
}

// Cuts every opening out of its wall and draws the door leaf and swing or the window glass.
void drawOpenings(Painter& painter, const FloorParts& parts)
{
    for (std::size_t i = 0; i < parts.openings.size(); ++i) {
        const OpeningPlacement& place = parts.openings[i];
        const Opening& opening = *parts.openingOf[i];
        if (place.footprint.size() >= 3) painter.shape({place.footprint}, true, SheetFill::Paper, SheetLine::None);
        const double half = place.thickness / 2.0;
        for (const auto& [at, tangent] : {std::pair{place.start, place.startTangent}, std::pair{place.end, place.endTangent}}) {
            const Vec2 n = rightOf(tangent);
            painter.shape({{{at.x + n.x * half, at.y + n.y * half}, {at.x - n.x * half, at.y - n.y * half}}}, false,
                          SheetFill::None, SheetLine::Normal);
        }
        if (opening.type == OpeningType::Door) {
            const bool hingeAtStart = opening.hinge == HingeEnd::Start;
            const Vec2 hinge = hingeAtStart ? place.start : place.end;
            const Vec2 other = hingeAtStart ? place.end : place.start;
            const double length = std::max(distance(hinge, other), 1e-9);
            const Vec2 along{(other.x - hinge.x) / length, (other.y - hinge.y) / length};
            Vec2 side = rightOf({(place.end.x - place.start.x) / length, (place.end.y - place.start.y) / length});
            if (opening.swing == WallSide::Left) side = {-side.x, -side.y};
            const double radius = opening.width;
            painter.shape({{hinge, {hinge.x + side.x * radius, hinge.y + side.y * radius}}}, false, SheetFill::None,
                          SheetLine::Normal);
            std::vector<Vec2> arc;
            for (int step = 0; step <= kArcSteps; ++step) {
                const double angle = (std::numbers::pi / 2.0) * step / kArcSteps;
                const double c = std::cos(angle) * radius;
                const double s = std::sin(angle) * radius;
                arc.push_back({hinge.x + along.x * c + side.x * s, hinge.y + along.y * c + side.y * s});
            }
            painter.shape({arc}, false, SheetFill::None, SheetLine::Fine);
        } else if (opening.type == OpeningType::Window) {
            for (const double shift : {place.thickness / 6.0, -place.thickness / 6.0}) {
                std::vector<Vec2> line;
                for (std::size_t k = 0; k < place.centreLine.size(); ++k) {
                    const std::size_t a = k == 0 ? 0 : k - 1;
                    const std::size_t b = k == 0 ? 1 : k;
                    if (b >= place.centreLine.size()) break;
                    const Vec2 d{place.centreLine[b].x - place.centreLine[a].x, place.centreLine[b].y - place.centreLine[a].y};
                    const double len = std::max(std::hypot(d.x, d.y), 1e-9);
                    const Vec2 n = rightOf({d.x / len, d.y / len});
                    line.push_back({place.centreLine[k].x + n.x * shift, place.centreLine[k].y + n.y * shift});
                }
                if (line.size() >= 2) painter.shape({line}, false, SheetFill::None, SheetLine::Fine);
            }
        }
    }
}

// Draws each stair as its outline, its steps and an arrow along the walk line.
void drawStairs(Painter& painter, const FloorParts& parts)
{
    for (const StairLayout& layout : parts.stairs) {
        for (const StairStep& step : layout.steps) {
            if (step.outline.size() >= 3) painter.shape({step.outline}, true, SheetFill::None, SheetLine::Fine);
        }
        if (layout.footprint.size() >= 3) painter.shape({layout.footprint}, true, SheetFill::None, SheetLine::Normal);
        if (layout.walkLine.size() < 2) continue;
        painter.shape({layout.walkLine}, false, SheetFill::None, SheetLine::Fine);
        const Vec2 a = layout.walkLine[layout.walkLine.size() - 2];
        const Vec2 b = layout.walkLine.back();
        const double length = std::max(distance(a, b), 1e-9);
        const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
        const Vec2 n = rightOf(d);
        const double head = 0.25;
        painter.shape({{{b.x - d.x * head + n.x * head / 2, b.y - d.y * head + n.y * head / 2},
                        b,
                        {b.x - d.x * head - n.x * head / 2, b.y - d.y * head - n.y * head / 2}}},
                      false, SheetFill::None, SheetLine::Fine);
    }
}

// Writes each room's name and area, and its size when it is a plain rectangle, in the middle of the room.
void labelRooms(Painter& painter, PlanSheet& sheet, const FloorParts& parts)
{
    for (const FloorParts::Room& entry : parts.rooms) {
        if (!entry.shape.closed || entry.shape.floorArea.empty()) continue;
        SheetRoom room;
        room.id = entry.room->id;
        room.name = roomTypeName(entry.room->type);
        room.area = entry.shape.area;
        Box box;
        for (const std::vector<Vec2>& ring : entry.shape.floorArea) {
            if (signedArea(ring) <= 0.0) continue;
            for (const Vec2 p : ring) box.add(p);
        }
        if (!box.empty()) {
            room.width = box.maxX - box.minX;
            room.depth = box.maxY - box.minY;
        }
        const bool plain = room.width > 0.0 && room.depth > 0.0 && entry.shape.area >= 0.98 * room.width * room.depth;

        std::vector<std::pair<std::string, bool>> lines = {{room.name, true}, {squareMetres(room.area), false}};
        if (plain) {
            char buffer[48];
            std::snprintf(buffer, sizeof buffer, "%.2f \xC3\x97 %.2f m", room.width, room.depth);
            lines.push_back({buffer, false});
        }
        const double room_width_mm = room.width * painter.map.perMetre - 2.0;
        std::vector<std::pair<std::string, bool>> fitting;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const double size = i == 0 ? 3.4 : (i == 1 ? 2.8 : 2.4);
            if (i == 0 || sheetTextWidth(lines[i].first, size, lines[i].second) <= room_width_mm) fitting.push_back(lines[i]);
        }
        const Vec2 centre = painter.map(entry.shape.labelPoint);
        const double total = 3.8 * static_cast<double>(fitting.size());
        double y = centre.y - total / 2.0 + 3.0;
        for (std::size_t i = 0; i < fitting.size(); ++i) {
            const double size = i == 0 ? 3.4 : (i == 1 ? 2.8 : 2.4);
            painter.text({centre.x, y}, fitting[i].first, size, SheetAnchor::Middle, fitting[i].second);
            y += 3.8;
        }
        sheet.totalArea += room.area;
        sheet.rooms.push_back(std::move(room));
    }
}

// Draws a horizontal dimension: extension lines up from the object edge, the line with its slanted ends and
// the length above it. xa and xb and the edge are paper positions.
void horizontalDimension(Painter& painter, PlanSheet& sheet, double xa, double xb, double edgeY, double lineY, double length)
{
    painter.paper({{{xa, edgeY - 1.5}, {xa, lineY - 2.0}}}, false, SheetFill::None, SheetLine::Dimension);
    painter.paper({{{xb, edgeY - 1.5}, {xb, lineY - 2.0}}}, false, SheetFill::None, SheetLine::Dimension);
    painter.paper({{{xa, lineY}, {xb, lineY}}}, false, SheetFill::None, SheetLine::Dimension);
    for (const double x : {xa, xb}) painter.paper({{{x - 1.0, lineY + 1.0}, {x + 1.0, lineY - 1.0}}}, false, SheetFill::None, SheetLine::Dimension);
    const std::string label = metres(length);
    if (sheetTextWidth(label, 2.6, false) <= xb - xa + 1.0) {
        painter.text({(xa + xb) / 2.0, lineY - 1.2}, label, 2.6, SheetAnchor::Middle);
    }
    ++sheet.dimensionCount;
}

// Draws a vertical dimension to the left of the object, the same way. The length reads upward.
void verticalDimension(Painter& painter, PlanSheet& sheet, double ya, double yb, double edgeX, double lineX, double length)
{
    painter.paper({{{edgeX - 1.5, ya}, {lineX - 2.0, ya}}}, false, SheetFill::None, SheetLine::Dimension);
    painter.paper({{{edgeX - 1.5, yb}, {lineX - 2.0, yb}}}, false, SheetFill::None, SheetLine::Dimension);
    painter.paper({{{lineX, ya}, {lineX, yb}}}, false, SheetFill::None, SheetLine::Dimension);
    for (const double y : {ya, yb}) painter.paper({{{lineX - 1.0, y + 1.0}, {lineX + 1.0, y - 1.0}}}, false, SheetFill::None, SheetLine::Dimension);
    const std::string label = metres(length);
    if (sheetTextWidth(label, 2.6, false) <= yb - ya + 1.0) {
        painter.text({lineX - 1.2, (ya + yb) / 2.0}, label, 2.6, SheetAnchor::Middle, false, -90.0);
    }
    ++sheet.dimensionCount;
}

// The chain of dimensions along the top and the left of the drawing, and the overall ones outside them.
void drawDimensions(Painter& painter, PlanSheet& sheet, const Floor& floor, const FloorParts& parts)
{
    const Box& b = parts.box;
    const std::vector<PlanArea> footprint = floorFootprint(floor);
    const Vec2 topLeft = painter.map({b.minX, b.minY});
    const Vec2 bottomRight = painter.map({b.maxX, b.maxY});

    const std::vector<double> xs = stops(footprint, true);
    if (xs.size() >= 3 && xs.size() <= kMaxChainStops) {
        for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
            horizontalDimension(painter, sheet, painter.map({xs[i], 0}).x, painter.map({xs[i + 1], 0}).x, topLeft.y, topLeft.y - 8.0,
                                xs[i + 1] - xs[i]);
        }
    }
    horizontalDimension(painter, sheet, topLeft.x, bottomRight.x, topLeft.y, topLeft.y - 16.0, b.maxX - b.minX);

    const std::vector<double> ys = stops(footprint, false);
    if (ys.size() >= 3 && ys.size() <= kMaxChainStops) {
        for (std::size_t i = 0; i + 1 < ys.size(); ++i) {
            verticalDimension(painter, sheet, painter.map({0, ys[i]}).y, painter.map({0, ys[i + 1]}).y, topLeft.x, topLeft.x - 8.0,
                              ys[i + 1] - ys[i]);
        }
    }
    verticalDimension(painter, sheet, topLeft.y, bottomRight.y, topLeft.x, topLeft.x - 16.0, b.maxY - b.minY);
}

// How tall the title block is for this many rooms on a paper of this width.
double stripHeight(double paperWidth, std::size_t rooms)
{
    const std::size_t columns = static_cast<std::size_t>(std::max(1.0, std::floor((paperWidth - 2 * kMargin - kStripLeft) / kColumnWidth)));
    const std::size_t rows = (rooms + columns - 1) / columns;
    return std::max(30.0, 10.0 + static_cast<double>(rows) * kRowHeight);
}

// Draws the frame and the title block with the project, floor, scale and the list of rooms.
void drawTitleBlock(Painter& painter, PlanSheet& sheet, double strip)
{
    const double left = kMargin;
    const double right = sheet.width - kMargin;
    const double top = kMargin;
    const double bottom = sheet.height - kMargin;
    const double stripTop = bottom - strip;
    painter.paper({{{left, top}, {right, top}, {right, bottom}, {left, bottom}}}, true, SheetFill::None, SheetLine::Heavy);
    painter.paper({{{left, stripTop}, {right, stripTop}}}, false, SheetFill::None, SheetLine::Normal);
    painter.paper({{{left + kStripLeft, stripTop}, {left + kStripLeft, bottom}}}, false, SheetFill::None, SheetLine::Normal);

    const double nameSize = std::min(6.0, 6.0 * (kStripLeft - 8.0) / std::max(sheetTextWidth(sheet.projectName, 6.0, true), 1.0));
    painter.text({left + 4.0, stripTop + 9.0}, sheet.projectName, nameSize, SheetAnchor::Start, true);
    painter.text({left + 4.0, stripTop + 15.5}, sheet.floorName.empty() ? sheet.floor : sheet.floorName, 4.0, SheetAnchor::Start);
    char scale[48];
    std::snprintf(scale, sizeof scale, "Scale 1 : %d on %s", sheet.scale, sheet.paper == "a4" ? "A4" : "A3");
    painter.text({left + 4.0, stripTop + 21.5}, scale, 3.0, SheetAnchor::Start);
    painter.text({left + 4.0, stripTop + 26.5}, "Total area " + squareMetres(sheet.totalArea), 3.0, SheetAnchor::Start);

    const std::size_t columns = static_cast<std::size_t>(std::max(1.0, std::floor((sheet.width - 2 * kMargin - kStripLeft) / kColumnWidth)));
    const std::size_t rows = (sheet.rooms.size() + columns - 1) / std::max<std::size_t>(columns, 1);
    painter.text({left + kStripLeft + 4.0, stripTop + 6.0}, "Rooms", 3.2, SheetAnchor::Start, true);
    for (std::size_t i = 0; i < sheet.rooms.size(); ++i) {
        const std::size_t column = rows == 0 ? 0 : i / rows;
        const std::size_t row = rows == 0 ? 0 : i % rows;
        const double x = left + kStripLeft + 4.0 + static_cast<double>(column) * kColumnWidth;
        const double y = stripTop + 11.0 + static_cast<double>(row) * kRowHeight;
        const SheetRoom& room = sheet.rooms[i];
        painter.text({x, y}, room.name, 2.8, SheetAnchor::Start);
        painter.text({x + kColumnWidth - 8.0, y}, squareMetres(room.area), 2.8, SheetAnchor::End);
    }
}

// The smallest scale at which a drawing this size fits the space.
std::optional<int> fittingScale(double widthMetres, double heightMetres, double spaceX, double spaceY)
{
    for (const int scale : kScales) {
        if (widthMetres * 1000.0 / scale <= spaceX && heightMetres * 1000.0 / scale <= spaceY) return scale;
    }
    return std::nullopt;
}

}

// The fill colours: pale blue rooms, dark walls, white paper.
std::array<std::uint8_t, 3> sheetFillColour(SheetFill fill)
{
    switch (fill) {
    case SheetFill::Room: return {0xE4, 0xEC, 0xF4};
    case SheetFill::Wall: return {0x20, 0x2A, 0x36};
    case SheetFill::Paper:
    case SheetFill::None: break;
    }
    return {0xFF, 0xFF, 0xFF};
}

// The line colours: black for the frame and the drawing, grey for the fine marks and the dimensions.
std::array<std::uint8_t, 3> sheetLineColour(SheetLine line)
{
    switch (line) {
    case SheetLine::Fine: return {0x6B, 0x77, 0x85};
    case SheetLine::Dimension: return {0x30, 0x5C, 0x8C};
    case SheetLine::Heavy:
    case SheetLine::Normal:
    case SheetLine::None: break;
    }
    return {0x10, 0x16, 0x1E};
}

// The line widths in millimetres.
double sheetLineWidth(SheetLine line)
{
    switch (line) {
    case SheetLine::Heavy: return 0.5;
    case SheetLine::Normal: return 0.25;
    case SheetLine::Fine: return 0.13;
    case SheetLine::Dimension: return 0.15;
    case SheetLine::None: break;
    }
    return 0.0;
}

std::array<std::uint8_t, 3> sheetTextColour()
{
    return {0x10, 0x16, 0x1E};
}

// Adds up the Helvetica widths of the characters. A character outside ASCII counts as a typical letter.
double sheetTextWidth(std::string_view text, double size, bool bold)
{
    double total = 0.0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= 32 && c <= 126) {
            total += kWidths[c - 32];
        } else {
            total += 556;
            if (c >= 0xC0) {
                while (i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) ++i;
            }
        }
    }
    return total * size / 1000.0 * (bold ? 1.05 : 1.0);
}

// Works out the whole sheet of one floor.
PlanSheet makePlanSheet(const Project& project, const Id& floorId, const PlanSheetOptions& options)
{
    PlanSheet sheet;
    sheet.floor = floorId;
    sheet.projectName = project.settings.name;
    sheet.paper = options.paper;
    const PaperSize landscape = paperSize(options.paper);
    if (landscape.width <= 0.0) {
        sheet.status = fail(ErrorCode::InvalidValue, "The paper must be a4 or a3, not '" + options.paper + "'.");
        return sheet;
    }
    const Floor* floor = findFloor(project.plan, floorId);
    if (floor == nullptr) {
        sheet.status = fail(ErrorCode::NotFound, "The plan has no floor " + floorId + ".");
        return sheet;
    }
    sheet.floorName = floor->name;
    const FloorParts parts = collect(project.plan, *floor);
    if (parts.box.empty()) {
        sheet.status = fail(ErrorCode::InvalidValue, "Floor " + floorId + " has no walls to draw yet.");
        return sheet;
    }

    const double drawingWidth = parts.box.maxX - parts.box.minX;
    const double drawingHeight = parts.box.maxY - parts.box.minY;
    std::size_t roomCount = 0;
    for (const FloorParts::Room& entry : parts.rooms) roomCount += entry.shape.closed && !entry.shape.floorArea.empty() ? 1 : 0;

    struct Choice {
        double width = 0.0;
        double height = 0.0;
        double strip = 0.0;
        int scale = 0;
    };
    std::optional<Choice> best;
    for (const bool turned : {false, true}) {
        const double w = turned ? landscape.height : landscape.width;
        const double h = turned ? landscape.width : landscape.height;
        const double strip = stripHeight(w, roomCount);
        const double spaceX = w - 2 * kMargin - 2 * kDimSpace;
        const double spaceY = h - 2 * kMargin - strip - 2 * kDimSpace;
        if (spaceX <= 0.0 || spaceY <= 0.0) continue;
        const std::optional<int> scale = fittingScale(drawingWidth, drawingHeight, spaceX, spaceY);
        if (scale && (!best || *scale < best->scale)) best = Choice{w, h, strip, *scale};
    }
    if (!best) {
        sheet.status = fail(ErrorCode::InvalidValue, "Floor " + floorId + " is too large to fit one sheet of " + options.paper + " at 1:5000.");
        return sheet;
    }
    sheet.width = best->width;
    sheet.height = best->height;
    sheet.scale = best->scale;

    Mapping map;
    map.perMetre = 1000.0 / sheet.scale;
    map.minX = parts.box.minX;
    map.minY = parts.box.minY;
    const double spaceX = sheet.width - 2 * kMargin - 2 * kDimSpace;
    const double spaceY = sheet.height - 2 * kMargin - best->strip - 2 * kDimSpace;
    map.originX = kMargin + kDimSpace + (spaceX - drawingWidth * map.perMetre) / 2.0;
    map.originY = kMargin + kDimSpace + (spaceY - drawingHeight * map.perMetre) / 2.0;

    Painter painter(sheet, map);
    drawWalls(painter, parts);
    drawOpenings(painter, parts);
    drawStairs(painter, parts);
    labelRooms(painter, sheet, parts);
    if (options.dimensions) drawDimensions(painter, sheet, *floor, parts);
    drawTitleBlock(painter, sheet, best->strip);
    return sheet;
}

}
