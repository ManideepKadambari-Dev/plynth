#pragma once

#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>

#include <QString>

namespace plynth::app {

// Draws round shell buildings: press at the centre and drag out the radius, snapped to the grid and to 5 cm steps
// (Ctrl places freely). On release a shell with a round foot is added with one door, as one undo step. + and - change
// the shell type. A click on a shell selects it.
class ShellTool : public Tool {
public:
    explicit ShellTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::Shell; }
    QString hint() const override;
    QString tooltip() const override;

    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    bool keyPressed(QKeyEvent* event) override;
    void floorChanged() override;
    void paint(QPainter& painter) override;

    // Adds a shell with a round foot and one door on the shown floor and selects it. For the release and for checks.
    // False when it was refused.
    bool place(plynth::Vec2 centre, double radius);

private:
    void cancel();
    void stepType(bool up);
    QString typeName() const;

    bool dragging_ = false;
    plynth::Vec2 centre_;
    double radius_ = 0.0;
    QString pressedShell_;
    plynth::Id typeId_ = "dome";
};

}
