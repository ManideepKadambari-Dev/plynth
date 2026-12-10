#include "AwningTool.h"

#include "canvas/OverlayBuilder.h"
#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/AwningCommands.h>

#include <QPainter>

#include <algorithm>
#include <limits>
#include <memory>

namespace plynth::app {

// The status bar hint for this tool.
QString AwningTool::hint() const
{
    return QObject::tr("Click beside a wall to add an awning.");
}

// The longer help shown in the tool's tooltip.
QString AwningTool::tooltip() const
{
    return QObject::tr("Click beside a wall to put an awning on that face. Click an awning to select it.");
}

// Starts with no preview.
void AwningTool::activate()
{
    preview_.reset();
}

// Hides the preview.
void AwningTool::deactivate()
{
    preview_.reset();
    lastScene_.reset();
}

// Finds the wall nearest a place on the plan and the face the place is on, as an awning with the defaults.
std::optional<plynth::Awning> AwningTool::awningAt(const QPointF& scene) const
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
    plynth::Awning awning;
    awning.wall = best->id;
    awning.side = found.side;
    return awning;
}

// A left click on an awning selects it, a click beside a wall adds an awning there.
void AwningTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    if (const QString existing = host_.canvas().awningAt(mouse.scene); !existing.isEmpty()) {
        host_.selection().set(SelectionKind::Awning, existing);
        return;
    }
    const std::optional<plynth::Awning> awning = awningAt(mouse.scene);
    if (awning.has_value())
        place(awning->wall, awning->side);
}

// Adds an awning on a wall face and selects it.
bool AwningTool::place(const plynth::Id& wall, plynth::WallSide side)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr)
        return false;
    plynth::Awning awning;
    awning.wall = wall;
    awning.side = side;
    auto command = std::make_unique<plynth::AddAwningCommand>(floor->id, awning);
    const plynth::AddAwningCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::Awning, QString::fromStdString(raw->newAwningId()));
    return true;
}

// Moves the preview with the cursor.
void AwningTool::mouseMoved(const ToolMouse& mouse)
{
    lastScene_ = mouse.scene;
    refreshPreview();
}

// Hides the preview when the cursor leaves the plan.
void AwningTool::mouseLeft()
{
    lastScene_.reset();
    refreshPreview();
}

// A changed plan can move the preview.
void AwningTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    refreshPreview();
}

// Works out the awning a click would add.
void AwningTool::refreshPreview()
{
    preview_.reset();
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (lastScene_.has_value() && floor != nullptr && ppm.has_value() && host_.canvas().awningAt(*lastScene_).isEmpty()) {
        preview_ = awningAt(*lastScene_);
        if (preview_.has_value())
            shape_ = makeOverlayAwning(*floor, *preview_, *ppm);
    }
    host_.canvas().viewport()->update();
}

// Draws the awning a click would add in amber.
void AwningTool::paint(QPainter& painter)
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
