#include "ShellTool.h"

#include "canvas/PlanCanvas.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Shells.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <QKeyEvent>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <vector>

namespace plynth::app {

namespace {

constexpr double kRadiusStep = 0.05;
constexpr double kMinRadius = 1.0;
constexpr double kMaxRadius = 50.0;
constexpr int kFootPoints = 32;

// A text of the core as Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// The plain name of the type in use.
QString ShellTool::typeName() const
{
    if (const plynth::ShellType* type = plynth::findShellType(typeId_))
        return fromCore(type->name());
    return fromCore(typeId_);
}

// The status bar hint for this tool.
QString ShellTool::hint() const
{
    return QObject::tr("Drag out a round shell from its centre. Type: %1").arg(typeName());
}

// The longer help shown in the tool's tooltip.
QString ShellTool::tooltip() const
{
    return QObject::tr("Press at the centre of a dome, cone or geodesic shell and drag out its radius. + and - change the "
                       "type. Ctrl places freely. Click a shell to select it and edit it in the inspector.");
}

// Drops a drag when another tool takes over.
void ShellTool::deactivate()
{
    cancel();
}

// A drag belongs to one floor.
void ShellTool::floorChanged()
{
    cancel();
}

// Forgets the drag and clears its preview.
void ShellTool::cancel()
{
    dragging_ = false;
    radius_ = 0.0;
    pressedShell_.clear();
    host_.canvas().viewport()->update();
}

// Picks the next or the previous type of the registry.
void ShellTool::stepType(bool up)
{
    const std::vector<const plynth::ShellType*> types = plynth::allShellTypes();
    if (types.empty())
        return;
    std::size_t at = 0;
    for (std::size_t i = 0; i < types.size(); ++i)
        if (types[i]->id() == typeId_)
            at = i;
    at = up ? (at + 1) % types.size() : (at + types.size() - 1) % types.size();
    typeId_ = std::string(types[at]->id());
}

// Starts a shell at the pressed place, snapped to the grid unless Ctrl is held.
void ShellTool::mousePressed(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (host_.floor() == nullptr || !ppm.has_value())
        return;
    pressedShell_ = host_.canvas().shellAt(mouse.scene);
    if (host_.document().isReadOnly()) {
        if (!pressedShell_.isEmpty())
            host_.selection().set(SelectionKind::Shell, pressedShell_);
        return;
    }
    centre_ = host_.snapLight(plynth::Vec2{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm},
                              (mouse.modifiers & Qt::ControlModifier) != 0);
    radius_ = 0.0;
    dragging_ = true;
}

// Follows the radius, in 5 cm steps unless Ctrl is held.
void ShellTool::mouseMoved(const ToolMouse& mouse)
{
    if (!dragging_ || !(mouse.buttons & Qt::LeftButton))
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    double radius = std::hypot(mouse.scene.x() / *ppm - centre_.x, mouse.scene.y() / *ppm - centre_.y);
    if ((mouse.modifiers & Qt::ControlModifier) == 0)
        radius = std::round(radius / kRadiusStep) * kRadiusStep;
    radius_ = std::min(radius, kMaxRadius);
    host_.canvas().viewport()->update();
}

// Adds the shell once the radius is big enough. A click that dragged nothing selects the shell under it.
void ShellTool::mouseReleased(const ToolMouse& mouse)
{
    if (mouse.button != Qt::LeftButton || !dragging_)
        return;
    const double radius = radius_;
    const plynth::Vec2 centre = centre_;
    const QString pressed = pressedShell_;
    cancel();
    if (radius < kMinRadius) {
        if (!pressed.isEmpty())
            host_.selection().set(SelectionKind::Shell, pressed);
        else
            host_.showMessage(QObject::tr("Drag out a radius of at least 1 m."));
        return;
    }
    place(centre, radius);
}

// Adds a shell with a round foot of 32 points, the type in use, one door at 90 degrees, and selects it.
bool ShellTool::place(plynth::Vec2 centre, double radius)
{
    const plynth::Floor* floor = host_.floor();
    if (floor == nullptr || host_.document().isReadOnly() || !(radius > 0.0))
        return false;
    plynth::Shell shell;
    shell.type = typeId_;
    for (int i = 0; i < kFootPoints; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / kFootPoints;
        shell.outline.push_back(plynth::PlanXY{centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)});
    }
    shell.rise = std::max(1.0, std::min(3.0, radius));
    shell.thickness = 0.3;
    plynth::ShellOpening door;
    door.type = plynth::OpeningType::Door;
    door.angle = 90.0;
    door.width = plynth::kDefaultOpeningWidth;
    door.height = radius < 2.2 ? 0.8 * radius : plynth::kDefaultOpeningHeight;
    shell.openings.push_back(door);
    auto command = std::make_unique<plynth::AddShellCommand>(floor->id, shell);
    const plynth::AddShellCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    host_.selection().set(SelectionKind::Shell, QString::fromStdString(raw->newShellId()));
    return true;
}

// Esc drops the drag; + and - change the shell type.
bool ShellTool::keyPressed(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Escape:
        cancel();
        return true;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        stepType(true);
        break;
    case Qt::Key_Minus:
        stepType(false);
        break;
    default:
        return false;
    }
    host_.hintChanged();
    host_.canvas().viewport()->update();
    return true;
}

// Draws the round foot of the shell being dragged, its centre, its radius and its type.
void ShellTool::paint(QPainter& painter)
{
    if (!dragging_ || radius_ <= 0.0)
        return;
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (!ppm.has_value())
        return;
    const Theme& t = Theme::instance();
    PlanCanvas& canvas = host_.canvas();
    const QPointF centre = canvas.sceneToView(QPointF(centre_.x * *ppm, centre_.y * *ppm));
    const double r = radius_ * *ppm * canvas.zoom();
    const bool fits = radius_ >= kMinRadius;
    const QColor accent = fits ? t.planSelection() : t.sheetInk();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QColor fill = accent;
    fill.setAlpha(t.overlayAlpha());
    painter.setPen(QPen(accent, 1.5));
    painter.setBrush(fill);
    painter.drawEllipse(centre, r, r);
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    const double dot = t.pointDot() / 2.0;
    painter.drawEllipse(centre, dot, dot);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(t.sheetInk(), 1));
    painter.drawText(centre + QPointF(r + t.gap(), -4.0),
                     QObject::tr("%1, %2 m").arg(typeName()).arg(radius_, 0, 'f', 2));
}

}
