#include "LightPaint.h"

#include "canvas/LabelPlacer.h"
#include "theme/Theme.h"

#include <QPainter>
#include <QPen>

#include <cmath>
#include <numbers>

namespace plynth::app {

// Paints the symbol of one light fixture centred on a point in canvas pixels, in the size the theme gives.
void paintLightSymbol(QPainter& painter, const QPointF& centre, const LightSymbol& symbol, const QColor& ink,
                      const QColor& fill, bool selected)
{
    const Theme& t = Theme::instance();
    const double r = t.lightMarker() / 2.0;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(ink, t.markStroke() + 0.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(fill);
    painter.save();
    painter.translate(centre);
    const double degrees = std::atan2(symbol.facing.x(), -symbol.facing.y()) * 180.0 / std::numbers::pi;
    if (symbol.mount == LightSymbol::Mount::Wall || symbol.shape == LightSymbol::Shape::Rect)
        painter.rotate(degrees);

    if (symbol.mount == LightSymbol::Mount::Wall) {
        const QRectF box(-r, -r, 2 * r, 2 * r);
        painter.drawChord(box, 0, 180 * 16);
        painter.drawLine(QPointF(-r, 0.0), QPointF(r, 0.0));
        painter.drawLine(QPointF(0.0, 0.0), QPointF(0.0, -r));
    } else {
        if (symbol.shape == LightSymbol::Shape::Rect)
            painter.drawRoundedRect(QRectF(-r * 1.6, -r * 0.8, r * 3.2, r * 1.6), r * 0.4, r * 0.4);
        else
            painter.drawEllipse(QPointF(0.0, 0.0), r, r);
        if (symbol.mount == LightSymbol::Mount::Standing) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(ink);
            painter.drawEllipse(QPointF(0.0, 0.0), r * 0.35, r * 0.35);
        } else {
            const double d = r / std::sqrt(2.0);
            painter.drawLine(QPointF(-d, -d), QPointF(d, d));
            painter.drawLine(QPointF(-d, d), QPointF(d, -d));
        }
    }
    painter.restore();
    if (selected) {
        painter.setPen(QPen(ink, 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(centre, r + 4, r + 4);
    }
    painter.restore();
}

// Paints the marker of one light in the size the theme gives.
void paintLightMarker(QPainter& painter, const QPointF& centre, int kind, const QColor& ink, const QColor& fill,
                      bool selected, const QPointF& facing)
{
    LightSymbol symbol;
    symbol.mount = kind == 1 ? LightSymbol::Mount::Wall
                   : kind == 2 ? LightSymbol::Mount::Standing
                               : LightSymbol::Mount::Ceiling;
    symbol.facing = facing;
    paintLightSymbol(painter, centre, symbol, ink, fill, selected);
}

// Paints the glow, the line and the point handles of one light strip, and hands its label to the placer.
void paintLightStrip(QPainter& painter, const QVector<QPolygonF>& pieces, const QPolygonF& points, const QString& label,
                     bool selected, bool problem, LabelPlacer* labels)
{
    const Theme& t = Theme::instance();
    const QColor accent = selected ? t.planSelection() : t.planLine();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    QColor glow = accent;
    glow.setAlphaF(t.stripGlowOpacity());
    painter.setPen(QPen(glow, t.stripGlow(), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const QPolygonF& piece : pieces)
        painter.drawPolyline(piece);
    const QColor ink = selected || problem ? t.planSelection() : t.sheetInk();
    painter.setPen(QPen(ink, t.stripLine(), problem ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const QPolygonF& piece : pieces)
        painter.drawPolyline(piece);

    if (selected) {
        const double half = t.handleSize() / 2.0;
        painter.setPen(QPen(t.planSelection(), 1.5));
        painter.setBrush(t.sheet());
        for (const QPointF& point : points)
            painter.drawRect(QRectF(point.x() - half, point.y() - half, half * 2.0, half * 2.0));
    }

    if (labels != nullptr && !label.isEmpty() && !pieces.isEmpty() && pieces.first().size() >= 2) {
        const QPointF a = pieces.first()[0];
        const QPointF b = pieces.first()[1];
        const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
        LabelRequest request = chipLabel(label, QPointF(), selected);
        const QSizeF size = labelSize(request);
        QPointF side(0.0, -1.0);
        if (length > 1e-6)
            side = QPointF(-(b.y() - a.y()) / length, (b.x() - a.x()) / length);
        const double away = t.stripGlow() / 2.0 + t.unit() + size.height() / 2.0;
        request.centre = (a + b) / 2.0 + side * away;
        labels->add(request);
    }
    painter.restore();
}

}
