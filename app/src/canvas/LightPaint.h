#pragma once

#include <QColor>
#include <QPointF>
#include <QPolygonF>
#include <QString>
#include <QVector>

class QPainter;

namespace plynth::app {

class LabelPlacer;

// What a light fixture looks like on the plan, taken from the fixture's own data: where it is fixed, the shape of its
// light, and the way it faces on the plan (a unit vector in canvas pixels, into the room for a wall light).
struct LightSymbol {
    enum class Mount { Standing, Wall, Ceiling };
    enum class Shape { Point, Rect };

    Mount mount = Mount::Ceiling;
    Shape shape = Shape::Point;
    QPointF facing{0.0, -1.0};
};

// Paints one light fixture centred on a point in canvas pixels, in the plan line colour. A ceiling fixture is a circle
// with a cross, a standing one a circle with a dot, a wall one a half circle on its wall side, and a fixture with a
// long light a rounded bar. A selected symbol gets a ring round it.
void paintLightSymbol(QPainter& painter, const QPointF& centre, const LightSymbol& symbol, const QColor& ink,
                      const QColor& fill, bool selected);

// Paints one light marker centred on a point in canvas pixels. kind is 0 for a ceiling light, 1 for a wall light on the
// side opposite facing and 2 for a standing lamp.
void paintLightMarker(QPainter& painter, const QPointF& centre, int kind, const QColor& ink, const QColor& fill,
                      bool selected, const QPointF& facing = QPointF(0.0, -1.0));

// Paints one light strip in canvas pixels: a soft glow round every piece with a thin bright line along it, amber
// when selected, dashed amber when it has a problem. A selected strip shows a handle on each of its points. The
// label goes to the placer as a chip beside the middle of the first piece; without a placer there is no label.
void paintLightStrip(QPainter& painter, const QVector<QPolygonF>& pieces, const QPolygonF& points, const QString& label,
                     bool selected, bool problem, LabelPlacer* labels = nullptr);

}
