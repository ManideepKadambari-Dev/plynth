#include "BayWindowTool.h"

#include "canvas/OverlayBuilder.h"
#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/BayWindows.h>
#include <plynth/core/Document.h>
#include <plynth/core/Openings.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/BayWindowCommands.h>

#include <QPainter>

#include <algorithm>
#include <limits>
#include <memory>

namespace plynth::app {

// The status bar hint for this tool.
QString BayWindowTool::hint() const
{
    return QObject::tr("Click beside a straight wall to add a bay window.");
}

// The longer help shown in the tool's tooltip.
QString BayWindowTool::tooltip() const
{
    return QObject::tr("Click beside a straight wall to put a bay window on that face. Click a bay window to select it.");
}

// Starts with no preview.
void BayWindowTool::activate()
{
    preview_.reset();
}

// Hides the preview.
void BayWindowTool::deactivate()
{
    preview_.reset();
    lastScene_.reset();
}

// Finds the straight wall nearest a place on the plan and the face the place is on, as a bay window with the defaults
// kept inside the free part of the wall.
std::optional<plynth::BayWindow> BayWindowTool::bayAt(const QPointF& scene) const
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
        if (!curve.valid || curve.curved)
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
    plynth::BayWindow bay = plynth::defaultBayWindow(best->id, found.offset);
    const plynth::WallSpan span = plynth::wallSpan(*floor, *best);
    const double low = span.start + bay.width / 2.0;
    const double high = span.end - bay.width / 2.0;
    bay.offset = low <= high ? std::clamp(found.offset, low, high) : (span.start + span.end) / 2.0;
    bay.side = found.side;
    return bay;
}

// A left click on a bay window selects it, a click beside a wall adds a bay window there.
void BayWindowTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    if (const QString existing = host_.canvas().bayWindowAt(mouse.scene); !existing.isEmpty()) {
        host_.selection().set(SelectionKind::BayWindow, existing);
        return;
    }
    const std::optional<plynth::BayWindow> bay = bayAt(mouse.scene);
    if (bay.has_value())
        place(bay->wall, bay->side.value_or(plynth::WallSide::Right), bay->offset);
}

// Adds a bay window on a wall face at an offset and selects it.
bool BayWindowTool::place(const plynth::Id& wall, plynth::WallSide side, double offset)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return false;
    plynth::BayWindow bay = plynth::defaultBayWindow(wall, offset);
    bay.side = side;
    auto command = std::make_unique<plynth::AddBayWindowCommand>(floor->id, bay);
    const plynth::AddBayWindowCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::BayWindow, QString::fromStdString(raw->newBayWindowId()));
    return true;
}

// Moves the preview with the cursor.
void BayWindowTool::mouseMoved(const ToolMouse& mouse)
{
    lastScene_ = mouse.scene;
    refreshPreview();
}

// Hides the preview when the cursor leaves the plan.
void BayWindowTool::mouseLeft()
{
    lastScene_.reset();
    refreshPreview();
}

// A changed plan can move the preview.
void BayWindowTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    refreshPreview();
}

// Works out the bay window a click would add.
void BayWindowTool::refreshPreview()
{
    preview_.reset();
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (lastScene_.has_value() && floor != nullptr && ppm.has_value() && host_.canvas().bayWindowAt(*lastScene_).isEmpty()) {
        preview_ = bayAt(*lastScene_);
        if (preview_.has_value())
            shape_ = makeOverlayBayWindow(host_.document().plan(), *floor, *preview_, *ppm);
    }
    host_.canvas().viewport()->update();
}

// Draws the bay window a click would add in amber.
void BayWindowTool::paint(QPainter& painter)
{
    if (!preview_.has_value())
        return;
    const Theme& t = Theme::instance();
    QColor fill = t.planSelection();
    fill.setAlpha(t.overlayAlpha());
    painter.setPen(QPen(t.planSelection(), 1.0));
    painter.setBrush(fill);
    const QTransform view = host_.canvas().viewportTransform();
    painter.drawPolygon(view.map(shape_.area));
}

}
