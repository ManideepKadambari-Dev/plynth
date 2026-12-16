#include "LabelPlacer.h"

#include "theme/Theme.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>

namespace plynth::app {

namespace {

// How many rows away from its preferred place a label may move.
constexpr int kMaxRings = 4;

// The priority a request is placed at: a selected label is never behind an ordinary one.
int effectivePriority(const LabelRequest& request)
{
    return request.selected ? std::max(request.priority, kSelectedLabelPriority) : request.priority;
}

// Says whether a box lies wholly inside an outline.
bool insideOutline(const QRectF& box, const QPolygonF& outline)
{
    const QPointF corners[4] = {box.topLeft(), box.topRight(), box.bottomRight(), box.bottomLeft()};
    return std::all_of(std::begin(corners), std::end(corners),
                       [&](const QPointF& corner) { return outline.containsPoint(corner, Qt::OddEvenFill); });
}

// The offsets a label is tried at, nearest first: none, then rings of eight directions.
QVector<QPointF> candidateOffsets(const QSizeF& size)
{
    const double stepX = std::max(size.width() / 2.0, size.height());
    const double stepY = size.height() + 2.0;
    QVector<QPointF> offsets;
    offsets << QPointF(0.0, 0.0);
    for (int ring = 1; ring <= kMaxRings; ++ring)
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (dx != 0 || dy != 0)
                    offsets << QPointF(dx * ring * stepX, dy * ring * stepY);
    std::stable_sort(offsets.begin() + 1, offsets.end(), [](const QPointF& a, const QPointF& b) {
        return std::hypot(a.x(), a.y()) < std::hypot(b.x(), b.y());
    });
    return offsets;
}

}

// The size of the box a label needs, backing included.
QSizeF labelSize(const LabelRequest& request)
{
    const int pad = Theme::instance().unit();
    const QFontMetricsF text(request.font);
    double width = text.horizontalAdvance(request.text);
    double height = text.height();
    if (!request.detail.isEmpty()) {
        const QFontMetricsF detail(request.detailFont);
        width = std::max(width, detail.horizontalAdvance(request.detail));
        height += detail.height();
    }
    return QSizeF(width + pad * 2.0, height + pad);
}

// A one line chip in the small mono font with a border.
LabelRequest chipLabel(const QString& text, const QPointF& centre, bool selected, int priority)
{
    const Theme& t = Theme::instance();
    LabelRequest request;
    request.text = text;
    request.font = t.monoFont(t.sizeSmall());
    request.ink = t.sheetInk();
    request.backing = t.sheet();
    request.backing.setAlpha(230);
    request.border = selected ? t.planSelection() : t.planLine();
    request.centre = centre;
    request.priority = priority;
    request.selected = selected;
    return request;
}

// Forgets every label.
void LabelPlacer::clear()
{
    requests_.clear();
}

// Adds a label to place.
void LabelPlacer::add(const LabelRequest& request)
{
    if (!request.text.isEmpty())
        requests_.append(request);
}

// Places the labels by priority, each at the clear spot nearest its preferred place.
QVector<PlacedLabel> LabelPlacer::place(const QRectF& view) const
{
    QVector<int> order(requests_.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return effectivePriority(requests_[a]) > effectivePriority(requests_[b]);
    });

    const QRectF reachable = view.adjusted(-200.0, -200.0, 200.0, 200.0);
    QVector<PlacedLabel> placed;
    for (const int index : order) {
        const LabelRequest& request = requests_[index];
        const QSizeF size = labelSize(request);
        QRectF home(QPointF(0.0, 0.0), size);
        home.moveCenter(request.centre);
        if (!reachable.intersects(home))
            continue;
        bool found = false;
        QRectF chosen = home;
        for (const QPointF& offset : candidateOffsets(size)) {
            const QRectF box = home.translated(offset);
            if (!request.within.isEmpty() && !insideOutline(box, request.within))
                continue;
            const QRectF margin = box.adjusted(-1.0, -1.0, 1.0, 1.0);
            const bool clear = std::none_of(placed.begin(), placed.end(),
                                            [&](const PlacedLabel& other) { return other.box.intersects(margin); });
            if (clear) {
                chosen = box;
                found = true;
                break;
            }
        }
        if (found || request.selected)
            placed.append({request, chosen});
    }
    return placed;
}

// Places the labels and draws them.
void LabelPlacer::paint(QPainter& painter, const QRectF& view) const
{
    const Theme& t = Theme::instance();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const PlacedLabel& label : place(view)) {
        const LabelRequest& request = label.request;
        painter.setPen(request.border.isValid() ? QPen(request.border, 1.0) : QPen(Qt::NoPen));
        painter.setBrush(request.backing);
        painter.drawRoundedRect(label.box, t.radius(), t.radius());
        const double top = label.box.top() + t.unit() / 2.0;
        const QFontMetricsF text(request.font);
        const QRectF first(label.box.left(), top, label.box.width(), text.height());
        painter.setFont(request.font);
        painter.setPen(request.ink);
        painter.drawText(first, Qt::AlignCenter, request.text);
        if (!request.detail.isEmpty()) {
            const QFontMetricsF detail(request.detailFont);
            const QRectF second(label.box.left(), first.bottom(), label.box.width(), detail.height());
            painter.setFont(request.detailFont);
            painter.setPen(request.detailInk.isValid() ? request.detailInk : request.ink);
            painter.drawText(second, Qt::AlignCenter, request.detail);
        }
    }
    painter.restore();
}

}
