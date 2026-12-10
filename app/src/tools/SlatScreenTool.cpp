#include "SlatScreenTool.h"

#include "canvas/OverlayBuilder.h"
#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/SlatScreenCommands.h>

#include <QPainter>

#include <algorithm>
#include <limits>
#include <memory>

namespace plynth::app {

// The status bar hint for this tool.
QString SlatScreenTool::hint() const
{
    return QObject::tr("Click beside a wall to add a slat screen.");
}

// The longer help shown in the tool's tooltip.
QString SlatScreenTool::tooltip() const
{
    return QObject::tr("Click beside a wall to stand a screen of slats in front of that face. Click a screen to select it.");
}

// Starts with no preview.
void SlatScreenTool::activate()
{
    preview_.reset();
}

// Hides the preview.
void SlatScreenTool::deactivate()
{
    preview_.reset();
    lastScene_.reset();
}

// Finds the wall nearest a place on the plan and the face the place is on, as a screen with the defaults.
std::optional<plynth::SlatScreen> SlatScreenTool::screenAt(const QPointF& scene) const
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return std::nullopt;
    const plynth::Vec2 at{scene.x() / *ppm, scene.y() / *ppm};
    const plynth::Wall* best = nullptr;
    plynth::CurveProjection found;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (const plynth::Wall& wall : floor->walls) {
        const plynth::WallCurve curve = plynth::wallCurve(*floor, wall);
        if (!curve.valid)
            continue;
        const plynth::CurveProjection projection = plynth::projectOntoCurve(at, curve);
        const double reach = wall.thickness / 2.0 + std::max(host_.snapRadiusMetres(), 0.4);
        if (projection.distance <= reach && projection.distance < bestDistance) {
            best = &wall;
            found = projection;
            bestDistance = projection.distance;
        }
    }
    if (best == nullptr)
        return std::nullopt;
    plynth::SlatScreen screen;
    screen.wall = best->id;
    screen.side = found.side;
    return screen;
}

// A left click on a screen selects it, a click beside a wall adds a screen there.
void SlatScreenTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    if (const QString existing = host_.canvas().slatScreenAt(mouse.scene); !existing.isEmpty()) {
        host_.selection().set(SelectionKind::SlatScreen, existing);
        return;
    }
    const std::optional<plynth::SlatScreen> screen = screenAt(mouse.scene);
    if (screen.has_value())
        place(screen->wall, screen->side);
}

// Adds a screen on a wall face and selects it.
bool SlatScreenTool::place(const plynth::Id& wall, plynth::WallSide side)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return false;
    plynth::SlatScreen screen;
    screen.wall = wall;
    screen.side = side;
    auto command = std::make_unique<plynth::AddSlatScreenCommand>(floor->id, screen);
    const plynth::AddSlatScreenCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::SlatScreen, QString::fromStdString(raw->newSlatScreenId()));
    return true;
}

// Moves the preview with the cursor.
void SlatScreenTool::mouseMoved(const ToolMouse& mouse)
{
    lastScene_ = mouse.scene;
    refreshPreview();
}

// Hides the preview when the cursor leaves the plan.
void SlatScreenTool::mouseLeft()
{
    lastScene_.reset();
    refreshPreview();
}

// A changed plan can move the preview.
void SlatScreenTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    refreshPreview();
}

// Works out the screen a click would add.
void SlatScreenTool::refreshPreview()
{
    preview_.reset();
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (lastScene_.has_value() && floor != nullptr && ppm.has_value() && host_.canvas().slatScreenAt(*lastScene_).isEmpty()) {
        preview_ = screenAt(*lastScene_);
        if (preview_.has_value())
            shape_ = makeOverlaySlatScreen(*floor, *preview_, *ppm);
    }
    host_.canvas().viewport()->update();
}

// Draws the screen a click would add in amber.
void SlatScreenTool::paint(QPainter& painter)
{
    if (!preview_.has_value())
        return;
    const Theme& t = Theme::instance();
    QColor fill = t.planSelection();
    fill.setAlpha(t.overlayAlpha());
    painter.setPen(QPen(t.planSelection(), 1.0));
    painter.setBrush(fill);
    const QTransform view = host_.canvas().viewportTransform();
    for (const QPolygonF& slat : shape_.slats)
        painter.drawPolygon(view.map(slat));
}

}
