#include "DeckTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/SnapGuides.h"
#include "tools/ToolController.h"

#include <plynth/core/Decks.h>
#include <plynth/core/commands/DeckCommands.h>

#include <QGuiApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QPolygonF>

#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

constexpr int kDragStartPixels = 3;

// Snaps a corner wanted at a place like a wall end: to points, walls, lines through other corners and the grid.
// free (Ctrl) turns it off.
plynth::SnapResult snapCorner(const ToolController& host, plynth::Vec2 wanted, bool free,
                              const std::vector<plynth::Vec2>& alignTo, std::optional<plynth::Vec2> straightFrom)
{
    plynth::SnapResult plain;
    plain.position = wanted;
    const plynth::Floor* floor = host.floor();
    if (floor == nullptr || free)
        return plain;
    plynth::SnapOptions options;
    options.radius = host.snapRadiusMetres();
    if (host.snapToGrid())
        options.gridSize = host.document().project().settings.gridSize;
    options.alignTo = alignTo;
    options.orthogonalFrom = straightFrom;
    return plynth::snapPosition(*floor, wanted, options);
}

// A plan point in metres as a canvas pixel position.
QPointF toView(ToolController& host, double ppm, double x, double y)
{
    return host.canvas().sceneToView(QPointF(x * ppm, y * ppm));
}

}

// The selected deck when it is on the shown floor and the project can be edited.
const plynth::Deck* DeckEditor::selected() const
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr || host_.document().isReadOnly() || host_.selection().kind() != SelectionKind::Deck)
        return nullptr;
    return plynth::findDeck(*floor, host_.selection().id().toStdString());
}

// The corner of the selected deck whose handle is under a canvas pixel position.
std::optional<std::size_t> DeckEditor::handleAt(const QPoint& view) const
{
    const plynth::Deck* deck = selected();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (deck == nullptr || !ppm.has_value())
        return std::nullopt;
    const double reach = Theme::instance().handleSize() / 2.0 + 3.0;
    for (std::size_t i = deck->outline.size(); i-- > 0;) {
        const QPointF at = toView(host_, *ppm, deck->outline[i].x, deck->outline[i].y);
        if (std::hypot(view.x() - at.x(), view.y() - at.y()) <= reach)
            return i;
    }
    return std::nullopt;
}

// Says whether the cursor is over a corner handle.
bool DeckEditor::overHandle(const QPoint& view) const
{
    return handleAt(view).has_value();
}

// Starts moving a corner of the selected deck when its handle is pressed.
bool DeckEditor::pressHandle(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return false;
    const std::optional<std::size_t> corner = handleAt(mouse.view);
    const plynth::Deck* deck = selected();
    if (!corner.has_value() || deck == nullptr)
        return false;
    mode_ = Mode::Corner;
    deck_ = deck->id;
    corner_ = *corner;
    startOutline_ = deck->outline;
    key_ = host_.nextMergeKey();
    return true;
}

// Selects the deck under the click and prepares to move it once the mouse has travelled a few pixels.
bool DeckEditor::pressBody(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return false;
    const QString id = host_.canvas().deckAt(mouse.scene);
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (id.isEmpty() || floor == nullptr || !ppm.has_value())
        return false;
    host_.selection().set(SelectionKind::Deck, id);
    const plynth::Deck* deck = plynth::findDeck(*floor, id.toStdString());
    if (deck == nullptr || host_.document().isReadOnly())
        return true;
    deck_ = deck->id;
    startOutline_ = deck->outline;
    key_ = host_.nextMergeKey();
    pressView_ = mouse.view;
    pressAt_ = plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    mode_ = Mode::MovePending;
    return true;
}

// Follows the cursor while a drag is in progress.
void DeckEditor::moved(const ToolMouse& mouse)
{
    if (mode_ == Mode::None || !(mouse.buttons & Qt::LeftButton))
        return;
    if (mode_ == Mode::MovePending) {
        const QPoint d = mouse.view - pressView_;
        if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
            return;
        mode_ = Mode::Move;
    }
    if (mode_ == Mode::Corner)
        moveCorner(mouse);
    else
        moveDeck(mouse);
}

// Runs SetDeckCommand with a new outline and the deck's other values. A refusal ends the drag.
bool DeckEditor::apply(const std::vector<plynth::PlanXY>& outline)
{
    const plynth::Floor* floor = host_.floor();
    const plynth::Deck* deck = floor ? plynth::findDeck(*floor, deck_) : nullptr;
    if (deck == nullptr)
        return false;
    if (deck->outline == outline)
        return true;
    plynth::Deck values = *deck;
    values.outline = outline;
    if (host_.run(std::make_unique<plynth::SetDeckCommand>(deck_, values, key_)).ok())
        return true;
    mode_ = Mode::None;
    snap_.reset();
    return false;
}

// Moves the held corner to the cursor, snapped and lined up with the corners next to it.
void DeckEditor::moveCorner(const ToolMouse& mouse)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value() || corner_ >= startOutline_.size())
        return;
    const std::size_t count = startOutline_.size();
    const plynth::PlanXY before = startOutline_[(corner_ + count - 1) % count];
    const plynth::PlanXY after = startOutline_[(corner_ + 1) % count];
    snap_ = snapCorner(host_, plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm},
                       (mouse.modifiers & Qt::ControlModifier) != 0,
                       {plynth::Vec2{before.x, before.y}, plynth::Vec2{after.x, after.y}}, std::nullopt);
    std::vector<plynth::PlanXY> outline = startOutline_;
    outline[corner_] = plynth::PlanXY{snap_->position.x, snap_->position.y};
    apply(outline);
}

// Moves the whole outline with the cursor. The first corner lands on the grid unless Ctrl is held.
void DeckEditor::moveDeck(const ToolMouse& mouse)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value() || startOutline_.empty())
        return;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const plynth::Vec2 first{startOutline_.front().x + at.x - pressAt_.x, startOutline_.front().y + at.y - pressAt_.y};
    const plynth::Vec2 placed = host_.snapLight(first, (mouse.modifiers & Qt::ControlModifier) != 0);
    const double dx = placed.x - startOutline_.front().x;
    const double dy = placed.y - startOutline_.front().y;
    std::vector<plynth::PlanXY> outline = startOutline_;
    for (plynth::PlanXY& p : outline) {
        p.x += dx;
        p.y += dy;
    }
    apply(outline);
}

// Ends the drag. The merge key already made it one undo step.
void DeckEditor::released()
{
    if (mode_ == Mode::None)
        return;
    mode_ = Mode::None;
    snap_.reset();
    host_.canvas().viewport()->update();
}

// Forgets a drag.
void DeckEditor::reset()
{
    mode_ = Mode::None;
    snap_.reset();
}

// Draws a square handle on every corner of the selected deck, and the snap of a corner being moved.
void DeckEditor::paintHandles(QPainter& painter, bool hover) const
{
    const plynth::Deck* deck = selected();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (deck == nullptr || !ppm.has_value())
        return;
    const Theme& t = Theme::instance();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const double half = t.handleSize() / 2.0;
    for (std::size_t i = 0; i < deck->outline.size(); ++i) {
        const QPointF at = toView(host_, *ppm, deck->outline[i].x, deck->outline[i].y);
        const bool active = (mode_ == Mode::Corner && i == corner_) || (hover && mode_ == Mode::None);
        painter.setPen(QPen(active ? t.planSelection() : t.planLine(), 2));
        painter.setBrush(t.sheet());
        painter.drawRect(QRectF(at.x() - half, at.y() - half, half * 2.0, half * 2.0));
    }
    if (snap_.has_value())
        paintSnap(painter, host_.canvas(), *ppm, *snap_);
}

// The status bar hint for this tool.
QString DeckTool::hint() const
{
    if (corners_.size() >= 3)
        return QObject::tr("Click the next corner, Enter to finish.");
    return QObject::tr("Click the corners of the deck or porch.");
}

// The longer help shown in the tool's tooltip.
QString DeckTool::tooltip() const
{
    return QObject::tr("Click each corner of a deck, porch or terrace outside the walls, then click the first corner or "
                       "press Enter to add the deck. Backspace takes back a corner. Shift keeps an edge straight. Ctrl "
                       "places freely. Esc stops.");
}

// Starts with no outline.
void DeckTool::activate()
{
    cancel();
}

// Drops the outline being drawn and any corner drag.
void DeckTool::deactivate()
{
    editor_.reset();
    corners_.clear();
    preview_.reset();
    lastScene_.reset();
}

// An outline belongs to one floor.
void DeckTool::floorChanged()
{
    editor_.reset();
    cancel();
}

// A change made from outside (undo, redo, reload) keeps the outline being drawn, but its snap may move.
void DeckTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    refreshPreview();
}

// Forgets the outline being drawn.
void DeckTool::cancel()
{
    corners_.clear();
    refreshPreview();
    host_.hintChanged();
}

// Snaps the cursor like a wall end, lined up with the corners placed so far. Shift keeps the edge from the last
// corner straight, Ctrl turns snapping off.
plynth::SnapResult DeckTool::snapFor(QPointF scene, Qt::KeyboardModifiers modifiers) const
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Vec2 at{scene.x() / *ppm, scene.y() / *ppm};
    std::optional<plynth::Vec2> straight;
    if (!corners_.empty() && (modifiers & Qt::ShiftModifier))
        straight = corners_.back();
    return snapCorner(host_, at, (modifiers & Qt::ControlModifier) != 0, corners_, straight);
}

// True when a canvas pixel position is on the first corner of an outline that can close.
bool DeckTool::nearFirstCorner(const QPoint& view) const
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (corners_.size() < 3 || !ppm.has_value())
        return false;
    const QPointF first = toView(host_, *ppm, corners_.front().x, corners_.front().y);
    return std::hypot(view.x() - first.x(), view.y() - first.y()) <= Theme::instance().snapRadius();
}

// A click adds a corner, or closes the outline on the first corner. A press on a handle of the selected deck
// moves that corner instead. Right click stops.
void DeckTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button == Qt::RightButton) {
        cancel();
        return;
    }
    if (mouse.button != Qt::LeftButton || host_.floor() == nullptr || !host_.pixelsPerMetre().has_value())
        return;
    if (corners_.empty() && editor_.pressHandle(mouse))
        return;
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

// Moves the rubber band with the cursor, or the corner being dragged.
void DeckTool::mouseMoved(const ToolMouse& mouse)
{
    if (editor_.busy()) {
        editor_.moved(mouse);
        return;
    }
    lastScene_ = mouse.scene;
    refreshPreview();
}

// Ends a corner drag.
void DeckTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button == Qt::LeftButton)
        editor_.released();
}

// Hides the rubber band when the cursor leaves the plan.
void DeckTool::mouseLeft()
{
    lastScene_.reset();
    refreshPreview();
}

// Enter adds the deck, Backspace takes back the last corner and Esc stops.
bool DeckTool::keyPressed(QKeyEvent* event)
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
void DeckTool::modifiersChanged()
{
    refreshPreview();
}

// Works out the snapped place under the last cursor position and repaints.
void DeckTool::refreshPreview()
{
    preview_.reset();
    if (lastScene_.has_value() && host_.pixelsPerMetre().has_value())
        preview_ = snapFor(*lastScene_, QGuiApplication::keyboardModifiers());
    host_.canvas().viewport()->update();
}

// Adds the outline drawn so far as a deck and starts a new one.
void DeckTool::finish()
{
    const std::vector<plynth::Vec2> corners = corners_;
    if (placeDeck(corners))
        cancel();
}

// Runs AddDeckCommand with the outline and the deck's start values, and selects the new deck.
bool DeckTool::placeDeck(const std::vector<plynth::Vec2>& corners)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr || host_.document().isReadOnly() || corners.size() < 3)
        return false;
    plynth::Deck deck;
    for (const plynth::Vec2& c : corners)
        deck.outline.push_back(plynth::PlanXY{c.x, c.y});
    auto command = std::make_unique<plynth::AddDeckCommand>(floor->id, deck);
    const plynth::AddDeckCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::Deck, QString::fromStdString(raw->newDeckId()));
    return true;
}

// Shows an outline being drawn with the cursor at its last corner, for checks.
void DeckTool::previewOutline(const std::vector<plynth::Vec2>& corners)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    corners_ = corners;
    lastScene_.reset();
    if (!corners_.empty() && ppm.has_value()) {
        lastScene_ = QPointF(corners_.back().x * *ppm, corners_.back().y * *ppm);
        corners_.pop_back();
    }
    preview_.reset();
    if (lastScene_.has_value()) {
        plynth::SnapResult at;
        at.position = plynth::Vec2{lastScene_->x() / *ppm, lastScene_->y() / *ppm};
        preview_ = at;
    }
    host_.hintChanged();
    host_.canvas().viewport()->update();
}

// Draws the outline so far with a faint fill, the rubber band to the cursor, the first corner ring that closes
// it, and the snap guides.
void DeckTool::paint(QPainter& painter)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    editor_.paintHandles(painter, false);
    const Theme& t = Theme::instance();
    painter.setRenderHint(QPainter::Antialiasing, true);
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
