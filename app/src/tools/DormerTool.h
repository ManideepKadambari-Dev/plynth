#pragma once

#include "canvas/PlanCanvas.h"
#include "tools/Tool.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Plan.h>

#include <QPoint>
#include <QPointF>
#include <QString>

#include <array>
#include <optional>

namespace plynth::app {

// Moves the dormers of the shown floor along their eaves and changes their width. The Dormer tool and the Select
// tool both use it. A press on a dormer selects it and a drag moves it along the eaves, or anywhere with Ctrl.
// The two handles at the ends of the selected dormer's front change its width. Every change is a
// SetDormerCommand, and one drag is one undo step. A place where the dormer does not fit is skipped, so it stops
// at the last place that fits.
class DormerEditor {
public:
    explicit DormerEditor(ToolController& host) : host_(host) {}

    // True while a dormer is pressed or dragged.
    bool busy() const { return mode_ != Mode::None; }
    // A press on a width handle of the selected dormer starts a width drag. Returns true when it did.
    bool pressHandle(const ToolMouse& mouse);
    // A press on a dormer selects it and prepares a move. Returns true when it did.
    bool pressBody(const ToolMouse& mouse);
    void moved(const ToolMouse& mouse);
    void released();
    // True when the cursor is over a width handle.
    bool overHandle(const QPoint& view) const;
    void paintHandles(QPainter& painter, bool hover) const;
    void reset();

private:
    enum class Mode { None, MovePending, Move, Width };

    const plynth::Dormer* selected() const;
    std::optional<std::array<QPointF, 2>> handlesView() const;
    void moveTo(const ToolMouse& mouse);
    void widenTo(const ToolMouse& mouse);
    void tryValues(const plynth::Dormer& values);

    ToolController& host_;
    Mode mode_ = Mode::None;
    plynth::Id dormer_;
    QPoint pressView_;
    plynth::Vec2 start_;
    plynth::Vec2 grab_;
    plynth::Vec2 along_;
    int key_ = 0;
};

// Places dormers: a click on a pitched roof section of the shown floor adds a dormer whose front stands there,
// with the values of the selected dormer or the defaults, and selects it. While the cursor is over a roof an
// outline shows where the dormer would go, amber where it fits. Dormers are moved and widened with DormerEditor.
// The roof sections show on the plan while the tool is in use.
class DormerTool : public Tool {
public:
    explicit DormerTool(ToolController& host) : Tool(host), editor_(host) {}

    ToolId id() const override { return ToolId::Dormer; }
    QString hint() const override;
    QString tooltip() const override;

    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseReleased(const ToolMouse& mouse) override;
    void mouseLeft() override;
    bool keyPressed(QKeyEvent* event) override;
    void floorChanged() override;
    void documentChanged(unsigned changes) override;
    void paint(QPainter& painter) override;

    // Shows where a new dormer would go with its front at a place in metres, as the cursor would. For checks.
    void previewAt(plynth::Vec2 at);

private:
    plynth::Dormer newDormer(plynth::Vec2 at) const;
    void clearPreview();

    DormerEditor editor_;
    std::optional<OverlayDormer> preview_;
    std::optional<plynth::Vec2> previewAt_;
    bool hover_ = false;
};

}
