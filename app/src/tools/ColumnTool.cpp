#include "ColumnTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "tools/ToolController.h"

#include <plynth/core/commands/ColumnCommands.h>

#include <QKeyEvent>

#include <cmath>
#include <memory>
#include <optional>

namespace plynth::app {

namespace {

constexpr int kDragStartPixels = 3;

}

// The status bar hint for this tool.
QString ColumnTool::hint() const
{
    return QObject::tr("Click to place a column.");
}

// The longer help shown in the tool's tooltip.
QString ColumnTool::tooltip() const
{
    return QObject::tr("Click to place a column. Drag a column to move it, Delete removes it. Ctrl places freely.");
}

// Drops a drag when another tool takes over.
void ColumnTool::deactivate()
{
    reset();
}

// Forgets a drag in progress.
void ColumnTool::reset()
{
    mode_ = Mode::None;
    column_.clear();
}

// Selects the column under the click and prepares a move, or places a new column there.
void ColumnTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.document().isReadOnly())
        return;
    const QString id = host_.canvas().columnAt(mouse.scene);
    if (!id.isEmpty()) {
        host_.selection().set(SelectionKind::Column, id);
        const plynth::Column* column = plynth::findColumn(*floor, id.toStdString());
        if (column == nullptr)
            return;
        column_ = column->id;
        key_ = host_.nextMergeKey();
        pressView_ = mouse.view;
        grab_ = QPointF(column->x - mouse.scene.x() / *ppm, column->y - mouse.scene.y() / *ppm);
        mode_ = Mode::MovePending;
        return;
    }
    const plynth::Vec2 at = host_.snapLight(plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm},
                                            (mouse.modifiers & Qt::ControlModifier) != 0);
    plynth::Column column;
    column.x = at.x;
    column.y = at.y;
    auto command = std::make_unique<plynth::AddColumnCommand>(floor->id, column);
    plynth::AddColumnCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return;
    host_.selection().set(SelectionKind::Column, QString::fromStdString(raw->newColumnId()));
}

// Moves the pressed column once the mouse has travelled a few pixels, snapped to the grid unless Ctrl is held.
void ColumnTool::mouseMoved(const ToolMouse& mouse)
{
    if (mode_ == Mode::None || !(mouse.buttons & Qt::LeftButton))
        return;
    if (mode_ == Mode::MovePending) {
        const QPoint d = mouse.view - pressView_;
        if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
            return;
        mode_ = Mode::Move;
    }
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Column* column = plynth::findColumn(*floor, column_);
    if (column == nullptr) {
        reset();
        return;
    }
    const plynth::Vec2 at = host_.snapLight(
        plynth::Vec2{mouse.scene.x() / *ppm + grab_.x(), mouse.scene.y() / *ppm + grab_.y()},
        (mouse.modifiers & Qt::ControlModifier) != 0);
    plynth::Column values = *column;
    values.x = at.x;
    values.y = at.y;
    if (values == *column)
        return;
    if (!host_.run(std::make_unique<plynth::SetColumnCommand>(column_, values, key_)).ok())
        mode_ = Mode::None;
}

// Ends the drag. The merge key already made it one undo step.
void ColumnTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button == Qt::LeftButton)
        mode_ = Mode::None;
}

// Esc clears the selection.
bool ColumnTool::keyPressed(QKeyEvent* event)
{
    if (event->key() != Qt::Key_Escape)
        return false;
    reset();
    host_.selection().clear();
    return true;
}

// A drag on the old floor ends when another floor is shown.
void ColumnTool::floorChanged()
{
    reset();
}

}
