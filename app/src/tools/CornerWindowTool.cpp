#include "CornerWindowTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Facade.h>
#include <plynth/core/commands/OpeningCommands.h>

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace plynth::app {

// The status bar hint for this tool.
QString CornerWindowTool::hint() const
{
    return QObject::tr("Click a wall corner to add a corner window.");
}

// The longer help shown in the tool's tooltip.
QString CornerWindowTool::tooltip() const
{
    return QObject::tr("Click a corner where two walls meet to put a corner window there.");
}

// Starts with no preview.
void CornerWindowTool::activate()
{
    preview_.reset();
}

// Hides the preview.
void CornerWindowTool::deactivate()
{
    preview_.reset();
    lastScene_.reset();
}

// The corner point nearest a place on the plan that can take a corner window, or nothing when none is close.
std::optional<plynth::Id> CornerWindowTool::cornerAt(const QPointF& scene) const
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value())
        return std::nullopt;
    const double reach = std::max(host_.snapRadiusMetres(), 0.3);
    const plynth::Point* best = nullptr;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (const plynth::Point& point : floor->points) {
        const double distance = std::hypot(point.x - scene.x() / *ppm, point.y - scene.y() / *ppm);
        if (distance > reach || distance >= bestDistance)
            continue;
        if (!plynth::cornerWindowWalls(*floor, point.id).has_value())
            continue;
        best = &point;
        bestDistance = distance;
    }
    if (best == nullptr)
        return std::nullopt;
    return best->id;
}

// A left click on a corner adds a corner window there.
void CornerWindowTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    const std::optional<plynth::Id> point = cornerAt(mouse.scene);
    if (point.has_value())
        place(*point);
}

// Adds a corner window at a point with the project's default window sizes and selects its first window.
bool CornerWindowTool::place(const plynth::Id& point)
{
    const plynth::DefaultSizes& sizes = host_.document().project().settings.defaults;
    plynth::CornerWindow window;
    window.point = point;
    window.firstWidth = sizes.windowWidth;
    window.secondWidth = sizes.windowWidth;
    window.sill = sizes.windowSill;
    window.height = sizes.windowHeight;
    auto command = std::make_unique<plynth::AddCornerWindowCommand>(window);
    const plynth::AddCornerWindowCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::Opening, QString::fromStdString(raw->firstId()));
    return true;
}

// Moves the preview with the cursor.
void CornerWindowTool::mouseMoved(const ToolMouse& mouse)
{
    lastScene_ = mouse.scene;
    refreshPreview();
}

// Hides the preview when the cursor leaves the plan.
void CornerWindowTool::mouseLeft()
{
    lastScene_.reset();
    refreshPreview();
}

// A changed plan can move the preview.
void CornerWindowTool::documentChanged(unsigned changes)
{
    Q_UNUSED(changes);
    refreshPreview();
}

// Works out the corner a click would use.
void CornerWindowTool::refreshPreview()
{
    preview_.reset();
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (lastScene_.has_value() && floor != nullptr && ppm.has_value()) {
        preview_ = cornerAt(*lastScene_);
        if (preview_.has_value()) {
            if (const plynth::Point* point = plynth::findPoint(*floor, *preview_))
                previewAt_ = QPointF(point->x * *ppm, point->y * *ppm);
            else
                preview_.reset();
        }
    }
    host_.canvas().viewport()->update();
}

// Rings the corner a click would put the window on, in amber.
void CornerWindowTool::paint(QPainter& painter)
{
    if (!preview_.has_value())
        return;
    const Theme& t = Theme::instance();
    QColor fill = t.planSelection();
    fill.setAlpha(t.overlayAlpha());
    painter.setPen(QPen(t.planSelection(), 1.5));
    painter.setBrush(fill);
    const QPointF centre = host_.canvas().viewportTransform().map(previewAt_);
    const double radius = t.pointDot() * 1.5;
    painter.drawEllipse(centre, radius, radius);
}

}
