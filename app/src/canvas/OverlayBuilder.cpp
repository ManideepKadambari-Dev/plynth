#include "OverlayBuilder.h"

#include "canvas/RailingPaint.h"
#include "canvas/SitePaint.h"
#include "tools/LightStripTool.h"

#include <plynth/core/Awnings.h>
#include <plynth/core/BayWindows.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Canopies.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/Columns.h>
#include <plynth/core/Decks.h>
#include <plynth/core/DisplayNames.h>
#include <plynth/core/DoubleHeight.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Items.h>
#include <plynth/core/LightFixtures.h>
#include <plynth/core/LightStrips.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/Pergolas.h>
#include <plynth/core/PlanView.h>
#include <plynth/core/Shells.h>
#include <plynth/core/SlatScreens.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/WallSlope.h>
#include <plynth/core/catalog/ItemAssets.h>
#include <plynth/core/catalog/AssetInfo.h>

#include <QObject>
#include <QPolygonF>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <limits>
#include <numbers>
#include <optional>

namespace plynth::app {

namespace {

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A closed outline in metres as a polygon in image pixels.
QPolygonF toPolygon(const std::vector<plynth::Vec2>& ring, double ppm)
{
    QPolygonF polygon;
    polygon.reserve(static_cast<qsizetype>(ring.size()));
    for (const plynth::Vec2& corner : ring)
        polygon << QPointF(corner.x * ppm, corner.y * ppm);
    return polygon;
}

// What an asset's own light data says about how to draw it on the plan.
struct LampInfo {
    bool lit = false;  // the asset carries at least one light
    bool rect = false; // its first light is a rect light
};

// Reads the lights of an asset from its info.json. The answer is kept until the file's write time changes, so
// drawing the plan reads each file once.
LampInfo assetLampInfo(const plynth::AssetCatalog* catalog, const std::string& assetId)
{
    if (catalog == nullptr || assetId.empty())
        return {};
    const std::optional<plynth::AssetRecord> record = catalog->asset(assetId);
    if (!record)
        return {};
    const std::filesystem::path file = record->folder / "info.json";
    std::error_code error;
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(file, error);
    if (error)
        return {};
    static std::mutex lock;
    static std::map<std::string, std::pair<std::filesystem::file_time_type, LampInfo>> known;
    const std::string key = file.string();
    const std::lock_guard<std::mutex> guard(lock);
    const auto found = known.find(key);
    if (found != known.end() && found->second.first == written)
        return found->second.second;
    LampInfo info;
    const plynth::AssetInfoRead read = plynth::readAssetInfo(file, record->id);
    if (read.status.ok() && !read.info.lights.empty()) {
        info.lit = true;
        info.rect = read.info.lights.front().type == "rect";
    }
    known[key] = {written, info};
    return info;
}

// Turns a light strip into the lines the canvas draws, with its tooltip and whether it has a problem.
OverlayLightStrip makeOverlayLightStrip(const plynth::Plan& plan, const plynth::Floor& floor,
                                        const plynth::LightStrip& strip, double ppm)
{
    OverlayLightStrip entry;
    entry.id = fromCore(strip.id);
    entry.step = strip.kind == plynth::LightStripKind::Step;
    entry.label = lightStripKindText(strip.kind);
    const QString problem = lightStripProblem(plan, floor, strip);
    if (entry.step) {
        const plynth::Stair* stair = strip.stair ? plynth::findStair(floor, *strip.stair) : nullptr;
        if (stair != nullptr) {
            const plynth::StairLayout layout = plynth::stairLayout(plan, floor, *stair);
            for (const plynth::StairStep& step : layout.steps)
                if (step.part == plynth::StairPart::Step)
                    if (const std::optional<plynth::StepNose> nose = plynth::stepNose(step.outline, layout.walkLine))
                        entry.pieces.append(QPolygonF({QPointF(nose->from.x * ppm, nose->from.y * ppm),
                                                       QPointF(nose->to.x * ppm, nose->to.y * ppm)}));
        }
        entry.tip = QObject::tr("%1 %2 on stair %3, %4 W per metre, %5 lm per metre")
                        .arg(lightStripKindText(strip.kind), entry.id,
                             strip.stair ? fromCore(*strip.stair) : QObject::tr("none"))
                        .arg(strip.power, 0, 'f', 1)
                        .arg(plynth::stripLumensPerMetre(strip.kind, strip.power), 0, 'f', 0);
    } else {
        QPolygonF line;
        for (const plynth::PlanXY& point : strip.points)
            line << QPointF(point.x * ppm, point.y * ppm);
        entry.points = line;
        if (line.size() >= 2)
            entry.pieces.append(line);
        entry.tip = QObject::tr("%1 %2, %3 m above the floor, %4 W per metre, %5 lm per metre")
                        .arg(lightStripKindText(strip.kind), entry.id)
                        .arg(strip.z, 0, 'f', 2)
                        .arg(strip.power, 0, 'f', 1)
                        .arg(plynth::stripLumensPerMetre(strip.kind, strip.power), 0, 'f', 0);
    }
    entry.problem = !problem.isEmpty();
    if (entry.problem)
        entry.tip += QLatin1Char('\n') + problem;
    return entry;
}

}

// The problem of a light strip in one sentence, or an empty text.
QString lightStripProblem(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::LightStrip& strip)
{
    const plynth::Status status = plynth::checkLightStrip(strip, floor);
    if (!status.ok())
        return fromCore(status.message);
    if (strip.kind == plynth::LightStripKind::Step && strip.stair)
        if (const plynth::Stair* stair = plynth::findStair(floor, *strip.stair))
            if (!plynth::stairLayout(plan, floor, *stair).status.ok())
                return QObject::tr("The stair cannot be built, so these step lights give no light.");
    return QString();
}

// Turns a stair layout into polygons in image pixels.
OverlayStair makeOverlayStair(const plynth::StairLayout& layout, double ppm)
{
    OverlayStair stair;
    stair.id = fromCore(layout.stair);
    for (const plynth::StairStep& step : layout.steps) {
        OverlayStairStep entry;
        entry.outline = toPolygon(step.outline, ppm);
        entry.part = step.part == plynth::StairPart::Step ? 0 : step.part == plynth::StairPart::Landing ? 1 : 2;
        stair.steps.append(entry);
    }
    stair.footprint = toPolygon(layout.footprint, ppm);
    stair.walkLine = toPolygon(layout.walkLine, ppm);
    stair.arrival = QPointF(layout.arrival.x * ppm, layout.arrival.y * ppm);
    if (!stair.walkLine.isEmpty())
        stair.origin = stair.walkLine.first();
    stair.ramp = plynth::isRampLayout(layout);
    stair.slope = rampSlopeText(layout);
    return stair;
}

// The rise of a ramp over its walk line, in percent with one decimal.
QString rampSlopeText(const plynth::StairLayout& layout)
{
    const std::optional<double> slope = plynth::rampSlope(layout);
    if (!slope)
        return QString();
    return QObject::tr("%1 %").arg(*slope * 100.0, 0, 'f', 1);
}

// Turns a roof section into the area, label and direction arrow the canvas draws, in image pixels.
OverlayRoof makeOverlayRoof(const plynth::RoofArea& roof, double ppm)
{
    OverlayRoof out;
    out.id = QStringLiteral("%1:%2").arg(fromCore(roof.floor)).arg(roof.index);
    out.area.setFillRule(Qt::OddEvenFill);
    out.area.addPolygon(toPolygon(roof.area.outline, ppm));
    out.area.closeSubpath();
    for (const std::vector<plynth::Vec2>& hole : roof.area.holes) {
        out.area.addPolygon(toPolygon(hole, ppm));
        out.area.closeSubpath();
    }
    out.labelPoint = QPointF(roof.labelPoint.x * ppm, roof.labelPoint.y * ppm);

    const plynth::RoofSettings& s = roof.settings;
    const plynth::RoofType* type = plynth::findRoofType(s.type);
    QString name = type != nullptr ? fromCore(std::string(type->name())) : fromCore(s.type);
    const QString pitch = QStringLiteral("%1°").arg(s.pitch, 0, 'f', s.pitch == std::floor(s.pitch) ? 0 : 1);
    if (type == nullptr)
        out.label = QObject::tr("%1 (unknown type)").arg(name);
    else if (type->usesParapet() && s.parapet > 0.0)
        out.label = QObject::tr("%1, parapet %2 m").arg(name).arg(s.parapet, 0, 'f', 2);
    else if (type->usesPitch())
        out.label = QStringLiteral("%1 %2").arg(name, pitch);
    else
        out.label = name;
    out.tip = QObject::tr("Roof section %1: %2. Click it to select it.").arg(out.id, out.label);
    // A sliver gets the hatch but no label, which would only cover the plan.
    if (plynth::planAreaSize(roof.area) < 0.25)
        out.label.clear();

    if (type == nullptr || !type->usesDirection())
        return out;
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const plynth::Vec2& p : roof.area.outline) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    plynth::Vec2 ridge{1.0, 0.0};
    if (s.direction) {
        const double r = *s.direction * std::numbers::pi / 180.0;
        ridge = {std::cos(r), std::sin(r)};
    } else if ((x1 - x0) < (y1 - y0)) {
        ridge = {0.0, 1.0};
    }
    const bool shed = s.type == plynth::kShedRoofId;
    plynth::Vec2 along = ridge;
    if (shed && !s.direction)
        along = std::fabs(ridge.x) >= std::fabs(ridge.y) ? plynth::Vec2{0.0, 1.0} : plynth::Vec2{1.0, 0.0};
    const double extent = std::fabs(along.x) * (x1 - x0) + std::fabs(along.y) * (y1 - y0);
    const double half = extent * 0.35 * ppm;
    const QPointF direction(along.x, along.y);
    out.arrow = true;
    out.ridge = !shed;
    out.arrowFrom = out.labelPoint - direction * half;
    out.arrowTo = out.labelPoint + direction * half;
    return out;
}

// Turns every canopy of the floor into its outline, label and tip in image pixels, with the posts that hold it up
// (canopyPosts) shown as its posts.
void addOverlayCanopies(OverlayData& overlay, const plynth::Floor& floor, double ppm)
{
    for (const plynth::Canopy& canopy : floor.canopies) {
        if (canopy.outline.size() < 3)
            continue;
        OverlayCanopy entry;
        entry.id = fromCore(canopy.id);
        std::vector<plynth::Vec2> ring;
        ring.reserve(canopy.outline.size());
        for (const plynth::PlanXY& corner : canopy.outline)
            ring.push_back(plynth::Vec2{corner.x, corner.y});
        const QPolygonF polygon = toPolygon(ring, ppm);
        entry.area.setFillRule(Qt::OddEvenFill);
        entry.area.addPolygon(polygon);
        entry.area.closeSubpath();
        entry.labelPoint = polygon.boundingRect().center();
        entry.label = QObject::tr("Canopy");
        const plynth::RoofType* type = plynth::findRoofType(canopy.roof.type);
        const QString roof = type != nullptr ? fromCore(std::string(type->name()))
                                             : QObject::tr("%1 (unknown type)").arg(fromCore(canopy.roof.type));
        entry.tip = QObject::tr("Canopy %1: %2 roof, underside %3 m above the floor. Click it to select it.")
                        .arg(entry.id, roof)
                        .arg(canopy.height, 0, 'f', 2);
        for (const plynth::Id& postId : plynth::canopyPosts(floor, canopy)) {
            const plynth::Item* found = plynth::findItem(floor, postId);
            if (found == nullptr)
                continue;
            const plynth::Item& item = *found;
            QPolygonF post;
            for (const plynth::Vec2& corner : plynth::itemFootprint(item).corners)
                post << QPointF(corner.x * ppm, corner.y * ppm);
            entry.posts.append(post);
        }
        overlay.canopies.append(entry);
    }
}

// Turns a column into the outline of its foot in image pixels.
static OverlayColumn makeOverlayColumn(const plynth::Column& column, double ppm)
{
    OverlayColumn out;
    out.id = fromCore(column.id);
    out.centre = QPointF(column.x * ppm, column.y * ppm);
    const plynth::ColumnShape* shape = plynth::findColumnShape(column.shape);
    if (shape == nullptr) {
        out.problem = true;
        out.tip = QObject::tr("Column %1. Its shape %2 is not known, so it is left out of the build.")
                      .arg(out.id, fromCore(column.shape));
        return out;
    }
    const double turn = column.rotation * std::numbers::pi / 180.0;
    const double c = std::cos(turn);
    const double s = std::sin(turn);
    std::vector<plynth::Vec2> ring;
    for (const plynth::Vec2& p : shape->section(column.width, column.topWidth.value_or(shape->defaultTopWidth(column.width)), 0.0))
        ring.push_back({column.x + p.x * c - p.y * s, column.y + p.x * s + p.y * c});
    out.outline = toPolygon(ring, ppm);
    out.tip = QObject::tr("Column %1: %2, %3 m wide. Click it to select it.")
                  .arg(out.id, fromCore(std::string(shape->name())))
                  .arg(column.width, 0, 'f', 2);
    return out;
}

// Turns an awning into its footprint in image pixels.
OverlayAwning makeOverlayAwning(const plynth::Floor& floor, const plynth::Awning& awning, double ppm)
{
    OverlayAwning out;
    out.id = fromCore(awning.id);
    const plynth::Wall* wall = plynth::findWall(floor, awning.wall);
    const plynth::WallCurve curve = wall ? plynth::wallCurve(floor, *wall) : plynth::WallCurve{};
    if (!wall || !curve.valid || !(curve.length > 0.0)) {
        out.problem = true;
        out.tip = QObject::tr("Awning %1. Its wall %2 is gone, so it is left out of the build.").arg(out.id, fromCore(awning.wall));
        return out;
    }
    const plynth::Status valid = plynth::checkAwning(awning);
    const plynth::AwningRange range = plynth::awningRange(awning, curve.length);
    const double side = awning.side == plynth::WallSide::Right ? 1.0 : -1.0;
    const double back = wall->thickness / 2.0;
    const double front = back + awning.projection;
    const auto place = [&](double u, double w) {
        const double at = std::clamp(u, 0.0, curve.length);
        const plynth::Vec2 base = plynth::pointAlong(curve, at);
        const plynth::Vec2 away = plynth::rightOf(plynth::tangentAlong(curve, at));
        return plynth::Vec2{base.x + away.x * side * w, base.y + away.y * side * w};
    };
    if (!range.empty()) {
        const int count = curve.curved ? plynth::arcSegmentCount(curve.radius, std::fabs(curve.sweep) * (range.to - range.from) / curve.length) : 1;
        std::vector<plynth::Vec2> ring;
        for (int k = 0; k <= count; ++k)
            ring.push_back(place(range.from + (range.to - range.from) * k / count, back));
        for (int k = count; k >= 0; --k)
            ring.push_back(place(range.from + (range.to - range.from) * k / count, front));
        out.area = toPolygon(ring, ppm);
    }
    QStringList sentences{QObject::tr("Awning %1, %2 m out, %3 m high")
                              .arg(out.id)
                              .arg(awning.projection, 0, 'f', 2)
                              .arg(awning.height, 0, 'f', 2)};
    if (!valid.ok()) {
        out.problem = true;
        sentences << fromCore(valid.message);
    }
    if (range.cut) {
        out.problem = true;
        sentences << (range.empty() ? QObject::tr("There is no room on the wall, so it is left out of the build.")
                                    : QObject::tr("It reaches past the wall and is cut to fit."));
    }
    out.tip = sentences.join(QLatin1Char('\n'));
    return out;
}

// Turns a band or cornice into lines along the outside faces of its walls in image pixels.
OverlayBand makeOverlayBand(const plynth::Floor& floor, const plynth::FacadeBand& band, double ppm)
{
    OverlayBand out;
    out.id = fromCore(band.id);
    out.cornice = band.kind == plynth::BandKind::Cornice;
    for (const plynth::Wall& wall : floor.walls) {
        if (!band.walls.empty() && std::find(band.walls.begin(), band.walls.end(), wall.id) == band.walls.end())
            continue;
        const plynth::WallCurve curve = plynth::wallCurve(floor, wall);
        if (!curve.valid || !(curve.length > 0.0))
            continue;
        const double away = wall.thickness / 2.0 + 0.04;
        const plynth::Vec2 mid = plynth::pointAlong(curve, curve.length / 2.0);
        const plynth::Vec2 midRight = plynth::rightOf(plynth::tangentAlong(curve, curve.length / 2.0));
        for (const double side : {1.0, -1.0}) {
            const plynth::Vec2 probe{mid.x + midRight.x * side * (away + 0.06), mid.y + midRight.y * side * (away + 0.06)};
            if (!plynth::roomAt(floor, probe).empty())
                continue;
            const int steps = curve.curved ? std::max(2, static_cast<int>(std::ceil(std::fabs(curve.sweep) / 0.1))) : 1;
            QPolygonF line;
            for (int k = 0; k <= steps; ++k) {
                const double at = curve.length * k / steps;
                const plynth::Vec2 base = plynth::pointAlong(curve, at);
                const plynth::Vec2 normal = plynth::rightOf(plynth::tangentAlong(curve, at));
                line << QPointF((base.x + normal.x * side * away) * ppm, (base.y + normal.y * side * away) * ppm);
            }
            out.lines.append(line);
        }
    }
    return out;
}

// Turns a slat screen into the footprints of its slats in image pixels.
OverlaySlatScreen makeOverlaySlatScreen(const plynth::Floor& floor, const plynth::SlatScreen& screen, double ppm)
{
    OverlaySlatScreen out;
    out.id = fromCore(screen.id);
    const plynth::Wall* wall = plynth::findWall(floor, screen.wall);
    const plynth::WallCurve curve = wall ? plynth::wallCurve(floor, *wall) : plynth::WallCurve{};
    if (!wall || !curve.valid || !(curve.length > 0.0)) {
        out.problem = true;
        out.tip = QObject::tr("Slat screen %1. Its wall %2 is gone, so it is left out of the build.")
                      .arg(out.id, fromCore(screen.wall));
        return out;
    }
    const plynth::Status valid = plynth::checkSlatScreen(screen);
    const plynth::SlatLayout layout = plynth::layoutSlats(screen, curve.length, plynth::wallHeight(floor, *wall));
    const bool horizontal = screen.direction == "horizontal";
    const double side = screen.side == plynth::WallSide::Right ? 1.0 : -1.0;
    const double back = wall->thickness / 2.0 + screen.offset;
    const double front = back + screen.slatDepth;
    const auto place = [&](double u, double w) {
        const double at = std::clamp(u, 0.0, curve.length);
        const plynth::Vec2 base = plynth::pointAlong(curve, at);
        const plynth::Vec2 away = plynth::rightOf(plynth::tangentAlong(curve, at));
        return plynth::Vec2{base.x + away.x * side * w, base.y + away.y * side * w};
    };
    const auto strip = [&](double from, double to) {
        const int count =
            curve.curved ? plynth::arcSegmentCount(curve.radius, std::fabs(curve.sweep) * (to - from) / curve.length) : 1;
        std::vector<plynth::Vec2> ring;
        for (int k = 0; k <= count; ++k)
            ring.push_back(place(from + (to - from) * k / count, back));
        for (int k = count; k >= 0; --k)
            ring.push_back(place(from + (to - from) * k / count, front));
        return toPolygon(ring, ppm);
    };
    if (!layout.slats.empty()) {
        if (horizontal) {
            out.slats.append(strip(layout.from, layout.to));
        } else {
            for (const plynth::SlatLayout::Slat& slat : layout.slats)
                out.slats.append(strip(slat.low, slat.high));
        }
        out.area = horizontal ? strip(layout.from, layout.to) : strip(layout.slats.front().low, layout.slats.back().high);
    }
    QStringList sentences{QObject::tr("Slat screen %1, %2 slats, %3 m wide, %4 m apart")
                              .arg(out.id)
                              .arg(layout.slats.size())
                              .arg(screen.slatWidth, 0, 'f', 3)
                              .arg(screen.gap, 0, 'f', 3)};
    if (!valid.ok()) {
        out.problem = true;
        sentences << fromCore(valid.message);
    }
    if (layout.tooMany || layout.cut) {
        out.problem = true;
        sentences << (layout.tooMany ? QObject::tr("It would need too many slats, so it is left out of the build.")
                      : layout.slats.empty() ? QObject::tr("There is no room for a slat, so it is left out of the build.")
                                             : QObject::tr("It reaches past the wall and is cut to fit."));
    }
    out.tip = sentences.join(QLatin1Char('\n'));
    return out;
}

// Turns a decal into its footprint in image pixels.
OverlayDecal makeOverlayDecal(const plynth::Floor& floor, const plynth::Decal& decal, double ppm)
{
    OverlayDecal out;
    out.id = fromCore(decal.id);
    out.wall = decal.surface == plynth::DecalSurface::Wall;
    out.ceiling = decal.surface == plynth::DecalSurface::Ceiling;
    const auto rectangle = [&](plynth::Vec2 centre, plynth::Vec2 along, plynth::Vec2 across, double length, double depth) {
        std::vector<plynth::Vec2> ring;
        for (const auto& [a, b] : {std::pair{-1.0, -1.0}, std::pair{1.0, -1.0}, std::pair{1.0, 1.0}, std::pair{-1.0, 1.0}})
            ring.push_back({centre.x + along.x * a * length / 2.0 + across.x * b * depth / 2.0,
                            centre.y + along.y * a * length / 2.0 + across.y * b * depth / 2.0});
        return toPolygon(ring, ppm);
    };
    if (out.wall) {
        const plynth::Wall* wall = decal.wall ? plynth::findWall(floor, *decal.wall) : nullptr;
        const plynth::WallCurve curve = wall ? plynth::wallCurve(floor, *wall) : plynth::WallCurve{};
        if (!wall || !curve.valid) {
            out.problem = true;
            out.shape = rectangle({decal.x, decal.y}, {1.0, 0.0}, {0.0, 1.0}, 0.2, 0.2);
            return out;
        }
        const plynth::CurveProjection hit = plynth::projectOntoCurve({decal.x, decal.y}, curve);
        const plynth::Vec2 tangent = plynth::tangentAlong(curve, hit.offset);
        plynth::Vec2 away = plynth::rightOf(tangent);
        if (decal.side == plynth::WallSide::Left)
            away = {-away.x, -away.y};
        const double reach = wall->thickness / 2.0 + 0.03;
        out.shape = rectangle({hit.position.x + away.x * reach, hit.position.y + away.y * reach}, tangent, away, decal.width, 0.06);
        return out;
    }
    const double angle = decal.rotation * std::numbers::pi / 180.0;
    const plynth::Vec2 along{std::cos(angle), -std::sin(angle)};
    const plynth::Vec2 across{std::sin(angle), std::cos(angle)};
    out.shape = rectangle({decal.x, decal.y}, along, across, decal.width, decal.height);
    return out;
}

// Turns a shell into its foot outline, centre and opening marks in image pixels, with a tooltip of what core finds wrong.
OverlayShell makeOverlayShell(const plynth::Floor& floor, const plynth::Shell& shell, double ppm)
{
    OverlayShell out;
    out.id = fromCore(shell.id);
    std::vector<plynth::Vec2> ring;
    for (const plynth::PlanXY& p : shell.outline)
        ring.push_back(plynth::Vec2{p.x, p.y});
    out.outline = toPolygon(ring, ppm);
    const plynth::Vec2 centre = plynth::shellCentre(ring);
    out.centre = QPointF(centre.x * ppm, centre.y * ppm);
    const plynth::ShellCheck check = plynth::checkShellBuild(shell, floor.id);
    const double radians = std::numbers::pi / 180.0;
    for (const plynth::ShellOpening& opening : shell.openings) {
        const double angle = opening.angle * radians;
        const double r = plynth::shellRadius(ring, centre, angle);
        if (!(r > 0.0))
            continue;
        const double half = std::clamp(opening.width / 2.0 / r, 0.0, std::numbers::pi / 2.0 - 0.01);
        const auto onOutline = [&](double at) {
            const double reach = plynth::shellRadius(ring, centre, at);
            return QPointF((centre.x + std::cos(at) * reach) * ppm, (centre.y + std::sin(at) * reach) * ppm);
        };
        OverlayShellOpening mark;
        mark.id = fromCore(opening.id);
        mark.kind = opening.type == plynth::OpeningType::Door ? 0 : opening.type == plynth::OpeningType::Window ? 1 : 2;
        mark.span = QLineF(onOutline(angle - half), onOutline(angle + half));
        mark.inward = QPointF(-std::cos(angle), -std::sin(angle));
        mark.leftOut = check.leftOut.count(opening.id) > 0;
        out.openings.append(mark);
    }
    double xMin = 0.0;
    double xMax = 0.0;
    if (!ring.empty()) {
        xMin = xMax = ring.front().x;
        for (const plynth::Vec2& p : ring) {
            xMin = std::min(xMin, p.x);
            xMax = std::max(xMax, p.x);
        }
    }
    const plynth::ShellType* type = plynth::findShellType(shell.type);
    QStringList sentences{QObject::tr("Shell %1, %2, about %3 m across, rise %4 m")
                              .arg(out.id, type ? fromCore(std::string(type->name())) : fromCore(shell.type))
                              .arg(xMax - xMin, 0, 'f', 2)
                              .arg(shell.rise, 0, 'f', 2)};
    for (const plynth::BuildProblem& problem : check.problems) {
        out.problem = true;
        sentences << fromCore(problem.message);
    }
    out.tip = sentences.join(QLatin1Char('\n'));
    return out;
}

// Turns a pergola into its outline, posts and rafter lines in image pixels.
OverlayPergola makeOverlayPergola(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::Pergola& pergola,
                                  double ppm)
{
    OverlayPergola out;
    out.id = fromCore(pergola.id);
    for (const plynth::PlanXY& p : pergola.outline)
        out.outline << QPointF(p.x * ppm, p.y * ppm);
    const plynth::Status valid = plynth::checkPergola(pergola, floor);
    if (valid.ok()) {
        for (const plynth::Column& post : plynth::pergolaPosts(plan, floor, pergola))
            out.posts << QPointF(post.x * ppm, post.y * ppm);
        for (const plynth::PergolaLine& line : plynth::pergolaRafters(pergola))
            out.rafters << QLineF(line.from.x * ppm, line.from.y * ppm, line.to.x * ppm, line.to.y * ppm);
    }
    QStringList sentences{QObject::tr("Pergola %1, %2 posts, rafters %3 m apart")
                              .arg(out.id)
                              .arg(out.posts.size())
                              .arg(pergola.rafterSpacing, 0, 'f', 2)};
    if (!valid.ok()) {
        out.problem = true;
        sentences << fromCore(valid.message);
    }
    out.tip = sentences.join(QLatin1Char('\n'));
    return out;
}

// Turns a dormer into its cut, front and tip in image pixels. The placement is in world X and Y, so worldToPlan
// turns it back into plan x and y.
OverlayDormer makeOverlayDormer(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::Dormer& dormer,
                                const std::vector<double>& levels, double ppm)
{
    OverlayDormer out;
    out.id = fromCore(dormer.id);
    out.front = QPointF(dormer.x * ppm, dormer.y * ppm);
    out.width = dormer.width * ppm;
    out.shed = dormer.type == plynth::kShedRoofId;
    QStringList sentences;
    const plynth::Status values = plynth::checkDormer(dormer);
    if (!values.ok()) {
        sentences << fromCore(values.message);
    } else {
        const plynth::DormerPlacement placement = plynth::dormerPlacement(plan, floor, dormer, levels);
        for (const plynth::Vec2& corner : placement.footprint) {
            const plynth::Vec2 at = plynth::worldToPlan(corner);
            out.footprint << QPointF(at.x * ppm, at.y * ppm);
        }
        if (!placement.footprint.empty()) {
            const plynth::Vec2 facing = plynth::worldToPlan(placement.facing);
            out.facing = QPointF(facing.x, facing.y);
        }
        if (!placement.status.ok())
            sentences << fromCore(placement.status.message);
    }
    out.problem = !sentences.isEmpty();
    const QString kind = dormer.type == plynth::kGableRoofId ? QObject::tr("Gable dormer")
                         : out.shed                          ? QObject::tr("Shed dormer")
                                                             : QObject::tr("Dormer");
    out.label = kind;
    out.tip = out.id.isEmpty() ? kind : QObject::tr("%1 %2").arg(kind, out.id);
    out.tip += QObject::tr(", %1 m wide").arg(dormer.width, 0, 'f', 2);
    if (out.problem)
        out.tip += QLatin1Char('\n') + sentences.join(QLatin1Char('\n'));
    return out;
}

// The blank sheet of a plan without an image in scene units, from core's blankSheetBox.
QRectF blankSheetRect(const plynth::Plan& plan, double ppm)
{
    const plynth::PlanBox box = plynth::blankSheetBox(plan);
    return QRectF(QPointF(box.minX * ppm, box.minY * ppm), QPointF(box.maxX * ppm, box.maxY * ppm));
}

// Gives the canvas the points, walls and rooms of the first floor.
OverlayData buildOverlay(const plynth::Plan& plan, const plynth::AssetCatalog* catalog,
                         const plynth::GeneratorLibrary* generators, const std::optional<plynth::AddonCache>* addons)
{
    if (plan.floors.empty())
        return OverlayData();
    return buildOverlay(plan, plan.floors.front().id, catalog, generators, addons);
}

// Gives the canvas the points, walls and rooms of one floor, and the faint walls of the floor below.
OverlayData buildOverlay(const plynth::Plan& plan, const std::string& floorId, const plynth::AssetCatalog* catalog,
                         const plynth::GeneratorLibrary* generators, const std::optional<plynth::AddonCache>* addons)
{
    OverlayData overlay;
    const plynth::Floor* shown = plynth::findFloor(plan, floorId);
    const std::optional<double> viewScale = plynth::viewPixelsPerMetre(plan);
    if (!viewScale.has_value() || shown == nullptr)
        return overlay;
    const double ppm = *viewScale;
    const plynth::Floor& floor = *shown;
    if (!floor.image.has_value()) {
        overlay.blankSheet = true;
        overlay.blankSheetRect = blankSheetRect(plan, ppm);
        overlay.blankGridStep = ppm;
    }
    overlay.imageOffset = QPointF(floor.imageOffset.x * ppm, floor.imageOffset.y * ppm);

    if (const plynth::Floor* below = plynth::floorBelow(plan, floorId)) {
        overlay.below.setFillRule(Qt::WindingFill);
        for (const plynth::Wall& wall : below->walls)
            for (const std::vector<plynth::Vec2>& ring : plynth::wallOutline(*below, wall)) {
                overlay.below.addPolygon(toPolygon(ring, ppm));
                overlay.below.closeSubpath();
            }
    }

    const std::vector<plynth::StairProblem> stairProblems = plynth::stairProblems(plan, floor);
    for (const plynth::Stair& stair : floor.stairs) {
        const plynth::StairLayout layout = plynth::stairLayout(plan, floor, stair);
        if (!layout.status.ok())
            continue;
        OverlayStair entry = makeOverlayStair(layout, ppm);
        if (stair.asset) {
            const std::optional<plynth::AssetRecord> record = catalog ? catalog->asset(stair.asset->id) : std::nullopt;
            entry.asset = fromCore(record ? record->name : stair.asset->id);
        }
        QStringList sentences;
        for (const plynth::StairProblem& problem : stairProblems)
            if (problem.stair == stair.id) {
                entry.problem = true;
                sentences << fromCore(problem.message);
            }
        if (stair.rise)
            sentences.prepend(QObject::tr("Outside steps %1, %2 m up").arg(entry.id).arg(layout.rise, 0, 'f', 2));
        entry.tip = sentences.join(QLatin1Char('\n'));
        overlay.stairs.append(entry);
    }
    for (const plynth::StairLayout& layout : plynth::stairsArrivingAt(plan, floorId)) {
        OverlayStair entry = makeOverlayStair(layout, ppm);
        const plynth::Floor* from = plynth::findFloor(plan, layout.fromFloor);
        entry.from = fromCore(from != nullptr ? from->name : layout.fromFloor);
        overlay.arriving.append(entry);
    }

    for (const plynth::RoofArea& roof : plynth::roofAreasOf(plan, floorId))
        overlay.roofs.append(makeOverlayRoof(roof, ppm));

    addOverlayCanopies(overlay, floor, ppm);

    if (const std::optional<std::size_t> index = plynth::floorIndex(plan, floorId)) {
        overlay.overhang.setFillRule(Qt::OddEvenFill);
        for (const plynth::PlanArea& area : plynth::overhangArea(plan, *index)) {
            overlay.overhang.addPolygon(toPolygon(area.outline, ppm));
            overlay.overhang.closeSubpath();
            for (const std::vector<plynth::Vec2>& hole : area.holes) {
                overlay.overhang.addPolygon(toPolygon(hole, ppm));
                overlay.overhang.closeSubpath();
            }
        }
        if (const plynth::Floor* above = plynth::floorAbove(plan, floorId))
            overlay.overhangTip = QObject::tr("%1 reaches past this floor here. The build closes its underside with a soffit.")
                                      .arg(fromCore(plynth::floorDisplayName(plan, *above)));
    }

    // The openings double height rooms below make in this floor.
    {
        const bool anyTall = std::any_of(plan.floors.begin(), plan.floors.end(), [](const plynth::Floor& f) {
            return std::any_of(f.rooms.begin(), f.rooms.end(), [](const plynth::Room& r) { return r.ceilingHeight.has_value(); });
        });
        if (anyTall) {
            overlay.gallery.setFillRule(Qt::OddEvenFill);
            QStringList rooms;
            for (const plynth::DoubleHeightRoom& d : plynth::doubleHeightRooms(plan)) {
                if (d.upperFloor != floorId)
                    continue;
                std::vector<plynth::Vec2> ring;
                for (const plynth::PlanXY& p : d.opening.outline)
                    ring.push_back({p.x, p.y});
                overlay.gallery.addPolygon(toPolygon(ring, ppm));
                overlay.gallery.closeSubpath();
                rooms << fromCore(d.room);
            }
            if (!rooms.isEmpty())
                overlay.galleryTip = QObject::tr("Open to the double height room %1 below. The floor is cut away here.")
                                         .arg(rooms.join(QStringLiteral(", ")));
        }
    }

    for (const plynth::LightMarker& light : floor.lights) {
        OverlayLight entry;
        entry.id = fromCore(light.id);
        entry.position = QPointF(light.x * ppm, light.y * ppm);
        entry.kind = light.kind == plynth::LightKind::Wall ? 1 : light.kind == plynth::LightKind::Standing ? 2 : 0;
        if (light.fixture)
            if (const plynth::LightFixtureType* type = plynth::findLightFixture(*light.fixture)) {
                entry.kind = type->mount() == plynth::FixtureMount::Wall       ? 1
                             : type->mount() == plynth::FixtureMount::Standing ? 2
                                                                               : 0;
                entry.rect = type->lightType() == "rect";
            }
        plynth::Item turned;
        turned.rotation = light.rotation;
        const plynth::Vec2 facing = plynth::itemFront(turned);
        entry.facing = QPointF(facing.x, facing.y);
        const QString kind = entry.kind == 1 ? QObject::tr("Wall light")
                             : entry.kind == 2 ? QObject::tr("Standing lamp")
                                               : QObject::tr("Ceiling light");
        entry.tip = QObject::tr("%1 %2, %3 m above the floor").arg(kind, entry.id).arg(light.z, 0, 'f', 2);
        overlay.lights.append(entry);
    }
    for (const plynth::LightStrip& strip : floor.lightStrips) {
        OverlayLightStrip entry = makeOverlayLightStrip(plan, floor, strip, ppm);
        if (!entry.pieces.isEmpty() || entry.problem)
            overlay.lightStrips.append(entry);
    }

    for (const plynth::Deck& deck : floor.decks) {
        if (deck.outline.size() < 3)
            continue;
        OverlayDeck entry;
        entry.id = fromCore(deck.id);
        entry.label = QObject::tr("Deck");
        QPointF sum;
        double longest = -1.0;
        for (std::size_t i = 0; i < deck.outline.size(); ++i) {
            const plynth::PlanXY& a = deck.outline[i];
            const plynth::PlanXY& b = deck.outline[(i + 1) % deck.outline.size()];
            entry.outline << QPointF(a.x * ppm, a.y * ppm);
            sum += QPointF(a.x * ppm, a.y * ppm);
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            if (length > longest && length > 1e-9) {
                longest = length;
                entry.boards = QPointF((b.x - a.x) / length, (b.y - a.y) / length);
            }
        }
        // The label goes at the average of the corners, or on the first corner when that falls outside.
        entry.labelPoint = sum / static_cast<double>(deck.outline.size());
        if (!entry.outline.containsPoint(entry.labelPoint, Qt::OddEvenFill))
            entry.labelPoint = entry.outline.first();
        QStringList sentences{QObject::tr("Deck %1, top %2 m above the floor").arg(entry.id).arg(deck.top, 0, 'f', 2)};
        const plynth::Status valid = plynth::checkDeck(deck);
        if (!valid.ok()) {
            entry.problem = true;
            sentences << fromCore(valid.message);
        }
        entry.tip = sentences.join(QLatin1Char('\n'));
        overlay.decks.append(entry);
    }
    const std::optional<std::size_t> shownIndex = plynth::floorIndex(plan, floor.id);
    for (const plynth::StairCore& core : plan.stairCores) {
        const auto range = plynth::stairCoreRange(plan, core);
        if (!range || !shownIndex || *shownIndex < range->first || *shownIndex > range->second || core.outline.size() < 3)
            continue;
        OverlayStairCore entry;
        entry.id = fromCore(core.id);
        entry.label = QObject::tr("Stairs");
        for (const plynth::PlanXY& p : core.outline)
            entry.outline << QPointF(p.x * ppm, p.y * ppm);
        entry.doorEdge = core.doorEdge;
        overlay.stairCores.append(entry);
    }
    for (const plynth::Railing& railing : floor.railings)
        overlay.railings.append(makeOverlayRailing(floor, railing, ppm));
    for (const plynth::SlatScreen& screen : floor.slatScreens)
        overlay.slatScreens.append(makeOverlaySlatScreen(floor, screen, ppm));
    for (const plynth::Decal& decal : floor.decals)
        overlay.decals.append(makeOverlayDecal(floor, decal, ppm));
    for (const plynth::Shell& shell : floor.shells)
        overlay.shells.append(makeOverlayShell(floor, shell, ppm));
    for (const plynth::Pergola& pergola : floor.pergolas)
        overlay.pergolas.append(makeOverlayPergola(plan, floor, pergola, ppm));
    for (const plynth::Column& column : floor.columns)
        overlay.columns.append(makeOverlayColumn(column, ppm));
    for (const plynth::Awning& awning : floor.awnings)
        overlay.awnings.append(makeOverlayAwning(floor, awning, ppm));
    for (const plynth::FacadeBand& band : floor.bands)
        overlay.bands.append(makeOverlayBand(floor, band, ppm));
    for (const plynth::BayWindow& bay : floor.bayWindows)
        overlay.bayWindows.append(makeOverlayBayWindow(plan, floor, bay, ppm));

    if (!floor.dormers.empty()) {
        const std::vector<double> levels = plynth::floorElevations(plan);
        for (const plynth::Dormer& dormer : floor.dormers)
            overlay.dormers.append(makeOverlayDormer(plan, floor, dormer, levels, ppm));
    }
    addOverlaySite(overlay, plan, floor, ppm);

    for (const plynth::Point& point : floor.points)
        overlay.points.append({fromCore(point.id), QPointF(point.x * ppm, point.y * ppm)});

    std::vector<plynth::WallSolid> slopedSolids;
    if (plynth::floorHasSlopedWalls(floor))
        slopedSolids = plynth::wallSolids(floor);
    for (const plynth::Wall& wall : floor.walls) {
        OverlayWall entry;
        entry.id = fromCore(wall.id);
        entry.band.setFillRule(Qt::WindingFill);
        for (const std::vector<plynth::Vec2>& ring : plynth::wallBand(floor, wall)) {
            entry.band.addPolygon(toPolygon(ring, ppm));
            entry.band.closeSubpath();
        }
        entry.outline.setFillRule(Qt::WindingFill);
        for (const std::vector<plynth::Vec2>& ring : plynth::wallOutline(floor, wall)) {
            entry.outline.addPolygon(toPolygon(ring, ppm));
            entry.outline.closeSubpath();
        }
        if (!slopedSolids.empty() && plynth::wallSlope(wall).sloped()) {
            const double height = plynth::wallHeight(floor, wall);
            for (const std::vector<plynth::Vec2>& ring : plynth::wallOutline(floor, wall)) {
                std::vector<plynth::Vec2> top;
                for (const plynth::Vec2& p : ring) {
                    const plynth::Vec2 s = plynth::slopeAt(slopedSolids, plynth::planToWorld(p));
                    top.push_back({p.x + s.x * height, p.y - s.y * height});
                }
                entry.top.addPolygon(toPolygon(top, ppm));
                entry.top.closeSubpath();
            }
        }
        if (!entry.band.isEmpty())
            overlay.walls.append(entry);
    }

    addOverlayOpenings(overlay, floor, ppm);

    for (const plynth::Room& room : floor.rooms) {
        const plynth::RoomShape shape = plynth::roomShape(floor, room);
        if (!shape.closed || shape.floorArea.empty())
            continue;
        OverlayRoom entry;
        entry.id = fromCore(room.id);
        entry.floor.setFillRule(Qt::OddEvenFill);
        for (const std::vector<plynth::Vec2>& ring : shape.floorArea) {
            entry.floor.addPolygon(toPolygon(ring, ppm));
            entry.floor.closeSubpath();
        }
        entry.label = QPointF(shape.labelPoint.x * ppm, shape.labelPoint.y * ppm);
        entry.name = fromCore(plynth::roomDisplayName(floor, room));
        entry.area = QStringLiteral("%1 m²").arg(shape.area, 0, 'f', 2);
        // The level badge: a room that stands above or below its floor's level says by how much.
        if (room.levelOffset != 0.0)
            entry.area += QStringLiteral(", level %1%2 m").arg(room.levelOffset > 0.0 ? QStringLiteral("+") : QString()).arg(room.levelOffset, 0, 'f', 2);
        overlay.rooms.append(entry);
    }

    plynth::AssetLookup lookup;
    plynth::AssetMountLookup mountLookup;
    if (catalog != nullptr) {
        lookup = plynth::assetLookupFor(*catalog);
        mountLookup = plynth::assetMountLookupFor(*catalog);
    }
    plynth::GeneratorItemLookup generatorLookup;
    if (generators != nullptr) {
        static const std::optional<plynth::AddonCache> noCache;
        generatorLookup = plynth::generatorItemLookupFor(*generators, addons != nullptr ? *addons : noCache);
    }
    const std::vector<plynth::ItemProblem> problems = plynth::itemProblems(floor, lookup, generatorLookup, mountLookup);
    for (const plynth::Item& item : floor.items) {
        OverlayItem entry;
        entry.id = fromCore(item.id);
        const plynth::ItemFootprint footprint = plynth::itemFootprint(item);
        for (const plynth::Vec2& corner : footprint.corners)
            entry.footprint << QPointF(corner.x * ppm, corner.y * ppm);
        entry.front = QPointF(footprint.front.x, footprint.front.y);
        for (const plynth::Vec2& corner : plynth::itemTiltedOutline(item))
            entry.outline << QPointF(corner.x * ppm, corner.y * ppm);
        entry.wall = item.wall.has_value();
        entry.label = fromCore(plynth::assetDisplayName(catalog, item.asset));
        if (item.generator.has_value()) {
            entry.label = fromCore(plynth::wordsFromId(item.generator->name));
            if (generators != nullptr)
                if (const plynth::GeneratorInfo* info = generators->find(item.generator->name))
                    entry.label = fromCore(info->name);
        } else if (catalog != nullptr) {
            if (const std::optional<plynth::AssetRecord> record = catalog->asset(item.asset))
                entry.label = fromCore(record->name);
        }
        QStringList sentences;
        for (const plynth::ItemProblem& problem : problems) {
            if (problem.item != item.id)
                continue;
            entry.problem = true;
            sentences << fromCore(problem.message);
            if (problem.kind == plynth::ItemProblemKind::GeneratorUnavailable)
                entry.unavailable = true;
            else
                entry.otherProblem = true;
            if (problem.kind == plynth::ItemProblemKind::MissingAsset) {
                entry.missing = true;
                entry.label = QObject::tr("Missing asset");
                entry.detail = fromCore(plynth::wordsFromId(item.asset));
            }
            if (problem.kind == plynth::ItemProblemKind::MissingGenerator && item.generator.has_value()) {
                entry.missing = true;
                entry.label = QObject::tr("Missing generator");
                entry.detail = fromCore(plynth::wordsFromId(item.generator->name));
            }
            if (problem.kind == plynth::ItemProblemKind::GeneratorUnavailable && item.generator.has_value() &&
                generators != nullptr) {
                if (const plynth::GeneratorInfo* info = generators->find(item.generator->name)) {
                    const plynth::GeneratorState state =
                        plynth::generatorState(*info, addons != nullptr ? *addons : std::optional<plynth::AddonCache>{});
                    QStringList names;
                    for (const std::string& addon : state.missingAddons)
                        names << fromCore(plynth::addonDisplayName(addon));
                    if (!names.isEmpty()) {
                        entry.missing = true;
                        entry.detail = entry.label;
                        entry.label = QObject::tr("Needs %1").arg(names.join(QStringLiteral(", ")));
                    }
                }
            }
        }
        entry.tip = sentences.join(QLatin1Char('\n'));
        if (!item.generator.has_value() && !entry.missing) {
            const LampInfo lamp = assetLampInfo(catalog, item.asset);
            entry.lamp = lamp.lit;
            entry.lampRect = lamp.rect;
            entry.lampMount = item.wall.has_value() ? 1 : item.onCeiling ? 2 : 0;
        }
        overlay.items.append(entry);
    }
    return overlay;
}

// Turns a bay window into its outline in image pixels.
OverlayBayWindow makeOverlayBayWindow(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::BayWindow& bay,
                                      double ppm)
{
    OverlayBayWindow out;
    out.id = fromCore(bay.id);
    const plynth::Wall* wall = plynth::findWall(floor, bay.wall);
    const plynth::WallCurve curve = wall ? plynth::wallCurve(floor, *wall) : plynth::WallCurve{};
    if (!wall || !curve.valid || curve.curved || !(curve.length > 0.0)) {
        out.problem = true;
        out.tip = QObject::tr("Bay window %1. Its wall %2 is gone or curved, so it is left out of the build.")
                      .arg(out.id, fromCore(bay.wall));
        return out;
    }
    const std::optional<std::size_t> index = plynth::floorIndex(plan, floor.id);
    plynth::BayStoreys storeys;
    if (index.has_value())
        storeys = plynth::bayWindowStoreys(plan, *index, bay);
    const plynth::WallSide face = storeys.storeys.empty() ? bay.side.value_or(plynth::WallSide::Right) : storeys.storeys[0].side;
    const double sign = face == plynth::WallSide::Right ? 1.0 : -1.0;
    const double at = std::clamp(bay.offset, 0.0, curve.length);
    const plynth::Vec2 centre = plynth::pointAlong(curve, at);
    const plynth::Vec2 along = plynth::tangentAlong(curve, at);
    const plynth::Vec2 away = plynth::rightOf(along);
    const double back = wall->thickness / 2.0;
    std::vector<plynth::Vec2> ring;
    for (const plynth::Vec2& p : plynth::bayWindowOutline(bay)) {
        const double distance = back + p.y;
        ring.push_back({centre.x + along.x * p.x + away.x * sign * distance, centre.y + along.y * p.x + away.y * sign * distance});
    }
    out.area = toPolygon(ring, ppm);
    QStringList sentences{QObject::tr("Bay window %1, %2 m wide, %3 m out")
                              .arg(out.id)
                              .arg(bay.width, 0, 'f', 2)
                              .arg(bay.projection, 0, 'f', 2)};
    const plynth::Status valid = plynth::checkBayWindow(bay, plan, floor);
    if (!valid.ok()) {
        out.problem = true;
        sentences << fromCore(valid.message);
    }
    if (storeys.cut) {
        out.problem = true;
        sentences << QObject::tr("It stops below the floor it was set to reach.");
    }
    out.tip = sentences.join(QLatin1Char('\n'));
    return out;
}

}
