#pragma once

#include "canvas/PlanCanvas.h"

#include <plynth/core/Addons.h>
#include <plynth/core/Dormers.h>
#include <plynth/core/Generators.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/catalog/AssetCatalog.h>

#include <optional>
#include <vector>

namespace plynth::app {

// Builds what the canvas draws over the plan image for the first floor of a plan, in image pixels. Walls
// and rooms come from the outlines core makes (wallBand, roomShape), so curved walls and rounded corners
// look the same here as in every other program. Items come from core's itemFootprint and itemProblems; with a
// catalog, items whose asset is gone or has a new size are marked, and without one they are not. The same
// goes for generator items with a generator library and the add-on cache: a generator that is gone, one that
// needs an add-on that is off, or one whose values no longer fit is marked. Nothing when a plan image waits for its scale
// (viewPixelsPerMetre). A floor without an image asks for a blank sheet (OverlayData::blankSheet).
OverlayData buildOverlay(const plynth::Plan& plan, const plynth::AssetCatalog* catalog = nullptr,
                         const plynth::GeneratorLibrary* generators = nullptr,
                         const std::optional<plynth::AddonCache>* addons = nullptr);

// The same for the floor with this id. Also gives the floor's image offset and the faint outline of the walls
// of the floor below. Scene units are plan metres times the scale, so the floor's image sits at its offset.
OverlayData buildOverlay(const plynth::Plan& plan, const std::string& floorId, const plynth::AssetCatalog* catalog,
                         const plynth::GeneratorLibrary* generators = nullptr,
                         const std::optional<plynth::AddonCache>* addons = nullptr);

// The blank sheet shown for a floor without a plan image, in scene units at ppm pixels per metre (core's
// blankSheetBox).
QRectF blankSheetRect(const plynth::Plan& plan, double ppm);

// What is wrong with a light strip now, in one sentence: what checkLightStrip refuses, or a stair that cannot be
// built under step lights. Empty when nothing is wrong.
QString lightStripProblem(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::LightStrip& strip);

// A stair layout from core as what the canvas draws, in image pixels. Problems are the stair's problem
// sentences, one per line.
OverlayStair makeOverlayStair(const plynth::StairLayout& layout, double ppm);

// The slope of a ramp as text in percent, its rise over the length of its walk line, such as "15.0 %". Empty
// for a layout that is not a ramp (isRampLayout).
QString rampSlopeText(const plynth::StairLayout& layout);

// A roof section from core as what the canvas draws, in image pixels. Its id is "<floor id>:<index>".
OverlayRoof makeOverlayRoof(const plynth::RoofArea& roof, double ppm);

// A dormer of a floor as what the canvas draws, in image pixels, from core's dormerPlacement at levels
// (floorElevations). Its problems are checkDormer's and dormerPlacement's sentences.
OverlayDormer makeOverlayDormer(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::Dormer& dormer,
                                const std::vector<double>& levels, double ppm);

// Works out where an opening is drawn on the plan, in image pixels, from core's openingPlacement. Not valid
// when the opening has no place (its wall is missing).
OverlayOpening makeOverlayOpening(const plynth::Floor& floor, const plynth::Opening& opening, double ppm);

// Adds every opening of the floor to the overlay, marking the ones that no longer fit their wall.
void addOverlayOpenings(OverlayData& overlay, const plynth::Floor& floor, double ppm);

// A slat screen as what the canvas draws, in image pixels: each vertical slat's footprint, or the one band of a
// horizontal screen, and a tooltip with the number of slats and what is wrong.
OverlaySlatScreen makeOverlaySlatScreen(const plynth::Floor& floor, const plynth::SlatScreen& screen, double ppm);

// A decal as what the canvas draws, in image pixels: a strip on its wall's face, or the turned rectangle on the floor or
// ceiling. A wall decal whose wall is gone has a small box at its place and is marked as a problem.
OverlayDecal makeOverlayDecal(const plynth::Floor& floor, const plynth::Decal& decal, double ppm);

// A shell building as what the canvas draws, in image pixels: its foot outline and centre, where each opening cuts the
// outline, and a tooltip with its type, size and the problems checkShellBuild finds.
OverlayShell makeOverlayShell(const plynth::Floor& floor, const plynth::Shell& shell, double ppm);

// An awning as what the canvas draws, in image pixels: its footprint on the plan, and a tooltip with its size and
// what is wrong.
OverlayAwning makeOverlayAwning(const plynth::Floor& floor, const plynth::Awning& awning, double ppm);
// A band or cornice as what the canvas draws, in image pixels: a line just outside each wall face that no room of
// the floor claims, for the walls it lists, or for every wall when it lists none.
OverlayBand makeOverlayBand(const plynth::Floor& floor, const plynth::FacadeBand& band, double ppm);
// A pergola as what the canvas draws, in image pixels: its outline, its posts and the centre lines of its rafters, and a
// tooltip with the number of posts and what is wrong.
OverlayPergola makeOverlayPergola(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::Pergola& pergola,
                                  double ppm);

// Adds every canopy of the floor to the overlay: its outline as drawn, its id and the generator items standing
// inside it as its posts.
void addOverlayCanopies(OverlayData& overlay, const plynth::Floor& floor, double ppm);

// A bay window as what the canvas draws, in image pixels: its outline standing out from the wall face on the side it
// stands on, closed along the wall, and a tooltip with its size and what is wrong.
OverlayBayWindow makeOverlayBayWindow(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::BayWindow& bay,
                                      double ppm);

}
