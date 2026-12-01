#include "StairPaint.h"

#include "theme/Theme.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace plynth::app {

namespace {

// A polygon in scene units as a polygon in canvas pixels.
QPolygonF mapped(const QPolygonF& polygon, const QTransform& view)
{
    return view.map(polygon);
}

// Draws the arrow head at the end of a walk line.
void paintArrowHead(QPainter& painter, const QPolygonF& line, const QColor& color)
{
    if (line.size() < 2)
        return;
    const QPointF tip = line.last();
    QPointF back = line[line.size() - 2];
    for (int i = static_cast<int>(line.size()) - 2; i >= 0; --i) {
        back = line[i];
        if (std::hypot(tip.x() - back.x(), tip.y() - back.y()) > 1.0)
            break;
    }
    const double length = std::hypot(tip.x() - back.x(), tip.y() - back.y());
    if (length < 1.0)
        return;
    const QPointF direction = (tip - back) / length;
    const QPointF side(-direction.y(), direction.x());
    const double size = Theme::instance().unit() * 3.0;
    QPolygonF head;
    head << tip << tip - direction * size + side * (size / 2.0) << tip - direction * size - side * (size / 2.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPolygon(head);
}

// Draws the two slope lines of a ramp, from the corners of its bottom edge to the top of the arrow, so the
// footprint narrows toward where it climbs to.
void paintRampSlope(QPainter& painter, const QPolygonF& footprint, const QPolygonF& walk, const QColor& color)
{
    if (footprint.size() < 3 || walk.size() < 2)
        return;
    const QPointF bottom = walk.first();
    QList<QPointF> corners = footprint;
    if (corners.size() > 1 && corners.first() == corners.last())
        corners.removeLast();
    std::sort(corners.begin(), corners.end(), [&](const QPointF& a, const QPointF& b) {
        return std::hypot(a.x() - bottom.x(), a.y() - bottom.y()) < std::hypot(b.x() - bottom.x(), b.y() - bottom.y());
    });
    painter.setPen(QPen(color, 1.0));
    painter.setBrush(Qt::NoBrush);
    for (int i = 0; i < 2 && i < corners.size(); ++i)
        painter.drawLine(corners[i], walk.last());
}

// Writes a ramp's slope along the middle of its arrow, turned to read along it and kept upright. Left out when
// the arrow is too short on screen to hold it.
void paintRampLabel(QPainter& painter, const QPolygonF& walk, const QString& text, const QColor& color)
{
    if (walk.size() < 2 || text.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QPointF from = walk.first();
    const QPointF to = walk.last();
    const double length = std::hypot(to.x() - from.x(), to.y() - from.y());
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetricsF metrics(font);
    const double width = metrics.horizontalAdvance(text);
    if (length < width + t.unit() * 8)
        return;
    double degrees = std::atan2(to.y() - from.y(), to.x() - from.x()) * 180.0 / std::numbers::pi;
    if (degrees > 90.0 || degrees < -90.0)
        degrees += 180.0;
    painter.save();
    painter.translate((from + to) / 2.0);
    painter.rotate(degrees);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QPointF(-width / 2.0, -t.unit() * 2.0), text);
    painter.restore();
}

// Writes the name of an asset stair in the middle of its box, left out when the box is too small to hold it.
void paintAssetLabel(QPainter& painter, const QPolygonF& footprint, const QString& text, const QColor& color)
{
    if (footprint.isEmpty() || text.isEmpty())
        return;
    const Theme& t = Theme::instance();
    const QRectF box = footprint.boundingRect();
    const QFont font = t.monoFont(t.sizeSmall());
    const QFontMetricsF metrics(font);
    if (metrics.horizontalAdvance(text) + t.unit() * 2 > box.width())
        return;
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QPointF(box.center().x() - metrics.horizontalAdvance(text) / 2.0, box.center().y()), text);
}

}

// Paints the steps, the footprint and the walk line of a stair. A ramp gets slope lines and its slope instead of
// step lines.
void paintStair(QPainter& painter, const OverlayStair& stair, const QTransform& view, StairLook look)
{
    const Theme& t = Theme::instance();
    const bool selected = look == StairLook::Selected;
    const bool preview = look == StairLook::Preview;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);

    QColor fill = preview ? t.signalBlue() : t.raised();
    fill.setAlpha(preview ? t.roomFillAlpha() * 2 : t.itemFillAlpha());
    const QColor stepLine = selected ? t.signalAmber() : preview ? t.signalBlue() : t.muted();
    painter.setPen(QPen(stepLine, 1.0));
    painter.setBrush(fill);
    for (const OverlayStairStep& step : stair.steps) {
        if (step.part == 2) {
            painter.setBrush(stepLine);
            painter.drawPolygon(mapped(step.outline, view));
            painter.setBrush(fill);
        } else {
            painter.drawPolygon(mapped(step.outline, view));
        }
    }

    const QColor accent = selected ? t.signalAmber() : t.signalBlue();
    const bool flagged = stair.problem && !selected;
    QPen outline(flagged ? t.signalAmber() : accent, selected ? 2.0 : 1.5);
    if (flagged)
        outline.setDashPattern({4.0, 3.0});
    painter.setPen(outline);
    painter.setBrush(Qt::NoBrush);
    painter.drawPolygon(mapped(stair.footprint, view));

    const QPolygonF walk = mapped(stair.walkLine, view);
    paintAssetLabel(painter, mapped(stair.footprint, view), stair.asset, stepLine);
    if (stair.ramp)
        paintRampSlope(painter, mapped(stair.footprint, view), walk, stepLine);
    if (walk.size() >= 2) {
        painter.setPen(QPen(accent, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolyline(walk);
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        const double radius = t.pointDot() / 2.0 - 1.0;
        painter.drawEllipse(walk.first(), radius, radius);
        paintArrowHead(painter, walk, accent);
        if (stair.ramp)
            paintRampLabel(painter, walk, stair.slope, accent);
    }
    painter.restore();
}

// Paints the locked outline and the arrival dot of a stair that comes up from the floor below.
void paintArrivingStair(QPainter& painter, const OverlayStair& stair, const QTransform& view)
{
    const Theme& t = Theme::instance();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QColor fill = t.signalBlue();
    fill.setAlpha(t.roomFillAlpha() / 2);
    QPen outline(t.signalBlue(), 1.5);
    outline.setDashPattern({4.0, 3.0});
    painter.setPen(outline);
    painter.setBrush(fill);
    painter.drawPolygon(mapped(stair.footprint, view));
    const QPointF at = view.map(stair.arrival);
    const double radius = t.pointDot() / 2.0;
    painter.setPen(Qt::NoPen);
    painter.setBrush(t.signalBlue());
    painter.drawEllipse(at, radius, radius);
    painter.restore();
}

}
