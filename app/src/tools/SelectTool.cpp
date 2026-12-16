#include "SelectTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/SnapGuides.h"
#include "tools/ToolController.h"

#include <plynth/core/Items.h>
#include <plynth/core/PlanObjects.h>
#include <plynth/core/Openings.h>
#include <plynth/core/Snapping.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/Stacking.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/MoveObjectsCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/PointCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace plynth::app {

namespace {

constexpr int kDragStartPixels = 3;
constexpr double kBendRound = 0.01;

}

// The status bar hint for this tool.
QString SelectTool::hint() const
{
    return QObject::tr("Click to select, drag to move. Drag on empty space to select several.");
}

// The longer help shown in the tool's tooltip.
QString SelectTool::tooltip() const
{
    return QObject::tr("Click to select, drag to move, right click for more. Drag on empty space to select several: "
                       "Shift adds, Ctrl takes out. Esc clears.");
}

// Forgets a drag that was in progress.
void SelectTool::deactivate()
{
    dragPoint_.clear();
    dragSnap_.reset();
    dragOpening_.clear();
    dragItem_.clear();
    itemMoved_ = false;
    rotateItem_.clear();
    tiltItem_.clear();
    bendWall_.clear();
    handleHover_ = false;
    dragging_ = false;
    marquee_ = false;
    group_ = false;
    groupOutlines_.clear();
    stairs_.reset();
    lights_.reset();
    strips_.reset();
    canopies_.reset();
    decks_.reset();
    railings_.reset();
    dormers_.reset();
    site_.reset();
}

// Drops every drag the editors may have started on a press, for a click that only changes the selection.
void SelectTool::cancelDrags()
{
    dragPoint_.clear();
    dragSnap_.reset();
    dragOpening_.clear();
    dragItem_.clear();
    itemMoved_ = false;
    rotateItem_.clear();
    tiltItem_.clear();
    bendWall_.clear();
    dragging_ = false;
    stairs_.reset();
    lights_.reset();
    strips_.reset();
    canopies_.reset();
    decks_.reset();
    railings_.reset();
    dormers_.reset();
    site_.reset();
}

// Handles a press. Right opens a menu. Left on one of several selected objects starts moving them all. Shift adds
// the object under the click to the selection and Ctrl takes it out. Left on empty space clears the selection and
// starts a selection rectangle.
void SelectTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button == Qt::RightButton) {
        if (!showItemMenu(mouse) && !showWallMenu(mouse))
            showRoomMenu(mouse);
        return;
    }
    if (mouse.button != Qt::LeftButton)
        return;
    marquee_ = false;
    group_ = false;
    const bool add = mouse.modifiers & Qt::ShiftModifier;
    const bool remove = !add && (mouse.modifiers & Qt::ControlModifier);
    if (!add && !remove && startGroupDrag(mouse))
        return;
    const QList<SelectionEntry> before = host_.selection().entries();
    pressObject(mouse);
    if (add || remove) {
        cancelDrags();
        if (host_.selection().isEmpty()) {
            host_.selection().setMany(before);
            if (host_.floor() != nullptr && host_.pixelsPerMetre().has_value())
                startMarquee(mouse, add ? MarqueeMode::Add : MarqueeMode::Remove);
        } else {
            const SelectionEntry clicked{host_.selection().kind(), host_.selection().id()};
            QList<SelectionEntry> next = before;
            next.removeAll(clicked);
            if (add)
                next.append(clicked);
            host_.selection().setMany(next);
        }
        host_.canvas().viewport()->update();
        return;
    }
    if (host_.selection().isEmpty() && host_.floor() != nullptr && host_.pixelsPerMetre().has_value())
        startMarquee(mouse, MarqueeMode::Replace);
}

// Selects what is under the click, or clears the selection. A point may start a drag, and so may the bend handle.
void SelectTool::pressObject(const ToolMouse& mouse)
{
    dragPoint_.clear();
    dragSnap_.reset();
    dragOpening_.clear();
    dragItem_.clear();
    itemMoved_ = false;
    rotateItem_.clear();
    tiltItem_.clear();
    bendWall_.clear();
    dragging_ = false;
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value()) {
        host_.selection().clear();
        return;
    }
    if (!host_.document().isReadOnly() && host_.selection().kind() == SelectionKind::Wall &&
        overBendHandle(mouse.view)) {
        bendWall_ = host_.selection().id().toStdString();
        dragKey_ = host_.nextMergeKey();
        host_.canvas().viewport()->update();
        return;
    }
    if (!host_.document().isReadOnly()) {
        const int axis = overTiltHandle(mouse.view);
        if (axis >= 0) {
            tiltItem_ = host_.selection().id().toStdString();
            tiltAxis_ = axis;
            dragKey_ = host_.nextMergeKey();
            host_.canvas().viewport()->update();
            return;
        }
    }
    if (!host_.document().isReadOnly() && overRotateHandle(mouse.view)) {
        rotateItem_ = host_.selection().id().toStdString();
        dragKey_ = host_.nextMergeKey();
        host_.canvas().viewport()->update();
        return;
    }
    if (stairs_.pressHandle(mouse) || canopies_.pressHandle(mouse) || decks_.pressHandle(mouse) ||
        dormers_.pressHandle(mouse)) {
        host_.canvas().viewport()->update();
        return;
    }
    if (lights_.pressBody(mouse))
        return;
    if (strips_.pressBody(mouse))
        return;
    if (railings_.pressBody(mouse))
        return;
    if (const QString screen = host_.canvas().slatScreenAt(mouse.scene); !screen.isEmpty()) {
        host_.selection().set(SelectionKind::SlatScreen, screen);
        return;
    }
    if (const QString shell = host_.canvas().shellEdgeAt(mouse.scene); !shell.isEmpty()) {
        host_.selection().set(SelectionKind::Shell, shell);
        return;
    }
    if (const QString pergola = host_.canvas().pergolaAt(mouse.scene); !pergola.isEmpty()) {
        host_.selection().set(SelectionKind::Pergola, pergola);
        return;
    }
    if (const QString column = host_.canvas().columnAt(mouse.scene); !column.isEmpty()) {
        host_.selection().set(SelectionKind::Column, column);
        return;
    }
    if (const QString awning = host_.canvas().awningAt(mouse.scene); !awning.isEmpty()) {
        host_.selection().set(SelectionKind::Awning, awning);
        return;
    }
    if (const QString band = host_.canvas().bandAt(mouse.scene); !band.isEmpty()) {
        host_.selection().set(SelectionKind::Band, band);
        return;
    }
    if (const QString bay = host_.canvas().bayWindowAt(mouse.scene); !bay.isEmpty()) {
        host_.selection().set(SelectionKind::BayWindow, bay);
        return;
    }
    if (site_.pressLine(mouse))
        return;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    host_.selection().setClickAt(at.x, at.y);
    const plynth::Pick pick = plynth::pickAt(*floor, at, host_.snapRadiusMetres());
    if ((pick.kind == plynth::PickKind::None || pick.kind == plynth::PickKind::Room) &&
        (dormers_.pressBody(mouse) || stairs_.pressBody(mouse) || decks_.pressBody(mouse)))
        return;
    if (pick.kind == plynth::PickKind::None && canopies_.pressBody(mouse))
        return;
    switch (pick.kind) {
    case plynth::PickKind::Point:
        host_.selection().set(SelectionKind::Point, QString::fromStdString(pick.id));
        if (!host_.document().isReadOnly()) {
            dragPoint_ = pick.id;
            pressView_ = mouse.view;
            dragKey_ = host_.nextMergeKey();
        }
        break;
    case plynth::PickKind::Wall:
        host_.selection().set(SelectionKind::Wall, QString::fromStdString(pick.id));
        break;
    case plynth::PickKind::Room:
        host_.selection().set(SelectionKind::Room, QString::fromStdString(pick.id));
        break;
    case plynth::PickKind::Opening:
        host_.selection().set(SelectionKind::Opening, QString::fromStdString(pick.id));
        if (!host_.document().isReadOnly()) {
            const plynth::Opening* opening = plynth::findOpening(*floor, pick.id);
            const plynth::Wall* wall = opening ? plynth::findWall(*floor, opening->wall) : nullptr;
            if (wall != nullptr) {
                dragOpening_ = pick.id;
                pressView_ = mouse.view;
                dragKey_ = host_.nextMergeKey();
                openingGrab_ = plynth::projectOntoCurve(at, plynth::wallCurve(*floor, *wall)).offset - opening->offset;
            }
        }
        break;
    case plynth::PickKind::Item:
        host_.selection().set(SelectionKind::Item, QString::fromStdString(pick.id));
        if (!host_.document().isReadOnly()) {
            if (const plynth::Item* item = plynth::findItem(*floor, pick.id)) {
                dragItem_ = pick.id;
                pressView_ = mouse.view;
                dragKey_ = host_.nextMergeKey();
                itemGrab_ = QPointF(item->x - at.x, item->y - at.y);
            }
        }
        break;
    case plynth::PickKind::None:
        if (const QString shell = host_.canvas().shellAt(mouse.scene); !shell.isEmpty()) {
            host_.selection().set(SelectionKind::Shell, shell);
            break;
        }
        if (!site_.pressSurface(mouse))
            host_.selection().clear();
        break;
    }
}

// Moves the pressed point once the mouse has travelled a few pixels, or bends the wall while its handle is held.
void SelectTool::mouseMoved(const ToolMouse& mouse)
{
    if (marquee_) {
        if (mouse.buttons & Qt::LeftButton) {
            marqueeNow_ = mouse.scene;
            marqueeNowView_ = mouse.view;
        } else {
            marquee_ = false;
        }
        host_.canvas().viewport()->update();
        return;
    }
    if (group_) {
        if (mouse.buttons & Qt::LeftButton)
            moveGroup(mouse);
        return;
    }
    if (stairs_.busy()) {
        if (mouse.buttons & Qt::LeftButton)
            stairs_.moved(mouse);
        return;
    }
    if (lights_.busy()) {
        lights_.moved(mouse);
        return;
    }
    if (strips_.busy()) {
        strips_.moved(mouse);
        return;
    }
    if (canopies_.busy()) {
        canopies_.moved(mouse);
        return;
    }
    if (decks_.busy()) {
        decks_.moved(mouse);
        return;
    }
    if (railings_.busy()) {
        railings_.moved(mouse);
        return;
    }
    if (dormers_.busy()) {
        dormers_.moved(mouse);
        return;
    }
    if (site_.busy()) {
        site_.moved(mouse);
        return;
    }
    if (!bendWall_.empty() && (mouse.buttons & Qt::LeftButton)) {
        bendTo(mouse);
        return;
    }
    if (!rotateItem_.empty() && (mouse.buttons & Qt::LeftButton)) {
        rotateItemTo(mouse);
        return;
    }
    if (!tiltItem_.empty() && (mouse.buttons & Qt::LeftButton)) {
        tiltItemTo(mouse);
        return;
    }
    if ((dragPoint_.empty() && dragOpening_.empty() && dragItem_.empty()) || !(mouse.buttons & Qt::LeftButton)) {
        setHandleHover(!host_.document().isReadOnly() &&
                       ((host_.selection().kind() == SelectionKind::Wall && overBendHandle(mouse.view)) ||
                        overRotateHandle(mouse.view) || overTiltHandle(mouse.view) >= 0 || stairs_.overHandle(mouse.view) ||
                        canopies_.overHandle(mouse.view) || decks_.overHandle(mouse.view) ||
                        dormers_.overHandle(mouse.view)));
        return;
    }
    if (!dragging_) {
        const QPoint d = mouse.view - pressView_;
        if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
            return;
        dragging_ = true;
        if (const plynth::Floor* floor = host_.floor())
            if (const plynth::Point* point = plynth::findPoint(*floor, dragPoint_))
                startMetres_ = QPointF(point->x, point->y);
    }
    if (!dragItem_.empty())
        moveItemTo(mouse);
    else if (!dragOpening_.empty())
        moveOpeningTo(mouse);
    else
        dragTo(mouse);
}

// Ends the drag. A point dropped on another point or on a wall is joined to it. The merge key makes the drag and
// the join one undo step. An item let go over a rug goes on it, and one let go over another item asks where it
// goes.
void SelectTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    if (marquee_) {
        finishMarquee(mouse);
        return;
    }
    if (group_) {
        finishGroup();
        return;
    }
    if (dragging_ && !dragPoint_.empty() && dragSnap_.has_value() &&
        (dragSnap_->kind == plynth::SnapKind::Point || dragSnap_->kind == plynth::SnapKind::Wall)) {
        const plynth::WallEnd target = plynth::wallEndFromSnap(*dragSnap_);
        const plynth::Id joined = dragPoint_;
        dragSnap_.reset();
        auto join = std::make_unique<plynth::JoinPointCommand>(joined, target, dragKey_);
        join->setMergeWalls(true);
        host_.run(std::move(join));
    }
    const plynth::Id dropped = dragging_ && itemMoved_ ? dragItem_ : plynth::Id();
    dragSnap_.reset();
    dragPoint_.clear();
    dragOpening_.clear();
    dragItem_.clear();
    itemMoved_ = false;
    rotateItem_.clear();
    tiltItem_.clear();
    bendWall_.clear();
    dragging_ = false;
    stairs_.released();
    lights_.released();
    strips_.released();
    canopies_.released();
    decks_.released();
    railings_.released();
    dormers_.released();
    site_.released();
    host_.canvas().viewport()->update();
    if (!dropped.empty())
        host_.settleDroppedItem(dropped, true);
}

// Hides the hover state of the bend handle when the cursor leaves the plan.
void SelectTool::mouseLeft()
{
    setHandleHover(false);
}

// Esc clears the selection.
bool SelectTool::keyPressed(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        marquee_ = false;
        group_ = false;
        groupOutlines_.clear();
        host_.canvas().viewport()->update();
        host_.selection().clear();
        return true;
    }
    return false;
}

// Runs MovePointCommand for the cursor position, snapped like a wall end: to other points and walls (to be joined
// on release), lined up with nearby points, to the grid and to Shift. Ctrl moves it freely.
void SelectTool::dragTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Point* point = plynth::findPoint(*floor, dragPoint_);
    if (point == nullptr)
        return;
    plynth::SnapOptions options;
    options.ignorePoints = {dragPoint_};
    const bool free = mouse.modifiers & Qt::ControlModifier;
    options.radius = free ? 0.0 : host_.snapRadiusMetres();
    if (!free && host_.snapToGrid())
        options.gridSize = host_.document().project().settings.gridSize;
    if (!free && (mouse.modifiers & Qt::ShiftModifier))
        options.orthogonalFrom = plynth::Vec2{startMetres_.x(), startMetres_.y()};
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    plynth::SnapResult snap = plynth::snapPosition(*floor, at, options);
    if (snap.kind == plynth::SnapKind::Point || snap.kind == plynth::SnapKind::Wall) {
        // Only offer a join that would work, so a point never lands on top of one it cannot join, such as the
        // other end of its own wall.
        plynth::Project trial = host_.document().project();
        plynth::JoinPointCommand join(dragPoint_, plynth::wallEndFromSnap(snap));
        if (!join.apply(trial).ok()) {
            options.toPoints = false;
            options.toWalls = false;
            snap = plynth::snapPosition(*floor, at, options);
        }
    }
    dragSnap_ = snap;
    host_.canvas().viewport()->update();
    if (snap.position.x == point->x && snap.position.y == point->y)
        return;
    host_.run(std::make_unique<plynth::MovePointCommand>(dragPoint_, snap.position.x, snap.position.y, dragKey_));
}

// Runs MoveOpeningCommand to slide the pressed opening along its wall to the cursor, in 5 cm steps unless
// Ctrl is held, kept inside the wall. The sill stays.
void SelectTool::moveOpeningTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Opening* opening = plynth::findOpening(*floor, dragOpening_);
    const plynth::Wall* wall = opening ? plynth::findWall(*floor, opening->wall) : nullptr;
    if (wall == nullptr)
        return;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    double offset = plynth::projectOntoCurve(at, plynth::wallCurve(*floor, *wall)).offset - openingGrab_;
    if (!(mouse.modifiers & Qt::ControlModifier))
        offset = std::round(offset / plynth::kOpeningSnapStep) * plynth::kOpeningSnapStep;
    plynth::Opening moved = *opening;
    moved.offset = offset;
    moved = plynth::fitOpeningBox(*floor, moved);
    if (moved.offset == opening->offset)
        return;
    host_.run(std::make_unique<plynth::MoveOpeningCommand>(dragOpening_, opening->wall, moved.offset, opening->sill,
                                                           dragKey_));
}

// Runs MoveItemCommand for the cursor position. A floor item is snapped to the grid and to wall faces, Ctrl
// moves it freely. A wall item is given the plain position, and core slides it along its wall.
void SelectTool::moveItemTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Item* item = plynth::findItem(*floor, dragItem_);
    if (item == nullptr)
        return;
    plynth::Vec2 wanted{mouse.scene.x() / *ppm + itemGrab_.x(), mouse.scene.y() / *ppm + itemGrab_.y()};
    if (!item->wall.has_value())
        wanted = host_.snapItem(*item, wanted, mouse.modifiers & Qt::ControlModifier);
    if (wanted.x == item->x && wanted.y == item->y)
        return;
    if (host_.run(std::make_unique<plynth::MoveItemCommand>(dragItem_, wanted, dragKey_)).ok())
        itemMoved_ = true;
}

// Runs RotateItemCommand so the item's front points at the cursor, in 15 degree steps unless Shift is held.
void SelectTool::rotateItemTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Item* item = plynth::findItem(*floor, rotateItem_);
    if (item == nullptr)
        return;
    const double dx = mouse.scene.x() / *ppm - item->x;
    const double dy = mouse.scene.y() / *ppm - item->y;
    if (std::hypot(dx, dy) < 1e-6)
        return;
    double degrees = std::atan2(-dx, dy) * 180.0 / std::numbers::pi;
    if (!(mouse.modifiers & Qt::ShiftModifier))
        degrees = std::round(degrees / plynth::kItemRotationStep) * plynth::kItemRotationStep;
    degrees = plynth::normalizeRotation(degrees);
    if (degrees == item->rotation)
        return;
    host_.run(std::make_unique<plynth::RotateItemCommand>(rotateItem_, degrees, dragKey_));
    host_.canvas().viewport()->update();
}

// Works out where one tilt handle of the selected item sits and which way it moves.
std::optional<SelectTool::TiltGeometry> SelectTool::tiltGeometry(int axis) const
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.selection().kind() != SelectionKind::Item)
        return std::nullopt;
    const plynth::Item* item = plynth::findItem(*floor, host_.selection().id().toStdString());
    if (item == nullptr)
        return std::nullopt;
    const plynth::ItemFootprint footprint = plynth::itemFootprint(*item);
    plynth::Vec2 right{footprint.corners[0].x - footprint.corners[1].x, footprint.corners[0].y - footprint.corners[1].y};
    const double rightLength = std::hypot(right.x, right.y);
    if (rightLength < 1e-9)
        return std::nullopt;
    right = {right.x / rightLength, right.y / rightLength};
    const plynth::Vec2 positive = axis == 0 ? footprint.front : right;
    const plynth::Vec2 edge = axis == 0
                                  ? plynth::Vec2{(footprint.corners[0].x + footprint.corners[1].x) / 2.0,
                                                 (footprint.corners[0].y + footprint.corners[1].y) / 2.0}
                                  : plynth::Vec2{(footprint.corners[0].x + footprint.corners[3].x) / 2.0,
                                                 (footprint.corners[0].y + footprint.corners[3].y) / 2.0};
    const QPointF edgeView = host_.canvas().sceneToView(QPointF(edge.x * *ppm, edge.y * *ppm));
    const QPointF centreView = host_.canvas().sceneToView(QPointF(item->x * *ppm, item->y * *ppm));
    const QPointF away = edgeView - centreView;
    const double awayLength = std::hypot(away.x(), away.y());
    if (awayLength < 1.0)
        return std::nullopt;
    const QPointF stepView = host_.canvas().sceneToView(
                                 QPointF((item->x + positive.x) * *ppm, (item->y + positive.y) * *ppm)) -
                             centreView;
    const double perMetre = std::hypot(stepView.x(), stepView.y());
    if (perMetre < 1e-9)
        return std::nullopt;
    TiltGeometry g;
    g.base = edgeView + away / awayLength * (Theme::instance().rotationHandle() * 2.0);
    g.direction = stepView / perMetre;
    g.pixelsPerMetre = perMetre;
    g.half = item->size.height / 2.0;
    g.tilt = axis == 0 ? item->tiltX : item->tiltY;
    return g;
}

// Where a tilt handle is in canvas pixels: its place at rest, moved along the tilt axis by how far the item's top has
// moved on the plan.
std::optional<QPointF> SelectTool::tiltHandleView(int axis) const
{
    const std::optional<TiltGeometry> g = tiltGeometry(axis);
    if (!g.has_value())
        return std::nullopt;
    const double shift = g->half * std::sin(g->tilt * std::numbers::pi / 180.0) * g->pixelsPerMetre;
    return g->base + g->direction * shift;
}

// Says which tilt handle a canvas position is on: 0 forward, 1 to the right, -1 none.
int SelectTool::overTiltHandle(const QPoint& view) const
{
    for (int axis = 0; axis < 2; ++axis) {
        const std::optional<QPointF> at = tiltHandleView(axis);
        if (!at.has_value())
            continue;
        const QPointF d = QPointF(view) - *at;
        if (std::hypot(d.x(), d.y()) <= Theme::instance().rotationHandle() / 2.0 + 3.0)
            return axis;
    }
    return -1;
}

// Runs SetItemTiltCommand so the dragged handle follows the cursor: how far it is from its rest place along the tilt axis
// is how far the top of the item has moved, which sets the angle. 5 degree steps unless Shift is held.
void SelectTool::tiltItemTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const plynth::Item* item = floor != nullptr ? plynth::findItem(*floor, tiltItem_) : nullptr;
    const std::optional<TiltGeometry> g = tiltGeometry(tiltAxis_);
    if (item == nullptr || !g.has_value() || g->half <= 0.0)
        return;
    const QPointF d = QPointF(mouse.view) - g->base;
    const double metres = (d.x() * g->direction.x() + d.y() * g->direction.y()) / g->pixelsPerMetre;
    const double ratio = std::clamp(metres / g->half, -1.0, 1.0);
    double degrees = std::asin(ratio) * 180.0 / std::numbers::pi;
    if (!(mouse.modifiers & Qt::ShiftModifier))
        degrees = std::round(degrees / plynth::kItemTiltStep) * plynth::kItemTiltStep;
    const double tiltX = tiltAxis_ == 0 ? degrees : item->tiltX;
    const double tiltY = tiltAxis_ == 1 ? degrees : item->tiltY;
    if (tiltX == item->tiltX && tiltY == item->tiltY)
        return;
    host_.run(std::make_unique<plynth::SetItemTiltCommand>(tiltItem_, tiltX, tiltY, dragKey_));
    host_.canvas().viewport()->update();
}

// Where the rotation handle of the selected floor item is in canvas pixels: beyond the middle of its front edge.
std::optional<QPointF> SelectTool::rotateHandleView() const
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.selection().kind() != SelectionKind::Item)
        return std::nullopt;
    const plynth::Item* item = plynth::findItem(*floor, host_.selection().id().toStdString());
    if (item == nullptr || item->wall.has_value())
        return std::nullopt;
    const plynth::ItemFootprint footprint = plynth::itemFootprint(*item);
    const plynth::Vec2 mid{(footprint.corners[2].x + footprint.corners[3].x) / 2.0,
                           (footprint.corners[2].y + footprint.corners[3].y) / 2.0};
    const QPointF edge = host_.canvas().sceneToView(QPointF(mid.x * *ppm, mid.y * *ppm));
    const QPointF centre = host_.canvas().sceneToView(QPointF(item->x * *ppm, item->y * *ppm));
    const QPointF away = edge - centre;
    const double length = std::hypot(away.x(), away.y());
    if (length < 1.0)
        return std::nullopt;
    return edge + away / length * (Theme::instance().rotationHandle() * 2.0);
}

// Says whether a canvas position is on the rotation handle of the selected item.
bool SelectTool::overRotateHandle(const QPoint& view) const
{
    const std::optional<QPointF> at = rotateHandleView();
    if (!at.has_value())
        return false;
    const QPointF d = QPointF(view) - *at;
    return std::hypot(d.x(), d.y()) <= Theme::instance().rotationHandle() / 2.0 + 3.0;
}

// Runs SetWallBulgeCommand for the cursor position. The wall goes straight when the cursor is within the snap
// radius of the line between its points, and the bend is rounded to 0.01 m unless Ctrl is held.
void SelectTool::bendTo(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const plynth::Wall* wall = plynth::findWall(*floor, bendWall_);
    if (wall == nullptr)
        return;
    const plynth::WallCurve curve = plynth::wallCurve(*floor, *wall);
    if (!curve.valid)
        return;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    double bulge = plynth::bulgeFromPosition(curve.from, curve.to, at);
    if (std::abs(bulge) <= host_.snapRadiusMetres())
        bulge = 0.0;
    else if (!(mouse.modifiers & Qt::ControlModifier))
        bulge = std::round(bulge / kBendRound) * kBendRound;
    if (bulge == wall->bulge)
        return;
    host_.run(std::make_unique<plynth::SetWallBulgeCommand>(bendWall_, bulge, dragKey_));
    host_.canvas().viewport()->update();
}

// Where the bend handle of the selected wall is in canvas pixels: the middle of its curve.
std::optional<QPointF> SelectTool::bendHandleView() const
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.selection().kind() != SelectionKind::Wall)
        return std::nullopt;
    const plynth::Wall* wall = plynth::findWall(*floor, host_.selection().id().toStdString());
    if (wall == nullptr)
        return std::nullopt;
    const plynth::WallCurve curve = plynth::wallCurve(*floor, *wall);
    if (!curve.valid)
        return std::nullopt;
    const plynth::Vec2 middle = plynth::pointAlong(curve, curve.length / 2.0);
    return host_.canvas().sceneToView(QPointF(middle.x * *ppm, middle.y * *ppm));
}

// Says whether a canvas position is on the bend handle of the selected wall.
bool SelectTool::overBendHandle(const QPoint& view) const
{
    const std::optional<QPointF> at = bendHandleView();
    if (!at.has_value())
        return false;
    const double reach = Theme::instance().bendHandle() / 2.0 + 3.0;
    const QPointF d = QPointF(view) - *at;
    return std::hypot(d.x(), d.y()) <= reach;
}

// Remembers whether the cursor is over the bend handle and repaints when that changes.
void SelectTool::setHandleHover(bool hover)
{
    if (handleHover_ == hover)
        return;
    handleHover_ = hover;
    host_.canvas().viewport()->update();
}

// Shows a small menu for the wall under a right click. "Split here" cuts the wall at that place with
// SplitWallCommand and selects the new point; a refusal, such as an opening over the place, shows in the status bar.
bool SelectTool::showWallMenu(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.document().isReadOnly())
        return false;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const plynth::Pick pick = plynth::pickAt(*floor, at, host_.snapRadiusMetres());
    if (pick.kind != plynth::PickKind::Wall)
        return false;
    const plynth::Wall* wall = plynth::findWall(*floor, pick.id);
    const plynth::WallCurve curve = wall ? plynth::wallCurve(*floor, *wall) : plynth::WallCurve{};
    if (!curve.valid)
        return false;
    const plynth::Id wallId = pick.id;
    const double offset = plynth::projectOntoCurve(at, curve).offset;
    const std::string earlier =
        host_.selection().kind() == SelectionKind::Wall ? host_.selection().id().toStdString() : std::string();
    host_.selection().set(SelectionKind::Wall, QString::fromStdString(wallId));

    // The walls this one could be joined with: the wall that was selected before the click, and the walls that
    // meet it at an end, when JoinWallsCommand would accept them.
    std::vector<plynth::Id> joinable;
    const auto offerJoin = [&](const plynth::Id& other) {
        if (other.empty() || other == wallId || std::find(joinable.begin(), joinable.end(), other) != joinable.end())
            return;
        if (plynth::checkJoinWalls(*floor, wallId, other).ok())
            joinable.push_back(other);
    };
    offerJoin(earlier);
    for (const plynth::Wall& other : floor->walls) {
        if (wall->from == other.from || wall->from == other.to || wall->to == other.from || wall->to == other.to)
            offerJoin(other.id);
    }

    QMenu menu(host_.dialogParent());
    QAction* split = menu.addAction(QObject::tr("Split here"));
    split->setToolTip(QObject::tr("Cut the wall in two at this place and add a point there"));
    QObject::connect(split, &QAction::triggered, &menu, [this, wallId, offset]() {
        auto command = std::make_unique<plynth::SplitWallCommand>(wallId, offset);
        const plynth::SplitWallCommand* raw = command.get();
        if (host_.run(std::move(command)).ok())
            host_.selection().set(SelectionKind::Point, QString::fromStdString(raw->newPointId()));
    });
    for (const plynth::Id& other : joinable) {
        const QString text = joinable.size() == 1 ? QObject::tr("Join walls")
                                                  : QObject::tr("Join walls with %1").arg(QString::fromStdString(other));
        QAction* join = menu.addAction(text);
        join->setToolTip(QObject::tr("Merge the two straight walls into one wall with no seam"));
        QObject::connect(join, &QAction::triggered, &menu, [this, wallId, other]() {
            if (host_.run(std::make_unique<plynth::JoinWallsCommand>(wallId, other)).ok())
                host_.selection().set(SelectionKind::Wall, QString::fromStdString(wallId));
        });
    }
    menu.exec(mouse.global);
    return true;
}

// Shows the stacking menu for the floor item under a right click: put it on top of the item below it, put it
// under that item, or keep both on the floor. Returns false when no item is under the click.
bool SelectTool::showItemMenu(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.document().isReadOnly())
        return false;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const plynth::Pick pick = plynth::pickAt(*floor, at, host_.snapRadiusMetres());
    if (pick.kind != plynth::PickKind::Item)
        return false;
    const plynth::Item* item = plynth::findItem(*floor, pick.id);
    if (item == nullptr)
        return false;
    host_.selection().set(SelectionKind::Item, QString::fromStdString(pick.id));
    if (item->wall.has_value())
        return true;
    const std::optional<plynth::Id> below = plynth::stackTargetAt(*floor, item->x, item->y, item->id);
    const plynth::Item* lower = below.has_value() ? plynth::findItem(*floor, *below) : nullptr;
    if (lower == nullptr && !item->on.has_value())
        return true;
    const plynth::Id itemId = item->id;
    const plynth::Id otherId = lower != nullptr ? lower->id : plynth::Id();

    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    if (lower != nullptr) {
        const QString name = host_.itemName(*lower);
        const QString menuName = QString(name).replace(QLatin1Char('&'), QStringLiteral("&&"));
        QAction* top = menu.addAction(QObject::tr("Put on top of %1").arg(menuName));
        top->setToolTip(QObject::tr("Stand this item on top of %1. It moves with it").arg(name));
        top->setEnabled(item->on != otherId);
        QObject::connect(top, &QAction::triggered, &menu, [this, itemId, otherId]() {
            host_.stackItem(itemId, otherId, StackChoice::OnTop);
        });
        QAction* under = menu.addAction(QObject::tr("Put under %1").arg(menuName));
        under->setToolTip(QObject::tr("Keep this item on the floor and stand %1 on it").arg(name));
        QObject::connect(under, &QAction::triggered, &menu, [this, itemId, otherId]() {
            host_.stackItem(itemId, otherId, StackChoice::Under);
        });
    }
    QAction* both = menu.addAction(lower != nullptr ? QObject::tr("Keep both on the floor") : QObject::tr("Put on the floor"));
    both->setToolTip(QObject::tr("Stand this item on the floor, not on another item"));
    both->setEnabled(item->on.has_value());
    QObject::connect(both, &QAction::triggered, &menu, [this, itemId, otherId]() {
        host_.stackItem(itemId, otherId, StackChoice::Floor);
    });
    menu.exec(mouse.global);
    return true;
}

// Draws the bend handle of the selected wall: a blue ring, amber while hovered or dragged. While a point is
// dragged, it also draws the snap guides.
void SelectTool::paint(QPainter& painter)
{
    paintMarquee(painter);
    paintGroup(painter);
    if (host_.document().isReadOnly())
        return;
    if (dragging_ && !dragPoint_.empty() && dragSnap_.has_value())
        if (const std::optional<double> ppm = host_.pixelsPerMetre())
            paintSnap(painter, host_.canvas(), *ppm, *dragSnap_);
    stairs_.paintHandles(painter, handleHover_);
    canopies_.paintHandles(painter, handleHover_);
    decks_.paintHandles(painter, handleHover_);
    dormers_.paintHandles(painter, handleHover_);
    if (const std::optional<QPointF> turn = rotateHandleView()) {
        const Theme& t = Theme::instance();
        const bool active = handleHover_ || !rotateItem_.empty();
        const plynth::Floor* floor = host_.floor();
        const plynth::Item* item = floor ? plynth::findItem(*floor, host_.selection().id().toStdString()) : nullptr;
        const std::optional<double> ppm = host_.pixelsPerMetre();
        painter.setRenderHint(QPainter::Antialiasing, true);
        if (item != nullptr && ppm.has_value()) {
            const plynth::ItemFootprint footprint = plynth::itemFootprint(*item);
            const QPointF edge = host_.canvas().sceneToView(
                QPointF((footprint.corners[2].x + footprint.corners[3].x) / 2.0 * *ppm,
                        (footprint.corners[2].y + footprint.corners[3].y) / 2.0 * *ppm));
            painter.setPen(QPen(t.planSelection(), 1.5));
            painter.drawLine(edge, *turn);
        }
        painter.setPen(QPen(active ? t.planSelection() : t.sheetInk(), 2));
        painter.setBrush(t.sheet());
        painter.drawEllipse(*turn, t.rotationHandle() / 2.0, t.rotationHandle() / 2.0);
    }
    for (int axis = 0; axis < 2; ++axis) {
        const std::optional<QPointF> handle = tiltHandleView(axis);
        const std::optional<TiltGeometry> g = tiltGeometry(axis);
        if (!handle.has_value() || !g.has_value())
            continue;
        const Theme& t = Theme::instance();
        const bool active = handleHover_ || (!tiltItem_.empty() && tiltAxis_ == axis);
        const double r = t.rotationHandle() / 2.0;
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(t.planSelection(), 1.0, Qt::DotLine));
        painter.drawLine(g->base, *handle);
        painter.setPen(QPen(active ? t.planSelection() : t.sheetInk(), 2));
        painter.setBrush(t.sheet());
        painter.drawRect(QRectF(handle->x() - r, handle->y() - r, r * 2.0, r * 2.0));
    }
    const std::optional<QPointF> at = bendHandleView();
    if (!at.has_value())
        return;
    const Theme& t = Theme::instance();
    const bool active = handleHover_ || !bendWall_.empty();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(active ? t.planSelection() : t.planLine(), 2));
    painter.setBrush(t.sheet());
    painter.drawEllipse(*at, t.bendHandle() / 2.0, t.bendHandle() / 2.0);
}


// Starts a selection rectangle at the press.
void SelectTool::startMarquee(const ToolMouse& mouse, MarqueeMode mode)
{
    marquee_ = true;
    marqueeMode_ = mode;
    marqueeStart_ = mouse.scene;
    marqueeNow_ = mouse.scene;
    marqueeStartView_ = mouse.view;
    marqueeNowView_ = mouse.view;
}

// Ends the rectangle and selects, adds or takes out every object inside it. A press that did not move only clears.
void SelectTool::finishMarquee(const ToolMouse& mouse)
{
    marquee_ = false;
    host_.canvas().viewport()->update();
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return;
    const QPoint d = mouse.view - marqueeStartView_;
    if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
        return;
    const plynth::PlanRect rect{{marqueeStart_.x() / *ppm, marqueeStart_.y() / *ppm},
                                {mouse.scene.x() / *ppm, mouse.scene.y() / *ppm}};
    QList<SelectionEntry> found;
    for (const plynth::ObjectRef& object : plynth::objectsInRect(host_.document().plan(), floor->id, rect)) {
        const SelectionKind kind = selectionKindOf(object.kind);
        if (kind != SelectionKind::None)
            found.append(SelectionEntry{kind, QString::fromStdString(object.id)});
    }
    switch (marqueeMode_) {
    case MarqueeMode::Replace:
        host_.selection().setMany(found);
        break;
    case MarqueeMode::Add:
        host_.selection().add(found);
        break;
    case MarqueeMode::Remove:
        host_.selection().remove(found);
        break;
    }
}

// The selectable objects under a place: what pickAt finds and the small objects within the snap radius.
QList<SelectionEntry> SelectTool::hitEntries(plynth::Vec2 at) const
{
    QList<SelectionEntry> hits;
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return hits;
    const double radius = host_.snapRadiusMetres();
    const plynth::Pick pick = plynth::pickAt(*floor, at, radius);
    const auto add = [&hits](SelectionKind kind, const plynth::Id& id) {
        hits.append(SelectionEntry{kind, QString::fromStdString(id)});
    };
    switch (pick.kind) {
    case plynth::PickKind::Point: add(SelectionKind::Point, pick.id); break;
    case plynth::PickKind::Wall: add(SelectionKind::Wall, pick.id); break;
    case plynth::PickKind::Room: add(SelectionKind::Room, pick.id); break;
    case plynth::PickKind::Opening: add(SelectionKind::Opening, pick.id); break;
    case plynth::PickKind::Item: add(SelectionKind::Item, pick.id); break;
    case plynth::PickKind::None: break;
    }
    const plynth::PlanRect around{{at.x - radius, at.y - radius}, {at.x + radius, at.y + radius}};
    for (const plynth::ObjectRef& object : plynth::objectsInRect(host_.document().plan(), floor->id, around)) {
        const SelectionKind kind = selectionKindOf(object.kind);
        if (kind != SelectionKind::None)
            hits.append(SelectionEntry{kind, QString::fromStdString(object.id)});
    }
    return hits;
}

// Starts moving all selected objects when the press is on one of them. False when it is not.
bool SelectTool::startGroupDrag(const ToolMouse& mouse)
{
    if (!host_.selection().isMany() || host_.document().isReadOnly())
        return false;
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return false;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    std::optional<SelectionEntry> pressed;
    for (const SelectionEntry& hit : hitEntries(at)) {
        if (host_.selection().contains(hit.kind, hit.id)) {
            pressed = hit;
            break;
        }
    }
    if (!pressed.has_value())
        return false;
    groupIds_.clear();
    for (const SelectionEntry& entry : host_.selection().entries())
        if (objectKindOf(entry.kind).has_value())
            groupIds_.push_back(entry.id.toStdString());
    if (groupIds_.empty())
        return false;
    group_ = true;
    groupMoved_ = false;
    groupPressed_ = *pressed;
    groupStart_ = at;
    groupOffset_ = plynth::Vec2{0.0, 0.0};
    pressView_ = mouse.view;
    collectOutlines();
    return true;
}

// Works out the outline of each selected object, in metres, for the preview of the move.
void SelectTool::collectOutlines()
{
    groupOutlines_.clear();
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return;
    const auto wallPath = [&](const plynth::Wall& wall, double from, double to) {
        const plynth::WallCurve curve = plynth::wallCurve(*floor, wall);
        GroupOutline outline;
        if (!curve.valid)
            return;
        for (const plynth::Vec2& p : plynth::curvePoints(curve, std::max(0.0, from), std::min(curve.length, to)))
            outline.points.append(QPointF(p.x, p.y));
        groupOutlines_.push_back(outline);
    };
    for (const SelectionEntry& entry : host_.selection().entries()) {
        const std::string id = entry.id.toStdString();
        switch (entry.kind) {
        case SelectionKind::Point:
            if (const plynth::Point* point = plynth::findPoint(*floor, id)) {
                GroupOutline outline;
                outline.points.append(QPointF(point->x, point->y));
                groupOutlines_.push_back(outline);
            }
            break;
        case SelectionKind::Wall:
            for (const plynth::Wall& wall : floor->walls)
                if (wall.id == id)
                    wallPath(wall, 0.0, plynth::wallCurve(*floor, wall).length);
            break;
        case SelectionKind::Room:
            for (const plynth::Room& room : floor->rooms) {
                if (room.id != id)
                    continue;
                for (const plynth::Id& wallId : room.walls)
                    for (const plynth::Wall& wall : floor->walls)
                        if (wall.id == wallId)
                            wallPath(wall, 0.0, plynth::wallCurve(*floor, wall).length);
            }
            break;
        case SelectionKind::Opening:
            if (const plynth::Opening* opening = plynth::findOpening(*floor, id))
                if (const plynth::Wall* wall = plynth::findWall(*floor, opening->wall))
                    wallPath(*wall, opening->offset, opening->offset + opening->width);
            break;
        case SelectionKind::Item:
            if (const plynth::Item* item = plynth::findItem(*floor, id)) {
                GroupOutline outline;
                outline.closed = true;
                for (const plynth::Vec2& corner : plynth::itemFootprint(*item).corners)
                    outline.points.append(QPointF(corner.x, corner.y));
                groupOutlines_.push_back(outline);
            }
            break;
        case SelectionKind::Light:
            if (const plynth::LightMarker* light = plynth::findLight(*floor, id)) {
                GroupOutline outline;
                outline.points.append(QPointF(light->x, light->y));
                groupOutlines_.push_back(outline);
            }
            break;
        case SelectionKind::Stair:
            if (const plynth::Stair* stair = plynth::findStair(*floor, id)) {
                GroupOutline outline;
                outline.closed = true;
                for (const plynth::Vec2& corner : plynth::stairLayout(host_.document().plan(), *floor, *stair).footprint)
                    outline.points.append(QPointF(corner.x, corner.y));
                if (!outline.points.isEmpty())
                    groupOutlines_.push_back(outline);
            }
            break;
        case SelectionKind::Site:
            if (const plynth::SiteSurface* surface = plynth::findSiteSurface(host_.document().plan(), id)) {
                GroupOutline outline;
                outline.closed = true;
                for (const plynth::PlanXY& p : surface->outline)
                    outline.points.append(QPointF(p.x, p.y));
                groupOutlines_.push_back(outline);
            } else {
                for (const plynth::SiteBoundary& boundary : host_.document().plan().site.boundaries) {
                    if (boundary.id != id)
                        continue;
                    GroupOutline outline;
                    outline.closed = boundary.closed;
                    for (const plynth::PlanXY& p : boundary.points)
                        outline.points.append(QPointF(p.x, p.y));
                    groupOutlines_.push_back(outline);
                }
            }
            break;
        default:
            break;
        }
    }
}

// Follows the cursor once it has travelled a few pixels. The offset snaps to the grid unless Ctrl is held, and Shift
// keeps to the longer direction.
void SelectTool::moveGroup(const ToolMouse& mouse)
{
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    if (!groupMoved_) {
        const QPoint d = mouse.view - pressView_;
        if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
            return;
        groupMoved_ = true;
    }
    plynth::Vec2 offset{mouse.scene.x() / *ppm - groupStart_.x, mouse.scene.y() / *ppm - groupStart_.y};
    const double grid = host_.document().project().settings.gridSize;
    if (!(mouse.modifiers & Qt::ControlModifier) && host_.snapToGrid() && grid > 0.0) {
        offset.x = std::round(offset.x / grid) * grid;
        offset.y = std::round(offset.y / grid) * grid;
    }
    if (mouse.modifiers & Qt::ShiftModifier) {
        if (std::abs(offset.x) >= std::abs(offset.y))
            offset.y = 0.0;
        else
            offset.x = 0.0;
    }
    groupOffset_ = offset;
    host_.canvas().viewport()->update();
}

// Ends the group move: one command moves every selected object. A press that did not move picks the pressed object
// alone.
void SelectTool::finishGroup()
{
    group_ = false;
    const std::vector<plynth::Id> ids = groupIds_;
    const plynth::Vec2 offset = groupOffset_;
    const bool moved = groupMoved_ && (offset.x != 0.0 || offset.y != 0.0);
    const SelectionEntry pressed = groupPressed_;
    groupIds_.clear();
    groupOutlines_.clear();
    groupMoved_ = false;
    host_.canvas().viewport()->update();
    if (!moved) {
        host_.selection().set(pressed.kind, pressed.id);
        return;
    }
    plynth::MoveBuild build = plynth::makeMoveCommand(host_.document().plan(), ids, offset);
    if (!build.status.ok()) {
        host_.showMessage(QString::fromUtf8(build.status.message.data(), static_cast<qsizetype>(build.status.message.size())));
        return;
    }
    host_.run(std::move(build.command));
}

// Draws the selection rectangle while it is dragged.
void SelectTool::paintMarquee(QPainter& painter)
{
    if (!marquee_)
        return;
    const QPoint d = marqueeNowView_ - marqueeStartView_;
    if (std::abs(d.x()) + std::abs(d.y()) < kDragStartPixels)
        return;
    const Theme& t = Theme::instance();
    QColor fill = t.planSelection();
    fill.setAlpha(t.overlayAlpha() / 4);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(t.planSelection(), 1.0, marqueeMode_ == MarqueeMode::Remove ? Qt::DashLine : Qt::SolidLine));
    painter.setBrush(fill);
    painter.drawRect(QRectF(marqueeStartView_, marqueeNowView_).normalized());
}

// Draws the outlines of the selected objects moved by the drag, so the result shows before the mouse is released.
void SelectTool::paintGroup(QPainter& painter)
{
    if (!group_ || !groupMoved_)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    const Theme& t = Theme::instance();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(t.planSelection(), 2.0, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    const auto toView = [&](const QPointF& metres) {
        return host_.canvas().sceneToView(
            QPointF((metres.x() + groupOffset_.x) * *ppm, (metres.y() + groupOffset_.y) * *ppm));
    };
    for (const GroupOutline& outline : groupOutlines_) {
        QPolygonF view;
        for (const QPointF& p : outline.points)
            view.append(toView(p));
        if (view.size() == 1)
            painter.drawEllipse(view.first(), 3.0, 3.0);
        else if (outline.closed)
            painter.drawPolygon(view);
        else
            painter.drawPolyline(view);
    }
}

}
