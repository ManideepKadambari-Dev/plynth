#pragma once

#include "canvas/PlanCanvas.h"
#include "tools/Tool.h"

#include <plynth/core/Plan.h>

#include <QPointF>

#include <optional>

namespace plynth::app {

// Puts bay windows on walls. Hover shows the bay a click would add, on the face of the wall the cursor is nearest, at
// the place the cursor is over; a click adds it with the default shape and selects it. A click on a bay selects it.
class BayWindowTool : public Tool {
public:
    explicit BayWindowTool(ToolController& host) : Tool(host) {}

    ToolId id() const override { return ToolId::BayWindow; }
    QString hint() const override;
    QString tooltip() const override;

    void activate() override;
    void deactivate() override;
    void mousePressed(const ToolMouse& mouse) override;
    void mouseMoved(const ToolMouse& mouse) override;
    void mouseLeft() override;
    void documentChanged(unsigned changes) override;
    void paint(QPainter& painter) override;

    // Adds a bay window on a wall face at an offset along the wall with the defaults and selects it. False when the
    // command is refused.
    bool place(const plynth::Id& wall, plynth::WallSide side, double offset);

private:
    std::optional<plynth::BayWindow> bayAt(const QPointF& scene) const;
    void refreshPreview();

    std::optional<QPointF> lastScene_;
    std::optional<plynth::BayWindow> preview_;
    OverlayBayWindow shape_;
};

}
