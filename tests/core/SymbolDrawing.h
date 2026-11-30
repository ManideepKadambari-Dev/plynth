#pragma once

#include "TestImages.h"

#include <plynth/core/detection/PlanSymbols.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace plynth::test {

// Test plans are drawn by these functions at 100 pixels per metre, the way a person would draw a floor plan:
// thick bars for walls and thin lines for everything else.

inline constexpr double kPpm = 100.0;

// A thin line in metres.
inline void thinLine(GrayImage& img, double x0, double y0, double x1, double y1, double widthPx = 2.0)
{
    fillBar(img, x0 * kPpm, y0 * kPpm, x1 * kPpm, y1 * kPpm, widthPx);
}

// A dashed thin line in metres.
inline void dashedLine(GrayImage& img, double x0, double y0, double x1, double y1, double dash = 0.15, double gap = 0.1)
{
    const double len = std::hypot(x1 - x0, y1 - y0);
    for (double t = 0.0; t < len; t += dash + gap) {
        const double e = std::min(len, t + dash);
        thinLine(img, x0 + (x1 - x0) * t / len, y0 + (y1 - y0) * t / len, x0 + (x1 - x0) * e / len, y0 + (y1 - y0) * e / len);
    }
}

// A wall bar from one centre line point to another, thickness in metres.
inline void wall(GrayImage& img, double x0, double y0, double x1, double y1, double thickness = 0.2)
{
    const double len = std::hypot(x1 - x0, y1 - y0);
    const double ux = (x1 - x0) / len;
    const double uy = (y1 - y0) / len;
    const double h = thickness / 2.0;
    fillBar(img, (x0 - ux * h) * kPpm, (y0 - uy * h) * kPpm, (x1 + ux * h) * kPpm, (y1 + uy * h) * kPpm, thickness * kPpm);
}

// A four wall room, outer corners on the given rectangle's centre lines.
inline void roomWalls(GrayImage& img, double x0, double y0, double x1, double y1, double thickness = 0.2)
{
    wall(img, x0, y0, x1, y0, thickness);
    wall(img, x1, y0, x1, y1, thickness);
    wall(img, x1, y1, x0, y1, thickness);
    wall(img, x0, y1, x0, y0, thickness);
}

// A symbol canvas that draws a registered symbol on an image at a position, size and rotation. The symbol's
// drawing runs from 0 to 1 across its width and from its back to its front; the front faces +y turned clockwise
// by the rotation, as Item::rotation says.
class ImageCanvas : public SymbolCanvas {
public:
    ImageCanvas(GrayImage& img, double cx, double cy, double width, double depth, double rotationDegrees, double strokePx = 2.0)
        : img_(img), cx_(cx), cy_(cy), w_(width), d_(depth), stroke_(strokePx)
    {
        const double r = rotationDegrees * std::numbers::pi / 180.0;
        e1x_ = std::cos(r);
        e1y_ = std::sin(r);
        e2x_ = -std::sin(r);
        e2y_ = std::cos(r);
    }

    void line(double x0, double y0, double x1, double y1) override
    {
        const auto a = at(x0, y0);
        const auto b = at(x1, y1);
        fillBar(img_, a.first * kPpm, a.second * kPpm, b.first * kPpm, b.second * kPpm, stroke_);
    }
    void box(double x, double y, double w, double d) override
    {
        line(x, y, x + w, y);
        line(x + w, y, x + w, y + d);
        line(x + w, y + d, x, y + d);
        line(x, y + d, x, y);
    }
    void ellipse(double cx, double cy, double rx, double ry) override
    {
        const int steps = 48;
        for (int i = 0; i < steps; ++i) {
            const double a0 = 2.0 * std::numbers::pi * i / steps;
            const double a1 = 2.0 * std::numbers::pi * (i + 1) / steps;
            line(cx + rx * std::cos(a0), cy + ry * std::sin(a0), cx + rx * std::cos(a1), cy + ry * std::sin(a1));
        }
    }

private:
    std::pair<double, double> at(double x, double y) const
    {
        const double u = (x - 0.5) * w_;
        const double v = (y - 0.5) * d_;
        return {cx_ + u * e1x_ + v * e2x_, cy_ + u * e1y_ + v * e2y_};
    }

    GrayImage& img_;
    double cx_;
    double cy_;
    double w_;
    double d_;
    double stroke_;
    double e1x_ = 1.0;
    double e1y_ = 0.0;
    double e2x_ = 0.0;
    double e2y_ = 1.0;
};

// Draws the registered symbol with this id.
inline void drawSymbol(GrayImage& img, const std::string& id, double cx, double cy, double width, double depth,
                       double rotation, double strokePx = 2.0)
{
    const Symbol* symbol = findSymbol(id);
    ImageCanvas canvas(img, cx, cy, width, depth, rotation, strokePx);
    symbol->draw(canvas);
}

// A door symbol on a wall: the leaf as a line and the swing as a quarter circle.
inline void doorArc(GrayImage& img, double hingeX, double hingeY, double radius, int quadrant)
{
    const double sx = (quadrant & 1) ? -1.0 : 1.0;
    const double sy = (quadrant & 2) ? -1.0 : 1.0;
    thinLine(img, hingeX, hingeY, hingeX + sx * radius, hingeY);
    const int steps = 24;
    for (int i = 0; i < steps; ++i) {
        const double a0 = std::numbers::pi / 2.0 * i / steps;
        const double a1 = std::numbers::pi / 2.0 * (i + 1) / steps;
        thinLine(img, hingeX + sx * radius * std::cos(a0), hingeY + sy * radius * std::sin(a0),
                 hingeX + sx * radius * std::cos(a1), hingeY + sy * radius * std::sin(a1));
    }
}

// A window symbol in a wall gap: the frame of two thin lines the wall's thickness apart.
inline void windowSymbol(GrayImage& img, double x0, double y0, double x1, double y1, double wallThickness = 0.2)
{
    const double len = std::hypot(x1 - x0, y1 - y0);
    const double nx = -(y1 - y0) / len * wallThickness / 2.0;
    const double ny = (x1 - x0) / len * wallThickness / 2.0;
    thinLine(img, x0 + nx, y0 + ny, x1 + nx, y1 + ny);
    thinLine(img, x0 - nx, y0 - ny, x1 - nx, y1 - ny);
    thinLine(img, x0, y0, x1, y1, 1.0);
}

// A stair of straight treads: an outline, a tread line every going, and optionally an arrow along the climb. The
// stair's bottom edge middle is at (x, y); it climbs along the direction frontOf(rotation). Metres and degrees.
inline void stairSymbol(GrayImage& img, double x, double y, double rotation, double width, int treads, double going,
                        bool arrow)
{
    const double r = rotation * std::numbers::pi / 180.0;
    const double cx = -std::sin(r);
    const double cy = std::cos(r);
    const double rx = std::cos(r);
    const double ry = std::sin(r);
    const auto at = [&](double along, double across) {
        return std::pair<double, double>{x + cx * along + rx * across, y + cy * along + ry * across};
    };
    const double length = going * treads;
    for (int i = 0; i <= treads; ++i) {
        const auto a = at(i * going, -width / 2.0);
        const auto b = at(i * going, width / 2.0);
        thinLine(img, a.first, a.second, b.first, b.second);
    }
    const auto a0 = at(0.0, -width / 2.0);
    const auto a1 = at(length, -width / 2.0);
    const auto b0 = at(0.0, width / 2.0);
    const auto b1 = at(length, width / 2.0);
    thinLine(img, a0.first, a0.second, a1.first, a1.second);
    thinLine(img, b0.first, b0.second, b1.first, b1.second);
    if (arrow) {
        const auto s = at(0.15 * length, 0.0);
        const auto e = at(0.85 * length, 0.0);
        thinLine(img, s.first, s.second, e.first, e.second);
        const auto h1 = at(0.85 * length - 0.2, -0.15);
        const auto h2 = at(0.85 * length - 0.2, 0.15);
        thinLine(img, e.first, e.second, h1.first, h1.second);
        thinLine(img, e.first, e.second, h2.first, h2.second);
    }
}

// The difference between two angles in degrees, from 0 to 180.
inline double angleGap(double a, double b)
{
    double d = std::fmod(std::fabs(a - b), 360.0);
    if (d > 180.0) d = 360.0 - d;
    return d;
}

}
