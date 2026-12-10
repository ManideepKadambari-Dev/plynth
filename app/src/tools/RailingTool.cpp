#include "RailingTool.h"

#include "canvas/PlanCanvas.h"
#include "canvas/RailingPaint.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Railings.h>
#include <plynth/core/commands/RailingCommands.h>

#include <QAction>
#include <QCursor>
#include <QKeyEvent>
#include <QMenu>
#include <QObject>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPolygonF>

#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

constexpr int kDragStartPixels = 3;
constexpr double kFinishPixels = 6.0;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A deck's outline as a polygon in metres.
QPolygonF deckPolygon(const plynth::Deck& deck)
{
    QPolygonF polygon;
    for (const plynth::PlanXY& p : deck.outline)
        polygon << QPointF(p.x, p.y);
    return polygon;
}

}

// Looks through the decks from the last one, which is drawn on top.
const plynth::Deck* deckAt(const plynth::Floor& floor, plynth::Vec2 at)
{
    for (auto it = floor.decks.rbegin(); it != floor.decks.rend(); ++it) {
        const QPolygonF outline = deckPolygon(*it);
        if (outline.size() >= 3 && outline.containsPoint(QPointF(at.x, at.y), Qt::OddEvenFill))
            return &*it;
    }
    return nullptr;
}

// Grows each deck's outline by the reach and keeps the first one that holds every point.
std::optional<plynth::Id> deckUnder(const plynth::Floor& floor, const std::vector<plynth::Vec2>& points, double reach)
{
    if (points.empty())
        return std::nullopt;
    for (auto it = floor.decks.rbegin(); it != floor.decks.rend(); ++it) {
        const QPolygonF outline = deckPolygon(*it);
        if (outline.size() < 3)
            continue;
        QPainterPath area;
        area.addPolygon(outline);
        area.closeSubpath();
        QPainterPathStroker stroker;
        stroker.setWidth(reach * 2.0);
        const QPainterPath grown = area.united(stroker.createStroke(area));
        bool all = true;
        for (const plynth::Vec2& p : points)
            all = all && grown.contains(QPointF(p.x, p.y));
        if (all)
            return it->id;
    }
    return std::nullopt;
}

// The style's name with the heights it allows.
QString railingStyleTip(const std::string& styleId)
{
    const plynth::RailingStyle* style = plynth::findRailingStyle(styleId);
    if (style == nullptr)
        return QObject::tr("%1 is not installed, so it is built with posts and rails").arg(fromCore(styleId));
    return QObject::tr("%1, from %2 m to %3 m tall")
        .arg(fromCore(style->name()))
        .arg(style->minHeight(), 0, 'f', 2)
        .arg(style->maxHeight(), 0, 'f', 2);
}

// Selects the railing under the press, preferring a point handle of the selected railing, and prepares a drag.
bool RailingEditor::pressBody(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return false;
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return false;
    QString id;
    int point = -1;
    if (host_.selection().kind() == SelectionKind::Railing) {
        point = host_.canvas().railingPointAt(host_.selection().id(), mouse.scene);
        if (point >= 0)
            id = host_.selection().id();
    }
    if (id.isEmpty())
        id = host_.canvas().railingAt(mouse.scene);
    if (id.isEmpty())
        return false;
    host_.selection().set(SelectionKind::Railing, id);
    const plynth::Railing* railing = plynth::findRailing(*floor, id.toStdString());
    if (railing == nullptr || host_.document().isReadOnly() || railing->points.empty())
        return true;
    railing_ = railing->id;
    point_ = point;
    startPoints_ = railing->points;
    key_ = host_.nextMergeKey();
    pressView_ = mouse.view;
    pressMetres_ = QPointF(mouse.scene.x() / *ppm, mouse.scene.y() / *ppm);
    mode_ = Mode::MovePending;
    return true;
}

// Moves the pressed point, or the whole line, once the mouse has travelled a few pixels. Points snap to the grid
// unless Ctrl is held; a whole line moves so its first point lands on the grid.
void RailingEditor::moved(const ToolMouse& mouse)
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
    const plynth::Railing* railing = floor ? plynth::findRailing(*floor, railing_) : nullptr;
    if (railing == nullptr || !ppm.has_value() || startPoints_.empty()) {
        mode_ = Mode::None;
        return;
    }
    const bool free = (mouse.modifiers & Qt::ControlModifier) != 0;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    plynth::Railing values = *railing;
    values.points = startPoints_;
    if (point_ >= 0 && point_ < static_cast<int>(values.points.size())) {
        const plynth::Vec2 snapped = host_.snapLight(at, free);
        values.points[static_cast<std::size_t>(point_)] = plynth::PlanXY{snapped.x, snapped.y};
    } else {
        const plynth::PlanXY first = startPoints_.front();
        const plynth::Vec2 snapped = host_.snapLight(
            plynth::Vec2{first.x + at.x - pressMetres_.x(), first.y + at.y - pressMetres_.y()}, free);
        const double dx = snapped.x - first.x;
        const double dy = snapped.y - first.y;
        for (plynth::PlanXY& p : values.points) {
            p.x += dx;
            p.y += dy;
        }
    }
    if (values == *railing)
        return;
    if (host_.run(std::make_unique<plynth::SetRailingCommand>(railing_, values, key_)).ok())
        return;
    mode_ = Mode::None;
}

// Ends the drag. The merge key already made it one undo step.
void RailingEditor::released()
{
    mode_ = Mode::None;
}

// Forgets a drag in progress.
void RailingEditor::reset()
{
    mode_ = Mode::None;
    railing_.clear();
    point_ = -1;
    startPoints_.clear();
}

// The status bar hint for this tool, which changes once a line is started.
QString RailingTool::hint() const
{
    if (!draft_.empty())
        return QObject::tr("Click the next point, Enter to finish.");
    return QObject::tr("Click along an edge to draw a railing.");
}

// The longer help shown in the tool's tooltip.
QString RailingTool::tooltip() const
{
    return QObject::tr("Click along a balcony, terrace or porch edge to draw a railing, or click a deck for railings along "
                       "its open edges. Ctrl click on a deck starts a line there. Enter, a right click or a click on the "
                       "last point ends the railing, a click on the first point closes it. Drag a railing or its points to "
                       "move them, Delete removes it. Ctrl places freely. Esc stops.");
}

// Drops the line and any drag when another tool takes over.
void RailingTool::deactivate()
{
    cancel();
    editor_.reset();
    hoverDeck_.clear();
}

// Starts or extends a line, ends or closes it on a click at its last or first point, or adds railings round a
// clicked deck. With no line started, a press on a railing selects it instead.
void RailingTool::mousePressed(const ToolMouse& mouse)
{
    if (menuOpen_)
        return;
    if (mouse.button == Qt::RightButton) {
        if (!draft_.empty())
            finish(mouse.global, false);
        return;
    }
    if (mouse.button != Qt::LeftButton)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Floor* floor = host_.floor();
    if (!ppm.has_value() || floor == nullptr || host_.document().isReadOnly())
        return;
    const bool free = (mouse.modifiers & Qt::ControlModifier) != 0;
    const auto viewOf = [&](const plynth::Vec2& p) { return host_.canvas().sceneToView(QPointF(p.x * *ppm, p.y * *ppm)); };
    const auto onPoint = [&](const plynth::Vec2& p) {
        const QPointF at = viewOf(p);
        return std::hypot(at.x() - mouse.view.x(), at.y() - mouse.view.y()) <= kFinishPixels;
    };
    if (draft_.empty()) {
        if (editor_.pressBody(mouse))
            return;
        const plynth::Deck* deck = deckAt(*floor, plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm});
        if (deck != nullptr && !free) {
            chooseDeckStyle(deck->id, mouse.global);
            return;
        }
    } else if (draft_.size() >= 3 && onPoint(draft_.front())) {
        finish(mouse.global, true);
        return;
    } else if (onPoint(draft_.back())) {
        finish(mouse.global, false);
        return;
    }
    const plynth::Vec2 at = snapPoint(mouse);
    draft_.push_back(at);
    hover_ = at;
    if (draft_.size() == 1)
        host_.hintChanged();
    host_.canvas().viewport()->update();
}

// Moves the pressed railing, follows the mouse with the next piece of the line, or marks the deck under the mouse.
void RailingTool::mouseMoved(const ToolMouse& mouse)
{
    if (editor_.busy()) {
        editor_.moved(mouse);
        return;
    }
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Floor* floor = host_.floor();
    if (!ppm.has_value() || floor == nullptr)
        return;
    if (draft_.empty()) {
        const plynth::Deck* deck = deckAt(*floor, plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm});
        const plynth::Id over = deck != nullptr && host_.canvas().railingAt(mouse.scene).isEmpty() ? deck->id : plynth::Id();
        if (over != hoverDeck_) {
            hoverDeck_ = over;
            host_.canvas().viewport()->update();
        }
        return;
    }
    hover_ = snapPoint(mouse);
    host_.canvas().viewport()->update();
}

// Ends a drag.
void RailingTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button == Qt::LeftButton)
        editor_.released();
}

// Hides the piece that follows the mouse and the deck mark while the mouse is off the plan.
void RailingTool::mouseLeft()
{
    hover_.reset();
    hoverDeck_.clear();
    host_.canvas().viewport()->update();
}

// Enter ends the line. Esc drops the line, or clears the selection when no line is started.
bool RailingTool::keyPressed(QKeyEvent* event)
{
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !draft_.empty()) {
        finish(QCursor::pos(), false);
        return true;
    }
    if (event->key() != Qt::Key_Escape)
        return false;
    if (!draft_.empty()) {
        cancel();
        return true;
    }
    editor_.reset();
    host_.selection().clear();
    return true;
}

// A line on the old floor is dropped when another floor is shown.
void RailingTool::floorChanged()
{
    cancel();
    editor_.reset();
    hoverDeck_.clear();
}

// Draws the outlines of the floor's decks, the one under the mouse in amber, and the line being drawn with the
// piece that follows the mouse.
void RailingTool::paint(QPainter& painter)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    const plynth::Floor* floor = host_.floor();
    if (!ppm.has_value() || floor == nullptr)
        return;
    const Theme& t = Theme::instance();
    const auto viewOf = [&](double x, double y) { return host_.canvas().sceneToView(QPointF(x * *ppm, y * *ppm)); };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    for (const plynth::Deck& deck : floor->decks) {
        QPolygonF outline;
        for (const plynth::PlanXY& p : deck.outline)
            outline << viewOf(p.x, p.y);
        const bool over = draft_.empty() && deck.id == hoverDeck_;
        painter.setPen(QPen(over ? t.planSelection() : t.sheetInk(), over ? t.railingLine() : 1.0));
        painter.drawPolygon(outline);
    }
    painter.restore();
    if (draft_.empty())
        return;
    QPolygonF points;
    for (const plynth::Vec2& p : draft_)
        points << viewOf(p.x, p.y);
    QPolygonF line = points;
    if (hover_.has_value())
        line << viewOf(hover_->x, hover_->y);
    paintRailing(painter, line, points, {}, {}, false, QString(), true, false);
}

// For checks: puts the tool in the middle of drawing a line through these points.
void RailingTool::showDraft(const std::vector<plynth::Vec2>& points)
{
    cancel();
    draft_ = points;
    if (!draft_.empty())
        hover_ = draft_.back();
    host_.hintChanged();
    host_.canvas().viewport()->update();
}

// The mouse place in metres, on a deck corner or the line's first point when one is near, else on the grid.
// Ctrl places freely.
plynth::Vec2 RailingTool::snapPoint(const ToolMouse& mouse) const
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return plynth::Vec2{};
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const bool free = (mouse.modifiers & Qt::ControlModifier) != 0;
    const plynth::Floor* floor = host_.floor();
    if (!free && floor != nullptr) {
        double best = host_.snapRadiusMetres();
        std::optional<plynth::Vec2> found;
        const auto consider = [&](double x, double y) {
            const double d = std::hypot(x - at.x, y - at.y);
            if (d <= best) {
                best = d;
                found = plynth::Vec2{x, y};
            }
        };
        for (const plynth::Deck& deck : floor->decks)
            for (const plynth::PlanXY& p : deck.outline)
                consider(p.x, p.y);
        if (draft_.size() >= 3)
            consider(draft_.front().x, draft_.front().y);
        if (found.has_value())
            return *found;
    }
    return host_.snapLight(at, free);
}

// Asks for the style of the drawn line and adds it. Closing the menu without a choice drops the line.
void RailingTool::finish(const QPoint& global, bool closed)
{
    if (draft_.size() < 2) {
        cancel();
        return;
    }
    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    for (const plynth::RailingStyle* style : plynth::allRailingStyles()) {
        const std::string id(style->id());
        QAction* action = menu.addAction(fromCore(style->name()));
        action->setToolTip(railingStyleTip(id));
        QObject::connect(action, &QAction::triggered, &menu,
                         [this, id, closed]() { host_.placeRailing(id, draft_, closed); });
    }
    menuOpen_ = true;
    menu.exec(global);
    menuOpen_ = false;
    cancel();
}

// Asks for the style of the railings round a deck and adds them.
void RailingTool::chooseDeckStyle(const plynth::Id& deckId, const QPoint& global)
{
    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    for (const plynth::RailingStyle* style : plynth::allRailingStyles()) {
        const std::string id(style->id());
        QAction* action = menu.addAction(fromCore(style->name()));
        action->setToolTip(railingStyleTip(id));
        QObject::connect(action, &QAction::triggered, &menu,
                         [this, id, deckId]() { host_.placeDeckRailings(deckId, id); });
    }
    menuOpen_ = true;
    menu.exec(global);
    menuOpen_ = false;
}

// Drops the line being drawn.
void RailingTool::cancel()
{
    const bool had = !draft_.empty();
    draft_.clear();
    hover_.reset();
    if (had) {
        host_.hintChanged();
        host_.canvas().viewport()->update();
    }
}

}
