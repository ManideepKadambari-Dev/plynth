#pragma once

#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>

#include <QPoint>
#include <QString>

namespace plynth::app {

// Draws round towers: press at the centre and drag out the radius, snapped to the grid and to 5 cm steps (Ctrl
// places freely). On release a small menu asks how many floors up the tower goes and how many curved walls make
// its circle, and picking a range adds the points, walls and a room on each of those floors as one undo step.
class TowerTool : public Tool {
public:
    explicit TowerTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::Tower; }
    QString hint() const override;
    QString tooltip() const override;

    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    bool keyPressed(QKeyEvent* event) override;
    void floorChanged() override;
    void paint(QPainter& painter) override;

    // Adds a tower on the shown floor up to a floor with the tool's number of walls, and selects its room there.
    // For the menu and for checks. False when it was refused.
    bool place(plynth::Vec2 centre, double radius, const plynth::Id& toFloor);

private:
    void cancel();
    void chooseRange(const QPoint& global);

    bool dragging_ = false;
    bool menuOpen_ = false;
    plynth::Vec2 centre_;
    double radius_ = 0.0;
    int arcs_ = 4;
};

}
