#include "DormerTool.h"

#include "canvas/OverlayBuilder.h"
#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Dormers.h>
#include <plynth/core/commands/DormerCommands.h>

#include <QKeyEvent>
#include <QPainter>

#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

constexpr int kDragStartPixels = 3;
// The preview is worked out again only when the cursor has moved this far, in metres.
constexpr double kPreviewStep = 0.01;

// Rounds a length to the project grid, or leaves it when the grid is off or Ctrl is held.
double snapLength(const ToolController& host, double metres, bool free)
{
    if (free || !host.snapToGrid())
        return metres;
    const double step = host.document().project().settings.gridSize;
    return step > 0.0 ? std::round(metres / step) * step : metres;
}

// The direction along the front of a drawn dormer, on the plan. Zero when it stands on no roof.
plynth::Vec2 alongFront(const OverlayDormer* drawn)
{
    if (drawn == nullptr)
        return plynth::Vec2{};
    return plynth::Vec2{-drawn->facing.y(), drawn->facing.x()};
}

}

// The selected dormer when it is on the shown floor and the project can be edited.
const plynth::Dormer* DormerEditor::selected() const
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr || host_.document().isReadOnly() || host_.selection().kind() != SelectionKind::Dormer)
        return nullptr;
    return plynth::findDormer(*floor, host_.selection().id().toStdString());
}

// Where the two width handles are in canvas pixels: the ends of the selected dormer's front. Empty when it stands
// on no roof, so its front has no direction.
std::optional<std::array<QPointF, 2>> DormerEditor::handlesView() const
{
    if (selected() == nullptr)
        return std::nullopt;
    const OverlayDormer* drawn = host_.canvas().dormer(host_.selection().id());
    if (drawn == nullptr || drawn->facing.isNull())
        return std::nullopt;
    const QPointF half = QPointF(-drawn->facing.y(), drawn->facing.x()) * (drawn->width / 2.0);
    return std::array<QPointF, 2>{host_.canvas().sceneToView(drawn->front - half),
                                  host_.canvas().sceneToView(drawn->front + half)};
}

// Says whether the cursor is over one of the width handles.
bool DormerEditor::overHandle(const QPoint& view) const
{
    const std::optional<std::array<QPointF, 2>> handles = handlesView();
    if (!handles.has_value())
        return false;
    const double reach = Theme::instance().handleSize() / 2.0 + 3.0;
    for (const QPointF& at : *handles)
        if (std::hypot(view.x() - at.x(), view.y() - at.y()) <= reach)
            return true;
    return false;
}

// Starts changing the width when a handle of the selected dormer is pressed.
bool DormerEditor::pressHandle(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton || !overHandle(mouse.view))
        return false;
    const plynth::Dormer* dormer = selected();
    const OverlayDormer* drawn = host_.canvas().dormer(host_.selection().id());
    if (dormer == nullptr || drawn == nullptr)
        return false;
    dormer_ = dormer->id;
    start_ = plynth::Vec2{dormer->x, dormer->y};
    along_ = alongFront(drawn);
    key_ = host_.nextMergeKey();
    mode_ = Mode::Width;
    return true;
}

// Selects the dormer under the press and remembers where on it the press was and which way its eaves run.
bool DormerEditor::pressBody(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return false;
    const QString id = host_.canvas().dormerAt(mouse.scene);
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (id.isEmpty() || floor == nullptr || !ppm.has_value())
        return false;
    host_.selection().set(SelectionKind::Dormer, id);
    const plynth::Dormer* dormer = plynth::findDormer(*floor, id.toStdString());
    if (dormer == nullptr || host_.document().isReadOnly())
        return true;
    dormer_ = dormer->id;
    start_ = plynth::Vec2{dormer->x, dormer->y};
    grab_ = plynth::Vec2{dormer->x - mouse.scene.x() / *ppm, dormer->y - mouse.scene.y() / *ppm};
    along_ = alongFront(host_.canvas().dormer(id));
    pressView_ = mouse.view;
    key_ = host_.nextMergeKey();
    mode_ = Mode::MovePending;
    return true;
}

// Follows the cursor once it has travelled a few pixels from the press.
void DormerEditor::moved(const ToolMouse& mouse)
{
    if (mode_ == Mode::None || !(mouse.buttons & Qt::LeftButton))
        return;
    if (mode_ == Mode::MovePending) {
        const QPoint d = mouse.view - pressView_;
        if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
            return;
        mode_ = Mode::Move;
    }
    if (mode_ == Mode::Move)
        moveTo(mouse);
    else
        widenTo(mouse);
}

// Moves the dormer along its eaves to the cursor, by grid steps unless Ctrl is held. With Ctrl it follows the
// cursor anywhere, up and down the slope too.
void DormerEditor::moveTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Dormer* dormer = floor && ppm ? plynth::findDormer(*floor, dormer_) : nullptr;
    if (dormer == nullptr)
        return;
    const bool free = (mouse.modifiers & Qt::ControlModifier) != 0;
    plynth::Vec2 at{mouse.scene.x() / *ppm + grab_.x, mouse.scene.y() / *ppm + grab_.y};
    if (!free && (along_.x != 0.0 || along_.y != 0.0)) {
        const double distance =
            snapLength(host_, (at.x - start_.x) * along_.x + (at.y - start_.y) * along_.y, false);
        at = plynth::Vec2{start_.x + along_.x * distance, start_.y + along_.y * distance};
    }
    if (at.x == dormer->x && at.y == dormer->y)
        return;
    plynth::Dormer values = *dormer;
    values.x = at.x;
    values.y = at.y;
    tryValues(values);
}

// Sets the width to twice the cursor's distance from the middle of the front, along the front, by grid steps
// unless Ctrl is held. The middle stays where it is.
void DormerEditor::widenTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Dormer* dormer = floor && ppm ? plynth::findDormer(*floor, dormer_) : nullptr;
    if (dormer == nullptr)
        return;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const double half = std::abs((at.x - start_.x) * along_.x + (at.y - start_.y) * along_.y);
    const double width = snapLength(host_, half * 2.0, (mouse.modifiers & Qt::ControlModifier) != 0);
    if (std::abs(width - dormer->width) < 1e-9)
        return;
    plynth::Dormer values = *dormer;
    values.width = width;
    tryValues(values);
}

// Runs SetDormerCommand with new values when core says the dormer fits there, and skips them otherwise. A
// refusal from the command, such as an overlap with another dormer, ends the drag.
void DormerEditor::tryValues(const plynth::Dormer& values)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return;
    const plynth::Plan& plan = host_.document().plan();
    if (!plynth::checkDormer(values).ok() ||
        !plynth::dormerPlacement(plan, *floor, values, plynth::floorElevations(plan)).status.ok())
        return;
    if (!host_.run(std::make_unique<plynth::SetDormerCommand>(dormer_, values, key_)).ok())
        mode_ = Mode::None;
}

// Ends the drag. The merge key already made it one undo step.
void DormerEditor::released()
{
    mode_ = Mode::None;
}

// Forgets a drag in progress.
void DormerEditor::reset()
{
    mode_ = Mode::None;
    dormer_.clear();
}

// Draws the two square width handles of the selected dormer, amber while hovered or dragged.
void DormerEditor::paintHandles(QPainter& painter, bool hover) const
{
    const std::optional<std::array<QPointF, 2>> handles = handlesView();
    if (!handles.has_value())
        return;
    const Theme& t = Theme::instance();
    const bool active = hover || mode_ == Mode::Width;
    const double side = t.handleSize();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(active ? t.planSelection() : t.planLine(), 2));
    painter.setBrush(t.sheet());
    for (const QPointF& at : *handles)
        painter.drawRect(QRectF(at.x() - side / 2.0, at.y() - side / 2.0, side, side));
}

// The status bar hint for this tool.
QString DormerTool::hint() const
{
    return QObject::tr("Click a pitched roof to add a dormer.");
}

// The longer help shown in the tool's tooltip.
QString DormerTool::tooltip() const
{
    return QObject::tr("Click a pitched roof to place a dormer with its front there. Drag a dormer to move it along the "
                       "eaves, Ctrl moves it freely. Drag the square handles at the ends of its front to change its width. "
                       "Delete removes it.");
}

// A new dormer with its front at a place: the values of the selected dormer of the shown floor, or the defaults.
plynth::Dormer DormerTool::newDormer(plynth::Vec2 at) const
{
    plynth::Dormer dormer;
    if (host_.selection().kind() == SelectionKind::Dormer)
        if (const plynth::Floor* floor = host_.floor())
            if (const plynth::Dormer* like = plynth::findDormer(*floor, host_.selection().id().toStdString()))
                dormer = *like;
    dormer.id.clear();
    dormer.x = at.x;
    dormer.y = at.y;
    return dormer;
}

// Drops the outline of the dormer that would be placed.
void DormerTool::clearPreview()
{
    if (!preview_.has_value() && !previewAt_.has_value())
        return;
    preview_.reset();
    previewAt_.reset();
    host_.canvas().viewport()->update();
}

// Drops a drag and the outline when another tool takes over.
void DormerTool::deactivate()
{
    editor_.reset();
    clearPreview();
    hover_ = false;
}

// Starts a width drag on a handle, selects a dormer under the click, or places a new dormer there.
void DormerTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    if (editor_.pressHandle(mouse) || editor_.pressBody(mouse)) {
        clearPreview();
        return;
    }
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    host_.placeDormer(newDormer(plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm}));
    clearPreview();
}

// Moves or widens the pressed dormer, or shows where a new one would go while the cursor is over a roof.
void DormerTool::mouseMoved(const ToolMouse& mouse)
{
    if (editor_.busy()) {
        editor_.moved(mouse);
        return;
    }
    const bool overHandle = editor_.overHandle(mouse.view);
    if (overHandle != hover_) {
        hover_ = overHandle;
        host_.canvas().viewport()->update();
    }
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (overHandle || !ppm.has_value() || !host_.canvas().dormerAt(mouse.scene).isEmpty() ||
        host_.canvas().roofAt(mouse.scene).isEmpty()) {
        clearPreview();
        return;
    }
    previewAt(plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm});
}

// Ends a drag.
void DormerTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button == Qt::LeftButton)
        editor_.released();
}

// Hides the outline when the cursor leaves the plan.
void DormerTool::mouseLeft()
{
    hover_ = false;
    clearPreview();
}

// Esc drops a drag and clears the selection.
bool DormerTool::keyPressed(QKeyEvent* event)
{
    if (event->key() != Qt::Key_Escape)
        return false;
    editor_.reset();
    clearPreview();
    host_.selection().clear();
    return true;
}

// A drag on the old floor ends when another floor is shown.
void DormerTool::floorChanged()
{
    editor_.reset();
    clearPreview();
}

// The roofs or the selected dormer may have changed, so the outline is worked out again.
void DormerTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    if (!previewAt_.has_value() || editor_.busy())
        return;
    const plynth::Vec2 at = *previewAt_;
    previewAt_.reset();
    previewAt(at);
}

// Works out the outline of a new dormer with its front at a place, unless the cursor has barely moved.
void DormerTool::previewAt(plynth::Vec2 at)
{
    if (previewAt_.has_value() && std::hypot(at.x - previewAt_->x, at.y - previewAt_->y) < kPreviewStep)
        return;
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Plan& plan = host_.document().plan();
    preview_ = makeOverlayDormer(plan, *floor, newDormer(at), plynth::floorElevations(plan), *ppm);
    previewAt_ = at;
    host_.canvas().viewport()->update();
}

// Draws the outline of the dormer that would be placed, dashed, amber where it fits and muted where it does not,
// then the width handles of the selected dormer.
void DormerTool::paint(QPainter& painter)
{
    if (preview_.has_value() && !preview_->footprint.isEmpty()) {
        const Theme& t = Theme::instance();
        const QTransform view = host_.canvas().viewportTransform();
        const QColor accent = preview_->problem ? t.sheetInk() : t.planSelection();
        const qreal dash = t.proposalDash();
        QPen outline(accent, 1.5);
        outline.setDashPattern({dash, dash});
        QColor fill = accent;
        fill.setAlpha(t.roomFillAlpha());
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(outline);
        painter.setBrush(fill);
        painter.drawPolygon(view.map(preview_->footprint));
        const QPointF half = QPointF(-preview_->facing.y(), preview_->facing.x()) * (preview_->width / 2.0);
        painter.setPen(QPen(accent, 3.0, Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(view.map(preview_->front - half), view.map(preview_->front + half));
    }
    editor_.paintHandles(painter, hover_);
}

}
