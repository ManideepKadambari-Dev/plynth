#pragma once

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>

class QPainter;

namespace plynth::app {

// How much each kind of plan label matters when two want the same place. Higher is placed first.
inline constexpr int kRoomLabelPriority = 100;
inline constexpr int kSelectedLabelPriority = 90;
inline constexpr int kItemLabelPriority = 60;
inline constexpr int kPillLabelPriority = 40;

// One label the plan wants to show: one or two lines of text on a backing, near a preferred place, in canvas pixels.
struct LabelRequest {
    QString text;
    QString detail; // an optional second line in its own font
    QFont font;
    QFont detailFont;
    QColor ink;
    QColor detailInk;
    QColor backing;
    QColor border; // an invalid colour draws no border
    QPointF centre;
    // When not empty the whole label must lie inside this outline, for example the footprint of an item.
    QPolygonF within;
    int priority = kPillLabelPriority;
    // A selected label is never hidden: when no clear place is found it stays at its preferred place.
    bool selected = false;
};

struct PlacedLabel {
    LabelRequest request;
    QRectF box;
};

// Collects the labels of one paint of the plan, then places them so none covers another. Labels are placed by
// priority, each at its preferred place or the nearest clear one; one that finds no clear place is left out.
class LabelPlacer {
public:
    void clear();
    void add(const LabelRequest& request);
    bool isEmpty() const { return requests_.isEmpty(); }

    // The labels that fit, with their boxes. Nothing is drawn.
    QVector<PlacedLabel> place(const QRectF& view) const;

    // Places the labels and draws them.
    void paint(QPainter& painter, const QRectF& view) const;

private:
    QVector<LabelRequest> requests_;
};

// The size of the box a label needs, backing included.
QSizeF labelSize(const LabelRequest& request);

// A one line chip in the small mono font with a border, as the pills on the plan look: a deck, a strip, a fence.
LabelRequest chipLabel(const QString& text, const QPointF& centre, bool selected, int priority = kPillLabelPriority);

}
