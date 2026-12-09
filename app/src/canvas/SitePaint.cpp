#include "SitePaint.h"

#include "theme/Theme.h"

#include <plynth/core/Railings.h>
#include <plynth/core/Site.h>

#include <QBrush>
#include <QFontMetrics>
#include <QObject>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The registered name of a railing style, or its id when no style has it.
QString styleName(const std::string& styleId)
{
    if (const plynth::RailingStyle* style = plynth::findRailingStyle(styleId))
        return fromCore(style->name());
    return fromCore(styleId);
}

// A line in metres as a polygon in image pixels.
QPolygonF toScene(const std::vector<plynth::Vec2>& line, double ppm)
{
    QPolygonF polygon;
    for (const plynth::Vec2& p : line)
        polygon << QPointF(p.x * ppm, p.y * ppm);
    return polygon;
}

// The distance between two points.
double lengthOf(const QPointF& d)
{
    return std::hypot(d.x(), d.y());
}

// Draws a small chip with a label centred on a place.
void paintChip(QPainter& painter, const QPointF& centre, const QString& label, bool selected)
{
    const Theme& t = Theme::instance();
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetrics metrics(font);
    const int pad = t.unit();
    QRectF chip(0, 0, metrics.horizontalAdvance(label) + pad * 2.0, metrics.height() + pad);
    chip.moveCenter(centre);
    painter.setPen(QPen(selected ? t.planSelection() : t.planLine(), 1.0));
    painter.setBrush(t.sheet());
    painter.drawRoundedRect(chip, t.radius(), t.radius());
    painter.setFont(font);
    painter.setPen(t.sheetInk());
    painter.drawText(chip, Qt::AlignCenter, label);
}

// Draws square handles on points.
void paintHandles(QPainter& painter, const QPolygonF& points)
{
    const Theme& t = Theme::instance();
    const double handle = t.handleSize() / 2.0;
    painter.setPen(QPen(t.planSelection(), t.markStroke()));
    painter.setBrush(t.sheet());
    for (const QPointF& point : points)
        painter.drawRect(QRectF(point.x() - handle, point.y() - handle, handle * 2.0, handle * 2.0));
}

}

// The names the app shows for the kinds of surface.
QString siteSurfaceKindText(plynth::SiteSurfaceKind kind)
{
    switch (kind) {
    case plynth::SiteSurfaceKind::Path: return QObject::tr("Path");
    case plynth::SiteSurfaceKind::Driveway: return QObject::tr("Driveway");
    case plynth::SiteSurfaceKind::Paving: return QObject::tr("Paving");
    case plynth::SiteSurfaceKind::Lawn: return QObject::tr("Lawn");
    }
    return QString();
}

// The names the app shows for the kinds of boundary.
QString boundaryKindText(plynth::BoundaryKind kind)
{
    return kind == plynth::BoundaryKind::Wall ? QObject::tr("Boundary wall") : QObject::tr("Fence");
}

// The refusal of checkSiteBoundary, if any.
QStringList siteProblemTexts(const plynth::SiteBoundary& boundary)
{
    QStringList texts;
    const plynth::Status status = plynth::checkSiteBoundary(boundary);
    if (!status.ok())
        texts << fromCore(status.message);
    return texts;
}

// The refusal of checkSiteSurface, if any.
QStringList siteProblemTexts(const plynth::SiteSurface& surface)
{
    QStringList texts;
    const plynth::Status status = plynth::checkSiteSurface(surface);
    if (!status.ok())
        texts << fromCore(status.message);
    return texts;
}

// The messages of the build problems core finds for the element.
QStringList siteBuildProblemTexts(const plynth::Plan& plan, const std::string& id)
{
    QStringList texts;
    for (const plynth::BuildProblem& problem : plynth::siteProblems(plan, id))
        texts << fromCore(problem.message);
    return texts;
}

// Builds the surfaces first, so the lines are drawn over them, then each boundary with its gates.
void addOverlaySite(OverlayData& overlay, const plynth::Plan& plan, const plynth::Floor& floor, double ppm)
{
    if (plan.floors.empty() || plynth::groundLevelFloor(plan).id != floor.id)
        return;
    for (const plynth::SiteSurface& surface : plan.site.surfaces) {
        OverlaySiteSurface entry;
        entry.id = fromCore(surface.id);
        for (const plynth::PlanXY& p : surface.outline)
            entry.outline << QPointF(p.x * ppm, p.y * ppm);
        entry.kind = static_cast<int>(surface.kind);
        const QStringList problems = siteProblemTexts(surface);
        entry.problem = !problems.isEmpty();
        entry.tip = QObject::tr("%1 %2, %3 m thick")
                        .arg(siteSurfaceKindText(surface.kind), entry.id)
                        .arg(surface.thickness, 0, 'f', 2);
        if (entry.problem)
            entry.tip += QLatin1Char('\n') + problems.join(QLatin1Char('\n'));
        overlay.siteSurfaces.append(entry);
    }
    for (const plynth::SiteBoundary& boundary : plan.site.boundaries) {
        OverlaySiteBoundary entry;
        entry.id = fromCore(boundary.id);
        entry.wall = boundary.kind == plynth::BoundaryKind::Wall;
        for (const plynth::PlanXY& p : boundary.points)
            entry.points << QPointF(p.x * ppm, p.y * ppm);
        const plynth::BoundaryLayout layout = plynth::boundaryLayout(boundary);
        std::vector<plynth::Vec2> line = layout.line.points;
        if (layout.line.closed && !line.empty())
            line.push_back(line.front());
        entry.line = toScene(line, ppm);
        const double length = layout.line.length;

        for (const plynth::Gate& gate : boundary.gates) {
            const double from = std::clamp(gate.offset - gate.width / 2.0, 0.0, length);
            const double to = std::clamp(gate.offset + gate.width / 2.0, 0.0, length);
            OverlayGate drawn;
            drawn.id = fromCore(gate.id);
            const plynth::Vec2 a = plynth::linePointAt(layout.line, from);
            const plynth::Vec2 b = plynth::linePointAt(layout.line, to);
            drawn.from = QPointF(a.x * ppm, a.y * ppm);
            drawn.to = QPointF(b.x * ppm, b.y * ppm);
            drawn.sliding = gate.sliding;
            drawn.tip = QObject::tr("%1 %2 in %3, %4 m wide")
                            .arg(gate.sliding ? QObject::tr("Sliding gate") : QObject::tr("Gate"), drawn.id, entry.id)
                            .arg(gate.width, 0, 'f', 2);
            entry.gates.append(drawn);
        }
        for (const std::vector<plynth::Vec2>& stretch : layout.stretches)
            entry.runs.append(toScene(stretch, ppm));

        const QStringList problems = siteProblemTexts(boundary);
        entry.problem = !problems.isEmpty();
        if (entry.wall)
            entry.tip = QObject::tr("Boundary wall %1, %2 m tall, %3 m thick")
                            .arg(entry.id)
                            .arg(boundary.height, 0, 'f', 2)
                            .arg(boundary.thickness, 0, 'f', 2);
        else
            entry.tip = QObject::tr("Fence %1 of %2, %3 m tall")
                            .arg(entry.id, styleName(boundary.style))
                            .arg(boundary.height, 0, 'f', 2);
        if (entry.problem)
            entry.tip += QLatin1Char('\n') + problems.join(QLatin1Char('\n'));
        overlay.siteBoundaries.append(entry);
    }
}

// Fills the outline, hatches a lawn, draws the outline, the handles and the label chip.
void paintSiteSurface(QPainter& painter, const QPolygonF& outline, int kind, const QString& label, bool selected,
                      bool problem)
{
    if (outline.size() < 3)
        return;
    const Theme& t = Theme::instance();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QColor fill = selected ? t.planSelection() : t.sheetInk();
    fill.setAlpha(t.siteFillAlpha());
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawPolygon(outline);
    if (kind == static_cast<int>(plynth::SiteSurfaceKind::Lawn)) {
        QColor hatch = t.sheetInk();
        hatch.setAlpha(t.overlayAlpha());
        painter.setBrush(QBrush(hatch, Qt::BDiagPattern));
        painter.drawPolygon(outline);
    }
    const QColor ink = selected || problem ? t.planSelection() : t.sheetInk();
    painter.setPen(QPen(ink, selected ? t.siteLine() : 1.0, problem && !selected ? Qt::DashLine : Qt::SolidLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawPolygon(outline);
    if (selected)
        paintHandles(painter, outline);
    if (!label.isEmpty())
        paintChip(painter, outline.boundingRect().center(), label, selected);
    painter.restore();
}

// Draws the runs, then the gates over the gaps, then the handles and the label.
void paintSiteBoundary(QPainter& painter, const QVector<QPolygonF>& runs, const QPolygonF& points,
                       const QVector<OverlayGate>& gates, bool wall, const QString& label, bool selected,
                       const QString& selectedGate, bool problem)
{
    const Theme& t = Theme::instance();
    const QColor ink = selected || problem ? t.planSelection() : t.sheetInk();
    const Qt::PenStyle style = problem && !selected ? Qt::DashLine : Qt::SolidLine;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    for (const QPolygonF& run : runs) {
        if (run.size() < 2)
            continue;
        if (wall) {
            painter.setPen(QPen(ink, t.siteWallLine(), style, Qt::FlatCap, Qt::MiterJoin));
            painter.drawPolyline(run);
            painter.setPen(QPen(t.sheet(), std::max(1, t.siteWallLine() - t.siteLine() * 2), Qt::SolidLine,
                                Qt::FlatCap, Qt::MiterJoin));
            painter.drawPolyline(run);
        } else {
            painter.setPen(QPen(ink, t.siteLine(), style, Qt::FlatCap, Qt::RoundJoin));
            painter.drawPolyline(run);
        }
    }

    const double reach = (wall ? t.siteWallLine() : t.siteLine()) / 2.0 + t.unit();
    for (const OverlayGate& gate : gates) {
        const QPointF along = gate.to - gate.from;
        const double width = lengthOf(along);
        if (width < 1e-6)
            continue;
        const QColor gateInk = selected || gate.id == selectedGate ? t.planSelection() : t.sheetInk();
        const QPointF unit = along / width;
        const QPointF side(unit.y(), -unit.x());
        painter.setPen(QPen(gateInk, t.siteLine(), Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(gate.from - side * reach, gate.from + side * reach);
        painter.drawLine(gate.to - side * reach, gate.to + side * reach);
        if (gate.sliding) {
            const QPointF shift = side * (reach + t.gateLine());
            painter.setPen(QPen(gateInk, t.gateLine(), Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(gate.from + shift, gate.to + shift);
            const QPointF tip = gate.to + shift + unit * (width * 0.4);
            painter.drawLine(gate.from + shift + unit * (width * 0.5), tip);
            const double head = t.unit() * 2.0;
            painter.drawLine(tip, tip - unit * head + side * head * 0.6);
            painter.drawLine(tip, tip - unit * head - side * head * 0.6);
        } else {
            const QPointF open = gate.from + side * width;
            painter.setPen(QPen(gateInk, t.gateLine(), Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(gate.from, open);
            const double start = std::atan2(-along.y(), along.x()) * 180.0 / std::numbers::pi;
            const QRectF circle(gate.from.x() - width, gate.from.y() - width, width * 2.0, width * 2.0);
            painter.setPen(QPen(gateInk, 1.0, Qt::DashLine, Qt::FlatCap));
            painter.drawArc(circle, static_cast<int>(std::lround(start * 16.0)), 90 * 16);
        }
    }

    if (selected)
        paintHandles(painter, points);
    if (!label.isEmpty() && points.size() >= 2) {
        const QPointF a = points[0];
        const QPointF b = points[1];
        const double length = lengthOf(b - a);
        QPointF side(0.0, -1.0);
        if (length > 1e-6)
            side = QPointF((b.y() - a.y()) / length, -(b.x() - a.x()) / length);
        const QFontMetrics metrics(t.monoFont(t.sizeSmall()));
        const double away = reach + t.unit() * 2.0 + metrics.height() / 2.0;
        paintChip(painter, (a + b) / 2.0 + side * away, label, selected);
    }
    painter.restore();
}

}
