#pragma once

#include "canvas/PlanCanvas.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Site.h>

#include <QPolygonF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstddef>
#include <vector>

class QPainter;

namespace plynth::app {

class LabelPlacer;

// The plain name of a site surface kind, such as "Path".
QString siteSurfaceKindText(plynth::SiteSurfaceKind kind);

// "Fence" or "Boundary wall".
QString boundaryKindText(plynth::BoundaryKind kind);

// What is wrong with a site element now, one sentence each: what checkSiteBoundary or checkSiteSurface refuses.
// Empty when nothing is wrong.
QStringList siteProblemTexts(const plynth::SiteBoundary& boundary);
QStringList siteProblemTexts(const plynth::SiteSurface& surface);

// The build's problems with one site element (siteProblems in core), one sentence each. Empty when there are none.
QStringList siteBuildProblemTexts(const plynth::Plan& plan, const std::string& id);

// Adds the site surfaces, fences, boundary walls and gates of a plan to the overlay, in image pixels, when the floor
// is the one at ground level. Other floors show no site.
void addOverlaySite(OverlayData& overlay, const plynth::Plan& plan, const plynth::Floor& floor, double ppm);

// Paints one site surface in canvas pixels: a light fill with a thin outline, hatched for a lawn, amber when
// selected and with a dashed amber outline when it has a problem. A selected one shows a handle on each corner. The
// label goes to the placer as a small chip in the middle.
void paintSiteSurface(QPainter& painter, const QPolygonF& outline, int kind, const QString& label, bool selected,
                      bool problem, LabelPlacer* labels = nullptr);

// Paints one fence or boundary wall in canvas pixels: the runs of its line between the gates, a thin line for a
// fence and a wide hollow one for a wall, then each gate as a leaf with its swing arc or a sliding leaf with an
// arrow. selectedGate names a gate drawn amber. The label goes to the placer as a small chip beside the first piece.
void paintSiteBoundary(QPainter& painter, const QVector<QPolygonF>& runs, const QPolygonF& points,
                       const QVector<OverlayGate>& gates, bool wall, const QString& label, bool selected,
                       const QString& selectedGate, bool problem, LabelPlacer* labels = nullptr);

}
