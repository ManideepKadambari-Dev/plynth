#pragma once

#include "canvas/PlanCanvas.h"

#include <plynth/core/Plan.h>

#include <QString>
#include <QStringList>

#include <string>

class QPainter;

namespace plynth::app {

class LabelPlacer;

// The name of a railing style for the app, such as "Glass panels", or the id itself when no style has it.
QString railingStyleText(const std::string& styleId);

// What is wrong with a railing now, one sentence each: what checkRailing refuses, then the warnings of
// railingProblems. Empty when nothing is wrong.
QStringList railingProblemTexts(const plynth::Floor& floor, const plynth::Railing& railing);

// A drawn railing as what the canvas draws, in image pixels: its line, its point handles, the posts and glass
// joints its style puts along each run, and its tooltip.
OverlayRailing makeOverlayRailing(const plynth::Floor& floor, const plynth::Railing& railing, double ppm);

// Paints one railing in canvas pixels: its line, a square mark on each post, and for glass a hollow line with a
// tick where two panels meet. It is amber when selected and dashed amber when it has a problem. A selected railing
// shows a handle on each of its points. The label goes to the placer as a small chip beside the middle of the first piece.
void paintRailing(QPainter& painter, const QPolygonF& line, const QPolygonF& points, const QVector<QPointF>& posts,
                  const QVector<QLineF>& joints, bool glass, const QString& label, bool selected, bool problem,
                  LabelPlacer* labels = nullptr);

}
