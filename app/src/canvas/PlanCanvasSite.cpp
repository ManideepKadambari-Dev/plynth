#include "PlanCanvas.h"

#include "canvas/SitePaint.h"
#include "theme/Theme.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace plynth::app {

namespace {

// True when a point lies within reach of the segment from a to b, all in canvas pixels.
bool nearSegment(const QPointF& at, const QPointF& a, const QPointF& b, double reach)
{
    const QPointF ab = b - a;
    const double lengthSquared = ab.x() * ab.x() + ab.y() * ab.y();
    double along = 0.0;
    if (lengthSquared > 1e-12)
        along = std::clamp(((at.x() - a.x()) * ab.x() + (at.y() - a.y()) * ab.y()) / lengthSquared, 0.0, 1.0);
    const QPointF d = at - (a + ab * along);
    return std::hypot(d.x(), d.y()) <= reach;
}

// A polygon in scene units mapped to canvas pixels.
QPolygonF mapped(const QTransform& view, const QPolygonF& polygon)
{
    QPolygonF out;
    out.reserve(polygon.size());
    for (const QPointF& point : polygon)
        out << view.map(point);
    return out;
}

}

// Looks at the gates first, then the lines of the boundaries. The one drawn last wins.
QString PlanCanvas::siteLineAt(const QPointF& scene) const
{
    const Theme& t = Theme::instance();
    const QTransform view = viewportTransform();
    const QPointF at = view.map(scene);
    for (int i = static_cast<int>(overlay_.siteBoundaries.size()) - 1; i >= 0; --i)
        for (const OverlayGate& gate : overlay_.siteBoundaries[i].gates)
            if (nearSegment(at, view.map(gate.from), view.map(gate.to), t.siteWallLine() / 2.0 + t.unit() * 2.0))
                return gate.id;
    for (int i = static_cast<int>(overlay_.siteBoundaries.size()) - 1; i >= 0; --i) {
        const OverlaySiteBoundary& boundary = overlay_.siteBoundaries[i];
        const double reach = (boundary.wall ? t.siteWallLine() : t.siteLine()) / 2.0 + 3.0;
        for (qsizetype k = 1; k < boundary.line.size(); ++k)
            if (nearSegment(at, view.map(boundary.line[k - 1]), view.map(boundary.line[k]), reach))
                return boundary.id;
    }
    return QString();
}

// The surface drawn last that holds the point wins.
QString PlanCanvas::siteSurfaceAt(const QPointF& scene) const
{
    for (int i = static_cast<int>(overlay_.siteSurfaces.size()) - 1; i >= 0; --i)
        if (overlay_.siteSurfaces[i].outline.size() >= 3 &&
            overlay_.siteSurfaces[i].outline.containsPoint(scene, Qt::OddEvenFill))
            return overlay_.siteSurfaces[i].id;
    return QString();
}

// Looks through the handles of the named boundary or surface, from the last one.
int PlanCanvas::sitePointAt(const QString& id, const QPointF& scene) const
{
    const QTransform view = viewportTransform();
    const QPointF at = view.map(scene);
    const double reach = Theme::instance().handleSize() / 2.0 + 3.0;
    const auto find = [&](const QPolygonF& points) {
        for (qsizetype k = points.size() - 1; k >= 0; --k) {
            const QPointF d = view.map(points[k]) - at;
            if (std::abs(d.x()) <= reach && std::abs(d.y()) <= reach)
                return static_cast<int>(k);
        }
        return -1;
    };
    for (const OverlaySiteBoundary& boundary : overlay_.siteBoundaries)
        if (boundary.id == id)
            return find(boundary.points);
    for (const OverlaySiteSurface& surface : overlay_.siteSurfaces)
        if (surface.id == id)
            return find(surface.outline);
    return -1;
}

// Paints the site surfaces in canvas pixels under the rooms and walls, the selected one last.
void PlanCanvas::paintSiteSurfaces(QPainter* painter)
{
    if (overlay_.siteSurfaces.isEmpty())
        return;
    painter->save();
    painter->resetTransform();
    const QTransform view = viewportTransform();
    const auto chosen = [this](const OverlaySiteSurface& surface) { return isSelected(SelectionKind::Site, surface.id); };
    const auto nameOf = [](const OverlaySiteSurface& surface) {
        return siteSurfaceKindText(static_cast<plynth::SiteSurfaceKind>(surface.kind));
    };
    for (const OverlaySiteSurface& surface : overlay_.siteSurfaces)
        if (!chosen(surface))
            paintSiteSurface(*painter, mapped(view, surface.outline), surface.kind, nameOf(surface), false, surface.problem,
                             &labels_);
    for (const OverlaySiteSurface& surface : overlay_.siteSurfaces)
        if (chosen(surface))
            paintSiteSurface(*painter, mapped(view, surface.outline), surface.kind, nameOf(surface), true, surface.problem,
                             &labels_);
    painter->restore();
}

// Paints the fences, boundary walls and gates in canvas pixels, the selected one last. A selected gate is drawn
// amber in its boundary.
void PlanCanvas::paintSiteLines(QPainter* painter)
{
    const QTransform view = viewportTransform();
    const QString selected = selectionKind_ == SelectionKind::Site ? selectionId_ : QString();
    const auto chosen = [this](const OverlaySiteBoundary& boundary) { return isSelected(SelectionKind::Site, boundary.id); };
    const auto paintOne = [&](const OverlaySiteBoundary& boundary) {
        QVector<QPolygonF> runs;
        for (const QPolygonF& run : boundary.runs)
            runs << mapped(view, run);
        QVector<OverlayGate> gates = boundary.gates;
        for (OverlayGate& gate : gates) {
            gate.from = view.map(gate.from);
            gate.to = view.map(gate.to);
        }
        paintSiteBoundary(*painter, runs, mapped(view, boundary.points), gates, boundary.wall,
                          boundaryKindText(boundary.wall ? plynth::BoundaryKind::Wall : plynth::BoundaryKind::Fence),
                          chosen(boundary), selected, boundary.problem, &labels_);
    };
    for (const OverlaySiteBoundary& boundary : overlay_.siteBoundaries)
        if (!chosen(boundary))
            paintOne(boundary);
    for (const OverlaySiteBoundary& boundary : overlay_.siteBoundaries)
        if (chosen(boundary))
            paintOne(boundary);
}

// The tooltip of the gate, boundary or surface under a scene point, or an empty text.
QString PlanCanvas::siteTip(const QPointF& scene) const
{
    const QString line = siteLineAt(scene);
    if (!line.isEmpty())
        for (const OverlaySiteBoundary& boundary : overlay_.siteBoundaries) {
            if (boundary.id == line)
                return boundary.tip;
            for (const OverlayGate& gate : boundary.gates)
                if (gate.id == line)
                    return gate.tip;
        }
    const QString surface = siteSurfaceAt(scene);
    for (const OverlaySiteSurface& entry : overlay_.siteSurfaces)
        if (!surface.isEmpty() && entry.id == surface)
            return entry.tip;
    return QString();
}

}
