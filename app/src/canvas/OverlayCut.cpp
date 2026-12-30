#include "canvas/OverlayCut.h"

#include "canvas/PlanCanvas.h"

#include <QPainterPath>
#include <QRectF>
#include <QVector>

namespace plynth::app {

namespace {

// Up to this many openings are cut from every wall together. More are sorted out by place first.
constexpr qsizetype kCutTogether = 8;
// How far past a wall, in scene units, an opening still counts as near it.
constexpr double kNear = 1.0;

struct Gap {
    QPainterPath path;
    QRectF box;
};

// The path without the gaps that are near it. Cutting a path by gaps far away changes nothing but costs as much as
// cutting it by near ones. Two small squares past its corners stand in for the far ones, so the path goes through the
// same cut and its outline comes out joined as before, also when no gap is near. all holds every gap and allBox its box:
// Qt cuts a path whose box lies outside or around that box in its own way, so those go through all of them.
QPainterPath cutByPlace(const QPainterPath& path, const QVector<Gap>& gaps, const QPainterPath& all, const QRectF& allBox)
{
    const QRectF own = path.boundingRect();
    if (!allBox.intersects(own) || own.contains(allBox))
        return path.subtracted(all);
    const QRectF box = own.adjusted(-kNear, -kNear, kNear, kNear);
    QPainterPath cut;
    cut.addRect(QRectF(box.left() - 2.0 * kNear, box.top() - 2.0 * kNear, kNear, kNear));
    cut.addRect(QRectF(box.right() + kNear, box.bottom() + kNear, kNear, kNear));
    for (const Gap& gap : gaps)
        if (gap.box.intersects(box))
            cut.addPath(gap.path);
    return path.subtracted(cut);
}

}

// Cuts the openings out of the walls.
void cutOpenings(OverlayData& overlay)
{
    if (overlay.openingsCut)
        return;
    overlay.openingsCut = true;
    QPainterPath together;
    QVector<Gap> gaps;
    gaps.reserve(overlay.openings.size());
    for (const OverlayOpening& opening : overlay.openings) {
        QPainterPath cut;
        cut.addPolygon(opening.footprint);
        cut.closeSubpath();
        together.addPath(cut);
        gaps.append({cut, cut.boundingRect()});
    }
    if (together.isEmpty())
        return;
    const bool few = gaps.size() <= kCutTogether;
    const QRectF allBox = together.boundingRect();
    for (OverlayWall& wall : overlay.walls) {
        wall.band = few ? wall.band.subtracted(together) : cutByPlace(wall.band, gaps, together, allBox);
        wall.outline = few ? wall.outline.subtracted(together) : cutByPlace(wall.outline, gaps, together, allBox);
    }
}

}
