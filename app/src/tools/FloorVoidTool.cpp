#include "FloorVoidTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/SnapGuides.h"
#include "tools/ToolController.h"

#include <plynth/core/commands/FloorVoidCommands.h>

#include <QGuiApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QPolygonF>

#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

// A plan point in metres as a canvas pixel position.
QPointF toView(ToolController& host, double ppm, double x, double y)
{
    return host.canvas().sceneToView(QPointF(x * ppm, y * ppm));
}

}

// The status bar hint for this tool.
QString FloorVoidTool::hint() const
{
    if (corners_.size() >= 3)
        return QObject::tr("Click the next corner, Enter to finish.");
    return QObject::tr("Click the corners of the hole in the floor.");
}

// The longer help shown in the tool's tooltip.
QString FloorVoidTool::tooltip() const
{
    return QObject::tr("Click each corner of the hole on the upper floor of a double height room or an atrium. Click the "
                       "first corner or press Enter to add the void. Backspace takes back a corner. Click a void to select "
                       "it. Esc stops.");
}

// Starts with no outline.
void FloorVoidTool::activate()
{
    cancel();
}

// Drops the outline being drawn.
void FloorVoidTool::deactivate()
{
    corners_.clear();
    preview_.reset();
    lastScene_.reset();
}

// An outline belongs to one floor.
void FloorVoidTool::floorChanged()
{
    cancel();
}

// A change made from outside (undo, redo, reload) keeps the outline being drawn, but its snap may move.
void FloorVoidTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    refreshPreview();
}

// Forgets the outline being drawn.
void FloorVoidTool::cancel()
{
    corners_.clear();
    refreshPreview();
    host_.hintChanged();
}

// Snaps the cursor like a wall end, lined up with the corners placed so far. Shift keeps the edge from the last
// corner straight, Ctrl turns snapping off.
plynth::SnapResult FloorVoidTool::snapFor(QPointF scene, Qt::KeyboardModifiers modifiers) const
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    plynth::SnapResult plain;
    plain.position = plynth::Vec2{scene.x() / *ppm, scene.y() / *ppm};
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr || (modifiers & Qt::ControlModifier))
        return plain;
    plynth::SnapOptions options;
    options.radius = host_.snapRadiusMetres();
    if (host_.snapToGrid())
        options.gridSize = host_.document().project().settings.gridSize;
    options.alignTo = corners_;
    if (!corners_.empty() && (modifiers & Qt::ShiftModifier))
        options.orthogonalFrom = corners_.back();
    return plynth::snapPosition(*floor, plain.position, options);
}

// True when a canvas pixel position is on the first corner of an outline that can close.
bool FloorVoidTool::nearFirstCorner(const QPoint& view) const
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (corners_.size() < 3 || !ppm.has_value())
        return false;
    const QPointF first = toView(host_, *ppm, corners_.front().x, corners_.front().y);
    return std::hypot(view.x() - first.x(), view.y() - first.y()) <= Theme::instance().snapRadius();
}

// The void of the shown floor under a scene position, or none.
std::optional<plynth::Id> FloorVoidTool::voidAt(QPointF scene) const
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return std::nullopt;
    const plynth::Vec2 at{scene.x() / *ppm, scene.y() / *ppm};
    for (auto it = floor->voids.rbegin(); it != floor->voids.rend(); ++it) {
        std::vector<plynth::Vec2> ring;
        for (const plynth::PlanXY& p : it->outline)
            ring.push_back(plynth::Vec2{p.x, p.y});
        if (ring.size() >= 3 && plynth::insidePolygon(at, ring))
            return it->id;
    }
    return std::nullopt;
}

// A click adds a corner, or closes the outline on the first corner. Before the first corner a click inside a void
// selects it. Right click stops.
void FloorVoidTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button == Qt::RightButton) {
        cancel();
        return;
    }
    if (mouse.button != Qt::LeftButton || host_.floor() == nullptr || !host_.pixelsPerMetre().has_value())
        return;
    if (corners_.empty()) {
        if (const std::optional<plynth::Id> hit = voidAt(mouse.scene)) {
            host_.selection().set(SelectionKind::FloorVoid, QString::fromStdString(*hit));
            return;
        }
    }
    if (nearFirstCorner(mouse.view)) {
        finish();
        return;
    }
    const plynth::SnapResult snap = snapFor(mouse.scene, mouse.modifiers);
    if (!corners_.empty() && plynth::distance(corners_.back(), snap.position) < 1e-6)
        return;
    corners_.push_back(snap.position);
    lastScene_ = mouse.scene;
    refreshPreview();
    host_.hintChanged();
}

// Moves the rubber band with the cursor.
void FloorVoidTool::mouseMoved(const ToolMouse& mouse)
{
    lastScene_ = mouse.scene;
    refreshPreview();
}

// Hides the rubber band when the cursor leaves the plan.
void FloorVoidTool::mouseLeft()
{
    lastScene_.reset();
    refreshPreview();
}

// Enter adds the void, Backspace takes back the last corner and Esc stops.
bool FloorVoidTool::keyPressed(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Escape:
        cancel();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (corners_.size() < 3)
            return false;
        finish();
        return true;
    case Qt::Key_Backspace:
        if (corners_.empty())
            return false;
        corners_.pop_back();
        refreshPreview();
        host_.hintChanged();
        return true;
    default:
        return false;
    }
}

// Shift and Control change the snapped position, so the preview is worked out again.
void FloorVoidTool::modifiersChanged()
{
    refreshPreview();
}

// Works out the snapped place under the last cursor position and repaints.
void FloorVoidTool::refreshPreview()
{
    preview_.reset();
    if (lastScene_.has_value() && host_.pixelsPerMetre().has_value())
        preview_ = snapFor(*lastScene_, QGuiApplication::keyboardModifiers());
    host_.canvas().viewport()->update();
}

// Adds the outline drawn so far as a void and starts a new one. A refused outline stays so it can be fixed.
void FloorVoidTool::finish()
{
    const std::vector<plynth::Vec2> corners = corners_;
    if (placeVoid(corners))
        cancel();
}

// Runs AddFloorVoidCommand with the outline and the void's start values, and selects the new void.
bool FloorVoidTool::placeVoid(const std::vector<plynth::Vec2>& corners)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr || host_.document().isReadOnly() || corners.size() < 3)
        return false;
    plynth::FloorVoid floorVoid;
    for (const plynth::Vec2& c : corners)
        floorVoid.outline.push_back(plynth::PlanXY{c.x, c.y});
    auto command = std::make_unique<plynth::AddFloorVoidCommand>(floor->id, floorVoid);
    const plynth::AddFloorVoidCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::FloorVoid, QString::fromStdString(raw->newFloorVoidId()));
    return true;
}

// Draws the voids of the shown floor hatched, the selected one stronger, then the outline so far with a faint fill,
// the rubber band to the cursor, the first corner ring that closes it, and the snap guides.
void FloorVoidTool::paint(QPainter& painter)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Floor* floor = host_.floor();
    if (!ppm.has_value() || floor == nullptr)
        return;
    const Theme& t = Theme::instance();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const plynth::FloorVoid& v : floor->voids) {
        QPolygonF ring;
        for (const plynth::PlanXY& p : v.outline)
            ring << toView(host_, *ppm, p.x, p.y);
        const bool selected = host_.selection().kind() == SelectionKind::FloorVoid &&
                              host_.selection().id() == QString::fromStdString(v.id);
        const QColor edge = selected ? t.planSelection() : t.planLine();
        QColor fill = edge;
        fill.setAlpha(static_cast<int>(std::lround(t.deckAreaOpacity() * 255.0)));
        painter.setPen(QPen(edge, selected ? 2.0 : 1.5));
        painter.setBrush(QBrush(fill, Qt::BDiagPattern));
        painter.drawPolygon(ring);
    }

    QPolygonF outline;
    for (const plynth::Vec2& c : corners_)
        outline << toView(host_, *ppm, c.x, c.y);
    const bool closing = preview_.has_value() && lastScene_.has_value() &&
                         nearFirstCorner(host_.canvas().sceneToView(*lastScene_).toPoint());
    if (preview_.has_value() && !corners_.empty() && !closing)
        outline << toView(host_, *ppm, preview_->position.x, preview_->position.y);
    if (outline.size() >= 3) {
        QColor fill = t.planSelection();
        fill.setAlpha(static_cast<int>(std::lround(t.deckAreaOpacity() * 255.0)));
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawPolygon(outline);
    }
    if (outline.size() >= 2) {
        painter.setPen(QPen(t.planSelection(), 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolyline(outline);
        if (closing || outline.size() >= 3) {
            QPen back(t.planSelection(), 1);
            back.setDashPattern({static_cast<qreal>(t.proposalDash()), static_cast<qreal>(t.proposalDash())});
            painter.setPen(back);
            painter.drawLine(outline.last(), outline.first());
        }
    }
    const double radius = t.pointDot() / 2.0;
    painter.setPen(Qt::NoPen);
    painter.setBrush(t.planSelection());
    for (const plynth::Vec2& c : corners_)
        painter.drawEllipse(toView(host_, *ppm, c.x, c.y), radius, radius);
    if (corners_.size() >= 3) {
        painter.setPen(QPen(closing ? t.planSelection() : t.sheetInk(), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(toView(host_, *ppm, corners_.front().x, corners_.front().y), radius + 4, radius + 4);
    }
    if (preview_.has_value() && !closing)
        paintSnap(painter, host_.canvas(), *ppm, *preview_);
}

}
