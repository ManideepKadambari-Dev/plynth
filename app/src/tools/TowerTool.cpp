#include "TowerTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/DisplayNames.h>
#include <plynth/core/RoundTowers.h>

#include <QAction>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace plynth::app {

namespace {

constexpr double kRadiusStep = 0.05;

// The numbers of walls + and - step through.
constexpr int kArcSteps[] = {2, 3, 4, 5, 6, 8, 12, 16};

// The next number of walls up or down from the one in use.
int steppedArcs(int arcs, bool up)
{
    if (up) {
        for (int n : kArcSteps) {
            if (n > arcs)
                return n;
        }
        return plynth::kMaxTowerArcs;
    }
    int found = plynth::kMinTowerArcs;
    for (int n : kArcSteps) {
        if (n < arcs)
            found = n;
    }
    return found;
}

}

// The status bar hint for this tool.
QString TowerTool::hint() const
{
    return QObject::tr("Drag out a round tower from its centre. Walls: %1").arg(arcs_);
}

// The longer help shown in the tool's tooltip.
QString TowerTool::tooltip() const
{
    return QObject::tr("Press at the centre of a round tower and drag out its radius. + and - change the number of curved "
                       "walls. Ctrl places freely.");
}

// Drops a drag when another tool takes over.
void TowerTool::deactivate()
{
    cancel();
}

// Forgets the drag and clears its preview.
void TowerTool::cancel()
{
    dragging_ = false;
    radius_ = 0.0;
    host_.canvas().viewport()->update();
}

// Starts a tower at the pressed place, snapped to the grid unless Ctrl is held.
void TowerTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton || menuOpen_)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (host_.floor() == nullptr || !ppm.has_value() || host_.document().isReadOnly())
        return;
    centre_ = host_.snapLight(plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm},
                              (mouse.modifiers & Qt::ControlModifier) != 0);
    radius_ = 0.0;
    dragging_ = true;
}

// Follows the radius, in 5 cm steps unless Ctrl is held.
void TowerTool::mouseMoved(const ToolMouse& mouse)
{
    if (!dragging_ || !(mouse.buttons & Qt::LeftButton))
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    double radius = std::hypot(mouse.scene.x() / *ppm - centre_.x, mouse.scene.y() / *ppm - centre_.y);
    if ((mouse.modifiers & Qt::ControlModifier) == 0)
        radius = std::round(radius / kRadiusStep) * kRadiusStep;
    radius_ = std::min(radius, plynth::kMaxTowerRadius);
    host_.canvas().viewport()->update();
}

// Asks for the floors once the radius is big enough, or drops a drag too short to be a tower.
void TowerTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton || !dragging_)
        return;
    if (radius_ < plynth::kMinTowerRadius) {
        cancel();
        host_.showMessage(QObject::tr("Drag out a radius of at least 0.5 m."));
        return;
    }
    chooseRange(mouse.global);
}

// Lists this floor and every floor above it. Picking one adds the tower up to that floor.
void TowerTool::chooseRange(const QPoint& global)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr) {
        cancel();
        return;
    }
    const plynth::Plan& plan = host_.document().plan();
    QMenu menu(host_.dialogParent());
    QAction* walls = menu.addAction(QObject::tr("%1 curved walls, + and - change it").arg(arcs_));
    walls->setEnabled(false);
    menu.addSeparator();
    const plynth::Vec2 centre = centre_;
    const double radius = radius_;
    const plynth::Id here = floor->id;
    QAction* only = menu.addAction(QObject::tr("This floor only"));
    QObject::connect(only, &QAction::triggered, &menu, [this, centre, radius, here]() { place(centre, radius, here); });
    for (const plynth::Floor* above = plynth::floorAbove(plan, here); above != nullptr;
         above = plynth::floorAbove(plan, above->id)) {
        const plynth::Id to = above->id;
        const QString name = QString::fromStdString(plynth::floorDisplayName(plan, *above));
        QAction* action = menu.addAction(QObject::tr("Up to %1").arg(name));
        QObject::connect(action, &QAction::triggered, &menu, [this, centre, radius, to]() { place(centre, radius, to); });
    }
    menuOpen_ = true;
    menu.exec(global);
    menuOpen_ = false;
    cancel();
}

// Adds the tower as one command and selects its room on the shown floor.
bool TowerTool::place(plynth::Vec2 centre, double radius, const plynth::Id& toFloor)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return false;
    plynth::RoundTower tower;
    tower.centre = {centre.x, centre.y};
    tower.radius = radius;
    tower.thickness = host_.newWallThickness();
    tower.arcs = arcs_;
    tower.fromFloor = floor->id;
    tower.toFloor = toFloor;
    auto command = std::make_unique<plynth::AddRoundTowerCommand>(tower);
    const plynth::AddRoundTowerCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    if (!raw->added().empty())
        host_.selection().set(SelectionKind::Room, QString::fromStdString(raw->added().front().room));
    return true;
}

// Esc drops the drag; + and - change the number of curved walls.
bool TowerTool::keyPressed(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Escape:
        cancel();
        return true;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        arcs_ = steppedArcs(arcs_, true);
        break;
    case Qt::Key_Minus:
        arcs_ = steppedArcs(arcs_, false);
        break;
    default:
        return false;
    }
    host_.hintChanged();
    host_.canvas().viewport()->update();
    return true;
}

// A drag on the old floor ends when another floor is shown.
void TowerTool::floorChanged()
{
    cancel();
}

// Draws the wall band of the tower being dragged, its centre line, the points between its walls and its radius.
void TowerTool::paint(QPainter& painter)
{
    if (!dragging_ || radius_ <= 0.0)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    const Theme& t = Theme::instance();
    PlanCanvas& canvas = host_.canvas();
    const QPointF centre = canvas.sceneToView(QPointF(centre_.x * *ppm, centre_.y * *ppm));
    const double scale = *ppm * canvas.zoom();
    const double r = radius_ * scale;
    const double half = std::max(1.0, host_.newWallThickness() * scale / 2.0);
    const bool fits = radius_ >= plynth::kMinTowerRadius;
    const QColor accent = fits ? t.planSelection() : t.sheetInk();
    painter.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath band;
    band.setFillRule(Qt::OddEvenFill);
    band.addEllipse(centre, r + half, r + half);
    if (r > half)
        band.addEllipse(centre, r - half, r - half);
    QColor fill = accent;
    fill.setAlpha(t.overlayAlpha());
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawPath(band);

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(accent, 1));
    painter.drawEllipse(centre, r, r);
    plynth::RoundTower tower;
    tower.centre = {centre_.x, centre_.y};
    tower.radius = radius_;
    tower.arcs = arcs_;
    painter.setBrush(accent);
    for (const plynth::PlanXY& p : plynth::roundTowerPoints(tower)) {
        const QPointF at = canvas.sceneToView(QPointF(p.x * *ppm, p.y * *ppm));
        painter.drawEllipse(at, 3.0, 3.0);
    }
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(t.sheetInk(), 1));
    painter.drawText(centre + QPointF(r + half + 6.0, -4.0), QObject::tr("%1 m").arg(radius_, 0, 'f', 2));
}

}
