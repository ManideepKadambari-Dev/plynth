#pragma once

#include "plynth/core/detection/PlanSymbols.h"

#include <opencv2/core.hpp>

#include <stop_token>
#include <vector>

namespace plynth {

// Everything one symbol detection run found, before it is put in a SymbolProposals.
struct SymbolFindings {
    std::vector<ProposedFurniture> furniture;
    std::vector<ProposedRailing> railings;
    std::vector<ProposedStair> stairs;
};

// The ink of the image split by stroke thickness. All masks are 8 bit, 255 where set.
struct SymbolLayers {
    double ppm = 0.0;
    cv::Mat ink;       // every dark pixel
    cv::Mat thick;     // strokes at least the wall thickness: walls and solid blocks
    cv::Mat thickNear; // thick, grown by a pixel, which also covers the soft edge of a wall
    cv::Mat thin;      // ink that is not thick: symbols, door arcs, windows, dimension lines, text
};

// One connected cluster of thin strokes (strokes closer than about 4 cm are one cluster).
struct StrokeGroup {
    std::vector<cv::Point> pixels;
    bool claimed = false; // a stair or a piece of furniture took it
};

// A turned rectangle round a group: centre, the unit direction e1 along its first side, e2 a quarter turn
// clockwise from it (on screen, y down), and the side lengths a (along e1) and b (along e2) in pixels.
struct StrokeFrame {
    cv::Point2f centre;
    cv::Point2f e1;
    cv::Point2f e2;
    float a = 0.f;
    float b = 0.f;
};

// The turned rectangle of smallest area round some pixels. With longFirst the first side is the longer one.
StrokeFrame strokeFrame(const std::vector<cv::Point>& pixels, bool longFirst);

// A position in pixels as metres.
Vec2 toMetres(cv::Point2f p, double ppm);

// Stairs: finds groups of evenly spaced parallel treads and marks those groups claimed.
std::vector<ProposedStair> findStairs(const SymbolLayers& layers, std::vector<StrokeGroup>& groups,
                                      const SymbolParams& params, std::stop_token stop);

// Furniture: matches each unclaimed group against the symbol set, and proposes plain footprints for closed
// shapes inside rooms that match nothing. Marks the groups it used claimed.
std::vector<ProposedFurniture> findFurniture(const SymbolLayers& layers, std::vector<StrokeGroup>& groups,
                                             const SymbolParams& params, std::stop_token stop);

// Railings: finds thin lines that run out from the walls along the open edges of balconies and decks, in the
// strokes no group has claimed.
std::vector<ProposedRailing> findRailings(const SymbolLayers& layers, const std::vector<StrokeGroup>& groups,
                                          const SymbolParams& params, std::stop_token stop);

SymbolFindings findSymbols(const GrayImage& image, double pixelsPerMetre, const SymbolParams& params,
                           std::stop_token stop);

}
