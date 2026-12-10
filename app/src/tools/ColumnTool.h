#pragma once

#include "tools/Tool.h"

#include <plynth/core/Plan.h>

#include <QPoint>
#include <QPointF>

namespace plynth::app {

// Places columns: a click on an empty spot adds a round column with the defaults, snapped to the grid, and selects
// it. A click on a column selects it and a drag moves it, one undo step for one drag. Ctrl places freely. Delete
// removes the selected column.
class ColumnTool : public Tool {
public:
    explicit ColumnTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::Column; }
    QString hint() const override;
    QString tooltip() const override;

    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    bool keyPressed(QKeyEvent* event) override;
    void floorChanged() override;

private:
    enum class Mode { None, MovePending, Move };

    void reset();

    Mode mode_ = Mode::None;
    plynth::Id column_;
    QPoint pressView_;
    QPointF grab_;
    int key_ = 0;
};

}
